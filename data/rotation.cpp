#include "spectral_container.h"
#include "observation_io.h"

#include <algorithm>
#include <stdexcept>

namespace {
constexpr unsigned hands = (1u << Lhc) | (1u << Rhc);
constexpr unsigned stokes = (1u << StokesI) | (1u << StokesV);
constexpr unsigned together = hands | stokes;

void permute(Observation& row, long long channels, unsigned mask)
{
    const auto n = static_cast<long long>(row.channels.size());
    const auto offset = (channels % n + n) % n;
    for (unsigned pol = 0; pol < polarizationCount; ++pol) {
        if (!(mask & (1u << pol))) continue;
        row.flux[pol].edit([&](auto& samples) {
            std::rotate(samples.begin(), samples.begin() + offset, samples.end());
        });
        auto& fixed = row.fixedSamples[pol];
        if (!fixed.empty()) std::rotate(fixed.begin(), fixed.begin() + offset, fixed.end());
    }
}

unsigned reverseSteps(Observation& row, const std::vector<RotationStep>& history, bool all)
{
    // Fold permutations so even a deep undo-all detaches each row at most once.
    const auto& before = all ? history.front() : history.back();
    const auto n = static_cast<long long>(row.channels.size());
    std::array<long long, polarizationCount> offsets{};
    bool derive = false;
    unsigned affected = 0;
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        derive |= it->deriveOnUndo;
        affected |= it->mask;
        for (unsigned p = 0; p < polarizationCount; ++p)
            if (it->mask & (1u << p)) offsets[p] = (offsets[p] - it->channels) % n;
        if (!all) break;
    }
    for (unsigned p = derive ? Lhc : StokesI; p < polarizationCount; ++p)
        if (offsets[p]) permute(row, offsets[p], 1u << p);
    if (derive) spectral_analysis::deriveStokes(row);
    row.stokesOverrides = before.previousOverrides;
    row.fitsStokesEdited = before.previousIndependent;
    row.samplesEdited = before.previousEdited;
    row.zeroedEdges = before.previousEdges;
    if (row.zeroedEdges) row.fixedSamples = {};
    return derive ? affected | stokes : affected;
}
} // namespace

// Explicit recalculation supersedes independent I/V permutations. Calibration
// commutes with hand permutations and must still be dirty after undo.
void Observation::retainHandRotations(bool otherEdit)
{
    if (rotations.empty()) return;
    const auto edges = rotations.front().previousEdges;
    for (auto& step : rotations) {
        step.previousEdited |= otherEdit;
        step.previousIndependent = false;
        step.previousOverrides = 0;
        step.deriveOnUndo = true;
    }
    rotations.erase(std::remove_if(rotations.begin(), rotations.end(),
        [](const auto& step) { return !(step.mask & hands); }), rotations.end());
    if (!rotations.empty()) rotations.front().previousEdges = edges;
    else if (edges) {
        zeroedEdges = edges;
        fixedSamples = {};
    }
}

void spectral_container::rotate(int epoch, int channels, bool direction,
                                bool rotateI, bool rotateV, bool rotateLhc, bool rotateRhc)
{
    validateEpochRange(epoch, epoch);
    const unsigned mask = rotateI | (rotateV << 1) | (rotateLhc << 2) | (rotateRhc << 3);
    if (channels > 0 && mask) rotateRange(epoch, epoch, direction ? channels : -channels, mask);
}

spectral_container::ChangedEpochs spectral_container::rotateRange(int first, int last, int channels, unsigned mask)
{
    if (!mask || mask > together) throw std::invalid_argument("Invalid rotation selection.");
    return changeRotations(first, last, channels, mask, false);
}

spectral_container::ChangedEpochs spectral_container::undoRotation(int epoch)
{
    return changeRotations(epoch, epoch, 0, 0, false);
}

spectral_container::ChangedEpochs spectral_container::undoAllRotations()
{
    if (empty()) return {};
    return changeRotations(1, int(size()), 0, 0, true);
}

