#include "spectral_analysis.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace spectral_analysis {

namespace {

template <typename Range>
bool finite(const Range& values)
{
    return std::all_of(values.begin(), values.end(), [](double value) { return std::isfinite(value); });
}

struct Variability
{
    double vi = 0.0;
    double fi = 0.0;
    double reducedChiSquared = 0.0;
};

Variability calculateVariability(std::size_t channel, int firstEpoch, int endEpoch,
                                 const std::vector<Observation>& observations, std::size_t pol,
                                 double meanRms, double relativeError)
{
    const int count = endEpoch - firstEpoch;
    if (count < 2)
        return {};

    double meanFlux = 0.0;
    for (int epoch = firstEpoch; epoch < endEpoch; ++epoch)
        meanFlux += observations[epoch].flux[pol][channel];
    meanFlux /= count;

    double minFlux = 0.0;
    double maxFlux = 0.0;
    double minError = 0.0;
    double maxError = 0.0;
    bool hasNonnegativeFlux = false;
    bool hasValidWeights = true;
    double chiSquared = 0.0;
    double sumWeights = 0.0;
    double weightedMoment = 0.0;
    for (int epoch = firstEpoch; epoch < endEpoch; ++epoch) {
        const double flux = observations[epoch].flux[pol][channel];
        const double error = std::hypot(observations[epoch].rms[pol], relativeError * flux);
        if (!std::isfinite(flux) || !std::isfinite(error))
            return {};

        // VI retains the emission-only extrema and significance cuts.
        if (flux >= 0.0) {
            if (!hasNonnegativeFlux || flux < minFlux) {
                minFlux = flux;
                minError = error;
            }
            if (!hasNonnegativeFlux || flux > maxFlux) {
                maxFlux = flux;
                maxError = error;
            }
            hasNonnegativeFlux = true;
        }

        if (error == 0.0) {
            hasValidWeights = false;
            continue;
        }

        const double normalizedResidual = (flux - meanFlux) / error;
        chiSquared += normalizedResidual * normalizedResidual;
        const double weight = 1.0 / (error * error);
        sumWeights += weight;
        weightedMoment += flux * (flux - meanFlux) * weight;
    }

    Variability result;
    const double upper = maxFlux - maxError;
    const double lower = minFlux + minError;
    if (maxFlux > 3.0 * maxError && upper - lower > 0.1)
        result.vi = (upper - lower) / (upper + lower);

    if (hasValidWeights) {
        result.reducedChiSquared = chiSquared / (count - 1);
        // Durjasz et al. (2019), Eq. A2, with the arithmetic mean flux.
        if (meanFlux > 0.0 && meanFlux >= 3.0 * meanRms && sumWeights > 0.0) {
            const double excessVariance = (weightedMoment / (count - 1) - 1.0)
                * count / sumWeights;
            if (excessVariance > 0.0)
                result.fi = std::sqrt(excessVariance) / meanFlux;
        }
    }
    return result;
}

} // namespace

void validateChannels(int first, int last, std::size_t channelCount)
{
    if (first < 1 || last < first || static_cast<std::size_t>(last) > channelCount)
        throw std::invalid_argument("Channel range exceeds available spectral channels.");
}

void validateRmsWindows(const RmsWindows& windows, std::size_t channelCount)
{
    validateChannels(windows[0], windows[1], channelCount);
    validateChannels(windows[2], windows[3], channelCount);
    if (windows[1] >= windows[2])
        throw std::invalid_argument("RMS windows must be ordered and disjoint.");
}

