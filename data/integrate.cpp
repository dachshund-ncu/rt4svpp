#include "spectral_container.h"
#include "export_table.h"

#include <cmath>
#include <stdexcept>
/*
Ten plik źródłowy przechowuje kod z metodami do liczenia
całki z widm
*/

namespace {

void validateIntegrationRange(int firstChannel, int lastChannel, std::size_t channelCount)
{
    if (firstChannel < 1 || lastChannel < firstChannel ||
        static_cast<std::size_t>(lastChannel) > channelCount)
        throw std::invalid_argument("Integration range exceeds available spectral channels.");
}

} // namespace

void spectral_container::integrate4Pols(int min_channel, int max_channel, bool isotimeInclude)
{
    auto integrationResults = getIntegrate(min_channel, max_channel);
    std::vector<std::vector<double>> integrationErrors;
    for (const auto* rms : {&spectraTableIERR, &spectraTableVERR, &spectraTableLHCERR, &spectraTableRHCERR})
        integrationErrors.push_back(integratePolErr(min_channel, max_channel, velocityTable, *rms));

    saveIntegrationToFile(min_channel, max_channel, integrationResults, integrationErrors, isotimeInclude);
}

std::vector<double> spectral_container::integratePol(int min_channel, int max_channel,
    const std::vector<std::vector<double>>& velocities, const std::vector<std::vector<double>>& fluxes)
{
    if (fluxes.empty() || velocities.size() != fluxes.size())
        throw std::invalid_argument("Missing spectra or velocity axes for integration.");

    std::vector<double> results(fluxes.size());
    for (std::size_t epoch = 0; epoch < fluxes.size(); ++epoch) {
        const auto& axis = velocities[epoch];
        const auto& flux = fluxes[epoch];
        if (axis.size() != flux.size())
            throw std::invalid_argument("Spectrum and velocity axis have different channel counts.");
        validateIntegrationRange(min_channel, max_channel, axis.size());

        // The integration limits are the centres of the selected endpoint channels.
        for (int channel = min_channel; channel < max_channel; ++channel) {
            const double width = std::abs(axis[channel] - axis[channel - 1]);
            results[epoch] += width * (flux[channel - 1] + flux[channel]) / 2.0;
        }
    }
    return results;
}

std::vector<double> spectral_container::integratePolErr(int min_channel, int max_channel,
    const std::vector<std::vector<double>>& velocities, const std::vector<double>& rms)
{
    if (velocities.empty() || rms.size() != velocities.size())
        throw std::invalid_argument("Missing velocity axes or RMS values for integration.");

    std::vector<double> errors(rms.size());
    for (std::size_t epoch = 0; epoch < rms.size(); ++epoch) {
        const auto& axis = velocities[epoch];
        validateIntegrationRange(min_channel, max_channel, axis.size());

        // Combine both trapezoids' contributions to each shared channel before propagating its RMS.
        double previousHalfWidth = 0.0;
        double sumSquaredWeights = 0.0;
        for (int channel = min_channel; channel < max_channel; ++channel) {
            const double halfWidth = std::abs(axis[channel] - axis[channel - 1]) / 2.0;
            const double weight = previousHalfWidth + halfWidth;
            sumSquaredWeights += weight * weight;
            previousHalfWidth = halfWidth;
        }
        sumSquaredWeights += previousHalfWidth * previousHalfWidth;
        errors[epoch] = rms[epoch] * std::sqrt(sumSquaredWeights);
    }
    return errors;
}

void spectral_container::saveIntegrationToFile(int min_channel, int max_channel, std::vector<std::vector<double> > &integrationResults, std::vector<std::vector<double> > &integrationErrors, bool isotimeInclude)
{
    // otwieramy plik do zapistwania
    std::ofstream integ;
    integ.open(getIntegrationFileName(min_channel, max_channel).c_str());

    int columnw = 14;
    // piszemy nagłówek pliku
    ExportTable table(integ, exportSeparator());
    if (table.isCsv()) {
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year"});
        table.fluxColumns();
        table.endRow();
    } else {
        integ << "# ----------------------------------------------" << std::endl;
        integ << "# integrated from channel " << min_channel << " to " << max_channel << std::endl;
        integ << "# velocity range: " << velocityTable[0][min_channel-1] << " to " << velocityTable[0][max_channel-1] << " km/s" << std::endl;
        integ << "# columns:" << std::endl;
        integ << "# " << std::left;
        if(isotimeInclude)
            integ << std::setw(columnw+14) << "time_in_isoformat ";

        integ << std::setw(columnw) << "MJD  " << std::setw(columnw+3) << "year ";
        integ << std::setw(columnw) << "I " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "V " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "LHC " << std::setw(columnw) << "+/- ";
        integ << std::setw(columnw) << "RHC " << std::setw(columnw) << "+/- " << std::endl;
        integ << "# ----------------------------------------------" << std::endl;
    }

    integ << std::right << std::fixed << std::setprecision(7);
    for (std::size_t i = 0; i < integrationResults[0].size(); ++i)
    {
        if (isotimeInclude)
            table.text(isotimeTable[i]);
        table.number(mjdTable[i], columnw + 1);
        table.number(decyrTable[i], columnw - 1);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(integrationResults[pol][i], columnw - 1);
            table.number(integrationErrors[pol][i], columnw - 1);
        }
        table.endRow();
    }
}

std::string spectral_container::getIntegrationFileName(int min_channel, int max_channel)
{
    std::string integration_file_name = saveDirectory + "/" + nameOfSource + "_integrated_from_" + std::to_string(min_channel) + "_to_" + std::to_string(max_channel) + exportExtension();
    return integration_file_name;
}

std::vector < std::vector < double > > spectral_container::getIntegrate(int min_channel, int max_channel)
{
    std::vector < std::vector < double > > integrationResults;
    // wyniki integracji
    integrationResults.push_back(integratePol(min_channel, max_channel, velocityTable, spectraTableI));
    integrationResults.push_back(integratePol(min_channel, max_channel, velocityTable, spectraTableV));
    integrationResults.push_back(integratePol(min_channel, max_channel, velocityTable, spectraTableLHC));
    integrationResults.push_back(integratePol(min_channel, max_channel, velocityTable, spectraTableRHC));
    return integrationResults;
}
