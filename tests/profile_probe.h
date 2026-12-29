#pragma once
#include "data/profile_uncertainty.h"
#include <string_view>

// Compare the entire original row against the extracted native slice AND
// each replica. Zero the innovations, never the detection RMS.
struct ProfileProbe {
    using Feature = spectral_analysis::FeatureDiagnostics;
    Feature expected;
    bool zero;
    Feature base{};
    unsigned seen = 0;
    std::vector<double> widths, peaks, retainedWidths;

    ProfileProbe(Feature feature, bool suppress) : expected(feature), zero(suppress) {}
    static bool equal(double a, double b) { return a == b || (std::isnan(a) && std::isnan(b)); }
    void check(const Feature &f) const {
        if (!equal(f.centroid, expected.centroid) || !equal(f.fwhm, expected.fwhm) ||
            !equal(f.peakVelocity, expected.peakVelocity) || !equal(f.peakFlux, expected.peakFlux) ||
            std::string_view(f.status) != expected.status)
            throw std::logic_error("Profile row or detection changed");
    }
    void original(const Feature &f) {
        check(f);
        base = f;
    }
    void innovations(std::vector<double> &z) const {
        if (zero)
            std::fill(z.begin(), z.end(), 0.);
    }
    void replica(const Feature &f) {
        ++seen;
        if (zero)
            check(f);
        if (std::isfinite(f.fwhm))
            widths.push_back(f.fwhm);
        if (f.peakVelocity == base.peakVelocity && std::isfinite(f.fwhm))
            retainedWidths.push_back(f.fwhm);
        if (std::isfinite(f.peakVelocity))
            peaks.push_back(f.peakVelocity);
    }
    void quantiles(const std::vector<double> &sorted) const {
        if (zero && !sorted.empty() && sorted[sorted.size() / 2] != sorted.front())
            throw std::logic_error("Zero-perturbation median changed");
    }
    void verify(const profile_error::Result &result, double point, unsigned count) const {
        if (seen != count || result.detected != peaks.size() ||
            result.valid != (std::isfinite(point) ? count : 0) || !equal(result.lower, point) ||
            !equal(result.upper, point))
            throw std::logic_error("Incorrect zero-perturbation interval");
    }
};
