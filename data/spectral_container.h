#ifndef SPECTRAL_CONTAINER_H
#define SPECTRAL_CONTAINER_H

#include "observation.h"
#include "observation_io.h"
#include "spectral_analysis.h"

#include <functional>
#include <optional>
#include <utility>
#include <memory>
#include <cstdint>

class spectral_container
{
public:
    enum class ExportFormat { Legacy, Text, Csv };
    using ProgressCallback = std::function<void(std::size_t current, std::size_t total)>;
    // Callbacks run only on the coordinating loader thread.
    using CancelCallback = std::function<bool()>;
    using StorageNotice = std::function<void(const StorageDecision&)>;
    void setStoragePreference(StoragePreference preference) { storagePreference_ = preference; }
    void setMemoryProvider(std::function<MemoryInformation()> provider) { memoryProvider_ = std::move(provider); }
    void setReplacementFootprint(std::uint64_t bytes) { replacementFootprint_ = bytes; }
    const std::optional<StorageDecision>& storageDecision() const { return storageDecision_; }
    StoragePayload storagePayload() const;

    struct LoadConfiguration {
        std::size_t workers = 0;   // zero: measured automatic policy
        std::size_t batchSize = 0; // zero: automatic
    };
    struct LoadMetrics {
        std::size_t workers = 1, batchSize = 1, admitted = 0;
        double resolutionMs = 0, decodeMs = 0, workerElapsedMs = 0,
               launchMs = 0, mergeMs = 0, finalizeMs = 0, totalMs = 0;
    };
    void setLoadConfiguration(LoadConfiguration configuration) { loadConfiguration_ = configuration; }
    const LoadConfiguration& loadConfiguration() const { return loadConfiguration_; }
    const LoadMetrics& lastLoadMetrics() const { return lastLoadMetrics_; }
    using RmsWindows = spectral_analysis::RmsWindows;
    using PolarizationSeries = spectral_analysis::PolarizationSeries;

