#ifndef RT4SV_SPECTRUM_MESH_H
#define RT4SV_SPECTRUM_MESH_H

#include "spectral_storage.h"
#include "temporal_coverage.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <vector>

namespace spectrum3d {
struct NativePoint { std::size_t observation = 0, channel = 0; };
struct NativeRow {
    std::size_t observation = 0;
    double mjd = 0.;
    SharedAxis velocity;
    SampleRow samples;
    std::uint64_t revision = 0;
};

// A source snapshot borrows immutable shared axes and sample buffers. Indices
// in rows match the distinct-epoch indices in the coverage snapshot.
struct Source {
    TemporalCoverage coverage;
    std::vector<NativeRow> rows;
};

struct Extent {
    double lower = std::numeric_limits<double>::infinity();
    double upper = -std::numeric_limits<double>::infinity();
    bool valid() const { return lower <= upper; }
    void include(double value);
    void include(Extent range);
    double normalized(double value) const;
    double physical(double value) const;
};
struct RowSummary {
    Extent amplitude;
    Extent hole;
    std::uint64_t revision = 0;
};
using Summaries = std::vector<RowSummary>;

struct Position { float x, y, z; };
struct Mesh {
    std::array<Extent, 3> bounds;
    std::vector<Position> vertices;
    std::vector<NativePoint> native;
    std::vector<std::uint32_t> points, lines, triangles;
    std::size_t epochs = 0;
    double lodMs = 0, geometryMs = 0;
    std::size_t bytes() const;
};

enum class Mode { Waterfall, Surface };
struct Plan {
    std::size_t epochs = 128;
    std::size_t knots = 144;
    std::size_t vertices = 60000;
    std::size_t triangles = 36000;
};

Summaries summarize(const Source&, const Summaries* previous = nullptr, const std::atomic<bool>* cancel = nullptr);
Mesh build(const Source&, Mode, Plan, const Summaries* = nullptr,
           std::size_t selectedObservation = std::numeric_limits<std::size_t>::max(),
           const std::atomic<bool>* cancel = nullptr);
Mesh selectedCurve(const NativeRow&, const std::array<Extent, 3>& bounds, std::size_t knots = 2048);
} // namespace spectrum3d
#endif
