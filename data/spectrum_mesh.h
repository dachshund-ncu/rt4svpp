#ifndef RT4SV_SPECTRUM_MESH_H
#define RT4SV_SPECTRUM_MESH_H

#include "spectral_storage.h"
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace spectrum3d {
struct NativePoint { std::size_t observation = 0, channel = 0; };
struct NativeRow {
    std::size_t observation = 0;
    double mjd = 0.;
    SharedAxis velocity;
    SampleRow samples;
    bool connectPrevious = false;
};

// Only the rows intersecting the requested domain (plus possible boundary
// neighbors) are captured. Row handles share the authoritative sample storage.
using Source = std::vector<NativeRow>;

struct Extent {
    double lower = std::numeric_limits<double>::infinity();
    double upper = -std::numeric_limits<double>::infinity();
    bool valid() const { return std::isfinite(lower) && std::isfinite(upper) && lower <= upper; }
    bool contains(double value) const { return value >= lower && value <= upper; }
    bool operator==(const Extent& other) const { return lower == other.lower && upper == other.upper; }
    bool operator!=(const Extent& other) const { return !(*this == other); }
    void include(double value);
    double normalized(double value) const;
    double physical(double value) const;
};
using Domain = std::array<Extent, 3>;
enum class Mode { Waterfall, Surface };
enum class Detail { Native, Spectral, Coverage };
enum class Quality { Automatic, Native, Coverage };

struct Position { float x, y, z; };
struct Mesh {
    Domain bounds;
    std::vector<Position> vertices;
    std::vector<NativePoint> native;
    std::vector<std::uint32_t> points, lines, triangles, support;
    Detail detail = Detail::Native;
    std::size_t epochs = 0, represented = 0, pairs = 0;
    std::size_t rowsRead = 0, samplesRead = 0;
    double geometryMs = 0;
    std::size_t bytes() const;
};

struct Plan {
    std::size_t vertices = 180000;
    std::size_t triangles = 100000;
    std::size_t velocityBins = 96;
    std::size_t timeBins = 192;
    Quality quality = Quality::Automatic;
};

// Half-open index interval on the authoritative distinct-MJD centers.
std::pair<std::size_t,std::size_t> rowWindow(const std::vector<double>& centers, Extent time, Mode);
Mesh build(const Source&, const Domain&, Mode, Plan = {}, const std::atomic<bool>* cancel = nullptr);
Mesh selectedCurve(const NativeRow&, const Domain&, std::size_t vertices = 8192);
} // namespace spectrum3d
#endif
