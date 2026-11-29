#include "spectral_container.h"
#include "export_table.h"

void spectral_container::exportRmsData() const
{
    validateEpochRange(1, 1);
    // -- otwieramy plik --
    ExportFile rmsValues(getFileNameForExportedRms());
    int columnw = 13;
    // -- piszemy nagłówek pliku --
    ExportTable table(rmsValues, exportSeparator());
    if (table.isCsv()) {
        table.columns({"MJD", "RMS_I", "RMS_V", "RMS_LHC", "RMS_RHC"});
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
        table.number(observation(i).mjd, columnw);
        table.number(observation(i).rms[StokesI], columnw);
        table.number(observation(i).rms[StokesV], columnw);
        table.number(observation(i).rms[Lhc], columnw);
        table.number(observation(i).rms[Rhc], columnw);
        table.endRow();
    }
    rmsValues.finish();
}

void spectral_container::exportTsysData() const
{
    validateEpochRange(1, 1);
    // -- otwieramy plik --
    ExportFile tsysValues(getFileNameForExportedTsys());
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
        table.number(observation(i).mjd, columnw);
        table.number(observation(i).systemTemperature, columnw, false);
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
