#include "spectral_container.h"
#include "export_table.h"

void spectral_container::saveSpectrum(int epoch, const std::string& path) const
{
    validateEpochRange(epoch, epoch);
    ExportFile asciiSpec(path.empty() ? getFileNameForAsciiSave(epoch) : path);

    int columnw = 13;
    // piszemy nagłówek pliku
    ExportTable table(asciiSpec, exportSeparator());
    table.axisProvenance(observations(), epoch - 1, epoch);
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const auto unit = observation(epoch-1).unitSummary();
    const bool mixed = observation(epoch-1).unitDiagnostic().mixed();
    table.intensityComment(unit);
    table.unitWarning(observation(epoch-1).unitDiagnostic());
    if (mixed && !table.isCsv()) table.unitColumns(false);
    if (table.isCsv()) {
        table.columns({"channel", "V_lsr (km/s)"});
        table.fluxColumns(mixed ? "" : unit);
        if (mixed) table.unitColumns(false);
        table.endRow();
    } else {
        asciiSpec << "# ----------------------------------------------" << std::endl;
        asciiSpec << "# ascii file, spectrum from epoch no. " << epoch << std::endl;
        asciiSpec << "# time (MJD): " << observation(epoch-1).mjd << std::endl;
        asciiSpec << "# time (ISO): " << observation(epoch-1).isoTime << std::endl;
        asciiSpec << "# columns:" << std::endl;
        asciiSpec << "# " << std::left << std::setw(columnw) << "channel "<< std::setw(columnw) << "V_lsr (km/s)  ";
        asciiSpec << std::setw(columnw) << "I "<< std::setw(columnw) << "+/- "<< std::setw(columnw) << "V ";
        asciiSpec << std::setw(columnw) << "+/- " << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        asciiSpec << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        asciiSpec << "# ----------------------------------------------" << std::endl;
    }

    asciiSpec << std::right << std::fixed << std::setprecision(7);
    const int epochIndex = epoch - 1;
    for (std::size_t i = 0; i < observation(epochIndex).flux[StokesI].size(); ++i)
    {
        table.number(observation(epochIndex).channels[i], 12);
        table.number(observation(epochIndex).velocityKmPerSecond[i], 12);
        table.number(observation(epochIndex).flux[StokesI][i], 12);
        table.number(observation(epochIndex).rms[StokesI], 12);
        table.number(observation(epochIndex).flux[StokesV][i], 12);
        table.number(observation(epochIndex).rms[StokesV], 12);
        table.number(observation(epochIndex).flux[Lhc][i], 12);
        table.number(observation(epochIndex).rms[Lhc], 12);
        table.number(observation(epochIndex).flux[Rhc][i], 12);
        table.number(observation(epochIndex).rms[Rhc], 12);
        if (mixed) table.rowUnits(observation(epoch-1).displayUnits(), false);
        table.endRow();
    }
    asciiSpec.finish();
}

void spectral_container::saveAllSpectra() const
{
    validateEpochRange(1, 1);
    // wykonujemy prostą pętlę po wszystkich epokach
    for(int i = 0; i < (int) size(); i++)
    {
        saveSpectrum(i+1); // epoka jest +1 bo tam przyjmujemy w argumencie numer epoki, numerowaney od 1
    }
}

std::string spectral_container::getFileNameForAsciiSave(int epoch) const
{
    validateEpochRange(epoch, epoch);
    auto path = std::filesystem::u8path(observation(epoch - 1).absolutePath);
    if (path.empty())
        return exportPath("_epoch_" + std::to_string(epoch) + "_ascii" + exportExtension(".DAT"));
    path.replace_extension();
    return path.u8string() + "_ascii" + exportExtension(".DAT");
}
