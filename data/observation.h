#ifndef RT4SV_OBSERVATION_H
#define RT4SV_OBSERVATION_H

#include "noise.h"
#include "spectral_storage.h"
#include "spectral_axis.h"
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <filesystem>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct ClipRegion {
    int first = 0, last = 0, nonfinite = 0, retained = 0, iterations = 0;
};
using ClipDiagnostics = std::array<ClipRegion, 2>;

enum class ObservationFormat { Fits, Avr };
// Qt 6.2 streams this signal argument through its unsigned int overload.
enum Polarization : unsigned int { StokesI, StokesV, Lhc, Rhc };
inline constexpr std::size_t polarizationCount = 4;
inline constexpr std::size_t maskedEdgeChannels = 24;

enum class MetadataState { Missing, Undefined, Empty, Malformed };
enum class MetadataType { Text, LegacyText, Number, Integer, Logical };
enum class MetadataGroup { Identity, Time, Pointing, Spectral, Instrument, Polarization, Provenance };
using MetadataValue = std::variant<MetadataState, double, std::int64_t, bool, std::string>;

struct MetadataField
{
    const char* keyword;
    const char* label;
    const char* unit;
    MetadataGroup group;
    MetadataType type;
    int hdu = 1;
    bool showWhenMissing = false;
};

struct MetadataCard
{
    const MetadataField* field;
    MetadataValue value;
    int hdu;
};

struct FitsUnitSource
{
    int column = 0;
    std::optional<MetadataState> unavailableColumn;
    bool tableFallback = false;
};

const std::vector<MetadataField>& observationMetadataFields();
const MetadataField* observationMetadataField(std::string_view keyword, int hdu = 1);

struct ObservationProperty
{
    MetadataGroup group;
    std::string label;
    std::string display;
    std::string exact;
    std::string provenance;
};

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

// One native permutation, kept on the record that moves through sorting.
// The previous edit flags distinguish a rotation from other unsaved work.
struct RotationStep
{
    int channels;
    int previousEdges;
    std::uint8_t mask;
    std::uint8_t previousOverrides;
    bool previousIndependent;
    bool previousEdited;
    bool deriveOnUndo;
};

struct Observation
{
    std::array<SampleRow, polarizationCount> flux;
    SharedAxis velocityKmPerSecond;
    SpectralAxis inputAxis;
    std::string axisWarning;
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
    std::array<ClipDiagnostics, polarizationCount> clipping{};
    std::array<double, polarizationCount> normalization{1., 1., 1., 1.};

    std::array<double, 6> dateTime{};
    std::string isoTime;
    double jd = 0.;
    double mjd = 0.;
    double decimalYear = 0.;
    // Missing aggregate diagnostic values are NaN, preserving epoch alignment.
    double systemTemperature = std::numeric_limits<double>::quiet_NaN();
    double restFrequencyMHz = 0.;
    double bandwidthMHz = 0.;
    double systemicVelocityKmPerSecond = 0.;
    std::string source;
    double dopplerTotalKmPerSecond = 0.;

    // Only selected scalar declarations. Absent FITS cards occupy no entry.
    std::vector<MetadataCard> metadata;
    std::array<FitsUnitSource, 2> fitsUnitSources{};
    const MetadataValue* metadataValue(std::string_view keyword, int hdu = 1) const;
    std::vector<ObservationProperty> propertyRows() const;
    std::string properties() const;

    std::string filename;
    std::string absolutePath;
    Smoothing smoothing = Smoothing::Unknown;
    // Compact symmetric read mask until the first edit. After a shift the
    // fixed samples can be anywhere, independently for each polarization.
    int zeroedEdges = 0;
    std::array<std::vector<bool>, polarizationCount> fixedSamples;
    bool fixed(std::size_t pol, std::size_t channel) const {
        if (!fixedSamples[pol].empty()) return fixedSamples[pol][channel];
        return channel < std::size_t(zeroedEdges) || channel + zeroedEdges >= channels.size();
    }
    ObservationFormat format = ObservationFormat::Fits;
    std::vector<RotationStep> rotations;
    void retainHandRotations(bool otherEdit);
    bool samplesEdited = false;
    bool fitsStokesEdited = false;
    std::uint8_t stokesOverrides = 0;
    ExactStorage stokesStorage = ExactStorage::Lazy;
    bool dirty() const { return samplesEdited || fitsStokesEdited; }

    // The identity of the on-disk revision from which these samples came.
    std::filesystem::file_time_type fileTime{};
    std::uintmax_t fileSize = 0;
};

#endif
