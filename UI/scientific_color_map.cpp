#include "scientific_color_map.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>

namespace {
constexpr double missing = std::numeric_limits<double>::quiet_NaN();

std::pair<int, int> visibleBins(const std::vector<double>& edges, QCPRange range)
{
    if (edges.size() < 2 || range.upper <= edges.front() || range.lower >= edges.back())
        return {0, 0};
    // Half-open range of cells with positive overlap.
    const int first = std::max<int>(0, std::upper_bound(edges.begin(), edges.end(), range.lower) - edges.begin() - 1);
    const int end = std::min<int>(edges.size()-1, std::lower_bound(edges.begin(), edges.end(), range.upper) - edges.begin());
    return {first, end};
}
}

ScientificColorMap::ScientificColorMap(QCPAxis* key, QCPAxis* value, const spectral_container* dataset)
    : QCPColorMap(key, value), dataset_(dataset)
{
    data()->setSize(0, 0);
    setSelectable(QCP::stNone);
}

std::vector<double> ScientificColorMap::edges(const std::vector<double>& centers)
{
    if (centers.empty()) return {};
    std::vector<double> result(centers.size() + 1);
    result.front() = centers.front() - (centers.size() == 1 ? 0.5 : (centers[1] - centers[0]) / 2);
    for (std::size_t i = 1; i < centers.size(); ++i)
        result[i] = centers[i-1] + (centers[i] - centers[i-1]) / 2;
    result.back() = centers.back() + (centers.size() == 1 ? 0.5 : (centers.back() - centers[centers.size()-2]) / 2);
    return result;
}

int ScientificColorMap::bin(const std::vector<double>& edges, double coordinate)
{
    if (edges.size() < 2 || !(coordinate >= edges.front() && coordinate <= edges.back()))
        return -1;
    return std::min<int>(edges.size()-2, std::upper_bound(edges.begin(), edges.end(), coordinate) - edges.begin() - 1);
}

void ScientificColorMap::prepareGeometry()
{
    if (dataset_->empty()) { clearGeometry(); return; }
    times_.clear();
    times_.reserve(dataset_->size());
    for (const auto& epoch : dataset_->observations())
        times_.push_back(epoch.mjd);
    ordinal_ = std::adjacent_find(times_.begin(), times_.end(), std::greater_equal<double>()) != times_.end();
    if (ordinal_)
        for (std::size_t i = 0; i < times_.size(); ++i) times_[i] = i + 1;
    const auto& axis = dataset_->observation(0).velocityKmPerSecond;
    velocities_.assign(axis.begin(), axis.begin() + dataset_->commonChannelCount());
    ascending_ = velocities_.front() < velocities_.back();
    if (!ascending_) std::reverse(velocities_.begin(), velocities_.end());
    timeEdges_ = edges(times_);
    velocityEdges_ = edges(velocities_);
    invalidateSamples();
}

void ScientificColorMap::clearGeometry()
{
    times_.clear(); velocities_.clear(); timeEdges_.clear(); velocityEdges_.clear();
    mMapImage = QImage();
    invalidateSamples();
}

void ScientificColorMap::setSamples(Polarization pol, bool normalized)
{
    pol_ = pol;
    normalized_ = normalized;
    invalidateSamples();
}

QCPRange ScientificColorMap::fullTimeRange() const
{
    return timeEdges_.empty() ? QCPRange(0,1) : QCPRange(timeEdges_.front(), timeEdges_.back());
}

QCPRange ScientificColorMap::fullVelocityRange() const
{
    return velocityEdges_.empty() ? QCPRange(0,1) : QCPRange(velocityEdges_.front(), velocityEdges_.back());
}

std::size_t ScientificColorMap::rowForChannel(std::size_t channel) const
{
    return ascending_ ? channel : velocities_.size()-1-channel;
}

std::size_t ScientificColorMap::channelForRow(std::size_t row) const
{
    return ascending_ ? row : velocities_.size()-1-row;
}

int ScientificColorMap::epochAt(double time) const { return bin(timeEdges_, time); }
int ScientificColorMap::channelAt(double velocity) const
{
    const auto row = bin(velocityEdges_, velocity);
    return row < 0 ? -1 : static_cast<int>(channelForRow(row));
}

double ScientificColorMap::sample(std::size_t epoch, std::size_t channel) const
{
    const auto& record = dataset_->observation(epoch);
    double value = record.flux[pol_][channel];
    if (normalized_) {
        const double divisor = record.normalization[pol_];
        if (!std::isfinite(divisor) || divisor == 0.0) return missing;
        value /= divisor;
    }
    return std::isfinite(value) ? value : missing;
}

