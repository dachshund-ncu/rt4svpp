#include "spectral_container.h"
#include "observation_io.h"

#include <algorithm>
#include <stdexcept>

void spectral_container::rotate(int epoch, int channels, bool direction,
                                bool rotateI, bool rotateV, bool rotateLhc, bool rotateRhc)
{
    validateEpochRange(epoch, epoch);
    auto& observation = observations_[epoch - 1];
    const auto channelCount = observation.channels.size();
    if (channels <= 0 || !(rotateI || rotateV || rotateLhc || rotateRhc))
        return;
    const auto shift = static_cast<std::size_t>(channels) % channelCount;
    if (shift == 0)
        return;

    const bool fits = observation.format == ObservationFormat::Fits;
    const bool rotateAll = rotateI && rotateV && rotateLhc && rotateRhc;
    const std::array<bool, polarizationCount> selected{rotateI, rotateV, rotateLhc, rotateRhc};
    if (spectral_analysis::hasMissingSamples(observation))
        throw std::invalid_argument("Rotation is unavailable for spectra containing missing samples.");
    const auto offset = direction ? shift : channelCount - shift;
    const bool independentStokes = fits && !rotateAll && (rotateI || rotateV);
    const bool rederive = fits && !observation.fitsStokesEdited && !independentStokes &&
                          (rotateLhc || rotateRhc);
    Observation updated;
    updated.format = observation.format;
    updated.stokesStorage = observation.stokesStorage;
    updated.flux = observation.flux;
    updated.fixedSamples = observation.fixedSamples;
    if (observation.zeroedEdges) {
        for (auto& mask : updated.fixedSamples) {
            mask.resize(channelCount);
            std::fill_n(mask.begin(), observation.zeroedEdges, true);
            std::fill_n(mask.rbegin(), observation.zeroedEdges, true);
        }
    }
    for (std::size_t pol = rederive ? Lhc : StokesI; pol < polarizationCount; ++pol) {
        if (!selected[pol])
            continue;
        updated.flux[pol].edit([&](auto& flux) {
            std::rotate(flux.begin(), flux.begin() + offset, flux.end());
        });
        auto& mask = updated.fixedSamples[pol];
        if (!mask.empty()) std::rotate(mask.begin(), mask.begin() + offset, mask.end());
    }

    if (rederive)
        spectral_analysis::deriveStokes(updated);

    // All new buffers exist before publishing the edit and its revisions.
    invalidateIntegration(true,true,false,static_cast<std::size_t>(epoch-1));
    observation.flux = std::move(updated.flux);
    observation.zeroedEdges = 0;
    observation.fixedSamples = std::move(updated.fixedSamples);
    if (independentStokes)
        observation.fitsStokesEdited = true;
    if (observation.fitsStokesEdited || (!fits && !rotateAll)) {
        if (rotateI) observation.stokesOverrides |= 1u << StokesI;
        if (rotateV) observation.stokesOverrides |= 1u << StokesV;
    }
    if (!fits || rotateLhc || rotateRhc)
        observation.samplesEdited = true;
    refreshDerived(observation);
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
        refreshDerived(observation);
    }
}

bool spectral_container::hasEdits() const
{
    return std::any_of(observations_.begin(), observations_.end(),
                       [](const auto& observation) { return observation.dirty(); });
}

std::vector<std::string> spectral_container::saveModifiedEpochs()
{
    namespace fs = std::filesystem;

    std::vector<std::string> saved;
    if (!hasEdits())
        return saved;
    if (!canReload())
        throw std::runtime_error("This dataset has no local observation files to save.");

    for (const auto& observation : observations_) {
        if (!observation.dirty())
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
        if (!observation.dirty())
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
