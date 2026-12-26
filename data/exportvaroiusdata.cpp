#include "spectral_container.h"
#include "export_table.h"

#include <cmath>

void spectral_container::exportRmsData(const std::string& path) const
{
    validateEpochRange(1, 1);
    // -- otwieramy plik --
    ExportFile rmsValues(path.empty() ? getFileNameForExportedRms() : path);
    int columnw = 13;
    // -- piszemy nagłówek pliku --
    ExportTable table(rmsValues, exportSeparator());
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const auto unit = intensityUnit();
    const bool mixed = mixedUnits();
    table.intensityComment(unit);
    table.unitWarning(unitDiagnostic());
    if (mixed && !table.isCsv()) table.unitColumns(false);
    if (table.isCsv()) {
        table.text("MJD");
        for (const auto* column : {"RMS_I", "RMS_V", "RMS_LHC", "RMS_RHC"})
            table.text(mixed || unit.empty() ? column : std::string(column) + " (" + unit + ")");
        if (mixed) table.unitColumns(false);
        table.endRow();
    } else {
        rmsValues << "# ----------------------------------------------" << std::endl;
        rmsValues << "Rms values from source " << sourceName() << std::endl;
        rmsValues << "# columns:" << std::endl;
        rmsValues << "# " << std::left << std::setw(columnw) << "MJD " << std::setw(columnw) << "RMS I ";
        rmsValues << std::setw(columnw) << "RMS V ";
        rmsValues << std::setw(columnw) << "RMS LHC ";
        rmsValues << std::setw(columnw) << "RMS RHC " << std::endl;
        rmsValues << "# ----------------------------------------------" << std::endl;
    }

    rmsValues << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = 0; i < size(); ++i)
    {
        table.timeCoordinate(observation(i).mjd, columnw);
        table.number(observation(i).rms[StokesI], columnw);
        table.number(observation(i).rms[StokesV], columnw);
        table.number(observation(i).rms[Lhc], columnw);
        table.number(observation(i).rms[Rhc], columnw);
        if (mixed) table.rowUnits(observation(i).displayUnits(), false);
        table.endRow();
    }
    rmsValues.finish();
}

void spectral_container::exportTsysData(const std::string& path) const
{
    validateEpochRange(1, 1);
    // -- otwieramy plik --
    ExportFile tsysValues(path.empty() ? getFileNameForExportedTsys() : path);
    int columnw = 13;
    // -- piszemy nagłówek pliku --
    ExportTable table(tsysValues, exportSeparator());
    if (table.isCsv()) {
        table.columns({"MJD", "Tsys"});
        table.endRow();
    } else {
        tsysValues << "# ----------------------------------------------" << std::endl;
        tsysValues << "Rms values from source " << sourceName() << std::endl;
        tsysValues << "# columns:" << std::endl;
        tsysValues << "# " << std::left << std::setw(columnw) << "MJD " << std::setw(columnw) << "Tsys " << std::endl;
        tsysValues << "# ----------------------------------------------" << std::endl;
    }

    tsysValues << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = 0; i < size(); ++i)
    {
        table.timeCoordinate(observation(i).mjd, columnw);
        const double temperature = observation(i).systemTemperature;
        if (std::isfinite(temperature)) table.number(temperature, columnw, false);
        else if (table.isCsv()) table.text({});
        else tsysValues << std::setw(columnw) << "NA";
        table.endRow();
    }
    tsysValues.finish();
}

std::string spectral_container::getFileNameForExportedRms() const
{
    std::string fileName = exportPath(std::string("_rms_vs_time") + exportExtension());
    return fileName;
}

std::string spectral_container::getFileNameForExportedTsys() const
{
    std::string fileName = exportPath(std::string("_tsys_vs_time") + exportExtension());
    return fileName;
}
