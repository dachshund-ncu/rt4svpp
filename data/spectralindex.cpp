#include "spectral_container.h"
#include "export_table.h"
/* Zawiera metody do obliczania VI, FI i chi2red */

void spectral_container::spectralIndex4Pol(int begin_epoch, int end_epoch, double relativeError)
{
    // wektory, przechowujące widma x 4:
    std::vector < std::vector < double > > VIContainer, FIContainer, CHI2REDContainer;
    // dodajemy do VI Container widma
    VIContainer.push_back(viSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableI, spectraTableIERR, relativeError));
    VIContainer.push_back(viSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableV, spectraTableVERR, relativeError));
    VIContainer.push_back(viSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableLHC, spectraTableLHCERR, relativeError));
    VIContainer.push_back(viSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableRHC, spectraTableRHCERR, relativeError));

    FIContainer.push_back(fiSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableI, spectraTableIERR, relativeError));
    FIContainer.push_back(fiSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableV, spectraTableIERR, relativeError));
    FIContainer.push_back(fiSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableLHC, spectraTableIERR, relativeError));
    FIContainer.push_back(fiSpectralIndex1Pol(begin_epoch, end_epoch, spectraTableRHC, spectraTableIERR, relativeError));

    CHI2REDContainer.push_back(chi2SpectralIndex1Pol(begin_epoch, end_epoch, spectraTableI, spectraTableIERR, relativeError));
    CHI2REDContainer.push_back(chi2SpectralIndex1Pol(begin_epoch, end_epoch, spectraTableV, spectraTableIERR, relativeError));
    CHI2REDContainer.push_back(chi2SpectralIndex1Pol(begin_epoch, end_epoch, spectraTableLHC, spectraTableIERR, relativeError));
    CHI2REDContainer.push_back(chi2SpectralIndex1Pol(begin_epoch, end_epoch, spectraTableRHC, spectraTableIERR, relativeError));

    saveVariabilitySpectrum(getVIFileName(begin_epoch, end_epoch), "VI",
                            begin_epoch, end_epoch, relativeError, VIContainer);
    saveVariabilitySpectrum(getFIFileName(begin_epoch, end_epoch), "FI",
                            begin_epoch, end_epoch, relativeError, FIContainer);
    saveVariabilitySpectrum(getChi2RedFileName(begin_epoch, end_epoch), "Chi2Red",
                            begin_epoch, end_epoch, relativeError, CHI2REDContainer);
}

std::vector < double > spectral_container::chi2SpectralIndex1Pol(int begin_epoch, int end_epoch, std::vector<std::vector<double>> &poltab, std::vector<double> &errors, double relativeError)
{
    std::vector < double > spectrumOfChi2red ((int) poltab[begin_epoch-1].size());
    for (unsigned long int i = 0; i < poltab[begin_epoch-1].size(); i++)
    {
        spectrumOfChi2red[i] = chi2redFromSingleChannel(i+1, begin_epoch, end_epoch, poltab, errors, relativeError);
    }
    return spectrumOfChi2red;
}


std::vector < double > spectral_container::fiSpectralIndex1Pol(int begin_epoch, int end_epoch, std::vector < std::vector < double > > & poltab, std::vector < double > & errors, double relativeError)
{
    std::vector < double > spectrumOfFI( (int) poltab[begin_epoch-1].size());
    for(unsigned long int i = 0; i < poltab[begin_epoch-1].size(); i++)
    {
        spectrumOfFI[i] = fiSpectralIndex1channel(i+1, begin_epoch, end_epoch, poltab, errors, relativeError);
    }
    return spectrumOfFI;
}

std::vector < double > spectral_container::viSpectralIndex1Pol(int begin_epoch, int end_epoch, std::vector < std::vector < double > > & poltab, std::vector < double > & errors, double relativeError)
{
    std::vector < double > spectrumOfVI( (int) poltab[begin_epoch-1].size());
    for(unsigned long int i = 0; i < poltab[begin_epoch-1].size(); i++)
    {
        spectrumOfVI[i] = viSpectralIndex1channel(i+1, begin_epoch, end_epoch, poltab, errors, relativeError);
    }
    return spectrumOfVI;

}