    spectral_container() = default;
    ~spectral_container();
    spectral_container(const spectral_container&) = default;
    spectral_container& operator=(const spectral_container&) = default;
    spectral_container(spectral_container&&) = default;
    spectral_container& operator=(spectral_container&&) = default;
    struct DataRevision {
        std::uint64_t dataset=0,flux=0,rms=0,model=0;
        bool operator==(const DataRevision& b) const {return dataset==b.dataset&&flux==b.flux&&rms==b.rms&&model==b.model;}
        bool operator!=(const DataRevision& b) const {return !(*this==b);}
    };
    struct IntegrationSelection {
        enum class Mode { LegacyChannels, FullNative, VelocityInterval };
        Mode mode=Mode::FullNative;
        int first=0,last=0;
        double lower=0,upper=0;
        static IntegrationSelection channels(int first,int last) { return {Mode::LegacyChannels,first,last,0,0}; }
        static IntegrationSelection full() { return {}; }
        static IntegrationSelection velocity(double lower,double upper) { return {Mode::VelocityInterval,0,0,lower,upper}; }
        // On a validated observation, preserve native order and use {0,0} for no centers.
        std::pair<int,int> channelsFor(const Observation&) const;
        enum class Coverage { FullNative, Covered, Partial, Unavailable };
        Coverage coverage(const Observation&, int firstChannel) const;
        static const char* coverageName(Coverage coverage) {
            switch (coverage) {
            case Coverage::FullNative: return "full_native";
            case Coverage::Covered: return "covered";
            case Coverage::Partial: return "partial";
            case Coverage::Unavailable: return "unavailable";
            }
            throw std::invalid_argument("Invalid spectral coverage.");
        }
        bool operator==(const IntegrationSelection& b) const {
            return mode==b.mode&&(mode==Mode::FullNative ||
                (mode==Mode::LegacyChannels ? first==b.first&&last==b.last : lower==b.lower&&upper==b.upper));
        }
        bool operator!=(const IntegrationSelection& b) const { return !(*this==b); }
    };
    struct IntegrationResult {
        DataRevision revision;
        IntegrationSelection selection;
        std::shared_ptr<const PolarizationSeries> flux,errors;
        std::shared_ptr<const PolarizationSeries> independent, hanning;
    };
    struct IntegrationMetrics {
        std::uint64_t started=0,completed=0,cancelled=0,hits=0,fluxComputations=0,noiseComputations=0,fluxEpochs=0,noiseEpochs=0;
        double lastMs=0,gridMs=0,fluxMs=0,noiseMs=0;
        std::size_t workers=0;
    };
    // Controller-thread API. The single bounded read-only worker borrows
    // rows; every model mutation/move/destruction cancels and joins it first.
    DataRevision dataRevision() const;
    IntegrationMetrics integrationMetrics() const;
    std::shared_ptr<const IntegrationResult> cachedIntegration(IntegrationSelection selection) const;
    std::shared_ptr<const IntegrationResult> cachedIntegration(int first,int last) const { return cachedIntegration(IntegrationSelection::channels(first,last)); }
    void requestIntegration(IntegrationSelection selection) const;
    void requestIntegration(int first,int last) const { return requestIntegration(IntegrationSelection::channels(first,last)); }
    std::shared_ptr<const IntegrationResult> pollIntegration(IntegrationSelection selection) const;
    std::shared_ptr<const IntegrationResult> pollIntegration(int first,int last) const { return pollIntegration(IntegrationSelection::channels(first,last)); }
    std::shared_ptr<const IntegrationResult> integrationResult(IntegrationSelection selection) const;
    std::shared_ptr<const IntegrationResult> integrationResult(int first,int last) const { return integrationResult(IntegrationSelection::channels(first,last)); }
    void cancelIntegration() const;
    bool integrationPending(IntegrationSelection selection) const;
    bool integrationPending(int first,int last) const { return integrationPending(IntegrationSelection::channels(first,last)); }
    void validateIntegrationResult(const IntegrationResult&) const;
    // Original one-based inclusive observation numbers, in loaded time order.
    struct EpochRange { int first, last; };
    EpochRange epochsFor(std::optional<EpochRange> requested) const {
        auto range = requested.value_or(EpochRange{1, int(size())});
        validateEpochRange(range.first, range.last);
        return range;
    }
    std::string epochPath(const std::string& path, EpochRange range) const;
    void exportIntegration(const IntegrationResult&, bool includeIsoTime, const std::string& path = {},
                           bool diagnostics = false, const ProgressCallback& progress = {},
                           std::optional<EpochRange> epochs = {}) const;

    // In-memory ingestion for already decoded observations, including non-file sources.
    explicit spectral_container(std::vector<Observation> observations,
                                std::filesystem::path exportDirectory = std::filesystem::current_path());

    bool empty() const { return observations_.empty(); }
    std::size_t size() const { return observations_.size(); }
    std::size_t commonChannelCount() const { return commonChannelCount_; }
    const Observation& observation(std::size_t index) const { return observations_.at(index); }
    const std::vector<Observation>& observations() const { return observations_; }
    const std::string& sourceName() const { return sourceName_; }
    std::string intensityUnit() const;
    std::string polarizationUnit(Polarization pol) const;
    bool mixedUnits() const;
    AmplitudeUnitSummary unitDiagnostic(int first, int last, Polarization pol = StokesI) const;
    AmplitudeUnitSummary unitDiagnostic(Polarization pol = StokesI) const {
        return empty() ? AmplitudeUnitSummary{} : unitDiagnostic(1, static_cast<int>(size()), pol);
    }
    const RmsWindows& rmsWindows() const { return rmsWindows_; }
    const std::optional<RmsWindows>& customRmsWindows() const { return customRmsWindows_; }
    void setIntegralModel(IntegralModel);
    IntegralModel integralModel() const { return integralModel_; }
    NoiseEstimator noiseEstimator() const { return noiseEstimator_; }
    bool canReload() const { return !inputSelection_.empty(); }

