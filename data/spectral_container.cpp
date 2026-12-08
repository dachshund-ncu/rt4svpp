#include "spectral_container.h"
#include "observation_flags.h"
#include "observation_io.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <map>

namespace {

namespace fs = std::filesystem;

spectral_container::RmsWindows defaultRmsWindows(std::size_t channelCount)
{
    if (channelCount >= 1948)
        return {100, 400, 1648, 1948};

    // Scale the legacy windows for short spectra, keeping at least one
    // channel in each window and preserving a gap where the grid allows it.
    const auto count = static_cast<int>(channelCount);
    const int first = std::max(1, static_cast<int>(channelCount * 100 / 2048));
    const int last = std::clamp(static_cast<int>(channelCount * 400 / 2048), first, count / 2);
    return {first, last, count + 1 - last, count + 1 - first};
}

void validateIntensityUnits(const std::vector<Observation>& observations)
{
    if (observations.empty())
        return;
    const auto& first = observations.front();
    for (const auto& record : observations) {
        if (record.intensityUnit != first.intensityUnit)
            throw std::invalid_argument("Incompatible intensity units: " + first.filename +
                " (" + (first.intensityUnit.empty() ? "undeclared" : first.intensityUnit) + ") and " +
                record.filename + " (" + (record.intensityUnit.empty() ? "undeclared" : record.intensityUnit) + ")");
    }
}

// Reuse exact immutable coordinates, not merely tolerance-compatible ones.
class AxisPool {
public:
    void intern(Observation& record)
    {
        auto [it, inserted] = axes.try_emplace(record.channels.size(),
            std::make_pair(record.channels, record.velocityKmPerSecond));
        if (!inserted) {
            record.channels = it->second.first;
            if (record.velocityKmPerSecond == it->second.second)
                record.velocityKmPerSecond = it->second.second;
        }
    }
private:
    std::map<std::size_t, std::pair<SharedAxis, SharedAxis>> axes;
};

std::size_t sortAndFindCommonWidth(std::vector<Observation>& observations)
{
    if (observations.empty())
        return 0;
    std::stable_sort(observations.begin(), observations.end(), [](const auto& left, const auto& right) {
        return left.mjd < right.mjd;
    });
    const auto shortest = std::min_element(observations.begin(), observations.end(),
                                         [](const auto& left, const auto& right) {
        return left.channels.size() < right.channels.size();
    });
    return shortest->channels.size();
}

} // namespace

spectral_container::spectral_container(std::vector<Observation> observations, fs::path exportDirectory)
    : observations_(std::move(observations)),
      exportDirectory_(fs::absolute(exportDirectory).lexically_normal().u8string())
{
    AxisPool axes;
    for (auto& observation : observations_) {
        spectral_analysis::validateObservation(observation);
        axes.intern(observation);
        observation.normalization.fill(1.);
        observation.samplesEdited = false;
        observation.fitsStokesEdited = false;
    }
    if (empty())
        return;
    validateIntensityUnits(observations_);
    sourceName_ = observations_.back().source;
    commonChannelCount_ = sortAndFindCommonWidth(observations_);
    rmsWindows_ = defaultRmsWindows(commonChannelCount_);
}

void spectral_container::load(const std::vector<std::string>& inputs, ProgressCallback progress)
{
    load(inputs, fs::current_path(), flaggedFilename_, observation_io::SelectionKind::Automatic,
         std::move(progress));
}

void spectral_container::load(const std::vector<std::string>& inputs, const fs::path& workingDirectory,
                              const std::string& flaggedFilename, observation_io::SelectionKind kind,
                              ProgressCallback progress)
{
    if (!workingDirectory.is_absolute() || !fs::is_directory(workingDirectory))
        throw std::runtime_error("Cannot open working directory: " + workingDirectory.u8string());
    if (flaggedFilename.empty())
        throw std::invalid_argument("Flagged observations filename cannot be empty.");

    std::vector<fs::path> selection;
    selection.reserve(inputs.size());
    for (const auto& input : inputs) {
        if (input.empty())
            throw std::invalid_argument("An observation path is empty.");
        selection.push_back((workingDirectory / fs::u8path(input)).lexically_normal());
    }
    const auto flags = flaggedFilename == observation_flags::defaultFilename ? flaggedFilename :
                       (workingDirectory / fs::u8path(flaggedFilename)).lexically_normal().u8string();
    loadSelection(std::move(selection), workingDirectory.u8string(), flags, kind, progress);
}

void spectral_container::reload(ProgressCallback progress)
{
    loadSelection(inputSelection_, exportDirectory_, flaggedFilename_, selectionKind_, progress);
}

spectral_container spectral_container::emptyWithCurrentSettings(bool keepRmsWindows) const
{
    spectral_container result;
    if (keepRmsWindows)
        result.customRmsWindows_ = customRmsWindows_;
    result.calibration_ = calibration_;
    result.setExportFormat(exportFormat_, csvSeparator_);
    result.setIncludeIsoTime(includeIsoTime_);
    return result;
}

