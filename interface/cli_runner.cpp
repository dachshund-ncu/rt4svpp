
#include "cli_runner.h"
#include "storage_settings.h"
#include "data/spectral_container.h"

#include <cstddef>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// Convert ALL (-1, -1) into the actual data range.
CliOptions::Range resolveRange(
    const CliOptions::Range& range,
    std::size_t maximum)
{
    if (range.first == CliOptions::ALL &&
        range.second == CliOptions::ALL) {

        if (maximum == 0 ||
            maximum > static_cast<std::size_t>(
                std::numeric_limits<int>::max()
            )) {
            throw std::out_of_range(
                "Invalid number of elements"
            );
        }

        return {
            1,
            static_cast<int>(maximum)
        };
    }

    return range;
}

// Validate a resolved range.
void validateRange(
    const CliOptions::Range& range,
    std::size_t maximum,
    const std::string& operation)
{
    if (range.first < 1 ||
        range.second < range.first ||
        static_cast<std::size_t>(range.second) > maximum) {

        throw std::out_of_range(
            operation + ": range " +
            std::to_string(range.first) + "-" +
            std::to_string(range.second) +
            " exceeds available data (1-" +
            std::to_string(maximum) + ")"
        );
    }
}

// Resolve and validate all ranges before processing.
std::vector<CliOptions::Range> prepareRanges(
    const std::vector<CliOptions::Range>& requested,
    std::size_t maximum,
    const std::string& operation)
{
    std::vector<CliOptions::Range> resolved;
    resolved.reserve(requested.size());

    for (const auto& range : requested) {
        const auto actual = resolveRange(range, maximum);

        validateRange(actual, maximum, operation);

        resolved.push_back(actual);
    }

    return resolved;
}

// The GUI restoration path borrows a staged dataset with desktop settings.
// Restore all four settings on success, write failure or cancellation.
class BatchExportSettings {
public:
    BatchExportSettings(spectral_container& data, const CliOptions& options)
        : data_(data), format_(data.getExportFormat()), separator_(data.getCsvSeparator()),
          iso_(data.includesIsoTime()), velocity_(data.includesVelocityInfo())
    {
        using Format = spectral_container::ExportFormat;
        data_.setExportFormat(options.exportFormat == "csv" ? Format::Csv :
                              options.exportFormat == "txt" ? Format::Text : Format::Legacy,
                              options.csvSeparator());
        data_.setIncludeIsoTime(options.includeIsoTime);
        data_.setIncludeVelocityInfo(options.includeVelocityInfo);
    }

    ~BatchExportSettings()
    {
        data_.setExportFormat(format_, separator_);
        data_.setIncludeIsoTime(iso_);
        data_.setIncludeVelocityInfo(velocity_);
    }

private:
    spectral_container& data_;
    spectral_container::ExportFormat format_;
    char separator_;
    bool iso_, velocity_;
};

} // namespace

void CliRunner::process(spectral_container& data, const CliOptions& options, std::ostream& output, const std::function<void()>& checkpoint)
{
    options.validateExportOptions();
    const auto nEpochs = data.size();
    const auto nChannels = data.commonChannelCount();
    // Resolve ALL and validate every requested range.
    // No output files are written before this succeeds.
    const auto aovRanges = prepareRanges(
        options.aovOperations,
        nChannels,
        "--aov"
    );

    const auto aotRanges = prepareRanges(
        options.aotOperations,
        nEpochs,
        "--aot"
    );

    for (const auto& [first, last] : aotRanges) {
        data.validateCommonGrid(first, last);
    }

    const auto warning = data.unitDiagnostic().warning();
    if (!warning.empty()) output << "Warning: " << warning << '\n';

    const BatchExportSettings settings(data, options);
    if (data.noiseEstimator() == NoiseEstimator::Clipped) {
        output << "Noise estimator: " << noiseEstimatorId(data.noiseEstimator())
               << (data.customRmsWindows() ? " (custom windows)" : " (native FITS windows)")
               << ", see RMS CSV for accepted counts and bounds.\n";
    }
    if (data.noiseEstimator() == NoiseEstimator::Pooled) {
        const auto& w = data.rmsWindows();
        output << "Noise estimator: " << noiseEstimatorId(data.noiseEstimator())
               << "; rt4svpp_native_noise_windows_v1: " << w[0] << '-' << w[1]
               << ", " << w[2] << '-' << w[3] << " (one-based inclusive)\n";
    }

    // Average over velocity (channels).
    for (const auto& [first, last] : aovRanges) {
        if (checkpoint) checkpoint();

        output << "AOV: channels "
                  << first << " -> " << last << '\n';

        data.averageOverVelocity4Pols(
            first,
            last,
            data.includesIsoTime()
        );

        output << "Output: "
                  << data.getAverOverVelFileName(
                         first, last)
                  << '\n';
    }

    // Average over time (epochs).
    for (const auto& [first, last] : aotRanges) {
        if (checkpoint) checkpoint();

        output << "AOT: epochs "
                  << first << " -> " << last << '\n';

        data.averOverTime4Pols(first, last);

        output << "Output: "
                  << data.getAverOverTimeFileName(
                         first, last)
                  << '\n';
    }
}

int CliRunner::run(Session session) const
{
    try {
        spectral_container data;
        data.setStoragePreference(configuredSpectralStorage());
        session.load(data, {}, {}, [](const StorageDecision& decision) {
            if (decision.warnFull) std::cerr << "Spectral storage warning: " << decision.reason << '\n';
        });
        const auto& decision = *data.storageDecision();
        std::cerr << "Spectral storage: " << storageId(decision.effective) << " (" << decision.reason << ")\n";
        std::cout << "Loaded " << data.size() << " epochs and "
                  << data.commonChannelCount() << " channels.\n";

        process(data, session.options, std::cout);
        session_history::record(std::move(session), true);
        std::cout << "CLI processing completed.\n";

        return 0;
    }
    catch (const std::exception& e) {
        std::cerr << "RT4SV++ CLI error: "
                  << e.what() << '\n';

        return 1;
    }
}
