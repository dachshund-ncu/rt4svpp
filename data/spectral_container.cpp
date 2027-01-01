#include "spectral_container.h"
#include "observation_flags.h"
#include "observation_io.h"
#include "velocity_grid.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <map>
#include <tuple>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <chrono>
#include <exception>
#include <limits>
#include <unordered_set>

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

spectral_container::RmsWindows nativeWindows(int n)
{
    return {26, std::min(n, 300), std::max(1, n - 299), n - 25};
}

double checkedNoise(const SampleRow& row, const spectral_container::RmsWindows& windows,
                    NoiseEstimator estimator, ClipDiagnostics& diagnostics)
{
    if (estimator == NoiseEstimator::Clipped)
        return spectral_analysis::clippedNoise(row, windows, diagnostics);
    if (!spectral_analysis::hasNoiseDegreesOfFreedom(windows, estimator)) {
        // Preserve selected-sample admission even when two singleton
        // regions cannot estimate a residual variance.
        if (std::isfinite(row[windows[0] - 1]) && std::isfinite(row[windows[2] - 1]))
            return std::numeric_limits<double>::quiet_NaN();
    } else {
        const double value = spectral_analysis::rms(row, windows, estimator);
        if (std::isfinite(value))
            return value;
    }
    throw std::invalid_argument("Invalid polarization samples in noise windows or noise overflow.");
}

// Reuse exact immutable coordinates, not merely tolerance-compatible ones.
class AxisPool {
public:
    void intern(Observation& record)
    {
        const auto size = record.channels.size();
        auto [channel, inserted] = channels.try_emplace(size, record.channels);
        if (!inserted) record.channels = channel->second;
        // Endpoint key is only a lookup accelerator; equality of the complete
        // native double axis is required before sharing.
        auto& candidates = velocities[{size, record.velocityKmPerSecond.front(),
                                      record.velocityKmPerSecond.back()}];
        for (const auto& candidate : candidates) {
            if (record.velocityKmPerSecond == candidate) {
                record.velocityKmPerSecond = candidate;
                return;
            }
        }
        candidates.push_back(record.velocityKmPerSecond);
    }
private:
    std::map<std::size_t, SharedAxis> channels;
    std::map<std::tuple<std::size_t, double, double>, std::vector<SharedAxis>> velocities;
};

