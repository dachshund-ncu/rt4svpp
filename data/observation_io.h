#ifndef RT4SV_OBSERVATION_IO_H
#define RT4SV_OBSERVATION_IO_H

#include "observation.h"

namespace observation_io {

enum class SelectionKind { Automatic, Files, List };

SelectionKind selectionKind(const std::filesystem::path& path);
std::vector<std::filesystem::path> resolveInputs(
    const std::vector<std::filesystem::path>& selection,
    SelectionKind kind = SelectionKind::Automatic);
// Parallel reads are permitted only with a reentrant CFITSIO runtime.
bool supportsParallelReads();
Observation read(const std::filesystem::path& path, ExactStorage mode = ExactStorage::Lazy);
std::optional<SpectralLayout> inspectLayout(const std::filesystem::path& path);
bool write(Observation& observation); // true when verified stored sample values differ

} // namespace observation_io

#endif