double spectral_container::chi2redFromSingleChannel(int channel, int begin_epoch, int end_epoch, std::vector<std::vector<double>> &poltab, std::vector<double> &errors, double relativeError)
{
    // wstępne wartości
    double sumChi = 0.0; // suma do chi2red
    double tmpFlux = 0.0; // tymczasowy strumień, żeby mniej pisać
    double tmpError = 0.0; // tymczasowa niepewność, żeby mniej pisać
    double meanFlux = meanOfChannel(channel, begin_epoch, end_epoch, poltab); // średni strumień
    // pętla sumująca chi
    for(int i = begin_epoch-1; i < end_epoch; i++)
    {
        tmpFlux = poltab[i][channel-1];
        tmpError = errors[i] + relativeError * tmpFlux;
        sumChi = sumChi + std::pow( (tmpFlux - meanFlux) / (tmpError), 2 );
    }

    // dodatkowe zabezpieczenia:
    if (end_epoch - begin_epoch <= 1)
        return 0.0;
    else
        return 1.0 / (end_epoch - begin_epoch - 1) * sumChi;

}

double spectral_container::fiSpectralIndex1channel(int channel, int begin_epoch, int end_epoch, std::vector<std::vector<double> > &poltab, std::vector<double> &errors, double relativeError)
{
    // TZW. STANDARDOWE UMIEJĘTNOŚCI MAGICZNE
    double sum1 = 0.0;
    double sum2 = 0.0;
    double sum3 = 0.0;
    double N = 0.0;

    // właściwa pętla licząca
    for(int i = begin_epoch-1; i < end_epoch; i++)
    {
        double flux = poltab[i][channel-1];
        double err = errors[i] + relativeError * flux;
        double weight = 1.0 / err;
        sum1 = sum1 + flux*flux * weight;
        sum2 = sum2 + flux * weight;
        sum3 = sum3 + weight;
        N = N + 1.0;

    }

    double sum_to_mean = meanOfChannel(channel, begin_epoch, end_epoch, poltab);
    // -- zabezpieczenie przed słabymi średnimi --
    if (3.0 * mean(errors) > sum_to_mean )
        return 0.0;
    // -------------------------------------------

    // obliczamy FI
    double FI; // zwracane FI
    if ( (begin_epoch - end_epoch) == 0 || N <= 1.0 || sum1 == 0.0 || sum2 == 0.0) // kilka skrajnych warunków, które skutkują błędami
        FI = 0.0;
    else
        FI = sqrt(abs((((sum1 - sum2)/(N-1.0)) - 1.0) * N / sum3)) * 1.0 / sum_to_mean; // właściwe obliczenia

    if(FI < 0.0) // nie może być mniejsze od 0!
        FI = 0.0;

    return FI;
}

double spectral_container::viSpectralIndex1channel(int channel, int begin_epoch, int end_epoch, std::vector < std::vector < double > > & poltab, std::vector < double > & errors, double relativeError)
{
    double minFlux, maxFlux, minFluxError, maxFluxError;
    std::vector < double > MinMaxErr = calculateMinAndMax(channel, begin_epoch, end_epoch, poltab, errors, relativeError);

    minFlux = MinMaxErr[0];
    minFluxError = MinMaxErr[1];
    maxFlux = MinMaxErr[2];
    maxFluxError = MinMaxErr[3];

    // liczymy
    double VI = 0.0;
    if( (maxFlux > 3.0 * maxFluxError) && ( ((maxFlux - maxFluxError) - (minFlux + minFluxError)) > 0.1 ) )
        VI = ((maxFlux - maxFluxError) - (minFlux + minFluxError)) / ((maxFlux - maxFluxError) + (minFlux + minFluxError));

    return VI;
}