using Clock = std::chrono::steady_clock;
double elapsedMs(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void checkCancelled(const spectral_container::CancelCallback& cancelled)
{
    if (cancelled && cancelled())
        throw std::runtime_error("Observation loading cancelled");
}

std::pair<std::size_t, std::size_t> loadingPolicy(
    spectral_container::LoadConfiguration configuration, std::size_t count)
{
    const auto hardware = std::thread::hardware_concurrency();
    // Conservative cap; explicit benchmark requests are bounded as well.
    const auto limit = std::max<std::size_t>(1, std::min<std::size_t>(hardware, 16));
    const auto batch = std::clamp<std::size_t>(configuration.batchSize ? configuration.batchSize : 8, 1, 4096);
    // Small loads do not amortize pool startup. For automatic loads leave
    // roughly a third of logical CPU capacity for the GUI and other work;
    // medium datasets cap at 8, large ones at 12 (measured diminishing returns).
    const auto budget = std::max<std::size_t>(1, static_cast<std::size_t>(hardware) * 2 / 3);
    const auto automatic = count < 64 ? std::size_t{1} :
        std::min<std::size_t>(budget, count < 768 ? 8 : 12);
    auto workers = configuration.workers ? configuration.workers : automatic;
    workers = std::min({workers, limit, std::max<std::size_t>(1, (count + batch - 1) / batch)});
    if (!observation_io::supportsParallelReads()) workers = 1;
    return {workers, batch};
}

// Workers own their decode handles and local axis pools. Slots are in input
// order, independent of completion order. The coordinator alone invokes
// callbacks and publishes the result, after every worker has joined.
void decodeObservations(const std::vector<fs::path>& paths,
                        const std::vector<std::size_t>& admitted,
                        std::vector<Observation>& loaded,
                        spectral_container::LoadMetrics& metrics, ExactStorage mode, bool nativeNoise,
                        const spectral_container::ProgressCallback& progress,
                        const spectral_container::CancelCallback& cancelled)
{
    const auto start = Clock::now();
    const auto flagged = paths.size() - admitted.size();
    std::size_t reported = 0;
    // Native windows depend only on this record. Compute before publication
    // using the existing bounded decoder pool, including its failure handling.
    auto read = [&](const fs::path& path) {
        auto record = observation_io::read(path, mode);
        if (nativeNoise) {
            const auto local = nativeWindows(record.channels.size());
            for (std::size_t p = 0; p < polarizationCount; ++p)
                record.rms[p] = spectral_analysis::clippedNoise(record.flux[p], local, record.clipping[p]);
        }
        return record;
    };
    auto report = [&](std::size_t completed) {
        // Reserve the final progress value for successful validation.
        const auto count = std::min(flagged + completed, paths.size() - 1);
        if (progress && count > reported) {
            progress(count, paths.size());
            reported = count;
        }
    };
    if (metrics.workers == 1) {
        AxisPool axes;
        // Retain the legacy path-by-path progress order, including flags.
        std::size_t recordIndex = 0;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            checkCancelled(cancelled);
            if (recordIndex < admitted.size() && admitted[recordIndex] == i) {
                auto record = read(paths[i]);
                axes.intern(record);
                loaded[recordIndex++] = std::move(record);
            }
            const auto count = std::min(i + 1, paths.size() - 1);
            if (progress && count > reported) {
                progress(count, paths.size());
                reported = count;
            }
        }
        metrics.decodeMs = metrics.workerElapsedMs = elapsedMs(start);
        return;
    }

    std::atomic<std::size_t> next{0}, completed{0}, earliestFailure{admitted.size()};
    std::atomic<std::size_t> active{metrics.workers};
    std::atomic<bool> stop{false};
    std::mutex mutex;
    std::condition_variable finished;
    struct WorkerResult {
        std::size_t failedIndex = std::numeric_limits<std::size_t>::max();
        std::exception_ptr error;
        double elapsed = 0;
    };
    std::vector<WorkerResult> results(metrics.workers);
    std::vector<std::thread> threads;
    threads.reserve(metrics.workers);
    auto join = [&] {
        for (auto& thread : threads)
            if (thread.joinable()) thread.join();
    };
    try {
        for (std::size_t worker = 0; worker < metrics.workers; ++worker) {
            threads.emplace_back([&, worker] {
                const auto started = Clock::now();
                auto& result = results[worker];
                AxisPool axes;
                while (!stop.load()) {
                    const auto first = next.fetch_add(metrics.batchSize);
                    if (first >= admitted.size() || first >= earliestFailure.load())
                        break;
                    const auto end = std::min(first + metrics.batchSize, admitted.size());
                    for (auto index = first; index < end; ++index) {
                        if (stop.load() || index >= earliestFailure.load()) break;
                        try {
                            auto record = read(paths[admitted[index]]);
                            axes.intern(record);
                            loaded[index] = std::move(record);
                            ++completed;
                        } catch (...) {
                            result.failedIndex = index;
                            result.error = std::current_exception();
                            auto previous = earliestFailure.load();
                            while (index < previous && !earliestFailure.compare_exchange_weak(previous, index)) {}
                            break;
                        }
                    }
                    if (result.error) break;
                }
                result.elapsed = elapsedMs(started);
                // Only one notification per worker, not per decoded file.
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    --active;
                }
                finished.notify_one();
            });
        }
        metrics.launchMs = elapsedMs(start);
        while (active.load()) {
            checkCancelled(cancelled);
            report(completed.load());
            std::unique_lock<std::mutex> lock(mutex);
            finished.wait_for(lock, std::chrono::milliseconds(5), [&] { return active.load() == 0; });
        }
        join();
        checkCancelled(cancelled);
    } catch (...) {
        stop.store(true);
        join();
        throw;
    }
    metrics.decodeMs = elapsedMs(start);
    const WorkerResult* failed = nullptr;
    for (const auto& result : results) {
        metrics.workerElapsedMs += result.elapsed;
        if (result.error && (!failed || result.failedIndex < failed->failedIndex))
            failed = &result;
    }
    if (failed) std::rethrow_exception(failed->error);
    report(completed.load());

    const auto mergeStart = Clock::now();
    // Worker-local sharing avoids retaining one duplicate axis per file.
    // Re-intern in input order so final identity/sharing is deterministic.
    AxisPool axes;
    for (auto& record : loaded) {
        checkCancelled(cancelled);
        axes.intern(record);
    }
    metrics.mergeMs = elapsedMs(mergeStart);
}

