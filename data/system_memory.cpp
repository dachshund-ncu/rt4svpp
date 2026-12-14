#include "storage_policy.h"

#include <algorithm>
#include <limits>

#if defined(__linux__)
#include <charconv>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/resource.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#endif

namespace {
#if defined(__linux__) || defined(_WIN32) || defined(__APPLE__)
void reduce(std::optional<std::uint64_t>& value, std::uint64_t limit)
{
    value = value ? std::min(*value, limit) : limit;
}
#endif

#if defined(__linux__)
void applyPhysicalLimit(MemoryInformation& memory, std::uint64_t limit,
                        std::optional<std::uint64_t> usage)
{
    reduce(memory.physicalLimit, limit);
    if (usage) reduce(memory.limitHeadroom, limit > *usage ? limit - *usage : 0);
    else memory.limitUncertain = true;
}
namespace fs = std::filesystem;

std::optional<std::uint64_t> numberFile(const fs::path& path)
{
    std::ifstream input(path);
    std::string text;
    if (!(input >> text)) return {};
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) return {};
    return value;
}

std::optional<std::uint64_t> kibibytes(const std::string& line, const char* field)
{
    if (line.rfind(field, 0) != 0) return {};
    std::istringstream input(line.substr(std::char_traits<char>::length(field)));
    std::uint64_t value;
    std::string unit;
    if (!(input >> value >> unit) || unit != "kB" ||
        value > std::numeric_limits<std::uint64_t>::max() / 1024) return {};
    return value * 1024;
}

bool includesMemoryController(const std::string& controllers)
{
    return ("," + controllers + ",").find(",memory,") != std::string::npos;
}

void inspectCgroup(MemoryInformation& memory, const fs::path& cgroup, bool unified)
{
    std::ifstream mounts("/proc/self/mountinfo");
    for (std::string line; std::getline(mounts, line);) {
        const auto separator = line.find(" - ");
        if (separator == std::string::npos) continue;
        std::istringstream fields(line.substr(separator + 3));
        std::string type, source, options;
        fields >> type >> source >> options;
        if (unified ? type != "cgroup2" : type != "cgroup" || !includesMemoryController(options))
            continue;

        std::istringstream prefix(line.substr(0, separator));
        std::string unused, root, mount;
        prefix >> unused >> unused >> unused >> root >> mount;
        if (root.empty() || mount.empty()) continue;
        const fs::path mountPath(mount);
        auto relative = cgroup.lexically_relative(root);
        // Namespaced cgroup paths may already be relative to the mounted root.
        if (relative.empty() || *relative.begin() == "..") relative = cgroup.relative_path();
        auto directory = (mountPath / relative).lexically_normal();
        if (directory.filename().empty()) directory = directory.parent_path();
        for (;;) {
            auto limit = numberFile(directory / (unified ? "memory.max" : "memory.limit_in_bytes"));
            // v1 uses a page-rounded LONG_MAX sentinel for an unlimited group.
            if (limit && (unified || *limit < (std::uint64_t{1} << 62)))
                applyPhysicalLimit(memory, *limit,
                    numberFile(directory / (unified ? "memory.current" : "memory.usage_in_bytes")));
            if (directory == mountPath || !directory.has_relative_path()) break;
            directory = directory.parent_path();
        }
    }
}

void addressSpaceLimit(MemoryInformation& memory, int resource, const char* field)
{
    struct rlimit limits{};
    if (getrlimit(resource, &limits) != 0 || limits.rlim_cur == RLIM_INFINITY) return;
    std::ifstream status("/proc/self/status");
    for (std::string line; std::getline(status, line);) {
        if (const auto usage = kibibytes(line, field)) {
            reduce(memory.addressSpaceHeadroom,
                   limits.rlim_cur > *usage ? limits.rlim_cur - *usage : 0);
            return;
        }
    }
    memory.limitUncertain = true;
}
#endif
} // namespace

MemoryInformation systemMemoryInformation()
{
    MemoryInformation memory;
#if defined(__linux__)
    std::ifstream info("/proc/meminfo");
    for (std::string line; std::getline(info, line);) {
        if (const auto total = kibibytes(line, "MemTotal:")) memory.total = total;
        if (const auto available = kibibytes(line, "MemAvailable:")) memory.available = available;
    }
    std::ifstream cgroups("/proc/self/cgroup");
    for (std::string line; std::getline(cgroups, line);) {
        const auto first = line.find(':');
        if (first == std::string::npos) continue;
        const auto second = line.find(':', first + 1);
        if (second == std::string::npos) continue;
        const auto controllers = line.substr(first + 1, second - first - 1);
        if (controllers.empty() || includesMemoryController(controllers))
            inspectCgroup(memory, fs::path(line.substr(second + 1)), controllers.empty());
    }
    addressSpaceLimit(memory, RLIMIT_AS, "VmSize:");
    addressSpaceLimit(memory, RLIMIT_DATA, "VmData:");
#elif defined(_WIN32)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        memory.total = status.ullTotalPhys;
        memory.available = status.ullAvailPhys;
        memory.addressSpaceHeadroom = status.ullAvailVirtual;
    }
    BOOL inJob = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), nullptr, &inJob)) {
        memory.limitUncertain = true;
    } else if (inJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION job{};
        if (!QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &job, sizeof(job), nullptr)) {
            memory.limitUncertain = true;
        } else {
            const auto flags = job.BasicLimitInformation.LimitFlags;
            // Job memory limits constrain committed virtual memory. Peak
            // usage provides conservative headroom when current usage is unavailable.
            const auto accountCommit = [&](std::uint64_t limit, std::uint64_t peak) {
                reduce(memory.addressSpaceHeadroom, limit > peak ? limit - peak : 0);
            };
            if (flags & JOB_OBJECT_LIMIT_JOB_MEMORY)
                accountCommit(job.JobMemoryLimit, job.PeakJobMemoryUsed);
            if (flags & JOB_OBJECT_LIMIT_PROCESS_MEMORY)
                accountCommit(job.ProcessMemoryLimit, job.PeakProcessMemoryUsed);
        }
    }
#elif defined(__APPLE__)
    std::uint64_t bytes = 0;
    std::size_t length = sizeof(bytes);
    if (sysctlbyname("hw.memsize", &bytes, &length, nullptr, 0) == 0 && length == sizeof(bytes))
        memory.total = bytes;
    const auto host = mach_host_self();
    vm_size_t pageSize = 0;
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_page_size(host, &pageSize) == KERN_SUCCESS &&
        host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &count) == KERN_SUCCESS) {
        // Use the free and inactive page counts as a headroom estimate.
        memory.available = (std::uint64_t{vm.free_count} + vm.inactive_count) * pageSize;
        if (memory.total) memory.available = std::min(*memory.total, *memory.available);
    }
    mach_port_deallocate(mach_task_self(), host);
    struct rlimit limits{};
    if (getrlimit(RLIMIT_AS, &limits) == 0 && limits.rlim_cur != RLIM_INFINITY) {
        mach_task_basic_info_data_t task{};
        mach_msg_type_number_t taskCount = MACH_TASK_BASIC_INFO_COUNT;
        if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                      reinterpret_cast<task_info_t>(&task), &taskCount) == KERN_SUCCESS)
            reduce(memory.addressSpaceHeadroom, limits.rlim_cur > task.virtual_size
                ? limits.rlim_cur - task.virtual_size : 0);
        else memory.limitUncertain = true;
    }
#endif
    return memory;
}
