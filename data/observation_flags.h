#ifndef RT4SV_OBSERVATION_FLAGS_H
#define RT4SV_OBSERVATION_FLAGS_H

#include <filesystem>
#include <string>
#include <unordered_set>

namespace observation_flags {

inline constexpr char defaultFilename[] = "flagged_obs.dat";

std::filesystem::path resolve(const std::string& filename,
                              const std::filesystem::path& firstObservation);
std::unordered_set<std::string> read(const std::filesystem::path& path, bool optional);
void append(const std::filesystem::path& path, const std::string& basename);

} // namespace observation_flags

#endif
