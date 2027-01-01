#include "spectral_container.h"
#include "export_table.h"
#include "velocity_grid.h"
#include <limits>
#include <sstream>
#include <cmath>

namespace {
constexpr double missing = std::numeric_limits<double>::quiet_NaN();
spectral_container::VelocityAverageEpoch nativeRow(const Observation& epoch, std::size_t ordinal, int first, int last)
{
    spectral_container::VelocityAverageEpoch row{epoch.mjd, epoch.decimalYear, epoch.isoTime, {}, epoch.rms, epoch.absolutePath, ordinal, {}, std::array<std::string,4>{epoch.unit(StokesI),epoch.unit(StokesV),epoch.unit(Lhc),epoch.unit(Rhc)}};
    if (!first) {
        row.flux.fill(missing);
        row.native.minimum = row.native.maximum = row.native.mean = missing;
        return row;
    }
    const auto& axis = epoch.velocityKmPerSecond;
    row.native = {first,last,last-first+1,std::min(axis[first-1],axis[last-1]),std::max(axis[first-1],axis[last-1]),
                  spectral_analysis::mean(axis.values(),first,last)};
    for (std::size_t pol=0;pol<polarizationCount;++pol) {
        row.flux[pol] = spectral_analysis::mean(epoch.flux[pol],first,last);
    }
    return row;
}

bool legacyCompatibleSelection(const spectral_container::VelocityAverage& result)
{
    return result.first > 0 && result.last >= result.first &&
        std::all_of(result.epochs.begin(), result.epochs.end(), [&](const auto& row) {
            return row.native.first == result.first && row.native.last == result.last &&
                row.native.minimum == std::min(result.lowerVelocity, result.upperVelocity) &&
                row.native.maximum == std::max(result.lowerVelocity, result.upperVelocity);
        });
}
}

spectral_container::VelocityAverage spectral_container::averageOverVelocity(int first, int last) const
{
    validateChannelRange(first, last);
    const auto& velocity = observation(0).velocityKmPerSecond;
    VelocityAverage result{first, last, velocity[first - 1], velocity[last - 1],
                          spectral_analysis::mean(velocity.values(), first, last), intensityUnit(), {}, VelocityAverage::Mode::LegacyChannels, {}, 0,
                          noiseEstimator(), rmsWindows()};
    result.epochs.reserve(size());
    for (const auto& epoch : observations()) {
        result.epochs.push_back(nativeRow(epoch, result.epochs.size()+1, first, last));
    }
    result.referencePath = observation(0).absolutePath;
    result.referenceEpoch = 1;
    return result;
}

spectral_container::VelocityAverage spectral_container::lightCurveAtVelocity(double velocity, int referenceEpoch, int referenceChannel, std::optional<EpochRange> requested) const
{
    const auto range = epochsFor(requested);
    if (!std::isfinite(velocity)) throw std::invalid_argument("Invalid requested velocity");
    VelocityAverage result{referenceChannel,referenceChannel,velocity,velocity,velocity,unitDiagnostic(range.first,range.last).label(),{},VelocityAverage::Mode::LegacyChannels,{},0,
                          noiseEstimator(), rmsWindows()};
    result.mode=VelocityAverage::Mode::NearestVelocity;
    if (referenceEpoch) {
        validateEpochRange(referenceEpoch,referenceEpoch);
        if(referenceChannel>0) {
            const auto& axis=observation(referenceEpoch-1).velocityKmPerSecond;
            spectral_analysis::validateChannels(referenceChannel,referenceChannel,axis.size());
            if(axis[referenceChannel-1]!=velocity) throw std::invalid_argument("Reference channel does not match requested velocity.");
        }
        result.referenceEpoch=referenceEpoch;
        result.referencePath=observation(referenceEpoch-1).absolutePath;
    }
    result.epochs.reserve(range.last-range.first+1);
    for (int i=range.first-1; i<range.last; ++i) {
        const auto& epoch = observation(i);
        const int channel=VelocityGrid(epoch.velocityKmPerSecond).nearest(velocity)+1;
        result.epochs.push_back(nativeRow(epoch,i+1,channel,channel));
    }
    return result;
}

