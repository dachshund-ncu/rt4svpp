#ifndef RT4SV_LIGHT_CURVE_H
#define RT4SV_LIGHT_CURVE_H

#include "spectral_container.h"
#include <cmath>
#include <limits>
#include "profile_uncertainty.h"

namespace light_curve {
using Selection = spectral_container::IntegrationSelection;
enum class Kind { SingleVelocity, VelocityAverage, VelocityIntegral, VelocityCentroid, Fwhm, PeakVelocity };
enum class Group { Amplitude, Integral, Position, Width };
enum class Uncertainty { ChannelRms, Propagated, Unavailable };

struct Observable {
    const char* id;
    const char* title;
    Group group;
    Uncertainty uncertainty;
    const char* method;
};
inline const Observable& describe(Kind);

// One native observation slice shared by all observables of a request.
struct ProfileEpoch {
    double mjd;
    std::size_t observationNumber;
    std::string observationPath, isoTime;
    spectral_container::NativeSelection native;
    Selection::Coverage coverage;
    AmplitudeUnitSummary amplitudeUnit;
    std::string leftUnit, rightUnit;
    double integral, uncertainty;
    spectral_analysis::FeatureDiagnostics diagnostics;
    double independent = NAN, hanning = NAN;
    Smoothing smoothing = Smoothing::Unknown;
    double noise = NAN;
    spectral_container::RmsWindows windows{};
};
struct Profile {
    IntegralModel model = IntegralModel::Auto;
    Selection selection;
    std::vector<ProfileEpoch> epochs;
    NoiseEstimator estimator;
    spectral_container::RmsWindows windows;
};

// Non-owning scalar view. References are valid for the snapshot lifetime.
struct Measurement {
    double mjd, value, uncertainty;
    std::size_t observationNumber;
    const std::string& observationPath;
    const spectral_container::NativeSelection& native;
};
struct Snapshot {
    static Snapshot fromAmplitude(std::shared_ptr<const spectral_container::VelocityAverage> source,
                                  Polarization pol, spectral_container::DataRevision revision = {}) {
        if (!source || pol>=polarizationCount) throw std::invalid_argument("Invalid amplitude source.");
        const auto kind = source->mode == spectral_container::VelocityAverage::Mode::NearestVelocity ?
            Kind::SingleVelocity : Kind::VelocityAverage;
        return {kind,pol,revision,std::move(source),nullptr};
    }
    Kind kind;
    Polarization polarization;
    spectral_container::DataRevision revision;
    // Keep the original four-polarization amplitude table for legacy exports.
    std::shared_ptr<const spectral_container::VelocityAverage> amplitude;
    std::shared_ptr<const Profile> profile;
    unsigned id = 0;
    // In-memory display result. The ordinary measurement and analysis weights stay unchanged.
    std::shared_ptr<const profile_error::Batch> intervals{};
    const Observable& observable() const { return describe(kind); }
    bool hasUncertainty() const { return observable().uncertainty != Uncertainty::Unavailable; }
    std::size_t size() const { return profile ? profile->epochs.size() : amplitude->epochs.size(); }
    Measurement sample(std::size_t i) const;
    bool measurementOutsideInterval(std::size_t i) const {
        if (kind != Kind::Fwhm || !intervals || !intervals->options.draws) return false;
        const double y = sample(i).value;
        const auto& r = intervals->rows.at(i);
        if (!std::isfinite(y) || !std::isfinite(r.lower) || !std::isfinite(r.upper) || r.lower > r.upper)
            return false;
        // Allow a few rounding steps at the scale of the compared endpoint only.
        auto beyond = [y](double endpoint, double gap) {
            return gap > 8 * std::numeric_limits<double>::epsilon() * std::max(std::abs(y), std::abs(endpoint));
        };
        return beyond(r.lower, r.lower - y) || beyond(r.upper, y - r.upper);
    }
    AmplitudeUnitSummary amplitudeUnits(std::size_t i) const;
    AmplitudeUnitSummary amplitudeUnits() const;
    std::string unit(const AmplitudeUnitSummary&) const;
    std::string unit() const { return unit(amplitudeUnits()); }
    std::string fileName(const spectral_container&) const;
    void write(const spectral_container&, const std::string& path) const;
};

struct NativeSlice {
    std::vector<double> x, y;
    std::vector<bool> fixed;
};

// Snapshot bounds are one-based inclusive. Retain the native orientation and mask.
inline NativeSlice intervalSlice(const spectral_container& data, const Snapshot& curve, std::size_t i)
{
    const auto& e = curve.profile->epochs.at(i);
    const auto& obs = data.observation(e.observationNumber - 1);
    NativeSlice slice;
    for (int j = e.native.first - 1; j >= 0 && j < e.native.last; ++j) {
        slice.x.push_back(obs.velocityKmPerSecond[j]);
        slice.y.push_back(obs.flux[curve.polarization][j]);
        slice.fixed.push_back(j < obs.zeroedEdges || j >= int(obs.velocityKmPerSecond.size()) - obs.zeroedEdges);
    }
    return slice;
}

inline const Observable& describe(Kind kind)
{
    static constexpr Observable types[] = {
        {"single_velocity","Amplitude",Group::Amplitude,Uncertainty::ChannelRms,"nearest native sample"},
        {"velocity_average","Amplitude",Group::Amplitude,Uncertainty::ChannelRms,"arithmetic mean"},
        {"velocity_integral","Integrated flux density",Group::Integral,Uncertainty::Propagated,"signed native trapezoids"},
        {"velocity_centroid","Velocity centroid",Group::Position,Uncertainty::Unavailable,"signed trapezoidal M1/M0"},
        {"fwhm","FWHM",Group::Width,Uncertainty::Unavailable,"nearest interpolated half-maximum crossings"},
        {"peak_velocity","Peak velocity",Group::Position,Uncertainty::Unavailable,"signed native maximum, lowest velocity on ties"}
    };
    if (kind<Kind::SingleVelocity || kind>Kind::PeakVelocity) throw std::invalid_argument("Invalid observable.");
    return types[static_cast<std::size_t>(kind)];
}

inline const char* polarizationName(Polarization pol)
{
    static constexpr const char* names[] = {"I","V","LHC","RHC"};
    return names[pol];
}

inline Measurement Snapshot::sample(std::size_t i) const
{
    if (amplitude) {
        const auto& e = amplitude->epochs.at(i);
        return {e.mjd,e.flux[polarization],e.rms[polarization],e.observationNumber,e.observationPath,e.native};
    }
    const auto& e = profile->epochs.at(i);
    double value;
    switch (kind) {
    case Kind::VelocityIntegral: value = e.integral; break;
    case Kind::VelocityCentroid: value = e.diagnostics.centroid; break;
    case Kind::Fwhm: value = e.diagnostics.fwhm; break;
    case Kind::PeakVelocity: value = e.diagnostics.peakVelocity; break;
    default: throw std::logic_error("Invalid profile observable.");
    }
    return {e.mjd,value,hasUncertainty() ? e.uncertainty : NAN,e.observationNumber,e.observationPath,e.native};
}

inline AmplitudeUnitSummary Snapshot::amplitudeUnits(std::size_t i) const
{
    return profile ? profile->epochs.at(i).amplitudeUnit :
        amplitude->epochs.at(i).unitDiagnostic(polarization,amplitude->intensityUnit);
}

inline AmplitudeUnitSummary Snapshot::amplitudeUnits() const
{
    if (amplitude) return amplitude->unitDiagnostic(polarization);
    AmplitudeUnitSummary summary;
    for (const auto& e : profile->epochs) summary.merge(e.amplitudeUnit);
    return summary;
}

inline std::string Snapshot::unit(const AmplitudeUnitSummary& units) const
{
    if (observable().group == Group::Amplitude) return units.display();
    if (observable().group == Group::Integral) return units.display() + " km/s";
    return "km/s";
}

std::vector<Snapshot> collect(const spectral_container&, const spectral_container::IntegrationResult&,
                              int firstEpoch, int lastEpoch, Polarization, const std::vector<Kind>&,
                              const spectral_container::ProgressCallback& progress = {});
}
#endif
