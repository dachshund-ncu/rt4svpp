#ifndef RT4SV_DECIMAL_YEAR_AXIS_H
#define RT4SV_DECIMAL_YEAR_AXIS_H

#include "libs/qcustomplot.h"
#include <QDate>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

// Display only: proleptic Gregorian calendar, with exact fractional MJD days.
// The legacy Observation::decimalYear and export convention are not involved.
namespace decimal_year_axis {
constexpr qint64 mjdEpoch = 2400001;
inline double mjd(const QDate& date)
{
    return date.isValid() ? double(date.toJulianDay() - mjdEpoch)
                          : std::numeric_limits<double>::quiet_NaN();
}

inline double year(double time)
{
    if (!std::isfinite(time) || std::abs(time) > 1e11)
        return std::numeric_limits<double>::quiet_NaN();
    const auto date = QDate::fromJulianDay(mjdEpoch + qint64(std::floor(time)));
    if (!date.isValid() || date.year() < 1)
        return std::numeric_limits<double>::quiet_NaN();
    return date.year() + (time - mjd(QDate(date.year(), 1, 1))) / date.daysInYear();
}

inline double time(double decimal)
{
    if (!std::isfinite(decimal) || decimal < 1 || decimal >= 1e8)
        return std::numeric_limits<double>::quiet_NaN();
    const int y = int(std::floor(decimal));
    const QDate start(y, 1, 1);
    return mjd(start) + (decimal - y) * start.daysInYear();
}

// Tick in decimal-year space, then map each tick individually to MJD.
// Width-dependent density leaves space for the extra digits at narrow zooms.
class Ticker final : public QCPAxisTicker {
public:
    explicit Ticker(QCPAxis* axis = nullptr) : axis_(axis) {}
    void generate(const QCPRange& range, const QLocale& locale, QChar, int,
                  QVector<double>& ticks, QVector<double>* subTicks,
                  QVector<QString>* labels) override
    {
        ticks.clear();
        if (subTicks) subTicks->clear();
        if (labels) labels->clear();
        QLocale display(locale);
        display.setNumberOptions(display.numberOptions() | QLocale::OmitGroupSeparator);
        const double lo = year(range.lower), hi = year(range.upper);
        if (!std::isfinite(lo) || !std::isfinite(hi)) return;
        if (hi <= lo) {
            // Below the representable decimal-year resolution, show a
            // single label instead of repeating indistinguishable values.
            ticks.append(range.center());
            if (labels) labels->append(display.toString(lo, 'f', 12));
            return;
        }
        const double span = hi - lo;
        const int digits = std::clamp(int(std::ceil(-std::log10(span))) + 2, 0, 12);
        const auto margins = axis_ ? axis_->axisRect()->margins() : QMargins();
        const int width = axis_ ? axis_->parentPlot()->viewport().width() -
                                  std::max(80, margins.left()+margins.right()) : 600;
        const int labelWidth = axis_ ? QFontMetrics(axis_->tickLabelFont()).horizontalAdvance(
            display.toString(hi, 'f', digits)) + 16 : 90;
        const int count = std::clamp(width / std::max(1, labelWidth), 1, 8);
        const double raw = span / count;
        const double decade = std::pow(10., std::floor(std::log10(raw)));
        const double ratio = raw / decade;
        const double step = decade * (ratio <= 1 ? 1 : ratio <= 2 ? 2 : ratio <= 5 ? 5 : 10);
        const int precision = std::clamp(int(std::ceil(-std::log10(step) - 1e-10)), 0, 12);
        const double first = std::ceil(lo / step);
        for (int i = 0; i <= count + 2; ++i) {
            const double decimal = (first + i) * step;
            if (decimal > hi) break;
            const double tick = time(decimal);
            if (tick < range.lower || tick > range.upper || !std::isfinite(tick)) continue;
            if (!ticks.isEmpty() && tick <= ticks.back()) continue;
            ticks.append(tick);
            if (labels) labels->append(display.toString(decimal, 'f', precision));
        }
        if (ticks.isEmpty()) {
            ticks.append(range.center());
            if (labels) labels->append(display.toString(year(range.center()), 'f', digits));
        }
    }
private:
    QCPAxis* axis_;
};

// Route upper-axis interactions to the bottom camera. QCP only handles
// axis-specific drag/zoom when that particular axis is a configured target;
// making the upper axis a target as well would introduce another camera.
class UpperInteraction final : public QObject {
public:
    explicit UpperInteraction(QCustomPlot* plot) : QObject(plot), plot_(plot) {}
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched != plot_) return false;
        const auto type = event->type();
        if (type == QEvent::Hide || type == QEvent::UngrabMouse) {
            dragging_ = false;
            return false;
        }
        if (type != QEvent::Wheel && type != QEvent::MouseButtonPress &&
            type != QEvent::MouseMove && type != QEvent::MouseButtonRelease) return false;
        auto* axis = plot_->xAxis;
        auto* area = plot_->axisRect();
        const auto rect = area->rect();
        const auto upper = [&](QPointF pos) {
            return pos.y() < rect.top() && pos.x() >= rect.left() && pos.x() <= rect.right();
        };
        if (event->type() == QEvent::Wheel) {
            auto* wheel = static_cast<QWheelEvent*>(event);
            const auto pos = wheel->position();
            if (upper(pos) && plot_->interactions().testFlag(QCP::iRangeZoom) &&
                area->rangeZoom().testFlag(Qt::Horizontal)) {
                axis->scaleRange(std::pow(area->rangeZoomFactor(Qt::Horizontal),
                                          wheel->angleDelta().y()/120.), axis->pixelToCoord(pos.x()));
                plot_->replot(QCustomPlot::rpQueuedReplot);
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonPress) {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton && upper(mouse->position()) &&
                plot_->interactions().testFlag(QCP::iRangeDrag) &&
                area->rangeDrag().testFlag(Qt::Horizontal) &&
                area->rangeDragAxes(Qt::Horizontal).contains(axis)) {
                dragging_ = true;
                startPixel_ = mouse->position().x();
                startRange_ = axis->range();
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && dragging_) {
            const auto pos = static_cast<QMouseEvent*>(event)->position();
            const double delta = axis->pixelToCoord(startPixel_) - axis->pixelToCoord(pos.x());
            axis->setRange(startRange_.lower+delta, startRange_.upper+delta);
            plot_->replot(QCustomPlot::rpQueuedReplot);
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && dragging_) {
            dragging_ = false;
            return true;
        }
        return false;
    }
private:
    QCustomPlot* plot_;
    bool dragging_ = false;
    double startPixel_ = 0;
    QCPRange startRange_;
};

inline void install(QCustomPlot* plot)
{
    auto* top = plot->xAxis2;
    top->setVisible(true);
    top->setTickLabels(true);
    top->setLabel(QObject::tr("Decimal year"));
    top->setTicker(QSharedPointer<Ticker>::create(top));
    top->setSubTicks(false);
    top->grid()->setVisible(false);
    top->setRange(plot->xAxis->range());
    QObject::connect(plot->xAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged),
                     top, qOverload<const QCPRange&>(&QCPAxis::setRange), Qt::UniqueConnection);
    // All interactions target the primary axis; the upper axis is a mirror.
    plot->installEventFilter(new UpperInteraction(plot));
}
}
#endif