spectral_container::VelocityAverage spectral_container::averageVelocityInterval(double lower,double upper,int ref,int first,int last, std::optional<EpochRange> requested) const
{
    const auto range = epochsFor(requested);
    if (!std::isfinite(lower) || !std::isfinite(upper) || lower>upper)
        throw std::invalid_argument("Invalid velocity interval (km/s)");
    VelocityAverage result{first,last,lower,upper,lower+(upper-lower)/2,unitDiagnostic(range.first,range.last).label(),{},VelocityAverage::Mode::LegacyChannels,{},0,
                          noiseEstimator(), rmsWindows()};
    result.mode=VelocityAverage::Mode::VelocityInterval;
    if (ref) {
        validateEpochRange(ref,ref);
        result.referenceEpoch=ref;
        result.referencePath=observation(ref-1).absolutePath;
    }
    if(ref && first>0) {
        const auto& axis=observation(ref-1).velocityKmPerSecond;
        spectral_analysis::validateChannels(first,last,axis.size());
        if (std::min(axis[first-1],axis[last-1])!=lower || std::max(axis[first-1],axis[last-1])!=upper)
            throw std::invalid_argument("Reference channel centers do not match requested interval.");
        result.centralVelocity=spectral_analysis::mean(axis.values(),first,last);
    }
    result.epochs.reserve(range.last-range.first+1);
    for (int i=range.first-1; i<range.last; ++i) {
        const auto& epoch = observation(i);
        const auto [a,b]=VelocityGrid(epoch.velocityKmPerSecond).centers(lower,upper);
        result.epochs.push_back(nativeRow(epoch,i+1,a,b));
    }
    return result;
}

spectral_container::VelocityAverage spectral_container::averageReferenceChannels(int epoch,int first,int last) const
{
    validateEpochRange(epoch,epoch);
    const auto& axis=observation(epoch-1).velocityKmPerSecond;
    spectral_analysis::validateChannels(first,last,axis.size());
    return averageVelocityInterval(std::min(axis[first-1],axis[last-1]),std::max(axis[first-1],axis[last-1]),epoch,first,last);
}

std::string spectral_container::epochPath(const std::string& path, EpochRange range) const
{
    if (range.first==1 && range.last==int(size())) return path;
    const auto file = std::filesystem::u8path(path);
    const auto suffix = "_epochs_" + std::to_string(range.first) + "_to_" + std::to_string(range.last);
    return (file.parent_path()/std::filesystem::u8path(file.stem().u8string()+suffix+file.extension().u8string())).u8string();
}

std::string spectral_container::getVelocityAverageFileName(const VelocityAverage& result) const
{
    const auto range = result.epochs.empty() ? EpochRange{1,int(size())} :
        EpochRange{int(result.epochs.front().observationNumber),int(result.epochs.back().observationNumber)};
    if (result.mode == VelocityAverage::Mode::LegacyChannels || legacyCompatibleSelection(result))
        return epochPath(getAverOverVelFileName(result.first,result.last),range);
    std::ostringstream suffix;
    suffix.imbue(std::locale::classic());
    suffix << std::setprecision(10) << (result.mode==VelocityAverage::Mode::NearestVelocity ? "_lc_at_velocity_" : "_averaged_velocity_")
           << result.lowerVelocity;
    if(result.mode==VelocityAverage::Mode::VelocityInterval) suffix << "_to_" << result.upperVelocity;
    suffix << "_km_s" << exportExtension();
    return epochPath(exportPath(suffix.str()),range);
}

void spectral_container::averageOverVelocity4Pols(int first, int last, bool includeIsoTime, const std::string& path) const
{
    exportVelocityAverage(averageOverVelocity(first, last), includeIsoTime, path);
}

