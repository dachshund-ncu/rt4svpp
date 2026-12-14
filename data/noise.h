#ifndef RT4SV_NOISE_H
#define RT4SV_NOISE_H

#include <string_view>
#include <stdexcept>

enum class NoiseEstimator { Pooled, LegacyRms };

inline constexpr std::string_view noiseEstimatorId(NoiseEstimator estimator)
{
    return estimator == NoiseEstimator::Pooled ? "pooled_within_region_std_v1" : "desktop_about_zero_n_minus_1_v1";
}

inline NoiseEstimator parseNoiseEstimator(std::string_view id)
{
    if (id == "pooled" || id == noiseEstimatorId(NoiseEstimator::Pooled))
        return NoiseEstimator::Pooled;
    if (id == "legacy" || id == noiseEstimatorId(NoiseEstimator::LegacyRms))
        return NoiseEstimator::LegacyRms;
    throw std::invalid_argument("Unknown noise estimator (expected pooled or legacy).");
}

inline constexpr const char* noiseEstimatorLabel(NoiseEstimator estimator)
{
    return estimator == NoiseEstimator::Pooled ? "Pooled noise std. dev." : "Legacy RMS";
}

#endif