void validateObservation(const Observation& observation)
{
    const auto count = observation.channels.size();
    if (count < 2 || count > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        observation.velocityKmPerSecond.size() != count || !finite(observation.velocityKmPerSecond))
        throw std::invalid_argument("Invalid observation channel or velocity axis.");

    const auto& velocity = observation.velocityKmPerSecond;
    const bool ascending = velocity.front() < velocity.back();
    const auto firstSpacing = std::abs(velocity[1]-velocity[0]);
    double previousEdge = velocity[0] + (ascending ? -firstSpacing : firstSpacing)/2;
    if (!std::isfinite(previousEdge))
        throw std::invalid_argument("Invalid spectral bin endpoint.");
    for (std::size_t channel = 0; channel < count; ++channel) {
        if (observation.channels[channel] != channel + 1 ||
            (channel > 0 && (ascending ? velocity[channel] <= velocity[channel - 1]
                                       : velocity[channel] >= velocity[channel - 1])))
            throw std::invalid_argument("Observation axes must have ordered, distinct channel centres.");
        if (channel > 0) {
            const double low = std::min(velocity[channel-1],velocity[channel]);
            const double high = std::max(velocity[channel-1],velocity[channel]);
            const double edge = low+(high-low)/2;
            if (!std::isfinite(edge) || (ascending ? edge<=previousEdge : edge>=previousEdge))
                throw std::invalid_argument("Invalid or overlapping native spectral bin edges.");
            previousEdge = edge;
        }
    }
    const auto lastSpacing = std::abs(velocity[count-1]-velocity[count-2]);
    const double lastEdge = velocity[count-1]+(ascending ? lastSpacing : -lastSpacing)/2;
    if (!std::isfinite(lastEdge) || (ascending ? lastEdge<=previousEdge : lastEdge>=previousEdge))
        throw std::invalid_argument("Invalid spectral bin endpoint.");
    for (const auto& flux : observation.flux) {
        if (flux.size() != count ||
            (!flux.derivesFromCompact(observation.flux[Lhc], observation.flux[Rhc]) &&
             flux.visit([](const auto& row) {
                 for (std::size_t channel = 0; channel < row.size(); ++channel)
                     if (std::isinf(row[channel])) return true;
                 return false;
             })))
            throw std::invalid_argument("Invalid polarization samples or incompatible observation dimensions.");
    }
    if (!finite(observation.rms) ||
        std::any_of(observation.rms.begin(), observation.rms.end(), [](double error) { return error < 0.; }))
        throw std::invalid_argument("Invalid observation RMS.");
    const std::array<double, 7> metadata{
        observation.jd, observation.mjd, observation.decimalYear,
        observation.restFrequencyMHz, observation.bandwidthMHz, observation.systemicVelocityKmPerSecond,
        observation.dopplerTotalKmPerSecond
    };
    if (!finite(metadata) || !finite(observation.dateTime) || std::isinf(observation.systemTemperature))
        throw std::invalid_argument("Invalid observation metadata.");
}

bool hasMissingSamples(const Observation& observation)
{
    return std::any_of(observation.flux.begin(), observation.flux.end(), [&](const auto& samples) {
        if (samples.derivesFromCompact(observation.flux[Lhc], observation.flux[Rhc]))
            return false;
        return samples.visit([](const auto& row) {
            for (std::size_t channel = 0; channel < row.size(); ++channel)
                if (!std::isfinite(row[channel])) return true;
            return false;
        });
    });
}

