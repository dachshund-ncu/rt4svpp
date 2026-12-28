#ifndef RT4SVPP_CLI_H
#define RT4SVPP_CLI_H

#include "../data/noise.h"
#include "../data/storage_policy.h"

#include <string>
#include <utility>
#include <vector>

struct CliOptions {
    using Range = std::pair<int, int>;

    static constexpr int ALL = -1;

    std::vector<std::string> inputFiles;
    std::string flaggedFile = "flagged_obs.dat";
    IntegralModel integralModel = IntegralModel::Auto;
    NoiseEstimator noiseEstimator = NoiseEstimator::Clipped;
    std::optional<StoragePreference> storageMode;

    std::vector<Range> aovOperations;
    std::vector<Range> aotOperations;

    // Batch export preferences are independent of the desktop settings.
    std::string exportFormat = "dat";
    std::string delimiter; // Empty means unspecified (effective CSV default: comma).
    bool includeIsoTime = false;
    bool includeVelocityInfo = false;

    char csvSeparator() const noexcept { return delimiter == "semicolon" ? ';' : ','; }
    void validateExportOptions() const;

    bool showHelp = false;

    bool hasOperations() const noexcept {
        return !aovOperations.empty() ||
               !aotOperations.empty();
    }
};

class CliParser {
public:
    CliOptions parse(int argc, char* argv[]) const;
    static void printHelp(const std::string& programName);

private:
    static int parseInteger(const std::string& value);
    static CliOptions::Range parseRange(const std::string& start,
                                        const std::string& end);
    static bool isOption(const std::string& argument);
    static void addInput(CliOptions& options, const std::string& path);
    static void validate(const CliOptions& options);
};

#endif // RT4SVPP_CLI_H