StorageEstimate estimateStorage(const std::vector<fs::path>& paths,
                                const std::vector<std::size_t>& admitted,
                                const spectral_container::CancelCallback& cancelled)
{
    StorageEstimate estimate;
    constexpr std::size_t probeCacheLimit = 4096;
    std::map<fs::path, std::optional<SpectralLayout>> layouts;
    for (auto index : admitted) {
        checkCancelled(cancelled);
        const auto& path = paths[index];
        const auto found = layouts.find(path);
        auto layout = found == layouts.end() ? observation_io::inspectLayout(path) : found->second;
        if (found == layouts.end() && layouts.size() < probeCacheLimit)
            layouts.emplace(path, layout);
        if (layout) estimate.add(*layout);
        else estimate.complete = false;
    }
    return estimate;
}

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
      exportDirectory_(fs::absolute(exportDirectory).lexically_normal().u8string()),
      noiseEstimator_(NoiseEstimator::LegacyRms)
{
    AxisPool axes;
    for (auto& observation : observations_) {
        spectral_analysis::validateObservation(observation);
        axes.intern(observation);
        observation.normalization.fill(1.);
        observation.rotations.clear();
        observation.samplesEdited = false;
        observation.fitsStokesEdited = false;
        observation.stokesOverrides = 0;
    }
    if (empty())
        return;
    sourceName_ = observations_.back().source;
    commonChannelCount_ = sortAndFindCommonWidth(observations_);
    rmsWindows_ = defaultRmsWindows(commonChannelCount_);
}

StoragePayload spectral_container::storagePayload() const
{
    StoragePayload payload;
    std::unordered_set<const void*> knownAxes;
    std::unordered_set<const void*> knownBuffers;
    const bool separatelyDecoded = canReload();
    for (const auto& epoch : observations_) {
        // File-backed records own separate decoded buffers. Account for
        // this epoch's snapshots without a hash entry for every native row.
        std::array<const void*, 8> localBuffers{};
        auto remember = [&](const void* identity) {
            if (!identity) return false;
            if (!separatelyDecoded) return knownBuffers.insert(identity).second;
            auto next = std::find(localBuffers.begin(), localBuffers.end(), nullptr);
            if (std::find(localBuffers.begin(), next, identity) != next) return false;
            *next = identity;
            return true;
        };
        payload.metadata += sizeof(Observation) + epoch.metadata.capacity() * sizeof(MetadataCard)
                         + epoch.absolutePath.capacity() + epoch.filename.capacity()
                         + epoch.isoTime.capacity() + epoch.source.capacity() + epoch.intensityUnit.capacity();
        if (epoch.circularUnits)
            for (const auto& unit : *epoch.circularUnits) payload.metadata += unit.capacity();
        for (const auto& card : epoch.metadata)
            if (const auto* text = std::get_if<std::string>(&card.value)) payload.metadata += text->capacity();
        for (const auto* axis : {&epoch.channels.values(), &epoch.velocityKmPerSecond.values()})
            if (knownAxes.insert(axis).second) payload.axes += axis->capacity() * sizeof(double);
        for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
            const auto buffer = epoch.flux[pol].storedBuffer();
            if (!remember(buffer.identity)) continue;
            if (epoch.format == ObservationFormat::Avr) payload.independent += buffer.bytes;
            else if (pol >= Lhc) payload.circular += buffer.bytes;
            else if (epoch.stokesOverrides & (1u << pol)) payload.overrides += buffer.bytes;
            else payload.fullStokes += buffer.bytes;
        }
        if (separatelyDecoded)
            for (auto pol : {StokesI, StokesV})
                for (const auto buffer : epoch.flux[pol].sourceBuffers())
                    if (remember(buffer.identity)) payload.snapshots += buffer.bytes;
    }
    if (!separatelyDecoded)
        for (const auto& epoch : observations_)
            for (auto pol : {StokesI, StokesV})
                for (const auto buffer : epoch.flux[pol].sourceBuffers())
                    if (buffer.identity && knownBuffers.insert(buffer.identity).second)
                        payload.snapshots += buffer.bytes;
    return payload;
}

