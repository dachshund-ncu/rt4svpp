#include "spectral_container.h"
#include "export_table.h"

void spectral_container::averageOverVelocity4Pols(int min_channel, int max_channel, bool isotimeInclude) const
{
    validateChannelRange(min_channel, max_channel);
    PolarizationSeries results;
    for (const auto& epoch : observations()) {
        for (std::size_t pol = 0; pol < polarizationCount; ++pol)
            results[pol].push_back(spectral_analysis::mean(epoch.flux[pol], min_channel, max_channel));
    }
    saveAveragingToFile(min_channel, max_channel, results, isotimeInclude);
}

void spectral_container::saveAveragingToFile(int min_channel, int max_channel, const PolarizationSeries& averagingResults, bool isotimeInclude) const
{
    // otwieramy plik do zapistwania
    ExportFile averVel(getAverOverVelFileName(min_channel, max_channel));

    int columnw = 14;
    // piszemy nagłówek pliku
    ExportTable table(averVel, exportSeparator());
    if (table.isCsv()) {
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year"});
        table.fluxColumns();
        table.endRow();
    } else {
        averVel << "# ----------------------------------------------" << std::endl;
        averVel << "# averaged over velocity from channel " << min_channel << " to " << max_channel << std::endl;
        averVel << "# velocity range: " << observation(0).velocityKmPerSecond[min_channel-1] << " to " << observation(0).velocityKmPerSecond[max_channel-1] << " km/s" << std::endl;
        averVel << "# central velocity: " << spectral_analysis::mean(observation(0).velocityKmPerSecond, min_channel, max_channel) << " km/s" << std::endl;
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
    for (std::size_t i = 0; i < averagingResults[0].size(); ++i)
    {
        if (isotimeInclude)
            table.text(observation(i).isoTime);
        table.number(observation(i).mjd, columnw + 1);
        table.number(observation(i).decimalYear, columnw - 1);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(averagingResults[pol][i], columnw - 1);
            table.number(observation(i).rms[pol], columnw - 1);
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
