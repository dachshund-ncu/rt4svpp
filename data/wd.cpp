#include "spectral_container.h"
#include "export_table.h"
/*
W tym pliku są metody do zapisywania widma dynamicznego do pliku
 */

void spectral_container::saveDynamicSpectrumToFile(int min_epoch, int max_epoch, int min_channel, int max_channel, bool isotimeInclude)
{
    // otwieramy plik do zapistwania
    std::ofstream dynSpecFile;
    dynSpecFile.open(getDynSpecFileName(min_epoch, max_epoch).c_str());

    int columnw = 15;
    // nagłówek
    ExportTable table(dynSpecFile, exportSeparator());
    if (table.isCsv()) {
        table.text("nr");
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year", "channel", "V_lsr (km/s)"});
        table.fluxColumns();
        table.endRow();
    } else {
        dynSpecFile << "# ----------------------------------------------" << std::endl;
        dynSpecFile << "# File with data for dynamic spectrum from rt4sv++" << std::endl;
        dynSpecFile << "# Source: " << nameOfSource << std::endl;
        dynSpecFile << "# Time range (MJD): " << mjdTable[min_epoch-1] << " -> " << mjdTable[max_epoch-1] << std::endl;
        dynSpecFile << "# Time range (ISO): " << isotimeTable[min_epoch-1] << " -> " << isotimeTable[max_epoch-1] << std::endl;
        dynSpecFile << "# Channel range: " << min_channel << " -> " << max_channel << std::endl;
        dynSpecFile << "# V_lsr range: " << velocityTable[min_epoch-1][min_channel-1] << " -> " << velocityTable[min_epoch-1][max_channel-1] << " km/s" << std::endl;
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
                table.text(isotimeTable[i], columnw);
            table.number(mjdTable[i], rowWidth);
            table.number(decyrTable[i], rowWidth);
            table.number(channelTable[i][j], rowWidth);
            table.number(velocityTable[i][j], rowWidth);
            table.number(spectraTableI[i][j], rowWidth);
            table.number(spectraTableIERR[i], rowWidth);
            table.number(spectraTableV[i][j], rowWidth);
            table.number(spectraTableVERR[i], rowWidth);
            table.number(spectraTableLHC[i][j], rowWidth);
            table.number(spectraTableLHCERR[i], rowWidth);
            table.number(spectraTableRHC[i][j], rowWidth);
            table.number(spectraTableRHCERR[i], rowWidth);
            table.endRow();
        }

        if (!table.isCsv())
            table.endRow();
    }
}

std::string spectral_container::getDynSpecFileName(int min_epoch, int max_epoch)
{
    std::string wdFileName;
    wdFileName = saveDirectory + "/" + nameOfSource + "_dynamic_spectrum_epochs_" + std::to_string(min_epoch) + "_to_" + std::to_string(max_epoch) + exportExtension();
    return wdFileName;
}
