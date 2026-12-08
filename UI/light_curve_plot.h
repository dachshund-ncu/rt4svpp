#ifndef RT4SV_LIGHT_CURVE_PLOT_H
#define RT4SV_LIGHT_CURVE_PLOT_H

#include "libs/qcustomplot.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

// Presentation-only bounds; a finite plotted point contributes both axes.
// Missing points cannot extend either the measured series or its error bars.
namespace light_curve_plot {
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
    bool outside(const QCPRange& range) const
    {
        return !empty() && (lower < range.lower || upper > range.upper);
    }
};

struct Bounds {
    Extent x, y;

    void add(const QCPGraph* graph, const QCPErrorBars* errors = nullptr)
    {
        if (!graph || !graph->visible()) return;
        const auto data = graph->data();
        const auto uncertainty = errors && errors->visible() ? errors->data() : QSharedPointer<QCPErrorBarsDataContainer>{};
        for (auto i = 0; i < data->size(); ++i) {
            const auto it = data->at(i);
            if (!std::isfinite(it->key) || !std::isfinite(it->value)) continue;
            x.add(it->key);
            y.add(it->value);
            if (uncertainty && i < uncertainty->size()) {
                const auto& error = uncertainty->at(i);
                if (std::isfinite(error.errorMinus) && error.errorMinus >= 0)
                    y.add(it->value - error.errorMinus);
                if (std::isfinite(error.errorPlus) && error.errorPlus >= 0)
                    y.add(it->value + error.errorPlus);
            }
        }
    }
};

enum class Domain { Unbounded, Positive, Power };

inline std::optional<QCPRange> fitted(const Extent& extent, Domain domain = Domain::Unbounded,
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
                                           10 * QCPRange::minRange);
    QCPRange range(extent.lower - std::max(lowerPadding, minimumPadding),
                   extent.upper + std::max(upperPadding, minimumPadding));
    if (domain == Domain::Positive) {
        // Keep a positive period lower edge even for very broad searches.
        if (range.lower <= 0) range.lower = extent.lower * 0.95;
    }
    // Power is normalized scientifically, but its visual camera may extend
    // slightly outside [0,1] to keep peaks away from the plot boundary.
    if (QCPRange::validRange(range)) return range;
    // Never hand QCustomPlot a nonrepresentable range. If margin alone
    // exceeds its coordinate limits, try the actual extent.
    QCPRange raw(extent.lower, extent.upper);
    if (QCPRange::validRange(raw)) return raw;
    return {};
}

inline void apply(QCPAxis* axis, const Extent& extent, bool expand = false,
                  Domain domain = Domain::Unbounded, double singletonPadding = 0,
                  double lowerFraction = 0.05, double upperFraction = 0.05)
{
    if (expand && !extent.outside(axis->range())) return;
    if (auto range = fitted(extent, domain, singletonPadding, lowerFraction, upperFraction)) {
        if (expand) range->expand(axis->range());
        if (QCPRange::validRange(*range)) axis->setRange(*range);
    }
}
}

// Fit is always a data/command operation in the owner, never an exposure
// operation. Match Single Spectrum's activation pattern: finish pending
// content/geometry/device-pixel-ratio work before first paint.
class LightCurvePlot final : public QCustomPlot {
public:
    using QCustomPlot::QCustomPlot;

protected:
    void showEvent(QShowEvent* event) override
    {
        QCustomPlot::showEvent(event);
        const bool geometryChanged = viewport() != rect();
        const double ratio = devicePixelRatioF();
        const bool scaleChanged = !qFuzzyCompare(ratio, bufferDevicePixelRatio());
        if (geometryChanged) setViewport(rect());
        if (scaleChanged) setBufferDevicePixelRatio(ratio);
        if (firstShow_ || geometryChanged || scaleChanged || mReplotQueued)
            replot(rpQueuedRefresh);
        firstShow_ = false;
    }
    void resizeEvent(QResizeEvent*) override
    {
        setViewport(rect());
        replot(rpQueuedReplot);
    }

private:
    bool firstShow_ = true;
};

#endif
