#include "observation_flags.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace observation_flags {

namespace fs = std::filesystem;

fs::path resolve(const std::string& filename, const fs::path& firstObservation)
{
    if (filename == defaultFilename)
        return firstObservation.parent_path() / filename;
    return fs::absolute(filename).lexically_normal();
}

std::unordered_set<std::string> read(const fs::path& path, bool optional)
{
    if (optional && !fs::exists(path))
        return {};
    if (!fs::is_regular_file(path))
        throw std::runtime_error("Cannot open observation flags: " + path.string());

    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("Cannot open observation flags: " + path.string());

    std::unordered_set<std::string> flags;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (std::any_of(line.begin(), line.end(), [](unsigned char character) {
                return character < 32 && character != '\t';
            }))
            throw std::runtime_error("Invalid text in observation flags: " + path.string());
        if (!line.empty())
            flags.insert(fs::path(line).filename().string());
    }
    if (!file.eof() || file.bad())
        throw std::runtime_error("Cannot read observation flags: " + path.string());
    return flags;
}

void append(const fs::path& path, const std::string& basename)
{
    if (basename.find_first_of("\r\n") != std::string::npos)
        throw std::runtime_error("Observation filename contains a line break: " + basename);
    // A hand-edited list may end without a newline.
    bool needsNewline = false;
    if (fs::exists(path)) {
        const auto flags = read(path, false);
        if (flags.count(basename))
            return;
        if (fs::file_size(path) != 0) {
            std::ifstream existing(path, std::ios::binary);
            existing.seekg(-1, std::ios::end);
            const int last = existing.get();
            if (last == std::char_traits<char>::eof())
                throw std::runtime_error("Cannot read observation flags: " + path.string());
            needsNewline = last != '\n';
        }
    }
    std::ofstream file(path, std::ios::app);
    if (needsNewline)
        file << '\n';
    file << basename << '\n';
    file.close();
    if (!file)
        throw std::runtime_error("Cannot write observation flags: " + path.string());
}

} // namespace observation_flags
