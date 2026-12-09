#ifndef RT4SV_OBSERVATION_H
#define RT4SV_OBSERVATION_H

#include "spectral_storage.h"
#include <array>
#include <optional>
#include <filesystem>
#include <string>
#include <vector>

enum class ObservationFormat { Fits, Avr };
// Qt 6.2 streams this signal argument through its unsigned int overload.
enum Polarization : unsigned int { StokesI, StokesV, Lhc, Rhc };
inline constexpr std::size_t polarizationCount = 4;
inline constexpr std::size_t maskedEdgeChannels = 24;

// Metadata only: exact effective declarations, without inference or conversion.
// A missing declaration is uncertainty, not a numerical or physical veto.
struct AmplitudeUnitSummary
{
    std::string declared;
    bool undeclared = false;
    bool conflicting = false;

    void add(const std::string& unit) {
        if (unit.empty()) undeclared = true;
        else if (declared.empty()) declared = unit;
        else if (declared != unit) conflicting = true;
    }
    void merge(const AmplitudeUnitSummary& other) {
        if (!other.declared.empty()) add(other.declared);
        undeclared |= other.undeclared;
        conflicting |= other.conflicting;
    }
    bool mixed() const { return conflicting || (undeclared && !declared.empty()); }
    std::string label() const {
        return conflicting ? "mixed units" : mixed() ? "uncertain units" : declared;
    }
    std::string display() const { return label().empty() ? "undeclared" : label(); }
    std::string warning() const {
        if (conflicting)
            return undeclared ? "Conflicting and missing amplitude units: raw arithmetic may be physically meaningless; no conversion."
                              : "Conflicting amplitude units: raw arithmetic may be physically meaningless; no conversion.";
        if (mixed()) return "Uncertain amplitude units: declared and undeclared values mixed; no conversion.";
        return {};
    }
};

struct Observation
{
    std::array<SampleRow, polarizationCount> flux;
    SharedAxis velocityKmPerSecond;
    SharedAxis channels;
    // Empty means undeclared; never infer or convert intensity units.
    std::string intensityUnit;
    // Explicit circular units are stored when they differ. Homogeneous and
    // legacy in-memory records retain the existing single-unit representation.
    std::optional<std::array<std::string, 2>> circularUnits;
    AmplitudeUnitSummary unitDiagnostic(std::size_t pol = StokesI) const {
        AmplitudeUnitSummary summary;
        if (!circularUnits) summary.add(intensityUnit);
        else if (pol >= Lhc) summary.add((*circularUnits)[pol-Lhc]);
        else { summary.add((*circularUnits)[0]); summary.add((*circularUnits)[1]); }
        return summary;
    }
    std::string unit(std::size_t pol) const { return unitDiagnostic(pol).label(); }
    std::string displayUnit(std::size_t pol) const { return unitDiagnostic(pol).display(); }
    std::string unitSummary() const { return unitDiagnostic().label(); }
    std::array<std::string, polarizationCount> displayUnits() const {
        return {displayUnit(StokesI), displayUnit(StokesV), displayUnit(Lhc), displayUnit(Rhc)};
    }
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