void spectral_container::loadSelection(std::vector<fs::path> selection, std::string exportDirectory,
                                       std::string flaggedFilename, observation_io::SelectionKind kind,
                                       const ProgressCallback& progress)
{
    auto paths = observation_io::resolveInputs(selection, kind);
    auto flagFile = observation_flags::resolve(flaggedFilename, paths.front());
    for (const auto& path : paths) {
        std::error_code error;
        if (path == flagFile || fs::equivalent(path, flagFile, error))
            throw std::runtime_error("Flag file refers to an input observation: " + flagFile.u8string());
    }
    const auto flags = observation_flags::read(flagFile, flaggedFilename == observation_flags::defaultFilename);

    std::vector<Observation> loaded;
    loaded.reserve(paths.size());
    AxisPool axes;
    if (progress)
        progress(0, paths.size());
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const auto& path = paths[index];
        if (!flags.count(path.filename().u8string())) {
            auto record = observation_io::read(path);
            axes.intern(record);
            loaded.push_back(std::move(record));
        }
        if (progress)
            progress(index + 1, paths.size());
    }
    if (loaded.empty())
        throw std::runtime_error("All selected observations are flagged in " + flagFile.u8string());

    validateIntensityUnits(loaded);
    auto source = loaded.back().source;
    const auto width = sortAndFindCommonWidth(loaded);
    const auto windows = customRmsWindows_.value_or(defaultRmsWindows(width));
    for (auto& observation : loaded) {
        try {
            spectral_analysis::validateRmsWindows(windows, observation.channels.size());
            for (std::size_t pol = 0; pol < polarizationCount; ++pol)
                observation.rms[pol] = spectral_analysis::rms(observation.flux[pol], windows);
            if (std::any_of(observation.rms.begin(), observation.rms.end(),
                            [](double rms) { return !std::isfinite(rms); }))
                throw std::invalid_argument("RMS overflow.");
        } catch (const std::exception& error) {
            throw std::runtime_error(observation.absolutePath + ": " + error.what());
        }
    }

    observations_ = std::move(loaded);
    commonChannelCount_ = width;
    sourceName_ = std::move(source);
    exportDirectory_ = std::move(exportDirectory);
    inputSelection_ = std::move(selection);
    resolvedInputs_ = std::move(paths);
    selectionKind_ = kind;
    flaggedFilename_ = std::move(flaggedFilename);
    activeFlagFile_ = std::move(flagFile);
    rmsWindows_ = windows;
    normalizationRange_.reset();
}

void spectral_container::setFlaggedFile(const std::string& filename)
{
    if (filename.empty())
        throw std::invalid_argument("Flagged observations filename cannot be empty.");
    flaggedFilename_ = filename == observation_flags::defaultFilename ? filename :
                       fs::absolute(fs::u8path(filename)).lexically_normal().u8string();
}

void spectral_container::flag(int epoch)
{
    validateEpochRange(epoch, epoch);
    if (activeFlagFile_.empty())
        throw std::runtime_error("The dataset has no observation flag file.");
    observation_flags::append(activeFlagFile_, observation(epoch - 1).filename);
}

void spectral_container::validateChannelRange(int first, int last) const
{
    spectral_analysis::validateChannels(first, last, commonChannelCount_);
}

void spectral_container::validateEpochRange(int first, int last) const
{
    if (first < 1 || last < first || static_cast<std::size_t>(last) > size())
        throw std::invalid_argument("Epoch range exceeds available observations.");
}

void spectral_container::validateCommonGrid(int first, int last) const
{
    validateEpochRange(first, last);
    const auto& reference = observation(first - 1);
    for (int epoch = first; epoch < last; ++epoch) {
        const auto& next = observation(epoch);
        if (!spectral_analysis::compatibleVelocityGrids(reference, next))
            throw std::invalid_argument("Incompatible velocity grids or channel counts: " +
                                        reference.filename + " and " + next.filename);
    }
}

void spectral_container::refreshDerived(Observation& observation) const
{
    for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
        observation.rms[pol] = spectral_analysis::rms(observation.flux[pol], rmsWindows_);
        if (normalizationRange_) {
            const auto& [first, last] = *normalizationRange_;
            observation.normalization[pol] = spectral_analysis::mean(observation.flux[pol], first, last);
        }
    }
}

void spectral_container::setRmsWindows(const RmsWindows& windows)
{
    spectral_analysis::validateRmsWindows(windows, commonChannelCount_);

    std::vector<std::array<double, polarizationCount>> errors(size());
    for (std::size_t index = 0; index < size(); ++index) {
        for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
            errors[index][pol] = spectral_analysis::rms(observation(index).flux[pol], windows);
            if (!std::isfinite(errors[index][pol]))
                throw std::invalid_argument("RMS overflow for " + observation(index).filename);
        }
    }
    rmsWindows_ = windows;
    customRmsWindows_ = windows;
    for (std::size_t index = 0; index < size(); ++index)
        observations_[index].rms = errors[index];
}

void spectral_container::setNormalizationCoeffs(int first, int last)
{
    validateChannelRange(first, last);
    normalizationRange_ = spectral_analysis::ChannelRange{first, last};
    for (auto& observation : observations_) {
        for (std::size_t pol = 0; pol < polarizationCount; ++pol)
            observation.normalization[pol] = spectral_analysis::mean(observation.flux[pol], first, last);
    }
}

void spectral_container::clearNormalization()
{
    normalizationRange_.reset();
    for (auto& observation : observations_)
        observation.normalization.fill(1.);
}

std::string spectral_container::exportPath(const std::string& suffix) const
{
    auto basename = sourceName_;
    std::replace_if(basename.begin(), basename.end(), [](unsigned char character) {
        return character < 32 || character == '/' || character == '\\';
    }, '_');
    return (fs::u8path(exportDirectory_) / fs::u8path(basename + suffix)).u8string();
}
