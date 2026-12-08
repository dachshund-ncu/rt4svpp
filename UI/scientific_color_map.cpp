#include "scientific_color_map.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>
#include <unordered_map>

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
    representatives_.clear();
    epochCells_.clear();
    for (std::size_t i = 0; i < dataset_->size(); ++i) {
        const double mjd = dataset_->observation(i).mjd;
        if (times_.empty() || mjd != times_.back()) {
            times_.push_back(mjd);
            representatives_.push_back(i);
        }
        epochCells_.push_back(times_.size()-1);
    }
    const auto& axis = dataset_->observation(0).velocityKmPerSecond;
    velocities_.assign(axis.begin(), axis.end());
    ascending_ = velocities_.size() < 2 || velocities_.front() < velocities_.back();
    if (!ascending_) std::reverse(velocities_.begin(), velocities_.end());
    timeEdges_ = edges(times_);
    velocityEdges_ = edges(velocities_);
    unionVelocity_ = {velocityEdges_.front(), velocityEdges_.back()};
    homogeneous_ = true;
    // Only the first grid has cached explicit edges. All others use implicit
    // midpoint geometry over the shared immutable native coordinates.
    for (const auto& epoch : dataset_->observations()) {
        const auto& native = epoch.velocityKmPerSecond;
        if (native != axis) {
            homogeneous_ = false;
            VelocityGrid grid(native);
            unionVelocity_.lower = std::min(unionVelocity_.lower, grid.edge(0));
            unionVelocity_.upper = std::max(unionVelocity_.upper, grid.edge(grid.size()));
        }
    }
    invalidateSamples();
}

void ScientificColorMap::clearGeometry()
{
    times_.clear(); velocities_.clear(); timeEdges_.clear(); velocityEdges_.clear();
    representatives_.clear(); epochCells_.clear();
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
    return velocityEdges_.empty() ? QCPRange(0,1) : unionVelocity_;
}

std::size_t ScientificColorMap::rowForChannel(std::size_t channel) const
{
    return ascending_ ? channel : velocities_.size()-1-channel;
}

std::size_t ScientificColorMap::channelForRow(std::size_t row) const
{
    return ascending_ ? row : velocities_.size()-1-row;
}

int ScientificColorMap::epochAt(double time) const
{
    const int cell = bin(timeEdges_, time);
    return cell < 0 ? -1 : static_cast<int>(representatives_[cell]);
}

QCPRange ScientificColorMap::temporalCellRange(std::size_t epoch) const
{
    const auto cell = epochCells_.at(epoch);
    return {timeEdges_[cell], timeEdges_[cell+1]};
}
int ScientificColorMap::channelAt(std::size_t epoch, double velocity) const
{
    if (epoch >= dataset_->size()) return -1;
    if (homogeneous_) {
        const auto row = bin(velocityEdges_,velocity);
        return row<0 ? -1 : static_cast<int>(channelForRow(row));
    }
    return VelocityGrid(dataset_->observation(epoch).velocityKmPerSecond).nearest(velocity);
}

QCPRange ScientificColorMap::nativeCellRange(std::size_t epoch,std::size_t channel) const
{
    VelocityGrid grid(dataset_->observation(epoch).velocityKmPerSecond);
    const auto row=grid.row(channel);
    return {grid.edge(row),grid.edge(row+1)};
}

double ScientificColorMap::sample(std::size_t epoch, std::size_t channel) const
{
    const auto& record = dataset_->observation(epoch);
    if (channel >= record.channels.size()) return missing;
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
    if (firstEpoch == endEpoch) return fallback;
    // Store one interval per visible epoch; exact shared axes reuse lookup.
    std::vector<std::pair<std::size_t,std::size_t>> ranges;
    ranges.reserve(endEpoch-firstEpoch);
    std::size_t visibleCount=0;
    const auto [firstRow,endRow]=visibleBins(velocityEdges_,velocities);
    std::unordered_map<const double*,std::pair<std::size_t,std::size_t>> cached;
    for(int i=firstEpoch;i<endEpoch;++i) {
        const auto& axis=dataset_->observation(representatives_[i]).velocityKmPerSecond;
        VelocityGrid grid(axis);
        std::pair<std::size_t,std::size_t> bounds;
        if(homogeneous_) bounds={firstRow,endRow};
        else {
            auto found=cached.find(axis.values().data());
            if(found==cached.end()) found=cached.emplace(axis.values().data(),grid.overlap(velocities.lower,velocities.upper)).first;
            bounds=found->second;
        }
        if(bounds.first==bounds.second) ranges.emplace_back(0,0);
        else {
            auto a=grid.channel(bounds.first), b=grid.channel(bounds.second-1);
            ranges.emplace_back(std::min(a,b),std::max(a,b)+1);
            visibleCount+=bounds.second-bounds.first;
        }
    }
    if (!visibleCount) return fallback;
    long double sumRms = 0;
    std::size_t rmsCount = 0, finiteCount = 0;
    const std::size_t capacity = visibleCount / 1000 + 1;
    std::vector<double> heap;
    heap.reserve(capacity);
    const std::greater<double> order;
    for (int i = firstEpoch; i < endEpoch; ++i) {
        const auto [firstChannel,endChannel]=ranges[i-firstEpoch];
        if(firstChannel==endChannel) continue;
        const auto& record = dataset_->observation(representatives_[i]);
        const double divisor = normalized_ ? record.normalization[pol_] : 1.0;
        if (!std::isfinite(divisor) || divisor == 0.0) continue;
        const auto previousFinite=finiteCount;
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
        if(finiteCount>previousFinite) {
            sumRms += static_cast<long double>(record.rms[pol_]) / std::abs(divisor);
            ++rmsCount;
        }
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
        std::vector<double> pixelVelocities(pixels.height());
        for (int row=0;row<pixels.height();++row) {
            pixelVelocities[row]=valueAxis()->pixelToCoord(rect.top()+(row+0.5)*rect.height()/pixels.height());
            if(homogeneous_) channels[row]=channelAt(pixelVelocities[row]);
        }
        // One mapping per distinct grid present in the viewport raster, not
        // per dataset record. Total transient storage bounded by pixel count.
        std::unordered_map<const double*,std::vector<int>> mappings;
        std::vector<const std::vector<int>*> columnMappings(pixels.width(),&channels);
        if(!homogeneous_) {
            for(int col=0;col<pixels.width();++col) {
                if(epochs[col]<0) continue;
                const auto& axis=dataset_->observation(epochs[col]).velocityKmPerSecond;
                auto [it,inserted]=mappings.try_emplace(axis.values().data());
                if(inserted) {
                    VelocityGrid grid(axis);
                    it->second.reserve(pixels.height());
                    for(double v:pixelVelocities) it->second.push_back(grid.nearest(v));
                }
                columnMappings[col]=&it->second;
            }
        }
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
            if (homogeneous_ && row && channels[row] == channels[row-1]) {
                std::memcpy(dest, mMapImage.constScanLine(row-1), pixels.width() * sizeof(QRgb));
                continue;
            }
            for (int col = 0; col < pixels.width(); ++col) {
                if (col && epochs[col] == epochs[col-1]) {
                    scan[col] = scan[col-1];
                    continue;
                }
                const auto& column = columns[col];
                const int channel=(*columnMappings[col])[row];
                const double value = !column.samples || channel < 0 ? missing :
                    (*column.samples)[channel] / column.divisor;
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
