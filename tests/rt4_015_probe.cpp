// Offline cross-reader test. Stream native doubles to the RT4-015 Python runner.
#include "data/observation_io.h"
#include "data/spectral_container.h"
#include "data/spectral_analysis.h"
#include "data/velocity_grid.h"
#include <cassert>
#include <cmath>
#include <iostream>

static void send(double value)
{
    std::cout.write(reinterpret_cast<const char*>(&value), sizeof value);
}

int main(int argc, char** argv)
{
    using namespace spectral_analysis;
    if (argc != 5) return 2;
    const auto obs = observation_io::read(argv[1]);
    const auto full = observation_io::read(argv[1], ExactStorage::Full);
    spectral_container data(std::vector<Observation>{obs});
    data.setExportFormat(spectral_container::ExportFormat::Csv, ',');
    data.saveSpectrum(1, argv[4]);
    const auto& axis = obs.velocityKmPerSecond;
    VelocityGrid grid(axis);
    assert(grid.ascending() && axis.size() >= 1948);
    const auto [a,b] = grid.centers(std::stod(argv[2]), std::stod(argv[3]));
    assert(a && b > a);
    send(obs.mjd);
    send(a);
    send(b);
    for (std::size_t i = 0; i < axis.size(); ++i) {
        assert(obs.channels[i] == double(i+1));
        assert(grid.nearest(axis[i]) == int(i));
        assert(axis[i] == full.velocityKmPerSecond[i]);
        send(axis[i]);
        send(obs.restFrequencyMHz * (1. - axis[i]/SpectralAxis::c));
    }
    for (std::size_t pol = 0; pol < obs.flux.size(); ++pol) {
        const auto& row = obs.flux[pol];
        for (std::size_t i = 0; i < axis.size(); ++i) {
            assert(row[i] == full.flux[pol][i]);
            send(row[i]);
        }
        const auto sigma = rms(row, {100,400,1648,1948}, NoiseEstimator::Pooled);
        const auto area = integrate(axis, row, a, b);
        const auto feature = featureDiagnostics(axis, row, a, b, area);
        for (auto v : {sigma, area, integrationNoise(axis, sigma, a, b), feature.centroid,
                       feature.fwhm, feature.peakVelocity, feature.peakFlux}) send(v);
    }
    for (auto hand : {"1", "2"}) {
        const auto* side = obs.metadataValue(std::string("SIDE")+hand);
        if (!side) { send(0); continue; }
        const auto& label = std::get<std::string>(*side);
        send(label == "USB" ? 1 : label == "LSB" ? -1 : label == "MIXED" ? 2 : 3);
        for (auto card : {"LO1RAW", "LO1EFF", "BBCFR", "FVIDEO"}) {
            const auto* value = obs.metadataValue(std::string(card)+hand);
            assert(value);
            send(std::get<double>(*value));
        }
    }
}
