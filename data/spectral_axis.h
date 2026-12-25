#ifndef RT4SV_SPECTRAL_AXIS_H
#define RT4SV_SPECTRAL_AXIS_H

#include <cmath>
#include <cstddef>
#include <stdexcept>

// Input calibration only. Crops and analyses use the stored native centres.
struct SpectralAxis
{
    static constexpr double c = 299792.458;
    std::size_t count = 0;
    double restMHz = 0.;
    double referenceIndex = 0.;
    double referenceKms = 0.;
    double stepKms = 0.;
    const char* convention = "explicit-linear-v1";

    static SpectralAxis fullBand(std::size_t n, double rest, double bandwidth, double tracking)
    {
        if (!n || !std::isfinite(rest) || !std::isfinite(bandwidth) ||
            !(rest > 0. && bandwidth > 0. && std::abs(tracking) < c))
            throw std::runtime_error("Invalid rest frequency, bandwidth or tracking velocity");
        const double beta = tracking / c;
        const double tuning = rest * ((1. / std::sqrt(1. - beta * beta)) * (1. - beta));
        return {n, rest, double(n / 2), c * (1. - tuning / rest),
                c * (bandwidth / n) / rest, "rt4-full-band-v1"};
    }

    SpectralAxis reversed() const
    {
        return {count, restMHz, count - 1. - referenceIndex, referenceKms, -stepKms, convention};
    }

    double center(std::size_t i) const
    {
        return referenceKms + (double(i) - referenceIndex) * stepKms;
    }
};
#endif
