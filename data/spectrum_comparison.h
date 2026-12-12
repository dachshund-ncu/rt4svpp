#ifndef RT4SV_SPECTRUM_COMPARISON_H
#define RT4SV_SPECTRUM_COMPARISON_H

#include "observation.h"
#include "velocity_grid.h"
#include <cmath>

struct NativeSpectrumSample {
    enum Status { Uncovered, Missing, Sampled };
    Status status = Uncovered;
    int index = -1;
    double velocity = 0.;
    double channel = 0.;
    double amplitude = 0.;
};

// The lookup uses the same physical cell and midpoint rules as the map.
inline NativeSpectrumSample compareNativeSpectrum(const Observation& observation, Polarization pol,
                                                  double velocity)
{
    const int index = VelocityGrid(observation.velocityKmPerSecond).nearest(velocity);
    if (index < 0)
        return {};
    const double amplitude = observation.flux[pol][index];
    return {std::isfinite(amplitude) ? NativeSpectrumSample::Sampled : NativeSpectrumSample::Missing,
            index, observation.velocityKmPerSecond[index], observation.channels[index], amplitude};
}

#endif
