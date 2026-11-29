#include "spectral_container.h"
#include "export_table.h"

void spectral_container::exportRmsData()
{
    // -- otwieramy plik --
    std::ofstream rmsValues;
    rmsValues.open( (getFileNameForExportedRms()).c_str() );
    int columnw = 13;
    // -- piszemy nagłówek pliku --
    ExportTable table(rmsValues, exportSeparator());
    if (table.isCsv()) {
        table.columns({"MJD", "RMS_I", "RMS_V", "RMS_LHC", "RMS_RHC"});
        table.endRow();
    } else {
        rmsValues << "# ----------------------------------------------" << std::endl;
        rmsValues << "Rms values from source " << nameOfSource << std::endl;
        rmsValues << "# columns:" << std::endl;
        rmsValues << "# " << std::left << std::setw(columnw) << "MJD " << std::setw(columnw) << "RMS I ";
        rmsValues << std::setw(columnw) << "RMS V ";
        rmsValues << std::setw(columnw) << "RMS LHC ";
        rmsValues << std::setw(columnw) << "RMS RHC " << std::endl;
        rmsValues << "# ----------------------------------------------" << std::endl;
    }

    rmsValues << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = 0; i < mjdTable.size(); ++i)
    {
        table.number(mjdTable[i], columnw);
        table.number(spectraTableIERR[i], columnw);
        table.number(spectraTableVERR[i], columnw);
        table.number(spectraTableLHCERR[i], columnw);
        table.number(spectraTableRHCERR[i], columnw);
        table.endRow();
    }
}

void spectral_container::exportTsysData()
{
    // -- otwieramy plik --
    std::ofstream tsysValues;
    tsysValues.open( (getFileNameForExportedTsys()).c_str() );
    int columnw = 13;
    // -- piszemy nagłówek pliku --
    ExportTable table(tsysValues, exportSeparator());
    if (table.isCsv()) {
        table.columns({"MJD", "Tsys"});
        table.endRow();
    } else {
        tsysValues << "# ----------------------------------------------" << std::endl;
        tsysValues << "Rms values from source " << nameOfSource << std::endl;
        tsysValues << "# columns:" << std::endl;
        tsysValues << "# " << std::left << std::setw(columnw) << "MJD " << std::setw(columnw) << "Tsys " << std::endl;
        tsysValues << "# ----------------------------------------------" << std::endl;
    }

    tsysValues << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = 0; i < mjdTable.size(); ++i)
    {
        table.number(mjdTable[i], columnw);
        table.number(tsysTable[i], columnw, false);
        table.endRow();
    }
}

std::string spectral_container::getFileNameForExportedRms()
{
    std::string fileName = saveDirectory + "/" + nameOfSource + "_rms_vs_time" + exportExtension();
    return fileName;
}

std::string spectral_container::getFileNameForExportedTsys()
{
    std::string fileName = saveDirectory + "/" + nameOfSource + "_tsys_vs_time" + exportExtension();
    return fileName;
}
