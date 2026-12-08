#ifndef RT4SV_OBSERVATION_H
#define RT4SV_OBSERVATION_H

#include "spectral_storage.h"
#include <array>
#include <filesystem>
#include <string>
#include <vector>

enum class ObservationFormat { Fits, Avr };
// Qt 6.2 streams this signal argument through its unsigned int overload.
enum Polarization : unsigned int { StokesI, StokesV, Lhc, Rhc };
inline constexpr std::size_t polarizationCount = 4;
inline constexpr std::size_t maskedEdgeChannels = 24;

struct Observation
{
    std::array<SampleRow, polarizationCount> flux;
    SharedAxis velocityKmPerSecond;
    SharedAxis channels;
    // Empty means undeclared; never infer or convert intensity units.
    std::string intensityUnit;
    std::array<double, polarizationCount> rms{};
    std::array<double, polarizationCount> normalization{1., 1., 1., 1.};

    std::array<double, 6> dateTime{};
    std::string isoTime;
    double jd = 0.;
    double mjd = 0.;
    double decimalYear = 0.;
    double systemTemperature = 0.;
    double azimuth = 0.;
    double elevation = 0.;
    double zenithDistance = 0.;
    double restFrequencyMHz = 0.;
    double bandwidthMHz = 0.;
    double systemicVelocityKmPerSecond = 0.;
    std::string source;
    double equinox = 0.;
    std::string rightAscension;
    std::string declination;
    double frequencyBeginMHz = 0.;
    double frequencyEndMHz = 0.;
    double dopplerSunKmPerSecond = 0.;
    double dopplerObserverKmPerSecond = 0.;
    double dopplerTotalKmPerSecond = 0.;
    std::string molecule;

    std::string properties() const;

    std::string filename;
    std::string absolutePath;
    ObservationFormat format = ObservationFormat::Fits;
    bool samplesEdited = false;
    bool fitsStokesEdited = false;
    bool dirty() const { return samplesEdited || fitsStokesEdited; }

    // The identity of the on-disk revision from which these samples came.
    std::filesystem::file_time_type fileTime{};
    std::uintmax_t fileSize = 0;
};

#endif
