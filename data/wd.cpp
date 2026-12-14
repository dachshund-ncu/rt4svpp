#include "spectral_container.h"
#include "export_table.h"

void spectral_container::saveDynamicSpectrumToFile(int min_epoch, int max_epoch, int min_channel, int max_channel, bool isotimeInclude, const std::string& path) const
{
    validateEpochRange(min_epoch, max_epoch);
    for (int epoch = min_epoch - 1; epoch < max_epoch; ++epoch)
        spectral_analysis::validateChannels(min_channel, max_channel, observation(epoch).channels.size());

    const auto& reference = observation(min_epoch-1).velocityKmPerSecond;
    for (int epoch = min_epoch; epoch < max_epoch; ++epoch)
        if (observation(epoch).velocityKmPerSecond != reference)
            throw std::invalid_argument("Legacy rectangular dynamic spectrum export requires identical native velocity grids. Export individual native spectra instead.");

    const auto diagnostic = unitDiagnostic(min_epoch,max_epoch);

    // otwieramy plik do zapistwania
    ExportFile dynSpecFile(path.empty() ? getDynSpecFileName(min_epoch, max_epoch) : path);

    int columnw = 15;
    // nagłówek
    ExportTable table(dynSpecFile, exportSeparator());
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const auto unit = diagnostic.label();
    const bool mixed = diagnostic.mixed();
    table.intensityComment(unit);
    table.unitWarning(diagnostic);
    if (mixed && !table.isCsv()) table.unitColumns(false);
    if (table.isCsv()) {
        table.text("nr");
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year", "channel", "V_lsr (km/s)"});
        table.fluxColumns(mixed ? "" : unit);
        if (mixed) table.unitColumns(false);
        table.endRow();
    } else {
        dynSpecFile << "# ----------------------------------------------" << std::endl;
        dynSpecFile << "# File with data for dynamic spectrum from rt4sv++" << std::endl;
        dynSpecFile << "# Source: " << sourceName() << std::endl;
        dynSpecFile << "# Time range (MJD): " << observation(min_epoch-1).mjd << " -> " << observation(max_epoch-1).mjd << std::endl;
        dynSpecFile << "# Time range (ISO): " << observation(min_epoch-1).isoTime << " -> " << observation(max_epoch-1).isoTime << std::endl;
        dynSpecFile << "# Channel range: " << min_channel << " -> " << max_channel << std::endl;
        dynSpecFile << "# V_lsr range: " << observation(min_epoch-1).velocityKmPerSecond[min_channel-1] << " -> " << observation(min_epoch-1).velocityKmPerSecond[max_channel-1] << " km/s" << std::endl;
        dynSpecFile << "# columns:" << std::endl;
        dynSpecFile << "# " << std::left << std::setw(4) << "nr ";
        if(isotimeInclude)
            dynSpecFile << std::setw(columnw) << " time_in_isoformat        ";

        dynSpecFile << std::setw(columnw) << " MJD " << std::setw(columnw) << "year ";
        dynSpecFile << std::setw(columnw) << "channel " << std::setw(columnw) << "V_lsr ";
        dynSpecFile << std::setw(columnw) << "I " << std::setw(columnw) << "+/- ";
        dynSpecFile << std::setw(columnw) << "V " << std::setw(columnw) << "+/- ";
        dynSpecFile << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        dynSpecFile << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        dynSpecFile << "# ----------------------------------------------" << std::endl;
    }

    dynSpecFile << std::right << std::fixed << std::setprecision(7);
    for (int i = min_epoch - 1; i < max_epoch; ++i)
    {
        const int rowWidth = columnw - 2;
        for (int j = min_channel - 1; j < max_channel; ++j)
        {
            table.number(i - min_epoch + 2, 5);
            if (isotimeInclude)
                table.text(observation(i).isoTime, columnw);
            table.number(observation(i).mjd, rowWidth);
            table.number(observation(i).decimalYear, rowWidth);
            table.number(observation(i).channels[j], rowWidth);
            table.number(observation(i).velocityKmPerSecond[j], rowWidth);
            table.number(observation(i).flux[StokesI][j], rowWidth);
            table.number(observation(i).rms[StokesI], rowWidth);
            table.number(observation(i).flux[StokesV][j], rowWidth);
            table.number(observation(i).rms[StokesV], rowWidth);
            table.number(observation(i).flux[Lhc][j], rowWidth);
            table.number(observation(i).rms[Lhc], rowWidth);
            table.number(observation(i).flux[Rhc][j], rowWidth);
            table.number(observation(i).rms[Rhc], rowWidth);
            if (mixed) table.rowUnits(observation(i).displayUnits());
            table.endRow();
        }

        if (!table.isCsv())
            table.endRow();
    }
    dynSpecFile.finish();
}

std::string spectral_container::getDynSpecFileName(int min_epoch, int max_epoch) const
{
    std::string wdFileName;
    wdFileName = exportPath("_dynamic_spectrum_epochs_" + std::to_string(min_epoch) + "_to_" + std::to_string(max_epoch) + exportExtension());
    return wdFileName;
}