spectral_container::ChangedEpochs spectral_container::changeRotations(
    int first, int last, int channels, unsigned mask, bool undoAll)
{
    validateEpochRange(first, last);
    ChangedEpochs changed;
    // Stage only affected rows, without copying headers, axes or undo stacks.
    // Allocate before publishing so a failed range leaves no partial history.
    std::vector<Observation> staged;
    for (int i = first - 1; i < last; ++i) {
        auto& source = observations_[i];
        const auto n = source.channels.size();
        if (mask ? channels % static_cast<long long>(n) == 0 : source.rotations.empty()) continue;
        if (mask && spectral_analysis::hasMissingSamples(source))
            throw std::invalid_argument("Rotation is unavailable for spectra containing missing samples.");
        unsigned affected = mask;
        auto& row = staged.emplace_back();
        row.channels = source.channels;
        row.format = source.format;
        row.stokesStorage = source.stokesStorage;
        row.flux = source.flux;
        row.fixedSamples = source.fixedSamples;
        row.normalization = source.normalization;
        if (!mask) {
            affected = reverseSteps(row, source.rotations, undoAll);
        } else {
            auto& history = source.rotations;
            if (history.size() == history.capacity()) history.reserve(2 * history.size() + 1);
            if (source.zeroedEdges) {
                for (auto& fixed : row.fixedSamples) {
                    fixed.resize(n);
                    std::fill_n(fixed.begin(), source.zeroedEdges, true);
                    std::fill_n(fixed.rbegin(), source.zeroedEdges, true);
                }
            }
            const bool fits = source.format == ObservationFormat::Fits;
            const bool independent = source.fitsStokesEdited || (fits && mask != together && (mask & stokes));
            const bool derive = fits && !independent && (mask & hands);
            permute(row, channels, derive ? mask & hands : mask);
            if (derive) {
                spectral_analysis::deriveStokes(row);
                affected |= stokes;
            }
            row.fitsStokesEdited = independent;
            row.stokesOverrides = source.stokesOverrides;
            if (independent || (!fits && mask != together)) row.stokesOverrides |= mask & stokes;
            row.samplesEdited = source.samplesEdited || !fits || (mask & hands);
        }
        refreshDerived(row);
        changed.push_back({std::size_t(i), affected});
    }
    if (changed.empty()) return changed;
    if (changed.size() == 1) invalidateIntegration(true, true, false, changed.front().index);
    else invalidateIntegration(true, true);
    for (std::size_t j = 0; j < changed.size(); ++j) {
        auto& source = observations_[changed[j].index];
        auto& row = staged[j];
        if (mask) {
            source.rotations.push_back({channels, source.zeroedEdges, std::uint8_t(mask),
                source.stokesOverrides, source.fitsStokesEdited, source.samplesEdited,
                source.format == ObservationFormat::Fits && !source.fitsStokesEdited});
        } else if (undoAll || source.rotations.size() == 1) {
            std::vector<RotationStep>().swap(source.rotations);
        } else {
            source.rotations.pop_back();
        }
        source.flux = std::move(row.flux);
        source.fixedSamples = std::move(row.fixedSamples);
        source.zeroedEdges = row.zeroedEdges;
        source.stokesOverrides = row.stokesOverrides;
        source.fitsStokesEdited = row.fitsStokesEdited;
        source.samplesEdited = row.samplesEdited;
        source.rms = row.rms;
        source.clipping = std::move(row.clipping);
        source.normalization = row.normalization;
    }
    return changed;
}

void spectral_container::recalculateIfromPols(bool modifiedOnly)
{
    bool invalidated=false;
    for (auto& observation : observations_) {
        if (modifiedOnly && !observation.dirty())
            continue;
        if (observation.format == ObservationFormat::Fits && !observation.fitsStokesEdited)
            continue;

        if(!invalidated){invalidateIntegration(true,true);invalidated=true;}
        spectral_analysis::deriveStokes(observation);
        if (observation.format == ObservationFormat::Avr)
            observation.samplesEdited = true;
        observation.retainHandRotations(observation.format == ObservationFormat::Avr);
        refreshDerived(observation);
    }
}

bool spectral_container::hasEdits() const
{
    return std::any_of(observations_.begin(), observations_.end(),
                       [](const auto& observation) { return observation.dirty(); });
}

std::vector<std::string> spectral_container::saveModifiedEpochs(std::optional<int> onlyEpoch)
{
    namespace fs = std::filesystem;

    std::vector<std::string> saved;
    if (onlyEpoch) validateEpochRange(*onlyEpoch, *onlyEpoch);
    const auto selected = [&](const Observation& row) {
        return row.dirty() && (!onlyEpoch || &row == &observations_[*onlyEpoch - 1]);
    };
    if (!hasEdits())
        return saved;
    if (!canReload())
        throw std::runtime_error("This dataset has no local observation files to save.");

    for (const auto& observation : observations_) {
        if (!selected(observation))
            continue;
        if (observation.fitsStokesEdited)
            throw std::runtime_error(observation.absolutePath +
                ": FITS stores LHC and RHC. Recalculate I and V from LHC and RHC before saving.");

        for (const auto& other : observations_) {
            std::error_code error;
            if (&observation != &other && fs::equivalent(fs::u8path(observation.absolutePath), fs::u8path(other.absolutePath), error))
                throw std::runtime_error("Multiple epochs refer to the same observation file: " +
                                         observation.absolutePath);
        }
    }

    cancelIntegration(); // write-back replaces row storage even if values match
    saved.reserve(size());
    for (auto& observation : observations_) {
        if (!selected(observation))
            continue;

        auto path = observation.absolutePath;
        const auto index=std::size_t(&observation-observations_.data());
        const auto previousRms=observation.rms;
        bool changed=false;
        try {
            changed=observation_io::write(observation);
        } catch (const std::exception& error) {
            if (saved.empty())
                throw;
            throw std::runtime_error(std::to_string(saved.size()) + " observation(s) saved before failure. " +
                                     error.what());
        }
        try{refreshDerived(observation);}catch(...){invalidateIntegration(changed,true,false,index);throw;}
        if(changed||previousRms!=observation.rms)invalidateIntegration(changed,previousRms!=observation.rms,false,index);
        saved.push_back(std::move(path));
    }
    return saved;
}
