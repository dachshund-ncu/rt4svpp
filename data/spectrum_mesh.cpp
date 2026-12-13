#include "spectrum_mesh.h"
#include "velocity_grid.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>

namespace spectrum3d {
namespace {
using Clock = std::chrono::steady_clock;
double ms(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

bool stopped(const std::atomic<bool>* flag) { return flag && flag->load(std::memory_order_relaxed); }

struct Knot {
    double velocity, amplitude;
    std::size_t channel;
};
using Run = std::vector<Knot>;
using Curve = std::vector<Run>;

Extent domain(const NativeRow& row)
{
    if (!row.velocity.size()) return {};
    return {std::min(row.velocity.front(), row.velocity.back()), std::max(row.velocity.front(), row.velocity.back())};
}

Curve curve(const NativeRow& row, std::size_t limit)
{
    Curve result;
    const VelocityGrid grid(row.velocity);
    if (!grid.size() || !limit) return result;
    // Reserve room for the first, last, minimum and maximum of each bucket.
    const auto buckets = std::max<std::size_t>(1, limit / 4);
    const auto stride = grid.size() <= limit ? 1 : (grid.size() + buckets - 1) / buckets;
    row.samples.visit([&](const auto& values) {
        std::size_t used = 0;
        bool newRun = true;
        for (std::size_t i = 0; i < grid.size() && used < limit;) {
            const auto first = i;
            const auto firstChannel = grid.channel(first);
            const double initial = values[firstChannel];
            if (!std::isfinite(initial)) {
                newRun = true;
                ++i;
                continue;
            }
            const auto end = std::min(grid.size(), (i / stride + 1) * stride);
            auto minimum = i, maximum = i;
            double low = initial, high = initial;
            for (++i; i < end; ++i) {
                const double value = values[grid.channel(i)];
                if (!std::isfinite(value)) break;
                if (value < low) { low = value; minimum = i; }
                if (value > high) { high = value; maximum = i; }
            }
            if (newRun) result.emplace_back();
            auto& run = result.back();
            newRun = false;
            std::array<std::size_t, 4> keep{first, minimum, maximum, i - 1};
            std::sort(keep.begin(), keep.end());
            const auto last = std::unique(keep.begin(), keep.end());
            for (auto k = keep.begin(); k != last && used < limit; ++k, ++used) {
                const auto channel = grid.channel(*k);
                run.push_back({row.velocity[channel], values[channel], channel});
            }
        }
    });
    return result;
}

// Clip on the original finite native segment, even if a bucket omitted one
// of its samples. The attached provenance is one of its native endpoints.
Knot atVelocity(const NativeRow& row, double velocity)
{
    const VelocityGrid grid(row.velocity);
    std::size_t first = 0, last = grid.size() - 1;
    while (first + 1 < last) {
        const auto middle = first + (last - first) / 2;
        if (grid.center(middle) <= velocity) first = middle;
        else last = middle;
    }
    const auto a = grid.channel(first), b = grid.channel(last);
    const double x = row.velocity[a], y = row.velocity[b];
    if (velocity == x) return {velocity, row.samples[a], a};
    if (velocity == y) return {velocity, row.samples[b], b};
    const double fraction = (velocity - x) / (y - x);
    const double amplitude = (1. - fraction) * row.samples[a] + fraction * row.samples[b];
    return {velocity, amplitude, fraction <= .5 ? a : b};
}

Run clip(const Run& run, const NativeRow& row, Extent interval)
{
    const auto first = std::upper_bound(run.begin(), run.end(), interval.lower,
                                       [](double v, const Knot& k) { return v < k.velocity; });
    const auto last = std::lower_bound(first, run.end(), interval.upper,
                                      [](const Knot& k, double v) { return k.velocity < v; });
    Run result;
    result.reserve(std::size_t(last - first) + 2);
    result.push_back(atVelocity(row, interval.lower));
    result.insert(result.end(), first, last);
    result.push_back(atVelocity(row, interval.upper));
    return result;
}

std::vector<std::size_t> epochs(const Source& source, std::size_t limit, const Summaries* stats,
                                std::size_t selected, Mode mode)
{
    const auto count = source.rows.size();
    if (count <= limit) {
        std::vector<std::size_t> all(count);
        std::iota(all.begin(), all.end(), std::size_t{0});
        return all;
    }
    std::vector<std::size_t> chosen{0, count - 1};
    const auto rep = std::lower_bound(source.rows.begin(), source.rows.end(), selected,
        [](const NativeRow& row, std::size_t index) { return row.observation < index; });
    if (rep != source.rows.end() && rep->observation == selected) chosen.push_back(rep - source.rows.begin());
    if (source.coverage.mode() == GapDisplayMode::Masked) {
        const auto& gaps = source.coverage.gaps();
        std::vector<const ObservationGap*> longest;
        longest.reserve(gaps.size());
        for (const auto& gap : gaps) longest.push_back(&gap);
        const auto take = std::min({longest.size(), limit / 4, (limit - chosen.size()) / 2});
        std::partial_sort(longest.begin(), longest.begin() + take, longest.end(),
            [](const ObservationGap* a, const ObservationGap* b) {
                const double x = a->centers.upper - a->centers.lower;
                const double y = b->centers.upper - b->centers.lower;
                return x != y ? x > y : a->rightEpoch < b->rightEpoch;
            });
        for (std::size_t i = 0; i < take; ++i) {
            chosen.push_back(longest[i]->rightEpoch - 1);
            chosen.push_back(longest[i]->rightEpoch);
        }
    }
    const bool localStrips = mode == Mode::Surface && source.coverage.mode() == GapDisplayMode::Masked;
    const std::size_t buckets = (limit - chosen.size()) / (localStrips ? 4 : 2);
    const auto include = [&](std::size_t epoch) {
        chosen.push_back(epoch);
        // In heavily fragmented time coverage, give extrema a native
        // neighbor in their own segment so the overview can show local
        // surface patches where a long bridge would be inadmissible.
        if (localStrips) {
            if (source.coverage.canConnect(epoch, epoch+1)) chosen.push_back(epoch+1);
            else if (epoch && source.coverage.canConnect(epoch-1, epoch)) chosen.push_back(epoch-1);
        }
    };
    for (std::size_t bucket = 0; bucket < buckets; ++bucket) {
        const auto first = bucket * count / buckets;
        const auto last = (bucket + 1) * count / buckets;
        auto minEpoch = first + (last - first - 1) / 2;
        auto maxEpoch = std::min(minEpoch + 1, last - 1);
        if (stats) {
            Extent range;
            for (auto i = first; i < last; ++i) {
                const auto amplitude = (*stats)[i].amplitude;
                if (amplitude.lower < range.lower) { range.lower = amplitude.lower; minEpoch = i; }
                if (amplitude.upper > range.upper) { range.upper = amplitude.upper; maxEpoch = i; }
            }
        }
        include(minEpoch);
        include(maxEpoch);
    }
    std::sort(chosen.begin(), chosen.end());
    chosen.erase(std::unique(chosen.begin(), chosen.end()), chosen.end());
    return chosen;
}

struct Builder {
    Mesh mesh;
    const Plan& budget;

    std::uint32_t vertex(const NativeRow& row, const Knot& k)
    {
        const auto index = static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({float(mesh.bounds[0].normalized(k.velocity)),
            float(mesh.bounds[1].normalized(row.mjd)), float(mesh.bounds[2].normalized(k.amplitude))});
        mesh.native.push_back({row.observation, k.channel});
        return index;
    }

    void line(const NativeRow& row, const Curve& runs)
    {
        for (const auto& run : runs) {
            if (run.empty() || mesh.vertices.size() + run.size() > budget.vertices) return;
            auto previous = vertex(row, run.front());
            if (run.size() == 1) mesh.points.push_back(previous);
            for (std::size_t i = 1; i < run.size(); ++i) {
                const auto next = vertex(row, run[i]);
                mesh.lines.insert(mesh.lines.end(), {previous, next});
                previous = next;
            }
        }
    }

    void strip(const NativeRow& a, const NativeRow& b, const Run& first, const Run& second)
    {
        const auto count = first.size() + second.size();
        if (mesh.vertices.size() + count > budget.vertices ||
            mesh.triangles.size()/3 + count - 2 > budget.triangles) return;
        if (!std::isfinite(first.front().amplitude) || !std::isfinite(first.back().amplitude) ||
            !std::isfinite(second.front().amplitude) || !std::isfinite(second.back().amplitude)) return;
        const auto left = static_cast<std::uint32_t>(mesh.vertices.size());
        for (const auto& k : first) vertex(a,k);
        const auto right = static_cast<std::uint32_t>(mesh.vertices.size());
        for (const auto& k : second) vertex(b,k);
        std::uint32_t i = 0, j = 0;
        while (i+1 < first.size() || j+1 < second.size()) {
            if (j+1 == second.size() || (i+1 < first.size() && first[i+1].velocity <= second[j+1].velocity)) {
                mesh.triangles.insert(mesh.triangles.end(), {left+i, left+i+1, right+j});
                ++i;
            } else {
                mesh.triangles.insert(mesh.triangles.end(), {left+i, right+j+1, right+j});
                ++j;
            }
        }
    }

    void pair(const NativeRow& a, const NativeRow& b, const Curve& left, const Curve& right,
              Extent shared, Extent omitted)
    {
        for (std::size_t l = 0, r = 0; l < left.size() && r < right.size();) {
            const auto& x = left[l];
            const auto& y = right[r];
            const Extent overlap{std::max({shared.lower,x.front().velocity,y.front().velocity}),
                                 std::min({shared.upper,x.back().velocity,y.back().velocity})};
            const auto append = [&](Extent part) {
                if (part.lower < part.upper) strip(a,b,clip(x,a,part),clip(y,b,part));
            };
            if (omitted.valid()) {
                append({overlap.lower, std::min(overlap.upper, omitted.lower)});
                append({std::max(overlap.lower, omitted.upper), overlap.upper});
            } else append(overlap);
            if (x.back().velocity <= y.back().velocity) ++l;
            else ++r;
        }
    }
};
} // namespace

void Extent::include(double value)
{
    if (!std::isfinite(value)) return;
    lower = std::min(lower, value);
    upper = std::max(upper, value);
}
void Extent::include(Extent range)
{
    if (range.valid()) { include(range.lower); include(range.upper); }
}
double Extent::normalized(double value) const
{
    if (!valid() || lower == upper) return 0.;
    const double span = upper - lower;
    if (std::isfinite(span)) return (value - lower) / span - .5;
    return (value*.5 - lower*.5) / (upper*.5 - lower*.5) - .5;
}
double Extent::physical(double value) const
{
    if (!valid()) return 0.;
    const double fraction = value + .5;
    return (1. - fraction) * lower + fraction * upper;
}
std::size_t Mesh::bytes() const
{
    return vertices.capacity()*sizeof(Position) + native.capacity()*sizeof(NativePoint) +
           (points.capacity()+lines.capacity()+triangles.capacity())*sizeof(std::uint32_t);
}

Summaries summarize(const Source& source, const Summaries* previous, const std::atomic<bool>* cancel)
{
    Summaries result;
    result.reserve(source.rows.size());
    for (std::size_t i = 0; i < source.rows.size(); ++i) {
        if (stopped(cancel)) return {};
        const auto& row = source.rows[i];
        if (previous && i < previous->size() && (*previous)[i].revision == row.revision) {
            result.push_back((*previous)[i]);
            continue;
        }
        RowSummary summary;
        summary.revision = row.revision;
        row.samples.visit([&](const auto& values) {
            for (std::size_t channel = 0; channel < values.size(); ++channel) {
                const double value = values[channel];
                if (std::isfinite(value)) summary.amplitude.include(value);
                else {
                    summary.hole.include(row.velocity[channel ? channel-1 : channel]);
                    summary.hole.include(row.velocity[std::min(channel+1,values.size()-1)]);
                }
            }
        });
        result.push_back(summary);
    }
    return result;
}

Mesh build(const Source& source, Mode mode, Plan plan, const Summaries* summaries,
           std::size_t selected, const std::atomic<bool>* cancel)
{
    if (source.rows.empty()) return {};
    plan.epochs = std::clamp<std::size_t>(plan.epochs,4,512);
    plan.knots = std::clamp<std::size_t>(plan.knots,4,2048);
    plan.vertices = std::min<std::size_t>(plan.vertices,180000);
    plan.triangles = std::min<std::size_t>(plan.triangles,100000);
    // Keep even the temporary set of per-row curves within the vertex budget.
    plan.knots = std::min(plan.knots,std::max<std::size_t>(4,plan.vertices / plan.epochs));
    const auto* stats = summaries && summaries->size() == source.rows.size() ? summaries : nullptr;
    Builder out{{}, plan};
    const auto lod = Clock::now();
    const auto chosen = epochs(source,plan.epochs,stats,selected,mode);
    out.mesh.epochs = chosen.size();
    out.mesh.lodMs = ms(lod);
    const auto geometry = Clock::now();
    for (const auto& row : source.rows) out.mesh.bounds[0].include(domain(row));
    out.mesh.bounds[1] = {source.rows.front().mjd, source.rows.back().mjd};
    if (stats) for (const auto& s : *stats) out.mesh.bounds[2].include(s.amplitude);
    std::vector<Curve> curves;
    curves.reserve(chosen.size());
    for (auto i : chosen) {
        if (stopped(cancel)) return {};
        curves.push_back(curve(source.rows[i],plan.knots));
        if (!stats) for (const auto& run : curves.back()) for (const auto& k : run)
            out.mesh.bounds[2].include(k.amplitude);
    }
    if (out.mesh.bounds[2].valid()) out.mesh.bounds[2].include(0.);
    // Leave room for isolated curves even if earlier pairs use the surface quota.
    std::vector<bool> connected(chosen.size());
    if (mode == Mode::Surface) for (std::size_t p = 1; p < chosen.size(); ++p) {
        if (stopped(cancel)) return {};
        const auto first = chosen[p-1], last = chosen[p];
        if (!stats && last != first+1) continue;
        if (source.coverage.mode() == GapDisplayMode::Masked && !source.coverage.canConnect(first,last)) continue;
        const auto& a = source.rows[first];
        const auto& b = source.rows[last];
        Extent shared{std::max(domain(a).lower,domain(b).lower),std::min(domain(a).upper,domain(b).upper)};
        Extent omitted;
        for (auto i = first+1; i < last; ++i) {
            const auto next = domain(source.rows[i]);
            shared.lower = std::max(shared.lower,next.lower);
            shared.upper = std::min(shared.upper,next.upper);
            omitted.include((*stats)[i].hole);
        }
        if (shared.lower < shared.upper) {
            const auto before = out.mesh.triangles.size();
            out.pair(a,b,curves[p-1],curves[p],shared,omitted);
            if (before != out.mesh.triangles.size()) connected[p-1] = connected[p] = true;
        }
    }
    for (std::size_t i = 0; i < chosen.size(); ++i)
        if (!connected[i]) out.line(source.rows[chosen[i]],curves[i]);
    out.mesh.geometryMs = ms(geometry);
    return std::move(out.mesh);
}

Mesh selectedCurve(const NativeRow& row, const std::array<Extent, 3>& bounds, std::size_t knots)
{
    Plan plan;
    plan.vertices = std::min<std::size_t>(knots,4096);
    Builder out{{},plan};
    out.mesh.bounds = bounds;
    out.line(row,curve(row,plan.vertices));
    return std::move(out.mesh);
}
} // namespace spectrum3d