    void load(const std::vector<std::string>& inputs, ProgressCallback progress = {}, CancelCallback cancelled = {});
    void load(const std::vector<std::string>& inputs, const std::filesystem::path& workingDirectory,
              const std::string& flaggedFilename, observation_io::SelectionKind kind,
              ProgressCallback progress = {}, CancelCallback cancelled = {},
              std::optional<NoiseEstimator> estimator = {}, std::optional<RmsWindows> windows = {},
              const StorageNotice& storageNotice = {});
    void reload(ProgressCallback progress = {}, CancelCallback cancelled = {});
    const std::vector<std::filesystem::path>& resolvedInputs() const { return resolvedInputs_; }
    spectral_container emptyWithCurrentSettings(bool keepRmsWindows) const;
    void setFlaggedFile(const std::string& filename);
    void flag(int epoch);

    void setExportFormat(ExportFormat format, char separator)
    {
        exportFormat_ = format;
        csvSeparator_ = separator == ';' ? ';' : ',';
    }

    ExportFormat getExportFormat() const { return exportFormat_; }
    char getCsvSeparator() const { return csvSeparator_; }
    void setIncludeIsoTime(bool enabled) { includeIsoTime_ = enabled; }
    bool includesIsoTime() const { return includeIsoTime_; }
    void setIncludeVelocityInfo(bool enabled) { includeVelocityInfo_ = enabled; }
    bool includesVelocityInfo() const { return includeVelocityInfo_; }

