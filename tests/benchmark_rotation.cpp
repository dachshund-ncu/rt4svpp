// Linux data-layer benchmark. Input copies share immutable native storage.
#include "data/spectral_container.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <sys/resource.h>

int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    const int count = std::stoi(argv[1]);
    spectral_container inputs;
    if (std::getenv("RT4_LAZY")) inputs.setStoragePreference(StoragePreference::ExactLazy);
    inputs.load(std::vector<std::string>(argv + 2, argv + argc));
    std::vector<Observation> rows;
    rows.reserve(count);
    for (int i = 0; i < count; ++i) {
        rows.push_back(inputs.observation(i % inputs.size()));
        rows.back().metadata = std::vector<MetadataCard>{};
    }
    spectral_container data(std::move(rows));
    auto measure = [&](const char* name, auto run) {
        const auto start = std::chrono::steady_clock::now();
        const auto changed = run();
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        std::size_t bytes = 0;
        for (const auto& row : data.observations())
            bytes += row.rotations.capacity() * sizeof(RotationStep);
        rusage usage{};
        getrusage(RUSAGE_SELF, &usage);
        if (std::getenv("RT4_LAZY") && !data.observation(0).flux[StokesI].isDerived())
            throw std::runtime_error("Lazy mode was lost");
        std::cout << count << " " << name << " " << changed.size() << " " << ms.count()
                  << " ms " << bytes << " history bytes " << usage.ru_maxrss << " peak KiB\n";
    };
    measure("rotate", [&] { return data.rotateRange(1, count, 5, 15); });
    measure("undo", [&] { return data.undoRotation(count/2 + 1); });
    measure("undo_all", [&] { return data.undoAllRotations(); });
    return data.hasEdits() ? 1 : 0;
}
