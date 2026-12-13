#include "storage_policy.h"

#include <algorithm>
#include <limits>

namespace {
constexpr std::uint64_t MiB = 1024 * 1024;
constexpr std::uint64_t GiB = 1024 * MiB;
constexpr std::uint64_t lazyPreferenceThreshold = 8 * GiB;
constexpr std::uint64_t rendererReserve = 384 * MiB;
constexpr std::uint64_t qtAndScienceReserve = 640 * MiB;
constexpr std::uint64_t overheadPerObservation = 8192;

std::uint64_t addBytes(std::uint64_t left, std::uint64_t right)
{
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
    return right > maximum - left ? maximum : left + right;
}

std::uint64_t rowBytes(std::uint64_t count, unsigned width)
{
    constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
    return width && count > maximum / width ? maximum : count * width;
}

std::uint64_t subtract(std::uint64_t left, std::uint64_t right)
{
    return left > right ? left - right : 0;
}

void reduce(std::optional<std::uint64_t>& value, std::optional<std::uint64_t> limit)
{
    if (limit) value = value ? std::min(*value, *limit) : limit;
}
}

void StorageEstimate::add(SpectralLayout layout)
{
    if (layout.independent) {
        independent = addBytes(independent, rowBytes(layout.channels, 32));
    } else {
        circular = addBytes(circular, rowBytes(layout.channels, layout.circularBytesPerChannel));
        fullStokes = addBytes(fullStokes, rowBytes(layout.channels, 16));
    }
    // Budget one native double axis pair per record. Loader interning can
    // reduce this once the exact reconstructed grids are known.
    axesUpperBound = addBytes(axesUpperBound, rowBytes(layout.channels, 16));
    overhead = addBytes(overhead, overheadPerObservation);
    // Upper-bound live decoder scratch using the largest native width.
    temporary = std::max(temporary, rowBytes(layout.channels, 16 * 32));
}

std::uint64_t StorageEstimate::dataset(ExactStorage mode) const
{
    const auto samples = addBytes(circular, independent);
    const auto base = addBytes(addBytes(samples, axesUpperBound), overhead);
    return mode == ExactStorage::Full ? addBytes(base, fullStokes) : base;
}

std::uint64_t StorageDecision::replacementPeak(ExactStorage mode) const
{
    return addBytes(active, addBytes(estimate.dataset(mode), estimate.temporary));
}

StorageDecision chooseStorage(StoragePreference requested, MemoryInformation memory,
                              StorageEstimate estimate, std::uint64_t active)
{
    StorageDecision out;
    out.requested = requested;
    out.memory = memory;
    out.estimate = estimate;
    out.active = active;
    auto ceiling = memory.total;
    reduce(ceiling, memory.physicalLimit);
    out.reserve = addBytes(rendererReserve + qtAndScienceReserve, ceiling.value_or(0) / 8);

    if (memory.total && *memory.total && memory.available && *memory.available <= *memory.total &&
        !memory.limitUncertain) {
        // Available bytes already reflect active allocations. The independent
        // physical ceiling check accounts explicitly for a staged replacement.
        auto available = memory.available;
        reduce(available, memory.limitHeadroom);
        reduce(available, memory.addressSpaceHeadroom);
        reduce(available, subtract(*ceiling, active));
        out.availableBudget = subtract(*available, out.reserve);
    }
    const auto incrementalPeak = addBytes(estimate.dataset(ExactStorage::Full), estimate.temporary);
    const bool enough = out.availableBudget && incrementalPeak <= *out.availableBudget;
    if (requested == StoragePreference::ExactFull) {
        out.effective = ExactStorage::Full;
        out.warnFull = estimate.complete && out.availableBudget && !enough;
        out.reason = out.warnFull ? "Exact Full requested. Estimated peak exceeds the available budget."
                                  : "Exact Full requested.";
    } else if (requested == StoragePreference::ExactLazy) {
        out.reason = "Exact Lazy requested.";
    } else if (!out.availableBudget) {
        out.reason = "Exact Lazy selected because reliable memory information is unavailable.";
    } else if (*ceiling <= lazyPreferenceThreshold) {
        out.reason = "Exact Lazy selected for a physical memory ceiling of 8 GiB or less.";
    } else if (!estimate.complete) {
        out.reason = "Exact Lazy selected because input metadata could not bound the full dataset.";
    } else if (!enough) {
        out.reason = "Exact Lazy selected because the estimated full dataset peak exceeds the available budget.";
    } else {
        out.effective = ExactStorage::Full;
        out.reason = "Exact Full selected because the estimated dataset and replacement fit the available budget.";
    }
    return out;
}
