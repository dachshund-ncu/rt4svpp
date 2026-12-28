#ifndef RT4SV_NOISE_H
#define RT4SV_NOISE_H

#include <string_view>
#include <stdexcept>

enum class IntegralModel { Auto, Independent, Hanning };
enum class Smoothing { Unknown, SingleFullRate, NativeRT4, Unsupported, Conflict };

inline constexpr const char* integralId(IntegralModel model)
{
    return model == IntegralModel::Auto ? "auto" : model == IntegralModel::Independent ?
        "independent_trapezoid_v1" : "hanning_single_pass_trapezoid_v1";
}

inline IntegralModel parseIntegralModel(std::string_view id)
{
    if (id == "independent_channel_trapezoid_weights" || id == "independent_trapezoid_weights")
        return IntegralModel::Independent;
    for (auto m : {IntegralModel::Auto, IntegralModel::Independent, IntegralModel::Hanning})
        if (id == integralId(m)) return m;
    throw std::invalid_argument("Unknown integration uncertainty model.");
}

inline const char* smoothingId(Smoothing s)
{
    switch (s) {
    case Smoothing::SingleFullRate: return "hanning_single_full_rate";
    case Smoothing::NativeRT4: return "rt4_native_pi_hanning_v1";
    case Smoothing::Unknown: return "unknown";
    case Smoothing::Conflict: return "conflict";
    default: return "unsupported";
    }
}

struct IntegralChoice { IntegralModel effective; const char* reason; };
inline IntegralChoice chooseIntegral(IntegralModel mode, Smoothing s)
{
    using M = IntegralModel;
    if (mode == M::Independent) return {mode, "explicit_independent"};
    if (s == Smoothing::SingleFullRate) return {M::Hanning, "confirmed"};
    if (s == Smoothing::NativeRT4) return {M::Hanning, "pi_confirmed_rt4_history"};
    if (s == Smoothing::Conflict) return {M::Independent, "fallback_conflict"};
    if (s == Smoothing::Unsupported) return {M::Independent, "fallback_unsupported"};
    if (mode == M::Hanning) return {mode, "explicit_assumption"};
    return {M::Independent, "fallback_unknown"};
}

enum class NoiseEstimator { Pooled, LegacyRms, Clipped };

inline constexpr std::string_view noiseEstimatorId(NoiseEstimator estimator)
{
    if (estimator == NoiseEstimator::Clipped) return "mad3x5_pooled_within_region_std_v1";
    return estimator == NoiseEstimator::Pooled ? "pooled_within_region_std_v1" : "desktop_about_zero_n_minus_1_v1";
}

inline NoiseEstimator parseNoiseEstimator(std::string_view id)
{
    if (id == "clipped" || id == noiseEstimatorId(NoiseEstimator::Clipped))
        return NoiseEstimator::Clipped;
    if (id == "pooled" || id == noiseEstimatorId(NoiseEstimator::Pooled))
        return NoiseEstimator::Pooled;
    if (id == "legacy" || id == noiseEstimatorId(NoiseEstimator::LegacyRms))
        return NoiseEstimator::LegacyRms;
    throw std::invalid_argument("Unknown noise estimator (expected clipped, pooled or legacy).");
}

inline constexpr const char* noiseEstimatorLabel(NoiseEstimator estimator)
{
    if (estimator == NoiseEstimator::Clipped) return "3 sigma clipped pooled noise";
    return estimator == NoiseEstimator::Pooled ? "Pooled noise std. dev." : "Legacy RMS";
}

#endif
