#include "spectral_container.h"
#include "export_table.h"

void spectral_container::integrate4Pols(int min_channel, int max_channel, bool isotimeInclude, const std::string& path) const
{
    const auto results = getIntegrate(min_channel, max_channel);
    PolarizationSeries errors;
    for (const auto& epoch : observations()) {
        for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
            errors[pol].push_back(spectral_analysis::integrationNoise(
                epoch.velocityKmPerSecond, epoch.rms[pol], min_channel, max_channel));
        }
    }
    saveIntegrationToFile(min_channel, max_channel, results, errors, isotimeInclude, path);
}

spectral_container::PolarizationSeries spectral_container::getIntegrate(int min_channel, int max_channel) const
{
    validateChannelRange(min_channel, max_channel);
    validateCommonGrid(1,static_cast<int>(size()));
    PolarizationSeries results;
    for (const auto& epoch : observations()) {
        for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
            results[pol].push_back(spectral_analysis::integrate(
                epoch.velocityKmPerSecond, epoch.flux[pol], min_channel, max_channel));
        }
    }
    return results;
}

void spectral_container::saveIntegrationToFile(int min_channel, int max_channel, const PolarizationSeries& integrationResults,
                                               const PolarizationSeries& integrationErrors, bool isotimeInclude, const std::string& path) const
{
    // otwieramy plik do zapistwania
    ExportFile integ(path.empty() ? getIntegrationFileName(min_channel, max_channel) : path);

    int columnw = 14;
    // piszemy nagłówek pliku
    ExportTable table(integ, exportSeparator());
    const auto unit = intensityUnit();
    const bool mixed = mixedUnits();
    table.intensityComment(unit.empty() ? std::string{} : unit + " km/s");
    table.unitWarning(unitDiagnostic());
    if (mixed && !table.isCsv()) table.unitColumns(true);
    if (table.isCsv()) {
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year"});
        table.fluxColumns(mixed || unit.empty() ? std::string{} : unit + " km/s");
        if (mixed) table.unitColumns(true);
        table.endRow();
    } else {
        integ << "# ----------------------------------------------" << std::endl;
        integ << "# integrated from channel " << min_channel << " to " << max_channel << std::endl;
        integ << "# velocity range: " << observation(0).velocityKmPerSecond[min_channel-1] << " to " << observation(0).velocityKmPerSecond[max_channel-1] << " km/s" << std::endl;
        integ << "# columns:" << std::endl;
        integ << "# " << std::left;
        if(isotimeInclude)
            integ << std::setw(columnw+14) << "time_in_isoformat ";

        integ << std::setw(columnw) << "MJD  " << std::setw(columnw+3) << "year ";
        integ << std::setw(columnw) << "I " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "V " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        integ << "# ----------------------------------------------" << std::endl;
    }

    integ << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = 0; i < integrationResults[0].size(); ++i)
    {
        if (isotimeInclude)
            table.text(observation(i).isoTime);
        table.number(observation(i).mjd, columnw + 1);
        table.number(observation(i).decimalYear, columnw - 1);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(integrationResults[pol][i], columnw - 1);
            table.number(integrationErrors[pol][i], columnw - 1);
        }
        if (mixed) table.rowUnits(observation(i).displayUnits(), true);
        table.endRow();
    }
    integ.finish();
}

std::string spectral_container::getIntegrationFileName(int min_channel, int max_channel) const
{
    std::string integration_file_name = exportPath("_integrated_from_" + std::to_string(min_channel) + "_to_" + std::to_string(max_channel) + exportExtension());
    return integration_file_name;
}