QCPRange ScientificColorMap::visibleColorRange(const QCPRange& times, const QCPRange& velocities,
                                              bool logarithmic) const
{
    const auto fallback = logarithmic ? QCPRange(0.1, 1.0) : QCPRange(0.0, 1.0);
    const auto validRange = [&](double lower, double upper) {
        if (logarithmic && lower == 0.0)
            lower = upper > 0.0 ? std::max(upper * 1e-3, QCPRange::minRange) : fallback.lower;
        if (upper <= lower)
            upper = lower + std::max(lower * 0.1, 1e-12);
        return QCPRange::validRange(lower, upper) ? QCPRange(lower, upper) : fallback;
    };
    if (statisticsValid_ && times == statisticsX_ && velocities == statisticsY_)
        return hasFiniteSamples_ ? validRange(noiseFloor_, percentile_) : fallback;
    statisticsValid_ = true;
    hasFiniteSamples_ = false;
    statisticsX_ = times;
    statisticsY_ = velocities;
    const auto [firstEpoch, endEpoch] = visibleBins(timeEdges_, times);
    const auto [firstRow, endRow] = visibleBins(velocityEdges_, velocities);
    if (firstEpoch == endEpoch || firstRow == endRow) return fallback;
    const auto firstChannel = std::min(channelForRow(firstRow), channelForRow(endRow-1));
    const auto endChannel = std::max(channelForRow(firstRow), channelForRow(endRow-1)) + 1;
    long double sumRms = 0;
    std::size_t rmsCount = 0, finiteCount = 0;
    // Exact nearest-rank upper percentile: retain the largest K values,
    // with K bounded by visible cell count / 1000 + 1, not a full matrix.
    const std::size_t capacity = static_cast<std::size_t>(endEpoch-firstEpoch) *
                                 (endRow-firstRow) / 1000 + 1;
    std::vector<double> heap;
    heap.reserve(capacity);
    const std::greater<double> order;
    for (int i = firstEpoch; i < endEpoch; ++i) {
        const auto& record = dataset_->observation(i);
        const double divisor = normalized_ ? record.normalization[pol_] : 1.0;
        if (!std::isfinite(divisor) || divisor == 0.0) continue;
        sumRms += static_cast<long double>(record.rms[pol_]) / std::abs(divisor);
        ++rmsCount;
        record.flux[pol_].visit([&](const auto& row) {
            for (auto channel = firstChannel; channel < endChannel; ++channel) {
                const double value = normalized_ ? static_cast<double>(row[channel]) / divisor : row[channel];
                if (!std::isfinite(value)) continue;
                ++finiteCount;
                if (heap.size() < capacity) {
                    heap.push_back(value);
                    std::push_heap(heap.begin(), heap.end(), order);
                } else if (value > heap.front()) {
                    std::pop_heap(heap.begin(), heap.end(), order);
                    heap.back() = value;
                    std::push_heap(heap.begin(), heap.end(), order);
                }
            }
        });
    }
    if (!finiteCount) return fallback;
    const auto rankFromTop = finiteCount / 1000 + 1;
    while (heap.size() > rankFromTop) {
        std::pop_heap(heap.begin(), heap.end(), order);
        heap.pop_back();
    }
    noiseFloor_ = rmsCount ? static_cast<double>(2.0L * sumRms / rmsCount) : 0.0;
    percentile_ = heap.front();
    hasFiniteSamples_ = true;
    return validRange(noiseFloor_, percentile_);
}

QCPRange ScientificColorMap::getKeyRange(bool& found, QCP::SignDomain) const
{
    found = !times_.empty();
    return fullTimeRange();
}

QCPRange ScientificColorMap::getValueRange(bool& found, QCP::SignDomain, const QCPRange&) const
{
    found = !velocities_.empty();
    return fullVelocityRange();
}

void ScientificColorMap::draw(QCPPainter* painter)
{
    if (times_.empty() || velocities_.empty() || dataset_->empty()) return;
    const QRect rect = keyAxis()->axisRect()->rect();
    if (rect.isEmpty()) return;
    const auto xRange = keyAxis()->range(), yRange = valueAxis()->range();
    const double dpr = painter->device()->devicePixelRatioF();
    const QSize pixels(std::max(1, qRound(rect.width() * dpr)), std::max(1, qRound(rect.height() * dpr)));
    if (mMapImageInvalidated || renderedX_ != xRange || renderedY_ != yRange || renderedSize_ != pixels) {
        if (mMapImage.size() != pixels)
            mMapImage = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
        if (mMapImage.isNull()) return;
        // Map each physical display pixel center to its exact native bin.
        // No scientific data is interpolated, downcast, or copied into a matrix.
        std::vector<int> epochs(pixels.width()), channels(pixels.height());
        for (int col = 0; col < pixels.width(); ++col)
            epochs[col] = epochAt(keyAxis()->pixelToCoord(rect.left() + (col + 0.5) * rect.width() / pixels.width()));
        for (int row = 0; row < pixels.height(); ++row)
            channels[row] = channelAt(valueAxis()->pixelToCoord(rect.top() + (row + 0.5) * rect.height() / pixels.height()));
        struct PixelColumn { const SampleRow* samples = nullptr; double divisor = 1.0; };
        std::vector<PixelColumn> columns(pixels.width());
        for (int col = 0; col < pixels.width(); ++col) {
            if (epochs[col] < 0) continue;
            const auto& record = dataset_->observation(epochs[col]);
            const double divisor = normalized_ ? record.normalization[pol_] : 1.0;
            if (std::isfinite(divisor) && divisor != 0.0)
                columns[col] = {&record.flux[pol_], divisor};
        }
        std::vector<double> scan(pixels.width());
        for (int row = 0; row < pixels.height(); ++row) {
            auto* dest = mMapImage.scanLine(row);
            if (row && channels[row] == channels[row-1]) {
                std::memcpy(dest, mMapImage.constScanLine(row-1), pixels.width() * sizeof(QRgb));
                continue;
            }
            for (int col = 0; col < pixels.width(); ++col) {
                if (col && epochs[col] == epochs[col-1]) {
                    scan[col] = scan[col-1];
                    continue;
                }
                const auto& column = columns[col];
                const double value = !column.samples || channels[row] < 0 ? missing :
                    (*column.samples)[channels[row]] / column.divisor;
                scan[col] = std::isfinite(value) ? value : missing;
            }
            mGradient.colorize(scan.data(), mDataRange, reinterpret_cast<QRgb*>(dest),
                              pixels.width(), 1, mDataScaleType == QCPAxis::stLogarithmic);
        }
        renderedSize_ = pixels;
        renderedX_ = xRange;
        renderedY_ = yRange;
        mMapImageInvalidated = false;
    }
    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter->drawImage(QRectF(rect), mMapImage);
    painter->restore();
}
