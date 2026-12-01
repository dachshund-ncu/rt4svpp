#ifndef RT4SV_OBSERVATION_IO_H
#define RT4SV_OBSERVATION_IO_H

#include "observation.h"

namespace observation_io {

enum class SelectionKind { Automatic, Files, List };

SelectionKind selectionKind(const std::filesystem::path& path);
std::vector<std::filesystem::path> resolveInputs(
    const std::vector<std::filesystem::path>& selection,
    SelectionKind kind = SelectionKind::Automatic);
Observation read(const std::filesystem::path& path);
void write(Observation& observation);

} // namespace observation_io

#endif
