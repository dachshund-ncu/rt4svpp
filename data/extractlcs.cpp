#include "spectral_container.h"
#include "export_table.h"

void spectral_container::extractLCS4Pol(int min_channel, int max_channel, bool isotimeInclude, const std::string& path) const
{
    validateChannelRange(min_channel, max_channel);
    validateCommonGrid(1,static_cast<int>(size()));
    PolarizationSeries results;
    std::vector<double> velocities;
    velocities.reserve(size());
    for (const auto& epoch : observations()) {
        if(spectral_analysis::hasMissingSamples(epoch))
            throw std::invalid_argument("Peak extraction requires complete samples.");
        const auto peak = spectral_analysis::peakMean(epoch, min_channel, max_channel);
        velocities.push_back(peak.velocity);
        for (std::size_t pol = 0; pol < polarizationCount; ++pol)
            results[pol].push_back(peak.flux[pol]);
    }
    saveExtractingToFile(min_channel, max_channel, results, velocities, isotimeInclude, path);
}

void spectral_container::saveExtractingToFile(int min_channel, int max_channel, const PolarizationSeries& extractingResults,
                                             const std::vector<double>& extractingVels, bool isotimeInclude, const std::string& path) const
{
    // otwieramy plik do zapistwania
    ExportFile extractVel(path.empty() ? getExtractedFileName(min_channel, max_channel) : path);

    int columnw = 14;
    // piszemy nagłówek pliku
    ExportTable table(extractVel, exportSeparator());
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const auto unit = intensityUnit();
    const bool mixed = mixedUnits();
    table.intensityComment(unit);
    table.unitWarning(unitDiagnostic());
    if (mixed && !table.isCsv()) table.unitColumns(false);
    if (table.isCsv()) {
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year", "V_central (km/s)"});
        table.fluxColumns(mixed ? "" : unit);
        if (mixed) table.unitColumns(false);
        table.endRow();
    } else {
        extractVel << "# ----------------------------------------------" << std::endl;
        extractVel << "# velocity-extracted light curve from channel " << min_channel << " to " << max_channel << std::endl;
        extractVel << "# velocity range of extraction: " << observation(0).velocityKmPerSecond[min_channel-1] << " to " << observation(0).velocityKmPerSecond[max_channel-1] << " km/s" << std::endl;
        extractVel << "# light curve created by averaging three brightest channels in requested channel range" << std::endl;
        extractVel << "# columns:" << std::endl;
        extractVel << "# " << std::left;
        if(isotimeInclude)
            extractVel << std::setw(columnw+14) << "time_in_isoformat ";
        extractVel << std::setw(columnw) << "MJD  " << std::setw(columnw+3) << "year ";
        extractVel << std::setw(columnw) << "V_central ";
        extractVel << std::setw(columnw) << "I " << std::setw(columnw) << "+/- ";
        extractVel << std::setw(columnw) << "V " << std::setw(columnw) << "+/- ";
        extractVel << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        extractVel << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        extractVel << "# ----------------------------------------------" << std::endl;
    }

    extractVel << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = 0; i < extractingResults[0].size(); ++i)
    {
        if (isotimeInclude)
            table.text(observation(i).isoTime);
        table.timeCoordinate(observation(i).mjd, columnw + 1);
        table.timeCoordinate(observation(i).decimalYear, columnw - 1);
        table.number(extractingVels[i], columnw);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(extractingResults[pol][i], columnw - 1);
            table.number(observation(i).rms[pol], columnw - 1);
        }
        if (mixed) table.rowUnits(observation(i).displayUnits(), false);
        table.endRow();
    }
    extractVel.finish();
}

std::string spectral_container::getExtractedFileName(int min_channel, int max_channel) const
{
    std::string extractFileName;
    extractFileName = exportPath("_extracted_over_velocity_from_" + std::to_string(min_channel) + "_to_" + std::to_string(max_channel) + exportExtension());
    return extractFileName;
}
