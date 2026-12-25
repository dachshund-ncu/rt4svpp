#include "spectral_container.h"
#include "export_table.h"

void spectral_container::averOverTime4Pols(int begin_epoch, int end_epoch, const std::string& path) const
{
    validateCommonGrid(begin_epoch, end_epoch);
    const auto result = spectral_analysis::averageOverTime(observations(), begin_epoch - 1, end_epoch);
    saveAverOverTime(begin_epoch, end_epoch, result.flux, result.rms, path);
}

std::string spectral_container::getAverOverTimeFileName(int begin_epoch, int end_epoch) const
{
    std::string averFileName;
    averFileName = exportPath("_averaged_over_time_from_" + std::to_string(begin_epoch) + "_to_" + std::to_string(end_epoch) + exportExtension());
    return averFileName;
}

void spectral_container::saveAverOverTime(int begin_epoch, int end_epoch, const PolarizationSeries& results,
                                           const std::array<double, polarizationCount>& errors, const std::string& path) const
{
    // otwieramy plik do zapistwania
    ExportFile averTime(path.empty() ? getAverOverTimeFileName(begin_epoch, end_epoch) : path);

    int columnw = 13;
    // piszemy nagłówek pliku
    ExportTable table(averTime, exportSeparator());
    table.axisProvenance(observations(), begin_epoch - 1, end_epoch);
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const auto diagnostic = unitDiagnostic(begin_epoch,end_epoch);
    const auto unit = diagnostic.label();
    table.intensityComment(unit);
    table.inputUnitProvenance(diagnostic, observations(), begin_epoch, end_epoch);
    if (table.isCsv()) {
        table.columns({"channel", "V_lsr (km/s)"});
        table.fluxColumns(unit);
        table.endRow();
    } else {
        averTime << "# ----------------------------------------------" << std::endl;
        averTime << "# averaged over time from epoch " << begin_epoch << " to " << end_epoch << std::endl;
        averTime << "# time range (MJD): " << observation(begin_epoch-1).mjd << " to " << observation(end_epoch-1).mjd << std::endl;
        averTime << "# time range (ISO): " << observation(begin_epoch-1).isoTime << " to " << observation(end_epoch-1).isoTime << std::endl;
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
        table.number(observation(epoch).channels[i], 12);
        table.number(observation(epoch).velocityKmPerSecond[i], 12);
        for (int pol = 0; pol < 4; ++pol)
        {
            table.number(results[pol][i], 12);
            table.number(errors[pol], 12);
        }
        table.endRow();
    }
    averTime.finish();
}