double pooledNoise(const SampleRow& samples, const ChannelRange* regions, std::size_t regionCount)
{
    const auto unavailable = std::numeric_limits<double>::quiet_NaN();
    std::size_t count = 0;
    for (std::size_t i = 0; i < regionCount; ++i) {
        const auto [start, stop] = regions[i];
        if (start < 0 || stop <= start || static_cast<std::size_t>(stop) > samples.size())
            return unavailable;
        for (std::size_t j = 0; j < i; ++j) {
            if (start < regions[j][1] && regions[j][0] < stop)
                return unavailable;
        }
        count += stop - start;
    }
    if (count <= regionCount)
        return unavailable;

    const auto calculate = [&](const auto& row, const ChannelRange* ranges) {
        const auto sumRange = [](int start, int stop, const auto& term) {
            // Fixed independent partial sums keep both passes deterministic
            // and avoid a single dependency chain on long native windows.
            double a = 0., b = 0., c = 0., d = 0.;
            int channel = start;
            for (; channel <= stop - 4; channel += 4) {
                a += term(channel);
                b += term(channel + 1);
                c += term(channel + 2);
                d += term(channel + 3);
            }
            double sum = (a + b) + (c + d);
            for (; channel < stop; ++channel)
                sum += term(channel);
            return sum;
        };
        const auto sumSquares = [&](int start, int stop, const auto& valueAt) {
            // Shift before computing the mean to retain representable small
            // fluctuations around a large baseline.
            const double origin = valueAt(start);
            const auto shifted = [&](int channel) { return valueAt(channel) - origin; };
            const double mean = sumRange(start, stop, shifted) / (stop - start);
            return sumRange(start, stop, [&](int channel) {
                const double centered = shifted(channel) - mean;
                return centered * centered;
            });
        };
        double squares = 0.;
        const auto valueAt = [&](int channel) { return static_cast<double>(row[channel]); };
        for (std::size_t i = 0; i < regionCount; ++i)
            squares += sumSquares(ranges[i][0], ranges[i][1], valueAt);
        const double divisor = std::sqrt(static_cast<double>(count - regionCount));
        if (std::isfinite(squares) && squares >= std::numeric_limits<double>::min())
            return std::sqrt(squares) / divisor;

        // Only extreme magnitudes need the extra traversal. A binary
        // scaling factor preserves the input's representable differences.
        double result = 0.;
        for (std::size_t i = 0; i < regionCount; ++i) {
            const auto [start, stop] = ranges[i];
            double magnitude = 0.;
            bool nonconstant = false;
            const double first = valueAt(start);
            for (int channel = start; channel < stop; ++channel) {
                const double value = valueAt(channel);
                if (!std::isfinite(value))
                    return unavailable;
                magnitude = std::max(magnitude, std::abs(value));
                nonconstant |= value != first;
            }
            if (!nonconstant)
                continue;
            int exponent = 0;
            std::frexp(magnitude, &exponent);
            const auto scaled = [&](int channel) { return std::scalbn(valueAt(channel), -exponent); };
            const auto norm = std::sqrt(sumSquares(start, stop, scaled)) / divisor;
            result = std::hypot(result, std::scalbn(norm, exponent));
        }
        return std::isfinite(result) ? result : unavailable;
    };

    // The usual two Desktop regions fit in bounded scratch. Evaluate each
    // derived sample once, then run the same ordered two-pass kernel.
    constexpr int scratchSamples = 1024;
    if (samples.isDerived() && regionCount == 2 && count <= scratchSamples) {
        std::array<double, scratchSamples> scratch;
        const int firstLength = regions[0][1] - regions[0][0];
        const int secondLength = regions[1][1] - regions[1][0];
        samples.copyTo(regions[0][0], firstLength, scratch.data());
        samples.copyTo(regions[1][0], secondLength, scratch.data() + firstLength);
        const ChannelRange packed[]{{0, firstLength}, {firstLength, firstLength + secondLength}};
        return calculate(scratch, packed);
    }
    return samples.visit([&](const auto& row) { return calculate(row, regions); });
}

static double median(std::vector<double>& values)
{
    auto mid = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), mid, values.end());
    if (values.size() % 2) return *mid;
    return (*mid + *std::max_element(values.begin(), mid)) / 2.;
}

double clippedNoise(const SampleRow& samples, const RmsWindows& w, ClipDiagnostics& stats)
{
    stats = {};
    if (w[0] < 1 || w[0] > w[1] || w[1] >= w[2] || w[2] > w[3] ||
        w[3] > static_cast<int>(samples.size())) return NAN;
    ChannelRange packed[2];
    std::vector<double> accepted, scratch;
    const auto left = w[1] - w[0] + 1, right = w[3] - w[2] + 1;
    accepted.reserve(left + right);
    scratch.reserve(std::max(left, right));
    for (int r = 0; r < 2; ++r) {
        auto& region = stats[r];
        region.first = w[2*r];
        region.last = w[2*r+1];
        const int start = static_cast<int>(accepted.size());
        for (int i = region.first - 1; i < region.last; ++i) {
            double x = samples[i];
            if (std::isfinite(x)) accepted.push_back(x);
            else ++region.nonfinite;
        }
        // Recompute median/MAD on survivors. Preserve the original order
        // and amplitudes for the final independent-region variance.
        while (int(accepted.size()) > start && region.iterations < 5) {
            ++region.iterations;
            auto begin = accepted.begin() + start;
            double magnitude = 0.;
            for (auto i = begin; i != accepted.end(); ++i)
                magnitude = std::max(magnitude, std::abs(*i));
            int exponent;
            std::frexp(magnitude, &exponent);
            // Exact power-of-two multiplication for normal scale factors.
            // Retain ldexp for extremes where the factor itself may underflow or overflow.
            const bool normal = exponent >= -1023 && exponent <= 1022;
            const double factor = normal ? std::ldexp(1., -exponent) : 1.;
            auto scaled = [=](double x) { return normal ? x * factor : std::ldexp(x, -exponent); };
            scratch.resize(accepted.size() - start);
            std::transform(begin, accepted.end(), scratch.begin(), scaled);
            const double center = median(scratch);
            for (auto& x : scratch) x = std::abs(x - center);
            const double limit = 3. * (1.482602218505602 * median(scratch));
            auto end = std::remove_if(begin, accepted.end(), [&](double x) {
                return std::abs(scaled(x) - center) > limit;
            });
            if (end == accepted.end()) break;
            accepted.erase(end, accepted.end());
        }
        region.retained = int(accepted.size()) - start;
        packed[r] = {start, int(accepted.size())};
    }
    return pooledNoise(SampleRow(std::move(accepted)), packed, 2);
}