    void validateChannelRange(int first, int last) const;
    void validateEpochRange(int first, int last) const;
    void validateCommonGrid(int first, int last) const;
    void integrate4Pols(int first, int last, bool includeIsoTime, const std::string& path = {}) const;
    PolarizationSeries getIntegrate(int first, int last) const;
    std::string getIntegrationFileName(int first, int last) const;
    std::string getIntegrationFileName(IntegrationSelection) const;
    void validateIntegrationSelection(IntegrationSelection) const;
    struct NativeSelection {
        int first = 0, last = 0, count = 0; // one-based; zero means no coverage
        double minimum = 0, maximum = 0, mean = 0;
    };
    struct VelocityAverageEpoch {
        double mjd, decimalYear;
        std::string isoTime;
        std::array<double, polarizationCount> flux, rms;
        std::string observationPath;
        std::size_t observationNumber = 0;
        NativeSelection native;
        // Effective declarations; circular entries retain original metadata.
        std::optional<std::array<std::string, polarizationCount>> units = {};
        AmplitudeUnitSummary unitDiagnostic(Polarization pol, const std::string& legacyUnit) const {
            AmplitudeUnitSummary summary;
            if (!units) summary.add(legacyUnit);
            else if (pol >= Lhc) summary.add((*units)[pol]);
            else { summary.add((*units)[Lhc]); summary.add((*units)[Rhc]); }
            return summary;
        }
        std::array<std::string, polarizationCount> displayUnits(const std::string& legacyUnit) const {
            std::array<std::string, polarizationCount> result;
            for (std::size_t pol=0;pol<polarizationCount;++pol)
                result[pol]=unitDiagnostic(static_cast<Polarization>(pol),legacyUnit).display();
            return result;
        }
    };
    struct VelocityAverage {
        int first, last;
        double lowerVelocity, upperVelocity, centralVelocity;
        std::string intensityUnit;
        std::vector<VelocityAverageEpoch> epochs;
        enum class Mode { LegacyChannels, NearestVelocity, VelocityInterval };
        Mode mode = Mode::LegacyChannels;
        std::string referencePath;
        int referenceEpoch = 0;
        NoiseEstimator noiseEstimator = NoiseEstimator::LegacyRms;
        RmsWindows noiseWindows{};
        AmplitudeUnitSummary unitDiagnostic(Polarization pol = StokesI) const {
            AmplitudeUnitSummary summary;
            for (const auto& row : epochs) summary.merge(row.unitDiagnostic(pol,intensityUnit));
            if (epochs.empty()) summary.add(intensityUnit);
            return summary;
        }
        std::string polarizationUnit(Polarization pol) const { return unitDiagnostic(pol).display(); }
    };
    VelocityAverage averageOverVelocity(int first, int last) const;
    VelocityAverage lightCurveAtVelocity(double velocity, int referenceEpoch = 0, int referenceChannel = 0,
                                         std::optional<EpochRange> epochs = {}) const;
    VelocityAverage averageVelocityInterval(double lower, double upper, int referenceEpoch = 0,
                                             int first = 0, int last = 0, std::optional<EpochRange> epochs = {}) const;
    VelocityAverage averageReferenceChannels(int epoch, int first, int last) const;
    std::string getVelocityAverageFileName(const VelocityAverage& result) const;
    void exportVelocityAverage(const VelocityAverage& result, bool includeIsoTime,
                               const std::string& path = {}) const;
    void averageOverVelocity4Pols(int first, int last, bool includeIsoTime, const std::string& path = {}) const;
    std::string getAverOverVelFileName(int first, int last) const;
    void averOverTime4Pols(int first, int last, const std::string& path = {}) const;
    std::string getAverOverTimeFileName(int first, int last) const;
    void saveDynamicSpectrumToFile(int firstEpoch, int lastEpoch, int firstChannel, int lastChannel,
                                   bool includeIsoTime, const std::string& path = {}) const;
    struct DynamicExportSummary {
        struct Epoch { int number; double mjd; };
        std::size_t selected = 0, contributing = 0, fullyCovered = 0;
        std::uint64_t rows = 0;
        std::vector<Epoch> partial, empty;
        IntegrationSelection selection;
        std::string destination;
    };
    // Empty coverage returns a zero-row summary without opening the destination.
    DynamicExportSummary saveNativeDynamicSpectrum(int firstEpoch, int lastEpoch,
        IntegrationSelection selection, bool includeIsoTime, const std::string& path = {},
        const ProgressCallback& progress = {}) const;
    std::string getDynSpecFileName(int first, int last) const;
    void spectralIndex4Pol(int first, int last, double relativeError = 0.0) const;
    enum class VariabilityProduct { VI, FI, ReducedChiSquared };
    spectral_analysis::VariabilitySpectra variabilitySpectra(int first, int last, double relativeError) const;
    void exportVariabilitySpectrum(VariabilityProduct product, int first, int last, double relativeError,
                                   const spectral_analysis::VariabilitySpectra& result, const std::string& path) const;
    std::string getVIFileName(int first, int last) const;
    std::string getFIFileName(int first, int last) const;
    std::string getChi2RedFileName(int first, int last) const;
    void extractLCS4Pol(int first, int last, bool includeIsoTime, const std::string& path = {},
                        std::optional<EpochRange> epochs = {}) const;
    std::string getExtractedFileName(int first, int last) const;
    void saveSpectrum(int epoch, const std::string& path = {}) const;
    void saveAllSpectra() const;
    std::string getFileNameForAsciiSave(int epoch) const;
    void exportRmsData(const std::string& path = {}) const;
    void exportTsysData(const std::string& path = {}) const;
    std::string getFileNameForExportedRms() const;
    std::string getFileNameForExportedTsys() const;

    void rotate(int epoch, int channels = 1, bool direction = true,
                bool rotateI = true, bool rotateV = true, bool rotateLhc = true, bool rotateRhc = true);
    struct ChangedEpoch { std::size_t index; unsigned mask; };
    using ChangedEpochs = std::vector<ChangedEpoch>; // zero-based native rows for renderer invalidation
    ChangedEpochs rotateRange(int first, int last, int signedChannels, unsigned mask);
    ChangedEpochs undoRotation(int epoch);
    ChangedEpochs undoAllRotations();
    void recalculateIfromPols(bool modifiedOnly = true);
    bool hasEdits() const;
    std::vector<std::string> saveModifiedEpochs(std::optional<int> onlyEpoch = {});
    void loadLHCCaltab(const std::string& path);
    void loadRHCCaltab(const std::string& path);
    void calibrateAll(bool direction = true);
    void setRmsWindows(const RmsWindows& windows) { setNoiseConfiguration(windows, noiseEstimator_); }
    void setNoiseConfiguration(const RmsWindows& windows, NoiseEstimator estimator, bool customWindows = true);
    void setNormalizationCoeffs(int first, int last);
    void clearNormalization();

private:
    void loadSelection(std::vector<std::filesystem::path> selection, std::string exportDirectory,
                       std::string flaggedFilename, observation_io::SelectionKind kind,
                       const ProgressCallback& progress, const CancelCallback& cancelled,
                       NoiseEstimator estimator, const std::optional<RmsWindows>& windows,
                       const StorageNotice& storageNotice);
    ChangedEpochs changeRotations(int first, int last, int channels, unsigned mask, bool undoAll);
    void refreshDerived(Observation& observation) const;
    std::string exportPath(const std::string& suffix) const;

