#include "spectral_container.h"
#include "export_table.h"

void spectral_container::saveDynamicSpectrumToFile(int min_epoch, int max_epoch, int min_channel, int max_channel, bool isotimeInclude, const std::string& path) const
{
    validateEpochRange(min_epoch, max_epoch);
    for (int epoch = min_epoch - 1; epoch < max_epoch; ++epoch)
        spectral_analysis::validateChannels(min_channel, max_channel, observation(epoch).channels.size());

    const auto& reference = observation(min_epoch-1).velocityKmPerSecond;
    for (int epoch = min_epoch; epoch < max_epoch; ++epoch)
        if (observation(epoch).velocityKmPerSecond != reference)
            throw std::invalid_argument("Legacy rectangular dynamic spectrum export requires identical native velocity grids. Export individual native spectra instead.");

    writeDynamicSpectrum(min_epoch, max_epoch, IntegrationSelection::channels(min_channel, max_channel),
                         isotimeInclude, path, {});
}

spectral_container::DynamicExportSummary spectral_container::saveNativeDynamicSpectrum(
    int firstEpoch, int lastEpoch, IntegrationSelection selection, bool includeIsoTime,
    const std::string& path, const ProgressCallback& progress) const
{
    validateEpochRange(firstEpoch, lastEpoch);
    if (selection.mode == IntegrationSelection::Mode::LegacyChannels)
        throw std::invalid_argument("Use the matching-grid export for legacy channels.");
    validateIntegrationSelection(selection);
    DynamicExportSummary summary;
    summary.selection = selection;
    summary.destination = path.empty() ? getDynSpecFileName(firstEpoch, lastEpoch) : path;
    summary.selected = lastEpoch - firstEpoch + 1;
    // Preflight before opening the file. Only exceptional epochs need storage.
    for (int i = firstEpoch - 1; i < lastEpoch; ++i) {
        if (progress) progress(i - firstEpoch + 1, 2 * summary.selected);
        const auto& epoch = observation(i);
        spectral_analysis::validateObservation(epoch);
        const auto [first,last] = selection.channelsFor(epoch);
        switch (selection.coverage(epoch, first)) {
        case IntegrationSelection::Coverage::Unavailable:
            summary.empty.push_back({i+1, epoch.mjd});
            continue;
        case IntegrationSelection::Coverage::Partial:
            summary.partial.push_back({i+1, epoch.mjd});
            break;
        default:
            ++summary.fullyCovered;
        }
        ++summary.contributing;
        summary.rows += last - first + 1;
    }
    if (summary.rows)
        writeDynamicSpectrum(firstEpoch, lastEpoch, selection, includeIsoTime, summary.destination, progress);
    return summary;
}

void spectral_container::writeDynamicSpectrum(int min_epoch, int max_epoch, IntegrationSelection selection,
    bool isotimeInclude, const std::string& path, const ProgressCallback& progress) const
{
    const bool legacy = selection.mode == IntegrationSelection::Mode::LegacyChannels;
    const auto diagnostic = unitDiagnostic(min_epoch,max_epoch);

    // otwieramy plik do zapistwania
    ExportFile dynSpecFile(path.empty() ? getDynSpecFileName(min_epoch, max_epoch) : path);

    const int columnw = legacy ? 15 : 26;
    if (!legacy) dynSpecFile.imbue(std::locale::classic());
    // nagłówek
    ExportTable table(dynSpecFile, exportSeparator());
    table.axisProvenance(observations(), min_epoch - 1, max_epoch);
    table.noiseProvenance(noiseEstimator(), rmsWindows());
    const auto unit = diagnostic.label();
    const bool mixed = diagnostic.mixed();
    table.intensityComment(unit);
    table.unitWarning(diagnostic);
    if (mixed && !table.isCsv()) table.unitColumns(false);
    if (table.isCsv()) {
        table.text("nr");
        if (isotimeInclude)
            table.text("time_in_isoformat");
        table.columns({"MJD", "year", "channel", "V_lsr (km/s)"});
        table.fluxColumns(mixed ? "" : unit);
        if (mixed) table.unitColumns(false);
        table.endRow();
    } else {
        dynSpecFile << "# ----------------------------------------------" << std::endl;
        dynSpecFile << "# File with data for dynamic spectrum from rt4sv++" << std::endl;
        dynSpecFile << "# Source: " << sourceName() << std::endl;
        dynSpecFile << "# Time range (MJD): " << observation(min_epoch-1).mjd << " -> " << observation(max_epoch-1).mjd << std::endl;
        dynSpecFile << "# Time range (ISO): " << observation(min_epoch-1).isoTime << " -> " << observation(max_epoch-1).isoTime << std::endl;
        if (legacy) {
            dynSpecFile << "# Channel range: " << selection.first << " -> " << selection.last << std::endl;
            dynSpecFile << "# V_lsr range: " << observation(min_epoch-1).velocityKmPerSecond[selection.first-1] << " -> " << observation(min_epoch-1).velocityKmPerSecond[selection.last-1] << " km/s" << std::endl;
        } else {
            dynSpecFile << "# nr is the original one-based dataset epoch. Native channel order and V_lsr (km/s).\n";
            if (selection.mode == IntegrationSelection::Mode::FullNative)
                dynSpecFile << "# Full native velocity range of each observation independently.\n";
            else
                dynSpecFile << "# Requested inclusive native centers (km/s): " << std::setprecision(17)
                            << selection.lower << " to " << selection.upper << '\n';
        }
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

    dynSpecFile << std::right;
    if (legacy) dynSpecFile << std::fixed << std::setprecision(7);
    else dynSpecFile << std::defaultfloat << std::setprecision(17);
    const std::size_t count = max_epoch - min_epoch + 1;
    for (int i = min_epoch - 1; i < max_epoch; ++i) {
        const auto& epoch = observation(i);
        const auto [first,last] = selection.channelsFor(epoch);
        if (!first) continue;
        const int rowWidth = columnw - 2;
        for (int j = first - 1; j < last; ++j) {
            if (progress && (j - first + 1) % 4096 == 0)
                progress(count + (i - min_epoch + 1), 2 * count);
            table.number(legacy ? i - min_epoch + 2 : i + 1, 5);
            if (isotimeInclude) table.text(epoch.isoTime, columnw);
            table.timeCoordinate(epoch.mjd, rowWidth);
            table.timeCoordinate(epoch.decimalYear, rowWidth);
            table.number(epoch.channels[j], rowWidth);
            table.number(epoch.velocityKmPerSecond[j], rowWidth);
            for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
                table.number(epoch.flux[pol][j], rowWidth);
                table.number(epoch.rms[pol], rowWidth);
            }
            if (mixed) table.rowUnits(epoch.displayUnits());
            table.endRow();
        }
        if (!table.isCsv()) table.endRow();
    }
    dynSpecFile.finish();
}

std::string spectral_container::getDynSpecFileName(int min_epoch, int max_epoch) const
{
    std::string wdFileName;
    wdFileName = exportPath("_dynamic_spectrum_epochs_" + std::to_string(min_epoch) + "_to_" + std::to_string(max_epoch) + exportExtension());
    return wdFileName;
}