bool hasNoiseDegreesOfFreedom(const RmsWindows& windows, NoiseEstimator estimator)
{
    return estimator == NoiseEstimator::LegacyRms || windows[0] != windows[1] || windows[2] != windows[3];
}

double rms(const SampleRow& samples, const RmsWindows& windows, NoiseEstimator estimator)
{
    if (estimator == NoiseEstimator::Clipped) {
        ClipDiagnostics stats;
        return clippedNoise(samples, windows, stats);
    }
    if (estimator == NoiseEstimator::Pooled) {
        const ChannelRange regions[]{{windows[0] - 1, windows[1]}, {windows[2] - 1, windows[3]}};
        return pooledNoise(samples, regions, 2);
    }
    return samples.visit([&](const auto& row) {
        const auto valueAt = [&](int channel) { return static_cast<double>(row[channel]); };
        double sum = 0.;
        for (std::size_t window = 0; window < 4; window += 2) {
            for (int channel = windows[window] - 1; channel < windows[window + 1]; ++channel)
                sum += valueAt(channel) * valueAt(channel);
        }
        const int count = (windows[1] - windows[0] + 1) + (windows[3] - windows[2] + 1);
        if (std::isfinite(sum))
            return std::sqrt(sum / (count - 1));

        // Scale before accumulating when a finite sample squared exceeds double.
        double scaledNorm = 0.;
        const auto scale = std::sqrt(static_cast<double>(count - 1));
        for (std::size_t window = 0; window < 4; window += 2) {
            for (int channel = windows[window] - 1; channel < windows[window + 1]; ++channel)
                scaledNorm = std::hypot(scaledNorm, valueAt(channel) / scale);
        }
        return scaledNorm;
    });
}

double mean(const std::vector<double>& flux, int first, int last)
{
    if (first == last)
        return flux[first - 1];
    return std::accumulate(flux.begin() + (first - 1), flux.begin() + last, 0.) / (last - first + 1);
}

double mean(const SampleRow& flux, int first, int last)
{
    return flux.visit([&](const auto& row) {
        if (first == last) return static_cast<double>(row[first - 1]);
        double sum = 0.;
        for (int channel = first - 1; channel < last; ++channel)
            sum += row[channel];
        return sum / (last - first + 1);
    });
}

double integrate(const std::vector<double>& axis, const SampleRow& flux, int first, int last)
{
    if (axis.size() != flux.size())
        throw std::invalid_argument("Spectrum and velocity axis have different channel counts.");
    validateChannels(first, last, axis.size());
    if (first == last)
        return NAN;
    return flux.visit([&](const auto& row) {
        double result = 0.;
        double previous = row[first - 1];
        for (int channel = first; channel < last; ++channel) {
            const double current = row[channel];
            const double width = std::abs(axis[channel] - axis[channel - 1]);
            result += width * (previous + current) / 2.;
            previous = current;
        }
        return result;
    });
}

