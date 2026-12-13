#ifndef RT4SV_TEMPORAL_COVERAGE_H
#define RT4SV_TEMPORAL_COVERAGE_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

enum class GapDisplayMode { Disabled, Markers, Masked };

struct TemporalInterval {
    double lower = 0.;
    double upper = 0.;

    bool contains(double mjd) const { return mjd >= lower && mjd <= upper; }
    bool overlaps(TemporalInterval other) const
    {
        return std::max(lower, other.lower) < std::min(upper, other.upper);
    }
};

struct ObservationGap {
    std::size_t rightEpoch;
    TemporalInterval centers;
    // Open interval. These are display boundaries, independent of exposure.
    TemporalInterval uncovered;
};

// A projection of the authoritative, stably sorted MJD sequence. Each
// distinct center maps to the first observation at that MJD. All cell and
// gap indices refer to distinct epochs unless stated otherwise.
class TemporalCoverage {
public:
    TemporalCoverage() = default;

    template<class MjdAt>
    TemporalCoverage(std::size_t observationCount, MjdAt mjdAt,
                     GapDisplayMode mode = GapDisplayMode::Disabled, double threshold = 0.)
    {
        for (std::size_t observation = 0; observation < observationCount; ++observation) {
            const double mjd = mjdAt(observation);
            if (centers_.empty() || mjd != centers_.back()) {
                centers_.push_back(mjd);
                representatives_.push_back(observation);
            }
        }
        if (!centers_.empty()) {
            const auto count = centers_.size();
            edges_.resize(count + 1);
            edges_.front() = centers_.front() - (count == 1 ? .5 : (centers_[1] - centers_[0]) / 2.);
            for (std::size_t right = 1; right < count; ++right)
                edges_[right] = centers_[right - 1] + (centers_[right] - centers_[right - 1]) / 2.;
            edges_.back() = centers_.back() + (count == 1 ? .5 : (centers_.back() - centers_[count - 2]) / 2.);
        }
        configure(mode, threshold);
    }

    static bool validThreshold(double days) { return std::isfinite(days) && days > 0.; }
    GapDisplayMode mode() const { return mode_; }
    double threshold() const { return threshold_; }
    bool hasMaskedCoverage() const { return !clipped_.empty(); }
    const std::vector<double>& centers() const { return centers_; }
    const std::vector<double>& edges() const { return edges_; }
    const std::vector<std::size_t>& representatives() const { return representatives_; }
    const std::vector<ObservationGap>& gaps() const { return gaps_; }

    void clear()
    {
        TemporalCoverage empty;
        empty.mode_ = mode_;
        empty.threshold_ = threshold_;
        *this = std::move(empty);
    }

    // Returns whether display coverage needs a new revision. Marker-only
    // changes leave geometry and viewport statistics reusable.
    bool configure(GapDisplayMode mode, double threshold)
    {
        if ((!validThreshold(threshold) && !(mode == GapDisplayMode::Disabled && threshold == 0.)) ||
            (mode == mode_ && threshold == threshold_)) return false;
        const bool previouslyClipped = hasMaskedCoverage();
        const bool thresholdChanged = threshold != threshold_;
        std::vector<ObservationGap> newGaps;
        if (thresholdChanged) {
            if (validThreshold(threshold)) {
                const double half = threshold / 2.;
                for (std::size_t right = 1; right < centers_.size(); ++right) {
                    const double leftMjd = centers_[right - 1], rightMjd = centers_[right];
                    if (rightMjd - leftMjd > threshold) {
                        // Constrain the rounded endpoints to their original
                        // cells, even when the midpoint rounds to a center.
                        newGaps.push_back({right, {leftMjd, rightMjd},
                            {std::min(leftMjd + half, edges_[right]),
                             std::max(rightMjd - half, edges_[right])}});
                    }
                }
            }
        }
        const auto& gaps = thresholdChanged ? newGaps : gaps_;
        std::vector<TemporalInterval> clipped;
        if (mode == GapDisplayMode::Masked && std::any_of(gaps.begin(), gaps.end(),
                [](const auto& gap) { return gap.uncovered.lower < gap.uncovered.upper; })) {
            clipped.reserve(centers_.size());
            for (std::size_t epoch = 0; epoch < centers_.size(); ++epoch) clipped.push_back(cell(epoch));
            for (const auto& gap : gaps) {
                clipped[gap.rightEpoch - 1].upper = gap.uncovered.lower;
                clipped[gap.rightEpoch].lower = gap.uncovered.upper;
            }
        }
        if (thresholdChanged) gaps_ = std::move(newGaps);
        clipped_ = std::move(clipped);
        mode_ = mode;
        threshold_ = threshold;
        return previouslyClipped || hasMaskedCoverage();
    }

