
#include "cli_runner.h"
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

} // namespace

int CliRunner::run(const CliOptions& options) const
{
    try {
        spectral_container data;
        data.setFlaggedFile(options.flaggedFile);
        data.load(options.inputFiles);

        const auto nEpochs = data.size();
        const auto nChannels = data.commonChannelCount();

        std::cout << "Loaded "
                  << nEpochs << " epochs and "
                  << nChannels << " channels.\n";

        // 2. Resolve ALL and validate every requested range.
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

        for (const auto& [first, last] : aotRanges)
            data.validateCommonGrid(first, last);

        // 3. Average over velocity (channels).
        for (const auto& [first, last] : aovRanges) {

            std::cout << "AOV: channels "
                      << first << " -> " << last << '\n';

            data.averageOverVelocity4Pols(
                first,
                last,
                false
            );

            std::cout << "Output: "
                      << data.getAverOverVelFileName(
                             first, last)
                      << '\n';
        }

        // 4. Average over time (epochs).
        for (const auto& [first, last] : aotRanges) {

            std::cout << "AOT: epochs "
                      << first << " -> " << last << '\n';

            data.averOverTime4Pols(first, last);

            std::cout << "Output: "
                      << data.getAverOverTimeFileName(
                             first, last)
                      << '\n';
        }

        std::cout << "CLI processing completed.\n";

        return 0;
    }
    catch (const std::exception& e) {
        std::cerr << "RT4SV++ CLI error: "
                  << e.what() << '\n';

        return 1;
    }
}
