#include "light_curve.h"
#include "export_table.h"
#include <algorithm>
#include <cmath>

namespace light_curve {
std::vector<Snapshot> collect(const spectral_container& data, const spectral_container::IntegrationResult& result,
                             int firstEpoch, int lastEpoch, Polarization pol, const std::vector<Kind>& kinds,
                             const spectral_container::ProgressCallback& progress)
{
    data.validateEpochRange(firstEpoch,lastEpoch);
    data.validateIntegrationResult(result);
    if (pol >= polarizationCount || kinds.empty() || result.selection.mode == Selection::Mode::LegacyChannels)
        throw std::invalid_argument("Choose a polarization, observable and physical integration selection.");
    auto profile = std::make_shared<Profile>();
    profile->model = data.integralModel();
    profile->selection = result.selection;
    profile->estimator = data.noiseEstimator();
    profile->windows = data.rmsWindows();
    std::vector<Snapshot> curves;
    bool diagnostics = false;
    for (auto kind : kinds) {
        if (kind < Kind::VelocityIntegral || kind > Kind::PeakVelocity)
            throw std::invalid_argument("Invalid profile observable.");
        diagnostics |= kind != Kind::VelocityIntegral;
        curves.push_back({kind,pol,result.revision,nullptr,profile});
    }
    const auto count = lastEpoch-firstEpoch+1;
    profile->epochs.reserve(count);
    for (int i=firstEpoch-1; i<lastEpoch; ++i) {
        if (progress) progress(profile->epochs.size(),count);
        const auto& obs = data.observation(i);
        const auto [first,last] = result.selection.channelsFor(obs);
        const auto& axis = obs.velocityKmPerSecond;
        const double integral = (*result.flux)[pol][i];
        const spectral_container::NativeSelection native{
            first,last,first ? last-first+1 : 0,
            first ? std::min(axis[first-1],axis[last-1]) : NAN,
            first ? std::max(axis[first-1],axis[last-1]) : NAN,NAN};
        profile->epochs.push_back({obs.mjd,std::size_t(i+1),obs.absolutePath.empty() ? obs.filename : obs.absolutePath,obs.isoTime,native,
            result.selection.coverage(obs,first),obs.unitDiagnostic(pol),obs.displayUnit(Lhc),obs.displayUnit(Rhc),
            integral,(*result.errors)[pol][i],{}});
        auto& e = profile->epochs.back();
        e.smoothing = obs.smoothing;
        e.independent = (*result.independent)[pol][i];
        e.hanning = (*result.hanning)[pol][i];
        e.noise = obs.rms[pol];
        e.windows = profile->windows;
        if (profile->estimator == NoiseEstimator::Clipped) {
            const auto& c = obs.clipping[pol];
            e.windows = {c[0].first,c[0].last,c[1].first,c[1].last};
        }
        if (diagnostics)
            e.diagnostics = spectral_analysis::measuredFeature(axis,obs.flux[pol],first,last,integral,e.noise,pol==StokesV);
    }
    if (progress) progress(count,count);
    return curves;
}

std::string Snapshot::fileName(const spectral_container& data) const
{
    if (amplitude) return data.getVelocityAverageFileName(*amplitude);
    auto path = std::filesystem::u8path(data.getIntegrationFileName(profile->selection));
    const auto suffix = std::string("_") + observable().id + "_" + polarizationName(polarization) +
        "_epochs_" + std::to_string(profile->epochs.front().observationNumber) + "_to_" +
        std::to_string(profile->epochs.back().observationNumber) + "_curve_" + std::to_string(id);
    return (path.parent_path()/std::filesystem::u8path(path.stem().u8string()+suffix+path.extension().u8string())).u8string();
}

void Snapshot::write(const spectral_container& data, const std::string& path) const
{
    if (amplitude) {
        data.exportVelocityAverage(*amplitude,data.includesIsoTime(),path);
        return;
    }
    ExportFile out(path);
    out.imbue(std::locale::classic());
    out << std::setprecision(17);
    ExportTable table(out,data.getExportFormat()==spectral_container::ExportFormat::Csv ? data.getCsvSeparator() : 0);
    const auto& selection = profile->selection;
    const bool full = selection.mode == Selection::Mode::FullNative;
    const auto units=amplitudeUnits();
    if (!table.isCsv()) {
        table.unitWarning(units);
        out << "# ";
    }
    if (data.includesIsoTime()) table.text("time_in_isoformat");
    table.columns({"observation_number","observation_path","MJD","observable","polarization","value","unit",
                   "uncertainty","uncertainty_available","uncertainty_method","method","integration_mode",
                   "requested_lower_km_s","requested_upper_km_s","native_first_channel","native_last_channel",
                   "native_channel_count","sampled_min_km_s","sampled_max_km_s","coverage","first_epoch","last_epoch",
                   "curve_id","dataset_revision","flux_revision","rms_revision","LHC_unit","RHC_unit",
                   "noise_estimator","noise_first_start","noise_first_end","noise_second_start","noise_second_end","rms","peak_flux","profile_status","profile_method"});
    if (hasUncertainty()) table.columns({"requested_model","effective_model","smoothing","model_reason","independent_error","hanning_error"});
    if (intervals) table.columns({"interval_method","signal","coverage_level","condition","draws","seed",
        "requested_model","effective_model","smoothing","model_reason","lower_km_s","upper_km_s","interval_status",
        "detections","valid","missing_left","missing_right","invalid_samples","reversals","area","area_error",
        "fieller","first_root","second_root","delta_km_s","retention","adjacent","mode_km_s","peak_set_channels","peak_channel_counts",
        "measurement_outside_interval"});
    if (units.mixed() && table.isCsv()) table.text("amplitude_unit_status");
    table.endRow();
    auto text = [&](const std::string& s) {
        if (table.isCsv()) table.text(s);
        else out << std::quoted(s) << ' ';
    };
    auto number = [&](double x) {
        if (std::isfinite(x)) table.number(x,24);
        else table.text("NaN",24);
    };
    for (std::size_t i=0; i<size(); ++i) {
        const auto& e = profile->epochs[i];
        const auto m = sample(i);
        if (data.includesIsoTime()) text(e.isoTime);
        table.number(e.observationNumber,8);
        text(e.observationPath);
        number(m.mjd);
        table.text(observable().id);
        table.text(polarizationName(polarization));
        number(m.value);
        text(unit(e.amplitudeUnit));
        number(m.uncertainty);
        table.text(std::isfinite(m.uncertainty) ? "yes" : "no");
        const auto choice = chooseIntegral(profile->model, e.smoothing);
        table.text(!hasUncertainty() ? "unavailable" : choice.effective == IntegralModel::Independent ?
                   "independent_trapezoid_weights" : integralId(choice.effective));
        text(observable().method);
        table.text(full ? "full_native" : "velocity_interval");
        number(full ? e.native.minimum : selection.lower);
        number(full ? e.native.maximum : selection.upper);
        for (int n : {e.native.first,e.native.last,e.native.count}) table.number(n,8);
        number(e.native.minimum);
        number(e.native.maximum);
        table.text(Selection::coverageName(e.coverage));
        table.number(profile->epochs.front().observationNumber,8);
        table.number(profile->epochs.back().observationNumber,8);
        table.number(id,8);
        for (auto n : {revision.dataset,revision.flux,revision.rms}) table.number(n,8);
        text(e.leftUnit);
        text(e.rightUnit);
        table.text(noiseEstimatorId(profile->estimator));
        for (int n : e.windows) table.number(n,8);
        number(e.noise);
        number(e.diagnostics.peakFlux);
        table.text(e.diagnostics.status);
        table.text(hasUncertainty() ? "not_applicable" : spectral_analysis::profileMethod(polarization == StokesV));
        if (hasUncertainty()) {
            table.text(integralId(profile->model));
            table.text(integralId(choice.effective));
            table.text(smoothingId(e.smoothing));
            table.text(choice.reason);
            number(e.independent);
            number(e.hanning);
        }
        if (intervals) {
            const auto& r = intervals->rows.at(i);
            const auto& opt = intervals->options;
            const auto policy = chooseIntegral(intervals->model, e.smoothing);
            table.text(opt.method());
            table.text("observed");
            number(opt.level);
            table.text(opt.draws ? "detection_and_validity" : "gaussian_moments");
            table.number(opt.draws,8);
            table.number(opt.seed,12);
            table.text(integralId(intervals->model));
            table.text(integralId(policy.effective));
            table.text(smoothingId(e.smoothing));
            table.text(policy.reason);
            number(r.lower);
            number(r.upper);
            table.text(r.status);
            for (auto count : {r.detected,r.valid,r.left,r.right,r.invalidSamples,r.reversals})
                table.number(count,8);
            number(e.integral);
            number(r.areaError);
            table.text(r.fieller);
            number(r.firstRoot);
            number(r.secondRoot);
            number(r.sigma);
            number(r.retention);
            number(r.adjacent);
            number(r.mode);
            std::string channels;
            for (int j : r.peakSet) {
                if (!channels.empty()) channels += "|";
                channels += std::to_string(j + e.native.first);
            }
            text(channels);
            std::string counts;
            for (const auto& [j,count] : r.peakCounts) {
                if (!counts.empty()) counts += "|";
                counts += std::to_string(j + e.native.first) + "=" + std::to_string(count);
            }
            text(counts);
            table.text(measurementOutsideInterval(i) ? "true" : "false");
        }
        if (units.mixed() && table.isCsv()) table.text(units.warning());
        table.endRow();
    }
    out.finish();
}
}