void spectral_container::load(const std::vector<std::string>& inputs, ProgressCallback progress, CancelCallback cancelled)
{
    load(inputs, fs::current_path(), flaggedFilename_, observation_io::SelectionKind::Automatic,
         std::move(progress), std::move(cancelled));
}

void spectral_container::load(const std::vector<std::string>& inputs, const fs::path& workingDirectory,
                              const std::string& flaggedFilename, observation_io::SelectionKind kind,
                              ProgressCallback progress, CancelCallback cancelled,
                              std::optional<NoiseEstimator> estimator, std::optional<RmsWindows> windows,
                              const StorageNotice& storageNotice)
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
    loadSelection(std::move(selection), workingDirectory.u8string(), flags, kind, progress, cancelled,
                  estimator.value_or(noiseEstimator_), windows ? windows : customRmsWindows_, storageNotice);
}

void spectral_container::reload(ProgressCallback progress, CancelCallback cancelled)
{
    loadSelection(inputSelection_, exportDirectory_, flaggedFilename_, selectionKind_, progress, cancelled,
                  noiseEstimator_, customRmsWindows_, {});
}

spectral_container spectral_container::emptyWithCurrentSettings(bool keepRmsWindows) const
{
    spectral_container result;
    if (keepRmsWindows)
        result.customRmsWindows_ = customRmsWindows_;
    result.integralModel_ = integralModel_;
    result.noiseEstimator_ = noiseEstimator_;
    result.calibration_ = calibration_;
    result.loadConfiguration_ = loadConfiguration_;
    result.storagePreference_ = storagePreference_;
    result.memoryProvider_ = memoryProvider_;
    result.setExportFormat(exportFormat_, csvSeparator_);
    result.setIncludeIsoTime(includeIsoTime_);
    result.setIncludeVelocityInfo(includeVelocityInfo_);
    return result;
}

