#include "spectral_container.h"
#include "export_table.h"

void spectral_container::saveSpectrum(int epoch)
{
    // otwieramy plik do zapisywania
    std::ofstream asciiSpec;
    asciiSpec.open( (getFileNameForAsciiSave(epoch)).c_str() );

    int columnw = 13;
    // piszemy nagłówek pliku
    ExportTable table(asciiSpec, exportSeparator());
    if (table.isCsv()) {
        table.columns({"channel", "V_lsr (km/s)"});
        table.fluxColumns();
        table.endRow();
    } else {
        asciiSpec << "# ----------------------------------------------" << std::endl;
        asciiSpec << "# ascii file, spectrum from epoch no. " << epoch << std::endl;
        asciiSpec << "# time (MJD): " << mjdTable[epoch-1] << std::endl;
        asciiSpec << "# time (ISO): " << isotimeTable[epoch-1] << std::endl;
        asciiSpec << "# columns:" << std::endl;
        asciiSpec << "# " << std::left << std::setw(columnw) << "channel "<< std::setw(columnw) << "V_lsr (km/s)  ";
        asciiSpec << std::setw(columnw) << "I "<< std::setw(columnw) << "+/- "<< std::setw(columnw) << "V ";
        asciiSpec << std::setw(columnw) << "+/- " << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        asciiSpec << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        asciiSpec << "# ----------------------------------------------" << std::endl;
    }

    asciiSpec << std::right << std::fixed << std::setprecision(7);
    const int epochIndex = epoch - 1;
    for (std::size_t i = 0; i < spectraTableI[epochIndex].size(); ++i)
    {
        table.number(channelTable[epochIndex][i], 12);
        table.number(velocityTable[epochIndex][i], 12);
        table.number(spectraTableI[epochIndex][i], 12);
        table.number(spectraTableIERR[epochIndex], 12);
        table.number(spectraTableV[epochIndex][i], 12);
        table.number(spectraTableVERR[epochIndex], 12);
        table.number(spectraTableLHC[epochIndex][i], 12);
        table.number(spectraTableLHCERR[epochIndex], 12);
        table.number(spectraTableRHC[epochIndex][i], 12);
        table.number(spectraTableRHCERR[epochIndex], 12);
        table.endRow();
    }
}

void spectral_container::saveAllSpectra()
{
    // wykonujemy prostą pętlę po wszystkich epokach
    for(int i = 0; i < (int) spectraTableI.size(); i++)
    {
        saveSpectrum(i+1); // epoka jest +1 bo tam przyjmujemy w argumencie numer epoki, numerowaney od 1
    }
}

std::string spectral_container::getFileNameForAsciiSave(int epoch)
{
    std::string oldFileName = fileNamesTab[epoch-1];
    std::string asciiFileName = "";
    // dodajemy coś jeszcze
    if (!fileTypesTab[epoch-1])
    {
        oldFileName.erase(oldFileName.end()-4, oldFileName.end());
    }
    else
    {
        oldFileName.erase(oldFileName.end()-5, oldFileName.end());
    }
    asciiFileName += oldFileName + "_ascii" + exportExtension(".DAT");
    return asciiFileName;
}