    std::size_t distinctIndex(double observationMjd) const
    {
        return std::lower_bound(centers_.begin(), centers_.end(), observationMjd) - centers_.begin();
    }

    TemporalInterval cell(std::size_t distinctEpoch) const
    {
        return {edges_.at(distinctEpoch), edges_.at(distinctEpoch + 1)};
    }

    TemporalInterval visibleCell(std::size_t distinctEpoch) const
    {
        return hasMaskedCoverage() ? clipped_.at(distinctEpoch) : cell(distinctEpoch);
    }

    std::optional<std::size_t> observationAt(double mjd) const
    {
        if (edges_.empty() || !(mjd >= edges_.front() && mjd <= edges_.back())) return {};
        const auto historical = std::min(centers_.size() - 1, std::size_t(
            std::upper_bound(edges_.begin(), edges_.end(), mjd) - edges_.begin() - 1));
        if (!hasMaskedCoverage() || clipped_[historical].contains(mjd)) return representatives_[historical];
        // If a left cell ends exactly at the historical midpoint, its end
        // stays covered when the right cell now starts later.
        if (historical && clipped_[historical - 1].contains(mjd)) return representatives_[historical - 1];
        return {};
    }

    const ObservationGap* uncoveredAt(double mjd) const
    {
        if (!hasMaskedCoverage() || !std::isfinite(mjd)) return nullptr;
        const auto gap = std::upper_bound(gaps_.begin(), gaps_.end(), mjd,
            [](double time, const ObservationGap& item) { return time < item.uncovered.upper; });
        return gap != gaps_.end() && mjd > gap->uncovered.lower ? &*gap : nullptr;
    }

    // Half-open candidate index range for positive-width viewport overlap.
    // In a masked view a candidate cell can collapse to one MJD through
    // rounding. Consumers check that interior cells have positive width.
    std::pair<std::size_t, std::size_t> overlapping(TemporalInterval view) const
    {
        if (edges_.empty() || !(view.lower < view.upper) ||
            view.upper <= edges_.front() || view.lower >= edges_.back()) return {};
        std::size_t first = std::upper_bound(edges_.begin(), edges_.end(), view.lower) - edges_.begin() - 1;
        std::size_t last = std::lower_bound(edges_.begin(), edges_.end(), view.upper) - edges_.begin();
        if (hasMaskedCoverage()) {
            while (first < last && !clipped_[first].overlaps(view)) ++first;
            while (last > first && !clipped_[last - 1].overlaps(view)) --last;
        }
        return {first, last};
    }

    // Works for adjacent indices or an entire range skipped by visual LOD.
    // Detection is independent of the current marker/mask presentation.
    bool canConnect(std::size_t first, std::size_t last) const
    {
        if (first >= last || last >= centers_.size()) return false;
        const auto gap = std::upper_bound(gaps_.begin(), gaps_.end(), first,
            [](std::size_t epoch, const ObservationGap& item) { return epoch < item.rightEpoch; });
        return gap == gaps_.end() || gap->rightEpoch > last;
    }

    std::size_t capacityBytes() const
    {
        return (centers_.capacity() + edges_.capacity()) * sizeof(double) +
            representatives_.capacity() * sizeof(std::size_t) +
            gaps_.capacity() * sizeof(ObservationGap) + clipped_.capacity() * sizeof(TemporalInterval);
    }

private:
    GapDisplayMode mode_ = GapDisplayMode::Disabled;
    double threshold_ = 0.;
    std::vector<double> centers_, edges_;
    std::vector<std::size_t> representatives_;
    std::vector<ObservationGap> gaps_;
    std::vector<TemporalInterval> clipped_;
};

#endif
