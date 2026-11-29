#include "spectral_container.h"
#include "export_table.h"
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace {

using Spectra = std::vector<std::vector<double>>;

struct Variability
{
    double vi = 0.0;
    double fi = 0.0;
    double reducedChiSquared = 0.0;
};

Variability calculateVariability(std::size_t channel, int firstEpoch, int endEpoch,
                                 const Spectra& fluxes, const std::vector<double>& rms,
                                 double meanRms, double relativeError)
{
    const int count = endEpoch - firstEpoch;
    if (count < 2)
        return {};

    double meanFlux = 0.0;
    for (int epoch = firstEpoch; epoch < endEpoch; ++epoch)
        meanFlux += fluxes[epoch][channel];
    meanFlux /= count;

    double minFlux = 0.0;
    double maxFlux = 0.0;
    double minError = 0.0;
    double maxError = 0.0;
    bool hasNonnegativeFlux = false;
    bool hasValidWeights = true;
    double chiSquared = 0.0;
    double sumWeights = 0.0;
    double weightedMoment = 0.0;
    for (int epoch = firstEpoch; epoch < endEpoch; ++epoch) {
        const double flux = fluxes[epoch][channel];
        const double error = std::hypot(rms[epoch], relativeError * flux);
        if (!std::isfinite(flux) || !std::isfinite(error))
            return {};

        // VI retains the emission-only extrema and significance cuts.
        if (flux >= 0.0) {
            if (!hasNonnegativeFlux || flux < minFlux) {
                minFlux = flux;
                minError = error;
            }
            if (!hasNonnegativeFlux || flux > maxFlux) {
                maxFlux = flux;
                maxError = error;
            }
            hasNonnegativeFlux = true;
        }

        if (error == 0.0) {
            hasValidWeights = false;
            continue;
        }

        const double normalizedResidual = (flux - meanFlux) / error;
        chiSquared += normalizedResidual * normalizedResidual;
        const double weight = 1.0 / (error * error);
        sumWeights += weight;
        weightedMoment += flux * (flux - meanFlux) * weight;
    }

    Variability result;
    const double upper = maxFlux - maxError;
    const double lower = minFlux + minError;
    if (maxFlux > 3.0 * maxError && upper - lower > 0.1)
        result.vi = (upper - lower) / (upper + lower);

    if (hasValidWeights) {
        result.reducedChiSquared = chiSquared / (count - 1);
        // Durjasz et al. (2019), Eq. A2, with the arithmetic mean flux.
        if (meanFlux > 0.0 && meanFlux >= 3.0 * meanRms && sumWeights > 0.0) {
            const double excessVariance = (weightedMoment / (count - 1) - 1.0)
                * count / sumWeights;
            if (excessVariance > 0.0)
                result.fi = std::sqrt(excessVariance) / meanFlux;
        }
    }
    return result;
}

} // namespace

void spectral_container::spectralIndex4Pol(int begin_epoch, int end_epoch, double relativeError)
{
    if (begin_epoch < 1 || end_epoch < begin_epoch ||
        static_cast<std::size_t>(end_epoch) > spectraTableI.size() ||
        !std::isfinite(relativeError) || relativeError < 0.0)
        throw std::invalid_argument("Invalid epoch range or relative calibration error.");

    const int firstEpoch = begin_epoch - 1;
    const std::size_t channelCount = spectraTableI[firstEpoch].size();
    if (channelCount == 0 || velocityTable.size() <= static_cast<std::size_t>(firstEpoch) ||
        channelTable.size() <= static_cast<std::size_t>(firstEpoch) ||
        velocityTable[firstEpoch].size() != channelCount ||
        channelTable[firstEpoch].size() != channelCount)
        throw std::invalid_argument("Missing channel or velocity data for variability export.");

    Spectra vi, fi, reducedChiSquared;
    const Spectra* fluxes[] = {&spectraTableI, &spectraTableV, &spectraTableLHC, &spectraTableRHC};
    const std::vector<double>* errors[] = {
        &spectraTableIERR, &spectraTableVERR, &spectraTableLHCERR, &spectraTableRHCERR
    };

    for (std::size_t pol = 0; pol < 4; ++pol) {
        const auto& spectra = *fluxes[pol];
        const auto& rms = *errors[pol];
        if (spectra.size() < static_cast<std::size_t>(end_epoch) ||
            rms.size() < static_cast<std::size_t>(end_epoch))
            throw std::invalid_argument("Missing spectra or RMS values in the selected epochs.");
        for (int epoch = firstEpoch; epoch < end_epoch; ++epoch) {
            if (spectra[epoch].size() != channelCount)
                throw std::invalid_argument("Selected epochs have incompatible channel counts.");
        }

        const double meanRms = std::accumulate(rms.begin() + firstEpoch, rms.begin() + end_epoch, 0.0)
            / (end_epoch - firstEpoch);
        vi.emplace_back(channelCount);
        fi.emplace_back(channelCount);
        reducedChiSquared.emplace_back(channelCount);
        for (std::size_t channel = 0; channel < channelCount; ++channel) {
            const auto result = calculateVariability(channel, firstEpoch, end_epoch,
                                                      spectra, rms, meanRms, relativeError);
            vi.back()[channel] = result.vi;
            fi.back()[channel] = result.fi;
            reducedChiSquared.back()[channel] = result.reducedChiSquared;
        }
    }

    saveVariabilitySpectrum(getVIFileName(begin_epoch, end_epoch), "VI",
                            begin_epoch, end_epoch, relativeError, vi);
    saveVariabilitySpectrum(getFIFileName(begin_epoch, end_epoch), "FI",
                            begin_epoch, end_epoch, relativeError, fi);
    saveVariabilitySpectrum(getChi2RedFileName(begin_epoch, end_epoch), "Chi2Red",
                            begin_epoch, end_epoch, relativeError, reducedChiSquared);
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