    char exportSeparator() const { return exportFormat_ == ExportFormat::Csv ? csvSeparator_ : '\0'; }
    const char* exportExtension(const char* legacy = ".dat") const
    {
        switch (exportFormat_) {
        case ExportFormat::Text: return ".txt";
        case ExportFormat::Csv: return ".csv";
        case ExportFormat::Legacy: return legacy;
        }
        return legacy;
    }

    void writeDynamicSpectrum(int firstEpoch, int lastEpoch, IntegrationSelection selection,
                              bool includeIsoTime, const std::string& path, const ProgressCallback& progress) const;
    void saveIntegrationToFile(const IntegrationResult& result, bool includeIsoTime, const std::string& path,
                               bool diagnostics, const ProgressCallback& progress, EpochRange epochs) const;
    void saveAverOverTime(int first, int last, const PolarizationSeries& results,
                          const std::array<double, polarizationCount>& errors, const std::string& path) const;
    void saveVariabilitySpectrum(const std::string& path, const char* label, int first, int last,
                                 double relativeError, const PolarizationSeries& values) const;
    void saveExtractingToFile(int first, int last, const PolarizationSeries& results,
                             const std::vector<double>& velocities, bool includeIsoTime, const std::string& path,
                             EpochRange epochs) const;

    // Must be the first member: assignment cancels readers before replacing
    // observation storage. Destructor explicitly joins before member teardown.
    struct IntegrationCache {
        struct State;
        mutable std::unique_ptr<State> state;
        IntegrationCache();
        ~IntegrationCache();
        IntegrationCache(const IntegrationCache&);
        IntegrationCache& operator=(const IntegrationCache&);
        IntegrationCache(IntegrationCache&&);
        IntegrationCache& operator=(IntegrationCache&&);
        State& get() const;
        void cancel() const;
    };
    mutable IntegrationCache integration_;
    void invalidateIntegration(bool flux,bool rms,bool replacement=false,std::optional<std::size_t> epoch={});
    StoragePreference storagePreference_ = StoragePreference::Automatic;
    std::function<MemoryInformation()> memoryProvider_;
    std::uint64_t replacementFootprint_ = 0;
    std::optional<StorageDecision> storageDecision_;
    LoadConfiguration loadConfiguration_;
    LoadMetrics lastLoadMetrics_;
    std::vector<Observation> observations_;
    std::size_t commonChannelCount_ = 0;
    std::string sourceName_;
    std::string exportDirectory_;
    std::vector<std::filesystem::path> inputSelection_;
    std::vector<std::filesystem::path> resolvedInputs_;
    observation_io::SelectionKind selectionKind_ = observation_io::SelectionKind::Automatic;
    std::string flaggedFilename_ = "flagged_obs.dat";
    std::filesystem::path activeFlagFile_;
    IntegralModel integralModel_ = IntegralModel::Auto;
    NoiseEstimator noiseEstimator_ = NoiseEstimator::Clipped;
    bool noiseComputed_ = false;
    RmsWindows rmsWindows_{100, 400, 1648, 1948};
    std::optional<RmsWindows> customRmsWindows_;
    std::optional<spectral_analysis::ChannelRange> normalizationRange_;
    std::array<std::vector<std::pair<double, double>>, 2> calibration_;

    ExportFormat exportFormat_ = ExportFormat::Legacy;
    char csvSeparator_ = ',';
    bool includeIsoTime_ = false;
    bool includeVelocityInfo_ = false;
};

#endif
