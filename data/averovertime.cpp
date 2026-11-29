#include "spectral_container.h"
#include "export_table.h"

#include <cmath>
#include <stdexcept>
/*
Ten plik źródłowy przechowuje kod z metodami do liczenia
średniej po czasie
*/

void spectral_container::averOverTime4Pols(int begin_epoch, int end_epoch)
{
    if (begin_epoch < 1 || end_epoch < begin_epoch ||
        static_cast<std::size_t>(end_epoch) > spectraTableI.size())
        throw std::invalid_argument("Invalid epoch range for time averaging.");

    const int firstEpoch = begin_epoch - 1;
    const auto channelCount = spectraTableI[firstEpoch].size();
    if (channelCount == 0 || channelTable.size() <= static_cast<std::size_t>(firstEpoch) ||
        velocityTable.size() <= static_cast<std::size_t>(firstEpoch) ||
        channelTable[firstEpoch].size() != channelCount || velocityTable[firstEpoch].size() != channelCount)
        throw std::invalid_argument("Missing channel or velocity data for the averaged spectrum.");

    for (const auto* spectra : {&spectraTableI, &spectraTableV, &spectraTableLHC, &spectraTableRHC}) {
        if (spectra->size() < static_cast<std::size_t>(end_epoch))
            throw std::invalid_argument("Missing spectra in the selected epochs.");
        for (int epoch = firstEpoch; epoch < end_epoch; ++epoch) {
            if ((*spectra)[epoch].size() != channelCount)
                throw std::invalid_argument("Selected epochs have incompatible channel counts.");
        }
    }
    for (const auto* rms : {&spectraTableIERR, &spectraTableVERR, &spectraTableLHCERR, &spectraTableRHCERR}) {
        if (rms->size() < static_cast<std::size_t>(end_epoch))
            throw std::invalid_argument("Missing RMS values in the selected epochs.");
    }

    std::vector < std::vector < double > > results;
    std::vector < double > errors;
    results.push_back(averOverTime1Pol(begin_epoch, end_epoch, spectraTableI));
    results.push_back(averOverTime1Pol(begin_epoch, end_epoch, spectraTableV));
    results.push_back(averOverTime1Pol(begin_epoch, end_epoch, spectraTableLHC));
    results.push_back(averOverTime1Pol(begin_epoch, end_epoch, spectraTableRHC));

    errors.push_back(averOverTime1PolErr(begin_epoch, end_epoch, spectraTableIERR));
    errors.push_back(averOverTime1PolErr(begin_epoch, end_epoch, spectraTableVERR));
    errors.push_back(averOverTime1PolErr(begin_epoch, end_epoch, spectraTableLHCERR));
    errors.push_back(averOverTime1PolErr(begin_epoch, end_epoch, spectraTableRHCERR));

    saveAverOverTime(begin_epoch, end_epoch, results, errors);
}

std::vector < double > spectral_container::averOverTime1Pol(int begin_epoch, int end_epoch, std::vector < std::vector < double > > & fluxes)
{
    // zwracany kontener
    std::vector < double > resultingAverage((int) fluxes[begin_epoch - 1].size());

    // pętla - i leci tutaj po kanałach
    for(unsigned long int i = 0; i < fluxes[begin_epoch - 1].size(); i++)
    {
        resultingAverage[i] = averagedOverChannel(i, begin_epoch, end_epoch, fluxes);
    }

    return resultingAverage;
}

double spectral_container::averagedOverChannel(int channelNumber, int begin_epoch, int end_epoch, std::vector < std::vector < double > > & fluxes)
{
    double sum = 0.0; // suma średniej
    double count = 0.0; // licznik pętli, ale w double by dzielenie było łatwe

    // pętla - i leci tutaj po epokach, nr. kanału jest stały
    for (int i = begin_epoch - 1; i < end_epoch; i++)
    {
        sum = sum + fluxes[i][channelNumber];
        count = count + 1.0;
    }
    sum = sum / count;

    return sum;

}

double spectral_container::averOverTime1PolErr(int begin_epoch, int end_epoch, std::vector< double > & errors)
{
    double sumSquares = 0.0;
    for (int epoch = begin_epoch - 1; epoch < end_epoch; ++epoch)
        sumSquares += errors[epoch] * errors[epoch];

    // RMS of an equally weighted mean with independent epoch noise.
    return std::sqrt(sumSquares) / (end_epoch - begin_epoch + 1);
}

std::string spectral_container::getAverOverTimeFileName(int begin_epoch, int end_epoch)
{
    std::string averFileName;
    averFileName = saveDirectory + "/" + nameOfSource + "_averaged_over_time_from_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension();
    return averFileName;
}

void spectral_container::saveAverOverTime(int begin_epoch, int end_epoch, std::vector<std::vector<double> > &results, std::vector<double> &errors)
{
    // otwieramy plik do zapistwania
    std::ofstream averTime;
    averTime.open(getAverOverTimeFileName(begin_epoch, end_epoch).c_str());

    int columnw = 13;
    // piszemy nagłówek pliku
    ExportTable table(averTime, exportSeparator());
    if (table.isCsv()) {
        table.columns({"channel", "V_lsr (km/s)"});
        table.fluxColumns();
        table.endRow();
    } else {
        averTime << "# ----------------------------------------------" << std::endl;
        averTime << "# averaged over time from epoch " << begin_epoch << " to " << end_epoch << std::endl;
        averTime << "# time range (MJD): " << mjdTable[begin_epoch-1] << " to " << mjdTable[end_epoch-1] << std::endl;
        averTime << "# time range (ISO): " << isotimeTable[begin_epoch-1] << " to " << isotimeTable[end_epoch-1] << std::endl;
        averTime << "# columns:" << std::endl;
        averTime << "# " << std::left << std::setw(columnw) << "channel "<< std::setw(columnw) << "V_lsr (km/s)  ";
        averTime << std::setw(columnw) << "I "<< std::setw(columnw) << "+/- "<< std::setw(columnw) << "V ";
        averTime << std::setw(columnw) << "+/- " << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        averTime << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        averTime << "# ----------------------------------------------" << std::endl;
    }

    averTime << std::right << std::fixed << std::setprecision(7);
    const int epoch = begin_epoch - 1;
    for (std::size_t i = 0; i < results[0].size(); ++i)
    {
        table.number(channelTable[epoch][i], 12);
        table.number(velocityTable[epoch][i], 12);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(results[pol][i], 12);
            table.number(errors[pol], 12);
        }
        table.endRow();
    }
}
