#include "spectral_container.h"
#include "export_table.h"

spectral_container::VelocityAverage spectral_container::averageOverVelocity(int first, int last) const
{
    validateChannelRange(first, last);
    const auto& velocity = observation(0).velocityKmPerSecond;
    VelocityAverage result{first, last, velocity[first - 1], velocity[last - 1],
                          spectral_analysis::mean(velocity.values(), first, last), intensityUnit(), {}};
    result.epochs.reserve(size());
    for (const auto& epoch : observations()) {
        VelocityAverageEpoch row{epoch.mjd, epoch.decimalYear, epoch.isoTime, {}, epoch.rms};
        for (std::size_t pol = 0; pol < polarizationCount; ++pol)
            row.flux[pol] = spectral_analysis::mean(epoch.flux[pol], first, last);
        result.epochs.push_back(std::move(row));
    }
    return result;
}

void spectral_container::averageOverVelocity4Pols(int first, int last, bool includeIsoTime, const std::string& path) const
{
    exportVelocityAverage(averageOverVelocity(first, last), includeIsoTime, path);
}

void spectral_container::exportVelocityAverage(const VelocityAverage& result, bool isotimeInclude,
                                               const std::string& path) const
{
    const auto min_channel = result.first;
    const auto max_channel = result.last;
    ExportFile averVel(path.empty() ? getAverOverVelFileName(min_channel, max_channel) : path);

    int columnw = 14;
    // piszemy nagłówek pliku
    ExportTable table(averVel, exportSeparator());
    table.intensityComment(result.intensityUnit);
    if (table.isCsv()) {
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year"});
        table.fluxColumns(result.intensityUnit);
        table.endRow();
    } else {
        averVel << "# ----------------------------------------------" << std::endl;
        averVel << "# averaged over velocity from channel " << min_channel << " to " << max_channel << std::endl;
        averVel << "# velocity range: " << result.lowerVelocity << " to " << result.upperVelocity << " km/s" << std::endl;
        averVel << "# central velocity: " << result.centralVelocity << " km/s" << std::endl;
        averVel << "# columns:" << std::endl;
        averVel << "# " << std::left;
        if(isotimeInclude)
            averVel << std::setw(columnw+14) << "time_in_isoformat ";

        averVel << std::setw(columnw) << "MJD  " << std::setw(columnw+3) << "year ";
        averVel << std::setw(columnw) << "I " << std::setw(columnw) << "+/- ";
        averVel << std::setw(columnw) << "V " << std::setw(columnw) << "+/- ";
        averVel << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        averVel << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        averVel << "# ----------------------------------------------" << std::endl;
    }

    averVel << std::right << std::fixed << std::setprecision(7);
    for (const auto& epoch : result.epochs)
    {
        if (isotimeInclude)
            table.text(epoch.isoTime);
        table.number(epoch.mjd, columnw + 1);
        table.number(epoch.decimalYear, columnw - 1);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(epoch.flux[pol], columnw - 1);
            table.number(epoch.rms[pol], columnw - 1);
        }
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