void spectral_container::exportVelocityAverage(const VelocityAverage& result, bool isotimeInclude,
                                               const std::string& path) const
{
    const bool provenance = includeVelocityInfo_ && exportFormat_ != ExportFormat::Legacy;
    const char* mode = result.mode == VelocityAverage::Mode::LegacyChannels ? "legacy_channels" :
        result.mode == VelocityAverage::Mode::NearestVelocity ? "nearest_velocity" : "velocity_interval";
    const auto min_channel = result.first;
    const auto max_channel = result.last;
    const bool sameNativeSelection = legacyCompatibleSelection(result);
    ExportFile averVel(path.empty() ? getVelocityAverageFileName(result) : path);

    int columnw = 14;
    // piszemy nagłówek pliku
    ExportTable table(averVel, exportSeparator());
    const bool subset = !result.epochs.empty() && result.epochs.size()!=size();
    table.axisProvenance(observations(), subset ? result.epochs.front().observationNumber-1 : 0,
                          subset ? result.epochs.back().observationNumber : size());
    if (subset && !table.isCsv())
        averVel << "# observations " << result.epochs.front().observationNumber << " to "
                << result.epochs.back().observationNumber << " inclusive\n";
    table.noiseProvenance(result.noiseEstimator, result.noiseWindows);
    const bool mixed = result.unitDiagnostic().mixed();
    table.intensityComment(result.intensityUnit);
    table.unitWarning(result.unitDiagnostic());
    if (mixed && !table.isCsv()) table.unitColumns();
    if (table.isCsv()) {
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year"});
        table.fluxColumns(mixed ? "" : result.intensityUnit);
        if (provenance)
            table.columns({"observation_number","observation_path","selection_mode","reference_epoch","reference_path","reference_first_channel","reference_last_channel","reference_or_requested_min (km/s)","reference_or_requested_max (km/s)",
                           "native_first_channel","native_last_channel","native_channel_count","sampled_min (km/s)",
                           "sampled_max (km/s)","sampled_mean (km/s)"});
        if (subset && !provenance) table.text("observation_number");
        if (mixed) table.unitColumns();
        table.endRow();
    } else {
        averVel << "# ----------------------------------------------" << std::endl;
        if (result.mode == VelocityAverage::Mode::LegacyChannels || (!provenance && sameNativeSelection))
            averVel << "# averaged over velocity from channel " << min_channel << " to " << max_channel << std::endl;
        else
            averVel << "# " << (result.mode == VelocityAverage::Mode::NearestVelocity ? "nearest native sample at requested velocity" : "arithmetic mean of native centers in requested velocity interval") << std::endl;
        averVel << (provenance && result.mode==VelocityAverage::Mode::LegacyChannels && !sameNativeSelection ? "# first epoch reference velocity range: " : "# velocity range: ") << result.lowerVelocity << " to " << result.upperVelocity << " km/s" << std::endl;
        averVel << (provenance && result.mode==VelocityAverage::Mode::LegacyChannels && !sameNativeSelection ? "# first epoch reference central velocity: " : "# central velocity: ") << result.centralVelocity << " km/s" << std::endl;
        averVel << "# columns:" << std::endl;
        averVel << "# " << std::left;
        if(isotimeInclude)
            averVel << std::setw(columnw+14) << "time_in_isoformat ";

        averVel << std::setw(columnw) << "MJD  " << std::setw(columnw+3) << "year ";
        averVel << std::setw(columnw) << "I " << std::setw(columnw) << "+/- ";
        averVel << std::setw(columnw) << "V " << std::setw(columnw) << "+/- ";
        averVel << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        averVel << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- ";
        if (provenance) averVel << " observation_number observation_path selection_mode reference_epoch reference_path reference_first_channel reference_last_channel reference_or_requested_min(km/s) reference_or_requested_max(km/s) native_first_channel native_last_channel native_channel_count sampled_min(km/s) sampled_max(km/s) sampled_mean(km/s)";
        averVel << std::endl;
        averVel << "# ----------------------------------------------" << std::endl;
    }

    averVel << std::right << std::fixed << std::setprecision(7);
    for (const auto& epoch : result.epochs)
    {
        if (isotimeInclude)
            table.text(epoch.isoTime);
        table.timeCoordinate(epoch.mjd, columnw + 1);
        table.timeCoordinate(epoch.decimalYear, columnw - 1);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(epoch.flux[pol], columnw - 1);
            table.number(epoch.rms[pol], columnw - 1);
        }
        if (provenance) {
            table.number(epoch.observationNumber,8);
            // Quote fixed-width paths as well, preserving spaces in identities.
            if (table.isCsv()) table.text(epoch.observationPath);
            else averVel << std::quoted(epoch.observationPath) << ' ';
            table.text(mode);
            table.number(result.referenceEpoch, 8);
            if (table.isCsv()) table.text(result.referencePath);
            else averVel << std::quoted(result.referencePath) << ' ';
            table.number(result.first,8);
            table.number(result.last,8);
            averVel << std::defaultfloat << std::setprecision(std::numeric_limits<double>::max_digits10);
            table.number(std::min(result.lowerVelocity,result.upperVelocity), columnw);
            table.number(std::max(result.lowerVelocity,result.upperVelocity), columnw);
            table.number(epoch.native.first, 8);
            table.number(epoch.native.last, 8);
            table.number(epoch.native.count, 8);
            table.number(epoch.native.minimum,columnw);
            table.number(epoch.native.maximum,columnw);
            table.number(epoch.native.mean,columnw);
            averVel << std::fixed << std::setprecision(7);
        }
        if (subset && !provenance && table.isCsv()) table.number(epoch.observationNumber,8);
        if (mixed) table.rowUnits(epoch.displayUnits(result.intensityUnit));
        table.endRow();
    }
    averVel.finish();
}

std::string spectral_container::getAverOverVelFileName(int min_channel, int max_channel) const
{
    std::string averFileName;
    if (min_channel != max_channel)
        averFileName = exportPath("_averaged_over_velocity_from_" + std::to_string(min_channel) + "_to_" + std::to_string(max_channel) + exportExtension());
    else
        averFileName = exportPath("_lc_over_channel_" + std::to_string(min_channel) + exportExtension());

    return averFileName;
}
