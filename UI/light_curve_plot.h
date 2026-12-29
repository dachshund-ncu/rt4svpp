#ifndef RT4SV_LIGHT_CURVE_PLOT_H
#define RT4SV_LIGHT_CURVE_PLOT_H

#include "UI/plot/chart.h"
#include "data/light_curve.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

// Presentation-only bounds; a finite plotted point contributes both axes.
// Missing points cannot extend either the measured series or its error bars.
namespace light_curve_plot {
inline std::optional<rt4plot::ObservationIdentity> identity(
    const rt4plot::DatasetView& native, rt4plot::Id generation, const light_curve::Measurement& sample)
{
    if (!sample.observationNumber) return {};
    const rt4plot::ObservationIdentity id{generation, sample.observationNumber - 1};
    if (!id.validFor(native)) return {};
    const auto& record = native.record(id.epoch);
    if (sample.observationPath != record.absolutePath &&
        !(record.absolutePath.empty() && sample.observationPath == record.filename)) return {};
    return id;
}

inline bool displayed(const rt4plot::Series& graph)
{
    return graph.visible() && (graph.lineStyle() == rt4plot::Series::Connected ||
                               graph.scatterStyle().shape() != rt4plot::MarkerStyle::None);
}

inline std::optional<rt4plot::ObservationIdentity> pick(const rt4plot::Chart& chart, QPointF pixel)
{
    constexpr double radius = 8;
    const QRectF viewport(chart.axisRect()->rect());
    if (!viewport.contains(pixel)) return {};
    const double low = chart.xAxis->pixelToCoord(pixel.x() - radius);
    const double high = chart.xAxis->pixelToCoord(pixel.x() + radius);
    double best = std::numeric_limits<double>::infinity();
    std::optional<rt4plot::ObservationIdentity> hit;
    bool ambiguous = false;
    for (const auto* graph : chart.graphs()) {
        if (!graph->observationAt || !displayed(*graph)) continue;
        const auto* data = graph->data();
        const auto end = data->findEnd(high);
        for (auto it = data->findBegin(low); it != end; ++it) {
            const auto sample = *it;
            if (!std::isfinite(sample.key) || !std::isfinite(sample.value)) continue;
            const QPointF screen(chart.xAxis->coordToPixel(sample.key), chart.yAxis->coordToPixel(sample.value));
            if (!viewport.contains(screen)) continue;
            const auto delta = screen - pixel;
            const double distance = QPointF::dotProduct(delta, delta);
            if (distance > radius * radius || distance > best) continue;
            const auto id = graph->observationAt(it - data->begin());
            if (distance == best && hit != id) ambiguous = true;
            if (distance < best) {
                best = distance;
                hit = id;
                ambiguous = false;
            }
        }
    }
    return ambiguous ? std::nullopt : hit;
}

struct Extent {
    double lower = std::numeric_limits<double>::infinity();
    double upper = -std::numeric_limits<double>::infinity();

    void add(double value)
    {
        if (std::isfinite(value)) {
            lower = std::min(lower, value);
            upper = std::max(upper, value);
        }
    }
    bool empty() const { return lower > upper; }
    bool outside(const rt4plot::Range& range) const
    {
        return !empty() && (lower < range.lower || upper > range.upper);
    }
};

inline rt4plot::ErrorPoint intervalError(const light_curve::Snapshot& source, std::size_t i)
{
    const auto& r = source.intervals->rows.at(i);
    const auto y = source.sample(i).value;
    if (!std::isfinite(y) || !r.drawable() || source.measurementOutsideInterval(i))
        return {NAN,NAN};
    return {y - r.lower, r.upper - y};
}

struct Bounds {
    Extent x, y;

    void add(const rt4plot::Series* graph, const rt4plot::ErrorSeries* errors = nullptr,
             bool includeHidden = false)
    {
        if (!graph || (!includeHidden && !graph->visible())) return;
        const auto data = graph->data();
        const auto uncertainty = errors && (includeHidden || errors->visible()) ? errors->data() : nullptr;
        for (auto i = 0; i < data->size(); ++i) {
            const auto it = data->at(i);
            if (!std::isfinite(it->key) || !std::isfinite(it->value)) continue;
            x.add(it->key);
            y.add(it->value);
            if (uncertainty && i < uncertainty->size()) {
                const auto& error = uncertainty->at(i);
                if (std::isfinite(error.errorMinus) && error.errorMinus >= -error.errorPlus)
                    y.add(it->value - error.errorMinus);
                if (std::isfinite(error.errorPlus) && error.errorPlus >= -error.errorMinus)
                    y.add(it->value + error.errorPlus);
            }
        }
    }
};

enum class Domain { Unbounded, Positive, Power };

inline std::optional<rt4plot::Range> fitted(const Extent& extent, Domain domain = Domain::Unbounded,
                                     double singletonPadding = 0, double lowerFraction = 0.05,
                                     double upperFraction = 0.05)
{
    if (extent.empty()) return {};
    const double span = extent.upper - extent.lower;
    const double magnitude = std::max(std::abs(extent.lower), std::abs(extent.upper));
    double lowerPadding = span * lowerFraction;
    double upperPadding = span * upperFraction;
    if (span == 0) {
        // An isolated epoch has a natural half-day/half-index margin.
        // A constant nonzero amplitude instead uses its own scale.
        const double padding = singletonPadding > 0 ? singletonPadding :
                  domain == Domain::Power ? 0.01 : magnitude > 0 ? magnitude * 0.05 : 0.5;
        lowerPadding = upperPadding = padding;
    }
    const double minimumPadding = std::max(8 * std::numeric_limits<double>::epsilon() * magnitude,
                                           10 * rt4plot::Range::minRange);
    rt4plot::Range range(extent.lower - std::max(lowerPadding, minimumPadding),
                   extent.upper + std::max(upperPadding, minimumPadding));
    if (domain == Domain::Positive) {
        // Keep a positive period lower edge even for very broad searches.
        if (range.lower <= 0) range.lower = extent.lower * 0.95;
    }
    // Power is normalized scientifically, but its visual camera may extend
    // slightly outside [0,1] to keep peaks away from the plot boundary.
    if (rt4plot::Range::validRange(range)) return range;
    // Never hand the renderer a nonrepresentable range. If margin alone
    // exceeds its coordinate limits, try the actual extent.
    rt4plot::Range raw(extent.lower, extent.upper);
    if (rt4plot::Range::validRange(raw)) return raw;
    return {};
}

inline void apply(rt4plot::ChartAxis* axis, const Extent& extent, bool expand = false,
                  Domain domain = Domain::Unbounded, double singletonPadding = 0,
                  double lowerFraction = 0.05, double upperFraction = 0.05)
{
    if (expand && !extent.outside(axis->range())) return;
    if (auto range = fitted(extent, domain, singletonPadding, lowerFraction, upperFraction)) {
        if (expand) range->expand(axis->range());
        if (rt4plot::Range::validRange(*range)) axis->setRange(*range);
    }
}
}

using LightCurvePlot = rt4plot::Chart;

#endif
