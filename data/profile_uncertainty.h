#ifndef RT4_PROFILE_UNCERTAINTY_H
#define RT4_PROFILE_UNCERTAINTY_H

#include "spectral_analysis.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <numeric>
#include <random>
#include <type_traits>

// Conditional on post-reduction RMS and the fitted baseline. No weights for period searches.
namespace profile_error {
enum class Parameter { Centroid, Width, Peak };
struct Options {
    unsigned draws = 0, seed = 69;
    double level = .6827;
    const char *method() const { return draws ? "observed_perturbation_v1" : "delta_fieller_v1"; }
};
struct Result {
    const char *status = "missing_point";
    const char *fieller = "unavailable";
    double lower = NAN, upper = NAN, sigma = NAN, areaError = NAN, firstRoot = NAN, secondRoot = NAN;
    unsigned valid = 0, detected = 0, left = 0, right = 0, reversals = 0, invalidSamples = 0;
    double retention = NAN, adjacent = NAN, mode = NAN;
    std::vector<int> peakSet;
    std::vector<std::pair<int, unsigned>> peakCounts;
    bool drawable() const {
        return std::isfinite(lower) && std::isfinite(upper) && lower <= upper &&
               (std::string_view(status) == "bounded" || std::string_view(status) == "conditional" ||
                std::string_view(status) == "truncated");
    }
};
struct Batch {
    Options options;
    IntegralModel model;
    std::vector<Result> rows;
};

inline void analytical(Result &out, const std::vector<double> &x, const std::vector<bool> &fixed, double area,
                       double center, double rms, bool hann, double level, double numerator = NAN) {
    const bool zeroArea = area == 0 && std::isfinite(numerator);
    if (zeroArea)
        center = 0;
    // Lagged cross terms of the two gradients w and w*(v-vc). Native slots stay in place.
    double va = 0, vg = 0, cov = 0, a1 = 0, a2 = 0, g1 = 0, g2 = 0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double a = fixed.at(i) ? 0
                                     : rms * .5 *
                                           ((i ? std::abs(x[i] - x[i - 1]) : 0) +
                                            (i + 1 < x.size() ? std::abs(x[i + 1] - x[i]) : 0));
        const double g = a * (x[i] - center);
        va += a * a;
        vg += g * g;
        cov += a * g;
        if (hann) {
            va += a * (4 * a1 + a2) / 3;
            vg += g * (4 * g1 + g2) / 3;
            cov += (a * (4 * g1 + g2) + g * (4 * a1 + a2)) / 6;
        }
        a2 = a1;
        a1 = a;
        g2 = g1;
        g1 = g;
    }
    if (x.size() < 2 || !std::isfinite(area))
        return;
    out.areaError = std::sqrt(va);
    if (!std::isfinite(center))
        return;
    const double z = level == .6827 ? 1.0000217133229994 : 2.0000024438996027;
    const double a = area * area - z * z * va, b = z * z * cov,
                 c = (zeroArea ? numerator * numerator : 0.) - z * z * vg;
    const double disc = b * b - a * c;
    if (!std::isfinite(disc) || vg < 0) {
        out.status = "unavailable";
        return;
    }
    if (zeroArea && !a && !b && c > 0) {
        out.fieller = "empty";
        return;
    }
    if (!a || (disc <= 0 && a < 0)) {
        if (!a && b) {
            out.firstRoot = center - c / (2 * b);
            out.status = out.fieller = b > 0 ? "left_ray" : "right_ray";
        } else
            out.status = out.fieller = "all_real";
        return;
    }
    const double q = -b - std::copysign(std::sqrt(disc), b);
    const double l = center + q / a, h = q ? center + c / q : center;
    out.firstRoot = std::min(l, h);
    out.secondRoot = std::max(l, h);
    if (a < 0) {
        out.status = out.fieller = "disconnected";
        return;
    }
    out.status = out.fieller = "bounded";
    out.lower = out.firstRoot;
    out.upper = out.secondRoot;
    out.sigma = std::sqrt(vg) / std::abs(area);
}

