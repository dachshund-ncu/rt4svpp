#include "cli.h"

#include <iostream>
#include <limits>
#include <stdexcept>

int CliParser::parseInteger(const std::string& value) {
    std::size_t pos = 0;
    long long result = 0;
    try {
        result = std::stoll(value, &pos, 10);
    } catch (const std::exception&) {
        throw std::invalid_argument("Invalid integer: " + value);
    }
    if (pos != value.size() ||
        result < std::numeric_limits<int>::min() ||
        result > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("Invalid integer: " + value);
    }
    return static_cast<int>(result);
}

CliOptions::Range CliParser::parseRange(const std::string& start,
                                        const std::string& end) {
    const int first = parseInteger(start);
    const int last = parseInteger(end);
    if (first < 1 || last < first) {
        throw std::invalid_argument("Invalid range: " + start + " " + end +
                                    " (expected 1 <= START <= END)");
    }
    return {first, last};
}

bool CliParser::isOption(const std::string& argument) {
    // A single '-' is not considered an option here (but is not a supported input file).
    return !argument.empty() && argument[0] == '-';
}

void CliParser::addInput(CliOptions& options, const std::string& path) {
    if (path.empty()) {
        throw std::invalid_argument("Input filename cannot be empty");
    }
    options.inputFiles.push_back(path);
}


CliOptions CliParser::parse(int argc, char* argv[]) const {
    CliOptions options;

    if (argc < 0 || (argc > 0 && argv == nullptr)) {
        throw std::invalid_argument("Invalid argc/argv");
    }

    // Help takes precedence over malformed unrelated arguments.
    for (int i = 1; i < argc; ++i) {
        if (argv[i] != nullptr &&
            (std::string(argv[i]) == "--help" ||
             std::string(argv[i]) == "-h")) {
            options.showHelp = true;
            return options;
        }
    }

    bool formatSpecified = false;
    bool estimatorSpecified = false;
    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) {
            throw std::invalid_argument(
                "Null command-line argument"
            );
        }

        const std::string arg(argv[i]);

        if (arg == "--input") {
            // Consume a shell-expanded list until the next option.
            const int first = i + 1;

            while (i + 1 < argc &&
                   argv[i + 1] != nullptr &&
                   !isOption(argv[i + 1])) {
                addInput(options, argv[++i]);
            }

            if (i + 1 < argc && argv[i + 1] == nullptr) {
                throw std::invalid_argument(
                    "Null command-line argument"
                );
            }

            if (i + 1 == first) {
                throw std::invalid_argument(
                    "--input requires at least one filename"
                );
            }

        } else if (arg == "--flagged_files") {

            if (i + 1 >= argc ||
                argv[i + 1] == nullptr ||
                isOption(argv[i + 1]) ||
                std::string(argv[i + 1]).empty()) {
                throw std::invalid_argument(
                    "--flagged_files requires a filename"
                );
            }

            options.flaggedFile = argv[++i];

            if (options.flaggedFile.find_first_of("*?[]")
                != std::string::npos) {
                throw std::invalid_argument(
                    "Unexpanded wildcard pattern in "
                    "--flagged_files: " + options.flaggedFile
                );
            }

        } else if (arg == "--storage-mode") {
            if (i + 1 >= argc || argv[i + 1] == nullptr)
                throw std::invalid_argument("--storage-mode requires auto, exact-lazy or exact-full");
            const std::string mode(argv[++i]);
            StoragePreference preference;
            if (mode == "auto") preference = StoragePreference::Automatic;
            else if (mode == "exact-lazy") preference = StoragePreference::ExactLazy;
            else if (mode == "exact-full") preference = StoragePreference::ExactFull;
            else throw std::invalid_argument("Unsupported --storage-mode: " + mode + " (expected auto, exact-lazy or exact-full)");
            if (options.storageMode && *options.storageMode != preference)
                throw std::invalid_argument("Conflicting repeated --storage-mode options");
            options.storageMode = preference;
        } else if (arg == "--noise-estimator") {
            if (i + 1 >= argc || argv[i + 1] == nullptr)
                throw std::invalid_argument("--noise-estimator requires clipped, pooled or legacy");
            const auto estimator = parseNoiseEstimator(argv[++i]);
            if (estimatorSpecified && options.noiseEstimator != estimator)
                throw std::invalid_argument("Conflicting repeated --noise-estimator options");
            options.noiseEstimator = estimator;
            estimatorSpecified = true;
        } else if (arg == "--format" || arg == "--delimiter") {
            if (i + 1 >= argc || argv[i + 1] == nullptr ||
                isOption(argv[i + 1]) || std::string(argv[i + 1]).empty())
                throw std::invalid_argument(arg + " requires a value");

            const std::string value(argv[++i]);
            if (arg == "--format") {
                if (value != "dat" && value != "txt" && value != "csv")
                    throw std::invalid_argument("Unsupported --format: " + value + " (expected dat, txt or csv)");
                if (formatSpecified && options.exportFormat != value)
                    throw std::invalid_argument("Conflicting repeated --format options");
                options.exportFormat = value;
                formatSpecified = true;
            } else {
                if (value != "comma" && value != "semicolon")
                    throw std::invalid_argument("Unsupported --delimiter: " + value + " (expected comma or semicolon)");
                if (!options.delimiter.empty() && options.delimiter != value)
                    throw std::invalid_argument("Conflicting repeated --delimiter options");
                options.delimiter = value;
            }
        } else if (arg == "--include-isotime") {
            options.includeIsoTime = true;
        } else if (arg == "--include-velocity-info") {
            options.includeVelocityInfo = true;
        } else if (arg == "--aov" || arg == "--aot") {

            // Accept either:
            // --aov START END
            // --aov all
            // --aot START END
            // --aot all

            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                throw std::invalid_argument(
                    arg + " requires ALL or START END"
                );
            }

            CliOptions::Range range;
            const std::string next(argv[i + 1]);

            if (next == "all") {

                // Special range resolved after loading data.
                range = {
                    CliOptions::ALL,
                    CliOptions::ALL
                };

                i += 1;

            } else {

                if (i + 2 >= argc ||
                    argv[i + 2] == nullptr) {
                    throw std::invalid_argument(
                        arg + " requires START and END integers"
                    );
                }

                range = parseRange(
                    argv[i + 1],
                    argv[i + 2]
                );

                i += 2;
            }

            (arg == "--aov"
                ? options.aovOperations
                : options.aotOperations).push_back(range);

        } else if (isOption(arg)) {

            throw std::invalid_argument(
                "Unknown option: " + arg
            );

        } else {

            addInput(options, arg);
        }
    }

    validate(options);
    return options;
}