std::vector < double > spectral_container::calculateMinAndMax(int channel, int begin_epoch, int end_epoch, std::vector<std::vector<double> > &poltab, std::vector<double> &errors, double relativeError)
{
    // double
    double minFlux = 0.0;
    double maxFlux = 0.0;
    double minFluxError = 0.0;
    double maxFluxError = 0.0;
    // zwracany kontener
    std::vector < double > returned_container(4);
    returned_container[0] = minFlux;
    returned_container[1] = minFluxError;
    returned_container[2] = maxFlux;
    returned_container[3] = maxFluxError;

    // ustalamy wstępny minFlux
    for(int i = begin_epoch-1; i < end_epoch; i++)
    {
        if (poltab[i][channel-1] >= 0.0)
        {
            // min
            minFlux = poltab[i][channel-1];
            minFluxError = errors[i] + minFlux * relativeError;
            // max też
            maxFlux = minFlux;
            maxFluxError = minFluxError;
            // wychodzimy z pętli
            break;
        }
    }

    // sprawdzamy, czy cokolwiek się zapisał
    if (minFlux == 0.0 && maxFlux == 0.0 && minFluxError == 0.0 && maxFluxError == 0.0)
    {
        return returned_container;
    }

    // właściwa pętla do liczenia minmax
    // min
    for(int i = begin_epoch-1; i < end_epoch; i++)
    {
        if (poltab[i][channel-1] < minFlux && poltab[i][channel-1] >= 0.0)
        {
            minFlux = poltab[i][channel-1];
            minFluxError = errors[i] + minFlux * relativeError;
        }

        if (poltab[i][channel-1] > maxFlux && poltab[i][channel-1] >= 0.0)
        {
            maxFlux = poltab[i][channel-1];
            maxFluxError = errors[i] + maxFlux * relativeError;
        }
    }
    // ustalamy wartości w kontenerze
    returned_container[0] = minFlux;
    returned_container[1] = minFluxError;
    returned_container[2] = maxFlux;
    returned_container[3] = maxFluxError;
    return returned_container;
}

std::string spectral_container::getFIFileName(int begin_epoch, int end_epoch)
{
    std::string viFileName;
    viFileName = saveDirectory + "/" + nameOfSource + "_FI_spectrum_from_epoch_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension();
    return viFileName;
}

std::string spectral_container::getVIFileName(int begin_epoch, int end_epoch)
{
    std::string viFileName;
    viFileName = saveDirectory + "/" + nameOfSource + "_VI_spectrum_from_epoch_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension();
    return viFileName;
}

std::string spectral_container::getChi2RedFileName(int begin_epoch, int end_epoch)
{
    std::string chi2RedFileName;
    chi2RedFileName = saveDirectory + "/" + nameOfSource + "_chi2red_spectrum_from_epoch_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension();
    return chi2RedFileName;
}

void spectral_container::saveVariabilitySpectrum(
    const std::string& path, const char* label,
    int beginEpoch, int endEpoch, double relativeError,
    const std::vector<std::vector<double>>& values)
{
    std::ofstream output(path);
    ExportTable table(output, exportSeparator());
    const int start = beginEpoch - 1;
    const int end = endEpoch - 1;
    if (table.isCsv()) {
        table.columns({"channel", "V_lsr (km/s)", "I", "V", "LHC", "RHC"});
        table.endRow();
    } else {
        const int columnWidth = 13;
        output << "# ----------------------------------------------\n";
        output << "# " << label << " from epoch " << beginEpoch << " to " << endEpoch << '\n';
        output << "# time range (MJD): " << mjdTable[start] << " to " << mjdTable[end] << '\n';
        output << "# time range (ISO): " << isotimeTable[start] << " to " << isotimeTable[end] << '\n';
        if (relativeError != 0.0)
            output << "# Applied relative calibration error of " << relativeError << '\n';
        output << "# columns:\n";
        output << "# " << std::left << std::setw(columnWidth) << "channel " << std::setw(columnWidth) << "V_lsr (km/s)  ";
        output << std::setw(columnWidth) << "I " << std::setw(columnWidth) << "V ";
        output << std::setw(columnWidth) << "LHC " << std::setw(columnWidth) << "RHC " << '\n';
        output << "# ----------------------------------------------\n";
    }

    output << std::right << std::fixed << std::setprecision(7);
    for (std::size_t channel = 0; channel < values[0].size(); ++channel)
    {
        table.number(channelTable[start][channel], 12);
        table.number(velocityTable[start][channel], 12);
        for (const auto& polarization : values)
            table.number(polarization[channel], 12);
        table.endRow();
    }
}

double spectral_container::meanOfChannel(int channel, int begin_epoch, int end_epoch, std::vector<std::vector<double>> &poltab)
{
    double mean = 0.0;
    double counter = 0.0;
    // liczymy średnią
    for(int i = begin_epoch-1; i < end_epoch; i++)
    {
        mean = mean + poltab[i][channel-1];
        counter = counter + 1.0;
    }
    mean = mean / counter;
    return mean;
}

double spectral_container::mean(std::vector < double > tab)
{
    double suma = 0.0;
    for(auto &i : tab)
    {
        suma += i;
    }
    return suma / tab.size();
}
