#ifndef RT4SV_SPECTRAL_ANALYSIS_H
#define RT4SV_SPECTRAL_ANALYSIS_H

#include "observation.h"
#include "noise.h"

namespace spectral_analysis {

using PolarizationSeries = std::array<std::vector<double>, polarizationCount>;
using ChannelRange = std::array<int, 2>;
using RmsWindows = std::array<int, 4>;

void validateChannels(int first, int last, std::size_t channelCount);
void validateRmsWindows(const RmsWindows& windows, std::size_t channelCount);
void validateObservation(const Observation& observation);
bool hasMissingSamples(const Observation& observation);
// Generic pooled standard deviation over zero-based, half-open regions.
double pooledNoise(const SampleRow& flux, const ChannelRange* regions, std::size_t regionCount);
// Dataset windows are inclusive and one-based.
double rms(const SampleRow& flux, const RmsWindows& windows,
           NoiseEstimator estimator = NoiseEstimator::LegacyRms);
bool hasNoiseDegreesOfFreedom(const RmsWindows& windows, NoiseEstimator estimator);
double mean(const std::vector<double>& flux, int first, int last);
double mean(const SampleRow& flux, int first, int last);
double integrate(const std::vector<double>& axis, const SampleRow& flux,
                 int first, int last);
double integrationNoise(const std::vector<double>& axis, double rms, int first, int last);
void deriveStokes(Observation& observation);
bool compatibleVelocityGrids(const Observation& first, const Observation& second);

struct TimeAverage
{
    PolarizationSeries flux;
    std::array<double, polarizationCount> rms;
};

struct VariabilitySpectra
{
    PolarizationSeries vi;
    PolarizationSeries fi;
    PolarizationSeries reducedChiSquared;
};

struct PeakMean
{
    std::array<double, polarizationCount> flux;
    double velocity;
};

// Epoch offsets are zero-based and last is exclusive. The caller validates the shared grid.
TimeAverage averageOverTime(const std::vector<Observation>& observations, int first, int last);
VariabilitySpectra variability(const std::vector<Observation>& observations, int first, int last,
                               double relativeError);
PeakMean peakMean(const Observation& observation, int first, int last);

} // namespace spectral_analysis

#endif