void spectral_container::loadSelection(std::vector<fs::path> selection, std::string exportDirectory,
                                       std::string flaggedFilename, observation_io::SelectionKind kind,
                                       const ProgressCallback& progress, const CancelCallback& cancelled,
                                       NoiseEstimator estimator, const std::optional<RmsWindows>& customWindows,
                                       const StorageNotice& storageNotice)
{
    const auto start = Clock::now();
    LoadMetrics metrics;
    checkCancelled(cancelled);
    auto paths = observation_io::resolveInputs(selection, kind);
    auto flagFile = observation_flags::resolve(flaggedFilename, paths.front());
    for (const auto& path : paths) {
        checkCancelled(cancelled);
        std::error_code error;
        if (path == flagFile || fs::equivalent(path, flagFile, error))
            throw std::runtime_error("Flag file refers to an input observation: " + flagFile.u8string());
    }
    const auto flags = observation_flags::read(flagFile, flaggedFilename == observation_flags::defaultFilename);

    std::vector<std::size_t> admitted;
    admitted.reserve(paths.size());
    for (std::size_t index = 0; index < paths.size(); ++index) {
        checkCancelled(cancelled);
        if (!flags.count(paths[index].filename().u8string())) admitted.push_back(index);
    }
    metrics.admitted = admitted.size();
    std::tie(metrics.workers, metrics.batchSize) = loadingPolicy(loadConfiguration_, admitted.size());
    metrics.resolutionMs = elapsedMs(start);
    if (progress) progress(0, paths.size());
    if (admitted.empty())
        throw std::runtime_error("All selected observations are flagged in " + flagFile.u8string());
    const auto active = empty() ? replacementFootprint_ : storagePayload().accounted();
    StorageEstimate estimate;
    MemoryInformation memory;
    try {
        memory = memoryProvider_ ? memoryProvider_() : systemMemoryInformation();
        estimate = estimateStorage(paths, admitted, cancelled);
    } catch (const std::bad_alloc&) {
        estimate.complete = false;
    }
    auto decision = chooseStorage(storagePreference_, memory, estimate, active);
    metrics.resolutionMs = elapsedMs(start);
    if (storageNotice) storageNotice(decision);
    checkCancelled(cancelled);

    std::size_t highWater = 0;
    const ProgressCallback report = [&](std::size_t current, std::size_t total) {
        if (progress && current > highWater) {
            highWater = current;
            progress(current, total);
        }
    };
    std::size_t width = 0;
    RmsWindows windows{};
    std::string source;
    const auto prepare = [&] {
        std::vector<Observation> records(admitted.size());
        const bool nativeNoise = !customWindows && estimator == NoiseEstimator::Clipped;
        decodeObservations(paths, admitted, records, metrics, decision.effective, nativeNoise, report, cancelled);
        checkCancelled(cancelled);
        const auto finalizeStart = Clock::now();
        source = records.back().source;
        width = sortAndFindCommonWidth(records);
        windows = customWindows.value_or(estimator == NoiseEstimator::Clipped ? nativeWindows(width) : defaultRmsWindows(width));
        for (auto& observation : records) {
            checkCancelled(cancelled);
            if (nativeNoise) continue;
            try {
                spectral_analysis::validateRmsWindows(windows, observation.channels.size());
                for (std::size_t pol = 0; pol < polarizationCount; ++pol)
                    observation.rms[pol] = checkedNoise(observation.flux[pol], windows, estimator, observation.clipping[pol]);
            } catch (const std::bad_alloc&) {
                throw;
            } catch (const std::exception& error) {
                throw std::runtime_error(observation.absolutePath + ": " + error.what());
            }
        }
        metrics.finalizeMs = elapsedMs(finalizeStart);
        return records;
    };

    std::vector<Observation> loaded;
    try {
        loaded = prepare();
    } catch (const std::bad_alloc&) {
        checkCancelled(cancelled);
        if (decision.requested != StoragePreference::Automatic || decision.effective != ExactStorage::Full)
            throw StorageAllocationError(decision.effective);
        // prepare() unwound all staged rows and joined its workers.
        decision.effective = ExactStorage::Lazy;
        decision.reason = "Exact Lazy selected after one Exact Full allocation failure.";
        if (storageNotice) storageNotice(decision);
        try {
            loaded = prepare();
        } catch (const std::bad_alloc&) {
            throw StorageAllocationError(ExactStorage::Lazy);
        }
    }

    checkCancelled(cancelled);
    if (progress) progress(paths.size(), paths.size());
    checkCancelled(cancelled);
    metrics.totalMs = elapsedMs(start);
    invalidateIntegration(true,true,true);
    observations_ = std::move(loaded);
    storageDecision_ = decision;
    replacementFootprint_ = 0;
    lastLoadMetrics_ = metrics;
    commonChannelCount_ = width;
    sourceName_ = std::move(source);
    exportDirectory_ = std::move(exportDirectory);
    inputSelection_ = std::move(selection);
    resolvedInputs_ = std::move(paths);
    selectionKind_ = kind;
    flaggedFilename_ = std::move(flaggedFilename);
    activeFlagFile_ = std::move(flagFile);
    rmsWindows_ = windows;
    customRmsWindows_ = customWindows;
    noiseEstimator_ = estimator;
    noiseComputed_ = true;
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

AmplitudeUnitSummary spectral_container::unitDiagnostic(int first, int last, Polarization pol) const
{
    validateEpochRange(first,last);
    AmplitudeUnitSummary summary;
    for (int i=first-1; i<last; ++i) summary.merge(observation(i).unitDiagnostic(pol));
    return summary;
}

std::string spectral_container::intensityUnit() const { return unitDiagnostic().label(); }
bool spectral_container::mixedUnits() const { return unitDiagnostic().mixed(); }
std::string spectral_container::polarizationUnit(Polarization pol) const { return unitDiagnostic(pol).display(); }

std::pair<int,int> spectral_container::IntegrationSelection::channelsFor(const Observation& epoch) const
{
    switch (mode) {
    case Mode::LegacyChannels: return {first, last};
    case Mode::FullNative: return {1, static_cast<int>(epoch.velocityKmPerSecond.size())};
    case Mode::VelocityInterval: return VelocityGrid(epoch.velocityKmPerSecond).centers(lower, upper);
    }
    throw std::invalid_argument("Invalid native spectral selection.");
}

spectral_container::IntegrationSelection::Coverage
spectral_container::IntegrationSelection::coverage(const Observation& epoch, int firstChannel) const
{
    if (!firstChannel) return Coverage::Unavailable;
    if (mode == Mode::FullNative) return Coverage::FullNative;
    const auto& axis = epoch.velocityKmPerSecond;
    if (mode == Mode::VelocityInterval &&
        (lower < std::min(axis.front(), axis.back()) || upper > std::max(axis.front(), axis.back())))
        return Coverage::Partial;
    return Coverage::Covered;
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
        observation.rms[pol] = noiseEstimator_ == NoiseEstimator::Clipped
            ? spectral_analysis::clippedNoise(observation.flux[pol],
                customRmsWindows_.value_or(nativeWindows(observation.channels.size())), observation.clipping[pol])
            : spectral_analysis::rms(observation.flux[pol], rmsWindows_, noiseEstimator_);
        if (normalizationRange_) {
            const auto& [first, last] = *normalizationRange_;
            observation.normalization[pol] = spectral_analysis::mean(observation.flux[pol], first, last);
        }
    }
}