// Optional compile-time test probe. The application instantiation has no probe or noise control.
template<class Probe = std::nullptr_t>
inline Result estimate(const std::vector<double> &x, const std::vector<double> &y,
                       const std::vector<bool> &fixed, double rms, bool signedV, bool hann,
                       Parameter parameter, Options options, const std::string &identity,
                       const std::atomic<bool> &cancel, Probe probe = nullptr) {
    const int n = int(x.size());
    if (x.size() != y.size() || x.size() != fixed.size() || options.draws > 10000 ||
        (options.draws && options.draws < 32) || (options.level != .6827 && options.level != .9545))
        throw std::invalid_argument("Invalid native uncertainty request.");
    Result result;
    if (!n)
        return result;
    if (!std::isfinite(rms) || rms < 0) {
        result.status = "missing_rms";
        return result;
    }
    using namespace spectral_analysis;
    SampleRow row(y);
    auto area = integrate(x, row, 1, n);
    const auto original = measuredFeature(x, row, 1, n, area, rms, signedV);
    if constexpr (!std::is_same_v<Probe, std::nullptr_t>)
        probe->original(original);
    double numerator = NAN;
    if (area == 0 && std::isfinite(original.peakVelocity)) {
        numerator = 0;
        for (int j = 1; j < n; ++j)
            numerator += std::abs(x[j] - x[j - 1]) * (x[j - 1] * y[j - 1] + x[j] * y[j]) / 2;
    }
    analytical(result, x, fixed, area, original.centroid, rms, hann, options.level, numerator);
    if (!std::isfinite(original.centroid))
        result.status = "missing_point";
    if (!options.draws)
        return result;
    result.lower = result.upper = result.sigma = NAN;
    auto value = [&](const FeatureDiagnostics &f) {
        return parameter == Parameter::Centroid ? f.centroid
               : parameter == Parameter::Width  ? f.fwhm
                                                : f.peakVelocity;
    };
    // Per-record stream, independent of the order of collection or scheduling.
    std::seed_seq seq(identity.begin(), identity.end());
    std::uint32_t key[2];
    seq.generate(key, key + 2);
    std::mt19937_64 gen((std::uint64_t(key[0]) << 32) | (key[1] ^ options.seed));
    std::normal_distribution<double> normal;
    std::vector<double> samples, eps(n + 2);
    std::vector<unsigned> hist(n);
    const bool gaps = std::any_of(y.begin(), y.end(), [](double v) { return !std::isfinite(v); });
    result.invalidSamples = gaps ? options.draws : 0;
    for (unsigned b = 0; b < options.draws; ++b) {
        if (b % 32 == 0 && cancel.load())
            throw std::runtime_error("Cancelled");
        for (auto &z : eps)
            z = normal(gen);
        if constexpr (!std::is_same_v<Probe, std::nullptr_t>)
            probe->innovations(eps);
        auto draw = y;
        for (int i = 0; i < n; ++i)
            if (!fixed[i])
                draw[i] += rms * (hann ? (eps[i] + 2 * eps[i + 1] + eps[i + 2]) / std::sqrt(6.) : eps[i]);
        SampleRow sample(std::move(draw));
        const auto m = integrate(x, sample, 1, n);
        if (m * area < 0)
            ++result.reversals;
        auto f = measuredFeature(x, sample, 1, n, m, rms, signedV);
        if constexpr (!std::is_same_v<Probe, std::nullptr_t>)
            probe->replica(f);
        if (!std::isfinite(f.peakVelocity))
            continue;
        ++result.detected;
        const int peak = std::find(x.begin(), x.end(), f.peakVelocity) - x.begin();
        ++hist[peak];
        if (!std::isfinite(f.fwhm)) {
            auto missing = [&](int direction) {
                if (f.peakFlux > 0)
                    for (int j = peak + direction; j >= 0 && j < n; j += direction) {
                        if (!std::isfinite(sample[j]))
                            break;
                        if (sample[j] <= f.peakFlux / 2)
                            return false;
                    }
                return true;
            };
            const int direction = x.front() < x.back() ? 1 : -1;
            result.left += missing(-direction);
            result.right += missing(direction);
        }
        if (std::isfinite(value(f)))
            samples.push_back(value(f));
    }
    result.valid = unsigned(samples.size());
    if (parameter == Parameter::Peak)
        for (int i = 0; i < n; ++i)
            if (hist[i])
                result.peakCounts.emplace_back(i, hist[i]);
    if (!std::isfinite(value(original))) {
        result.status = "missing_point";
        return result;
    }
    if (samples.size() < 32) {
        result.status = "insufficient";
        return result;
    }
    std::sort(samples.begin(), samples.end());
    if constexpr (!std::is_same_v<Probe, std::nullptr_t>)
        probe->quantiles(samples);
    auto quantile = [&](double p) {
        if (parameter == Parameter::Peak)
            return samples[std::size_t(std::ceil(samples.size() * p)) - 1];
        const double pos = p * (samples.size() - 1);
        const auto i = std::size_t(pos);
        return samples[i] + (samples[std::size_t(std::ceil(pos))] - samples[i]) * (pos - i);
    };
    result.lower = quantile((1 - options.level) / 2);
    result.upper = quantile((1 + options.level) / 2);
    result.status = "conditional";
    if (parameter == Parameter::Centroid && std::string_view(result.fieller) != "bounded")
        result.status = "unstable_ratio";
    if (parameter == Parameter::Width && (result.left || result.right))
        result.status = "truncated";
    if (parameter == Parameter::Peak) {
        int p = std::find(x.begin(), x.end(), original.peakVelocity) - x.begin();
        result.retention = double(hist[p]) / result.detected;
        result.adjacent = double((p ? hist[p - 1] : 0) + (p + 1 < n ? hist[p + 1] : 0)) / result.detected;
        std::vector<int> order(n);
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(),
                  [&](int a, int b) { return hist[a] != hist[b] ? hist[a] > hist[b] : x[a] < x[b]; });
        result.mode = x[order.front()];
        unsigned sum = 0;
        for (int i : order) {
            result.peakSet.push_back(i);
            sum += hist[i];
            if (sum >= options.level * result.detected)
                break;
        }
        auto range = std::minmax_element(result.peakSet.begin(), result.peakSet.end());
        if (*range.second - *range.first + 1 > int(result.peakSet.size()))
            result.status = "disconnected";
    }
    return result;
}
} // namespace profile_error
#endif
