#ifndef RT4SV_STORAGE_POLICY_H
#define RT4SV_STORAGE_POLICY_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string_view>

enum class StoragePreference : std::uint8_t { Automatic, ExactLazy, ExactFull };
enum class ExactStorage : std::uint8_t { Lazy, Full };

constexpr std::string_view storageId(StoragePreference mode)
{
    switch (mode) {
    case StoragePreference::ExactLazy: return "exact_lazy";
    case StoragePreference::ExactFull: return "exact_full";
    case StoragePreference::Automatic: return "auto";
    }
    return "auto";
}

constexpr std::string_view storageId(ExactStorage mode)
{
    return mode == ExactStorage::Full ? "exact_full" : "exact_lazy";
}

struct MemoryInformation {
    std::optional<std::uint64_t> total;
    std::optional<std::uint64_t> available;
    std::optional<std::uint64_t> physicalLimit;
    std::optional<std::uint64_t> limitHeadroom;
    std::optional<std::uint64_t> addressSpaceHeadroom;
    bool limitUncertain = false;
};

MemoryInformation systemMemoryInformation();

struct SpectralLayout {
    std::uint64_t channels;
    unsigned circularBytesPerChannel;
    bool independent; // AVR stores all four Float64 rows.
};

struct StorageEstimate {
    std::uint64_t circular = 0;
    std::uint64_t fullStokes = 0;
    std::uint64_t independent = 0;
    std::uint64_t axesUpperBound = 0;
    std::uint64_t overhead = 0;
    std::uint64_t temporary = 0;
    bool complete = true;

    void add(SpectralLayout layout);
    std::uint64_t dataset(ExactStorage mode) const;
};

struct StoragePayload {
    std::uint64_t circular = 0;
    std::uint64_t fullStokes = 0;
    std::uint64_t independent = 0;
    std::uint64_t overrides = 0;
    std::uint64_t snapshots = 0;
    std::uint64_t axes = 0;
    std::uint64_t metadata = 0;

    std::uint64_t samples() const { return circular + fullStokes + independent + overrides + snapshots; }
    std::uint64_t accounted() const { return samples() + axes + metadata; }
};

struct StorageDecision {
    StoragePreference requested = StoragePreference::Automatic;
    ExactStorage effective = ExactStorage::Lazy;
    MemoryInformation memory;
    StorageEstimate estimate;
    std::uint64_t active = 0;
    std::uint64_t reserve = 0;
    std::optional<std::uint64_t> availableBudget;
    bool warnFull = false;
    const char* reason = "No dataset selected.";

    std::uint64_t replacementPeak(ExactStorage mode) const;
};

StorageDecision chooseStorage(StoragePreference requested, MemoryInformation memory,
                              StorageEstimate estimate, std::uint64_t active);

class StorageAllocationError : public std::runtime_error {
public:
    explicit StorageAllocationError(ExactStorage attempted)
        : std::runtime_error(attempted == ExactStorage::Full
              ? "Exact Full could not allocate the staged dataset. Retry with Memory efficient storage."
              : "Memory efficient storage could not allocate the staged dataset."),
          attempted(attempted) {}
    const ExactStorage attempted;
};

#endif