FeatureDiagnostics featureDiagnostics(const std::vector<double>& axis, const SampleRow& flux,
                                      int first, int last, double integral)
{
    if (axis.size() != flux.size())
        throw std::invalid_argument("Spectrum and velocity axis have different channel counts.");
    if (!first && !last) return {};
    validateChannels(first, last, axis.size());
    const int begin = first - 1;
    return flux.visit([&](const auto& row) {
        FeatureDiagnostics result;
        int peak = -1;
        double moment = 0.;
        double previous = 0.;
        for (int i = begin; i < last; ++i) {
            const double value = row[i];
            if (std::isfinite(value) && (peak < 0 || value > result.peakFlux ||
                    (value == result.peakFlux && axis[i] < result.peakVelocity))) {
                peak = i;
                result.peakFlux = value;
                result.peakVelocity = axis[i];
            }
            const double current = axis[i] * value;
            if (i > begin)
                moment += std::abs(axis[i] - axis[i-1]) * (previous + current) / 2.;
            previous = current;
        }
        if (first < last && integral != 0. && std::isfinite(integral)) {
            const double centroid = moment / integral;
            if (std::isfinite(centroid)) result.centroid = centroid;
        }
        if (peak < 0 || result.peakFlux <= 0.) return result;

        // Walk outwards in native order. The first point on a half-height
        // plateau is the crossing. A gap ends the search on that side.
        const double half = result.peakFlux / 2.;
        auto crossing = [&](int step) -> double {
            for (int i = peak + step; i >= begin && i < last; i += step) {
                const double value = row[i];
                if (!std::isfinite(value)) break;
                if (value == half) return axis[i];
                if (value < half) {
                    const int inner = i - step;
                    const double above = row[inner];
                    return axis[inner] + (half - above) / (value - above) * (axis[i] - axis[inner]);
                }
            }
            return std::numeric_limits<double>::quiet_NaN();
        };
        const double width = std::abs(crossing(1) - crossing(-1));
        if (std::isfinite(width)) result.fwhm = width;
        return result;
    });
}

FeatureDiagnostics measuredFeature(const std::vector<double>& axis, const SampleRow& flux,
                                   int first, int last, double integral, double noise, bool signedStokes)
{
    auto f = featureDiagnostics(axis, flux, first, last, integral);
    if (!std::isfinite(f.peakFlux)) return f;
    if (!std::isfinite(noise) || noise < 0.) f.status = "missing_rms";
    else if (!signedStokes && f.peakFlux < emissionThresholdSigma * noise) f.status = "below_5sigma";
    else if (f.peakFlux == 0. && (!signedStokes || flux.visit([&](const auto& y) {
        for (int i = first-1; i < last; ++i) if (y[i] < 0.) return false;
        return true;
    }))) f.status = "zero_signal";
    else {
        f.status = signedStokes ? "signed_v" : "detected";
        return f;
    }
    f.peakVelocity = f.fwhm = f.centroid = NAN;
    return f;
}

IntegralFactors integralFactors(const std::vector<double>& axis, int first, int last,
                                int edges, const std::vector<bool>& deterministic)
{
    validateChannels(first, last, axis.size());
    if (edges < 0 || (!deterministic.empty() && deterministic.size() != axis.size()))
        throw std::invalid_argument("Invalid native noise mask.");
    if (first == last) return {NAN, NAN};
    double previousHalf = 0., previous = 0., previous2 = 0.;
    double historical = 0., g0 = 0., g1 = 0., g2 = 0.;
    for (int i = first-1; i < last; ++i) {
        const double half = i+1 == last ? 0. : std::abs(axis[i+1]-axis[i])/2.;
        double w = previousHalf + half;
        previousHalf = half;
        historical += w*w;
        if (i < edges || i >= int(axis.size())-edges || (!deterministic.empty() && deterministic[i]))
            w = 0.;
        g0 += w*w;
        g1 += previous*w;
        g2 += previous2*w;
        previous2 = previous;
        previous = w;
    }
    return {std::sqrt(historical), std::sqrt(g0 + (4*g1+g2)/3)};
}

double integrationNoise(const std::vector<double>& axis, double rms, int first, int last)
{
    return integralFactors(axis, first, last).independent * rms;
}

void deriveStokes(Observation& observation)
{
    const auto mode = observation.format == ObservationFormat::Avr ? ExactStorage::Full : observation.stokesStorage;
    auto stokes = SampleRow::stokes(observation.flux[Lhc], observation.flux[Rhc], mode);
    if (!observation.fixedSamples[Lhc].empty()) {
        // A derived value is deterministic only where both inputs are fixed.
        auto mask = observation.fixedSamples[Lhc];
        for (std::size_t i = 0; i < mask.size(); ++i)
            mask[i] = mask[i] && observation.fixedSamples[Rhc][i];
        observation.fixedSamples[StokesI] = mask;
        observation.fixedSamples[StokesV] = std::move(mask);
    }
    observation.flux[StokesI] = std::move(stokes[0]);
    observation.flux[StokesV] = std::move(stokes[1]);
    observation.fitsStokesEdited = false;
    observation.stokesOverrides = 0;
}