void CliOptions::validateExportOptions() const {
    if (exportFormat != "dat" && exportFormat != "txt" && exportFormat != "csv")
        throw std::invalid_argument("Unsupported --format: " + exportFormat + " (expected dat, txt or csv)");
    if (!delimiter.empty() && delimiter != "comma" && delimiter != "semicolon")
        throw std::invalid_argument("Unsupported --delimiter: " + delimiter + " (expected comma or semicolon)");
    if (!delimiter.empty() && exportFormat != "csv")
        throw std::invalid_argument("--delimiter requires --format csv");
    if (exportFormat == "dat" && (includeIsoTime || includeVelocityInfo))
        throw std::invalid_argument("--include-isotime and --include-velocity-info require --format txt or csv (not dat)");
}

void CliParser::validate(const CliOptions& options) {
    options.validateExportOptions();
    if (options.hasOperations() && options.inputFiles.empty()) {
        throw std::invalid_argument("Input files are required for CLI operations");
    }
}

void CliParser::printHelp(const std::string& programName) {
    std::cout
        << "RT4SV++ - Radio Telescope Spectra Visualizer\n\n"
        << "Usage:\n  " << programName << " [FILES...] [options]\n\n"
        << "Input:\n"
        << "  Positional files or --input FILE [FILE ...].\n"
        << "  Accepted by the loading layer: FITS/AVR files or an observations list.\n"
        << "  Use shell globs or quote a filename pattern (e.g., '*.fits').\n\n"
        << "Options:\n"
        << "  --input FILE [FILE ...]  Add one or more input paths\n"
        << "  --aov START END | all   Average over velocity (channels)\n"
        << "  --aot START END | all   Average over time (epochs)\n"
        << "  --flagged_files FILE    Flagged observations list (default: flagged_obs.dat)\n"
        << "  --format dat|txt|csv    Scientific export format (default: dat)\n"
        << "  --delimiter comma|semicolon  CSV separator (default: comma; CSV only)\n"
        << "  --include-isotime       Include observation ISO timestamps where applicable\n"
        << "  --noise-estimator MODE   clipped (default), pooled or legacy\n"
        << "  --storage-mode MODE      auto, exact-lazy or exact-full\n"
        << "  --include-velocity-info  Include native velocity/channel provenance where applicable\n"
        << "  -v, --version           Show the application version\n"
        << "  -h, --help              Show this help\n\n"
        << "Operations are independent and may be repeated. Export options apply to all operations.\n"
        << "Optional metadata requires TXT or CSV. AOV uses local channels; AOT already includes channel/velocity.\n\n"
        << "Examples:\n"
        << "  " << programName << " observation.fits\n"
        << "  " << programName << " --input *.fits --aov 100 300\n"
        << "  " << programName << " obs1.fits obs2.fits --aov 100 300 --aot 1 20\n"
        << "  " << programName << " --input '*.fits' --aov 100 110 --format csv --delimiter semicolon --include-isotime --include-velocity-info\n";
}