void spectral_container::setNoiseConfiguration(const RmsWindows& requested, NoiseEstimator estimator,
                                               bool customWindows)
{
    const auto custom = customWindows ? std::optional<RmsWindows>(requested) : customRmsWindows_;
    const bool native = !custom && estimator == NoiseEstimator::Clipped;
    const auto windows = custom.value_or(native ? nativeWindows(commonChannelCount_) : defaultRmsWindows(commonChannelCount_));
    if (noiseComputed_ && custom == customRmsWindows_ && estimator == noiseEstimator_) {
        customRmsWindows_ = custom;
        return;
    }
    if (!native) spectral_analysis::validateRmsWindows(windows, commonChannelCount_);
    std::vector<decltype(Observation::clipping)> stats(size());

    std::vector<std::array<double, polarizationCount>> errors(size());
    for (std::size_t index = 0; index < size(); ++index) {
        for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
            try {
                errors[index][pol] = checkedNoise(observation(index).flux[pol],
                    native ? nativeWindows(observation(index).channels.size()) : windows, estimator, stats[index][pol]);
            } catch (const std::invalid_argument& error) {
                throw std::invalid_argument(observation(index).filename + ": " + error.what());
            }
        }
    }
    invalidateIntegration(false, true);
    rmsWindows_ = windows;
    customRmsWindows_ = custom;
    noiseEstimator_ = estimator;
    noiseComputed_ = true;
    for (std::size_t index = 0; index < size(); ++index) {
        observations_[index].rms = errors[index];
        observations_[index].clipping = stats[index];
    }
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