bool compatibleVelocityGrids(const Observation& first, const Observation& second)
{
    const auto& reference = first.velocityKmPerSecond;
    const auto& candidate = second.velocityKmPerSecond;
    if (reference.size() < 2 || reference.size() != candidate.size() || first.channels != second.channels)
        return false;

    if(reference==candidate)return true; // identical shared immutable axis: no per-channel scan

    // Allow floating-point roundoff, bounded by a small fraction of local channel spacing.
    constexpr double absoluteToleranceKmPerSecond = 1e-6;
    constexpr double maximumChannelFraction = 1e-3;
    for (std::size_t channel = 0; channel < reference.size(); ++channel) {
        const auto neighbor = channel == 0 ? 1 : channel - 1;
        const double spacing = std::abs(reference[channel] - reference[neighbor]);
        const double tolerance = std::min(absoluteToleranceKmPerSecond, spacing * maximumChannelFraction);
        if (std::abs(reference[channel] - candidate[channel]) > tolerance)
            return false;
    }
    return true;
}

TimeAverage averageOverTime(const std::vector<Observation>& observations, int first, int last)
{
    TimeAverage result{};
    const auto count = observations.at(first).channels.size();
    for (auto& flux : result.flux)
        flux.resize(count, 0.);
    std::array<double, polarizationCount> sumSquares{};
    for (int epoch = first; epoch < last; ++epoch) {
        const auto& observation = observations[epoch];
        // Consume all four rows while this epoch's native buffers are hot.
        // Each channel and noise sum still sees epochs in the original order.
        for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
            auto& flux = result.flux[pol];
            observation.flux[pol].visit([&](const auto& row) {
                for (std::size_t channel = 0; channel < count; ++channel)
                    flux[channel] += static_cast<double>(row[channel]);
            });
            sumSquares[pol] += observation.rms[pol] * observation.rms[pol];
        }
    }
    for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
        for (auto& sample : result.flux[pol])
            sample /= last - first;
        if (last - first == 1) {
            result.rms[pol] = observations[first].rms[pol];
        } else if (std::isfinite(sumSquares[pol])) {
            result.rms[pol] = std::sqrt(sumSquares[pol]) / (last - first);
        } else {
            for (int epoch = first; epoch < last; ++epoch)
                result.rms[pol] = std::hypot(result.rms[pol], observations[epoch].rms[pol] / (last - first));
        }
    }
    return result;
}

VariabilitySpectra variability(const std::vector<Observation>& observations, int first, int last,
                               double relativeError)
{
    if (!std::isfinite(relativeError) || relativeError < 0.)
        throw std::invalid_argument("Invalid relative calibration error.");

    VariabilitySpectra result;
    const auto count = observations.at(first).channels.size();
    for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
        double meanRms = 0.;
        for (int epoch = first; epoch < last; ++epoch)
            meanRms += observations[epoch].rms[pol];
        meanRms /= last - first;
        result.vi[pol].resize(count);
        result.fi[pol].resize(count);
        result.reducedChiSquared[pol].resize(count);
        for (std::size_t channel = 0; channel < count; ++channel) {
            const auto indices = calculateVariability(channel, first, last, observations, pol, meanRms, relativeError);
            result.vi[pol][channel] = indices.vi;
            result.fi[pol][channel] = indices.fi;
            result.reducedChiSquared[pol][channel] = indices.reducedChiSquared;
        }
    }
    return result;
}

PeakMean peakMean(const Observation& observation, int first, int last)
{
    validateChannels(first, last, observation.channels.size());
    std::vector<int> order(last - first + 1);
    std::iota(order.begin(), order.end(), first - 1);

    // Preserve the legacy ordering of tied Stokes I samples. Other
    // polarizations and velocities use those same selected channels.
    observation.flux[StokesI].visit([&](const auto& intensity) {
        for (std::size_t left = 0; left + 1 < order.size(); ++left) {
            for (std::size_t right = left + 1; right < order.size(); ++right) {
                if (intensity[order[right]] < intensity[order[left]])
                    std::swap(order[left], order[right]);
            }
        }
    });

    PeakMean result{};
    const auto peaks = std::min<std::size_t>(3, order.size());
    for (std::size_t peak = 0; peak < peaks; ++peak) {
        const auto channel = order[order.size() - 1 - peak];
        result.velocity += observation.velocityKmPerSecond[channel];
        for (std::size_t pol = 0; pol < polarizationCount; ++pol)
            result.flux[pol] += observation.flux[pol][channel];
    }
    result.velocity /= peaks;
    for (auto& flux : result.flux)
        flux /= peaks;
    return result;
}

} // namespace spectral_analysis
