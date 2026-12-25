#include "spectral_container.h"
#include "export_table.h"

void spectral_container::spectralIndex4Pol(int begin_epoch, int end_epoch, double relativeError) const
{
    const auto result = variabilitySpectra(begin_epoch, end_epoch, relativeError);
    exportVariabilitySpectrum(VariabilityProduct::VI, begin_epoch, end_epoch, relativeError, result,
                              getVIFileName(begin_epoch, end_epoch));
    exportVariabilitySpectrum(VariabilityProduct::FI, begin_epoch, end_epoch, relativeError, result,
                              getFIFileName(begin_epoch, end_epoch));
    exportVariabilitySpectrum(VariabilityProduct::ReducedChiSquared, begin_epoch, end_epoch, relativeError, result,
                              getChi2RedFileName(begin_epoch, end_epoch));
}

spectral_analysis::VariabilitySpectra spectral_container::variabilitySpectra(
    int begin_epoch, int end_epoch, double relativeError) const
{
    validateCommonGrid(begin_epoch, end_epoch);
    for(int i=begin_epoch-1;i<end_epoch;++i)
        if(spectral_analysis::hasMissingSamples(observation(i)))
            throw std::invalid_argument("Variability requires complete samples.");
    return spectral_analysis::variability(observations(), begin_epoch - 1, end_epoch, relativeError);
}

void spectral_container::exportVariabilitySpectrum(
    VariabilityProduct product, int first, int last, double relativeError,
    const spectral_analysis::VariabilitySpectra& result, const std::string& path) const
{
    switch (product) {
    case VariabilityProduct::VI:
        saveVariabilitySpectrum(path, "VI", first, last, relativeError, result.vi);
        break;
    case VariabilityProduct::FI:
        saveVariabilitySpectrum(path, "FI", first, last, relativeError, result.fi);
        break;
    case VariabilityProduct::ReducedChiSquared:
        saveVariabilitySpectrum(path, "Chi2Red", first, last, relativeError, result.reducedChiSquared);
        break;
    }
}

std::string spectral_container::getFIFileName(int begin_epoch, int end_epoch) const
{
    std::string viFileName;
    viFileName = exportPath("_FI_spectrum_from_epoch_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension());
    return viFileName;
}

std::string spectral_container::getVIFileName(int begin_epoch, int end_epoch) const
{
    std::string viFileName;
    viFileName = exportPath("_VI_spectrum_from_epoch_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension());
    return viFileName;
}

std::string spectral_container::getChi2RedFileName(int begin_epoch, int end_epoch) const
{
    std::string chi2RedFileName;
    chi2RedFileName = exportPath("_chi2red_spectrum_from_epoch_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension());
    return chi2RedFileName;
}

void spectral_container::saveVariabilitySpectrum(
    const std::string& path, const char* label,
    int beginEpoch, int endEpoch, double relativeError,
    const PolarizationSeries& values) const
{
    ExportFile output(path);
    ExportTable table(output, exportSeparator());
    table.axisProvenance(observations(), beginEpoch - 1, endEpoch);
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const int start = beginEpoch - 1;
    const int end = endEpoch - 1;
    table.inputUnitProvenance(unitDiagnostic(beginEpoch,endEpoch), observations(), beginEpoch, endEpoch);
    if (table.isCsv()) {
        table.columns({"channel", "V_lsr (km/s)", "I", "V", "LHC", "RHC"});
        table.endRow();
    } else {
        const int columnWidth = 13;
        output << "# ----------------------------------------------\n";
        output << "# " << label << " from epoch " << beginEpoch << " to " << endEpoch << '\n';
        output << "# time range (MJD): " << observation(start).mjd << " to " << observation(end).mjd << '\n';
        output << "# time range (ISO): " << observation(start).isoTime << " to " << observation(end).isoTime << '\n';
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
        table.number(observation(start).channels[channel], 12);
        table.number(observation(start).velocityKmPerSecond[channel], 12);
        for (const auto& polarization : values)
            table.number(polarization[channel], 12);
        table.endRow();
    }
    output.finish();
}
