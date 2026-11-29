// Build with: g++ -std=c++17 tests/test_numerical.cpp data/*.cpp -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/test_numerical
#include "../data/spectral_container.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

void expectNear(double actual, double expected, const char* name)
{
    if (!std::isfinite(actual) || std::abs(actual - expected) > 1e-7)
        throw std::runtime_error(std::string(name) + ": expected " + std::to_string(expected) +
                                 ", got " + std::to_string(actual));
}

template <class Operation>
void expectInvalid(Operation operation)
{
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Expected an invalid spectral range or shape to be rejected.");
}

std::vector<double> readCsvRow(const std::string& path, int rowIndex)
{
    std::ifstream input(path);
    std::string row;
    std::getline(input, row); // Header
    for (int index = 0; index <= rowIndex; ++index) {
        if (!std::getline(input, row))
            throw std::runtime_error("Missing CSV row in " + path);
    }
    std::istringstream fields(row);
    std::vector<double> values;
    while (std::getline(fields, row, ','))
        values.push_back(std::stod(row));
    return values;
}

std::vector<Observation> exampleObservations()
{
    const std::array<std::vector<double>, 3> intensity{{{20, 10, 2}, {20, 10, 2}, {60, 10, 4}}};
    const std::array<std::vector<double>, 3> circular{{{20, 10, 2}, {20, 10, -20}, {60, 10, 20}}};
    std::vector<Observation> observations(3);
    for (std::size_t epoch = 0; epoch < observations.size(); ++epoch) {
        auto& observation = observations[epoch];
        observation.source = "test_numerical";
        observation.flux = {intensity[epoch], circular[epoch], intensity[epoch], intensity[epoch]};
        // The large RMS in epoch 1 must not affect indices for epochs 2 and 3.
        observation.rms = epoch == 0 ? std::array<double, 4>{1000, 1000, 1000, 1000} :
                                      std::array<double, 4>{1, 2, 3, 4};
        observation.channels = {1, 2, 3};
        observation.velocityKmPerSecond = {0, 2, 5};
        observation.mjd = 55100 + epoch;
        observation.decimalYear = 2010;
        observation.isoTime = "2010-01-0" + std::to_string(epoch + 1);
    }
    return observations;
}

void testVariability(spectral_container& data)
{
    data.spectralIndex4Pol(2, 3);
    const auto vi = readCsvRow(data.getVIFileName(2, 3), 0);
    const auto fi = readCsvRow(data.getFIFileName(2, 3), 0);
    const auto chi = readCsvRow(data.getChi2RedFileName(2, 3), 0);
    for (int pol = 0; pol < 4; ++pol) {
        const double rms = pol + 1.0;
        expectNear(vi.at(2 + pol), (40.0 - 2.0 * rms) / 80.0, "VI by polarization");
        expectNear(fi.at(2 + pol), std::sqrt(800.0 - rms * rms) / 40.0, "FI by polarization");
        expectNear(chi.at(2 + pol), 800.0 / (rms * rms), "chi-squared with two epochs");
    }
    expectNear(readCsvRow(data.getFIFileName(2, 3), 1).at(2), 0.0, "FI of constant flux");

    data.spectralIndex4Pol(2, 3, 0.1);
    const auto chiWithCalibration = readCsvRow(data.getChi2RedFileName(2, 3), 2);
    expectNear(chiWithCalibration.at(3), 100.0, "calibration uncertainty for signed Stokes V");
    data.spectralIndex4Pol(2, 3, 0.02);
    const double weightLow = 1.0 / 1.16;
    const double weightHigh = 1.0 / 2.44;
    const double excessVariance = (-400.0 * weightLow + 1200.0 * weightHigh - 1.0) *
        2.0 / (weightLow + weightHigh);
    expectNear(readCsvRow(data.getFIFileName(2, 3), 0).at(2),
               std::sqrt(excessVariance) / 40.0, "FI with unequal weights");

    data.spectralIndex4Pol(1, 1);
    for (const auto& path : {data.getVIFileName(1, 1), data.getFIFileName(1, 1),
                             data.getChi2RedFileName(1, 1)}) {
        const auto row = readCsvRow(path, 0);
        for (int pol = 0; pol < 4; ++pol)
            expectNear(row.at(2 + pol), 0.0, "single-epoch variability");
    }
}

void testIntegration(spectral_container& data)
{
    // A trapezoidal sum on this axis has channel weights 1, 2.5 and 1.5.
    data.integrate4Pols(1, 3, false);
    const auto row = readCsvRow(data.getIntegrationFileName(1, 3), 1);
    for (int pol = 0; pol < 4; ++pol) {
        expectNear(row.at(2 + 2 * pol), pol == 1 ? 15.0 : 48.0, "nonuniform-axis integral");
        expectNear(row.at(3 + 2 * pol), (pol + 1) * std::sqrt(9.5), "integral uncertainty");
    }
    expectNear(data.getIntegrate(2, 3).at(0).at(1), 18.0, "integration subrange");
    expectNear(data.getIntegrate(2, 2).at(0).at(1), 0.0, "single-channel trapezoidal integral");
    expectNear(spectral_analysis::integrationNoise({0}, 2, 1, 1), 0.0, "single-channel uncertainty");
    expectNear(spectral_analysis::integrate({5, 2, 0}, {2, 10, 20}, 1, 3), 48.0,
               "descending-axis integral");
    expectInvalid([&] { spectral_analysis::integrate({0, 2}, {2, 4}, 1, 3); });
}

void testTimeAveraging(spectral_container& data)
{
    data.averOverTime4Pols(2, 3);
    auto row = readCsvRow(data.getAverOverTimeFileName(2, 3), 0);
    expectNear(row.at(2), 40.0, "time average flux");
    expectNear(row.at(3), 2.5, "time average with unequal RMS");
    expectNear(row.at(5), std::sqrt(2.0), "time average with equal RMS");
    data.averOverTime4Pols(1, 3);
    row = readCsvRow(data.getAverOverTimeFileName(1, 3), 0);
    expectNear(row.at(3), 13.0 / 3.0, "time average full range");
    data.averOverTime4Pols(3, 3);
    row = readCsvRow(data.getAverOverTimeFileName(3, 3), 0);
    expectNear(row.at(3), 4.0, "single epoch RMS");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "Usage: test_numerical <output-directory>\n";
        return 2;
    }
    try {
        auto observations = exampleObservations();
        spectral_container data(observations, argv[1]);
        data.setExportFormat(spectral_container::ExportFormat::Csv, ',');
        testVariability(data);
        testIntegration(data);

        observations[0].rms[StokesI] = 12.;
        observations[1].rms[StokesI] = 3.;
        observations[2].rms[StokesI] = 4.;
        spectral_container timeData(observations, argv[1]);
        timeData.setExportFormat(spectral_container::ExportFormat::Csv, ',');
        testTimeAveraging(timeData);

        expectNear(spectral_analysis::peakMean(data.observation(0), 1, 3).flux[StokesI],
                   32.0 / 3.0, "three-channel peak mean");
        expectNear(spectral_analysis::peakMean(data.observation(0), 2, 3).velocity,
                   3.5, "two-channel velocity mean");
        observations.back().flux[StokesV].pop_back();
        expectInvalid([&] { spectral_container invalidShape(observations, argv[1]); });
        expectInvalid([&] { data.setNormalizationCoeffs(1, 4); });
        std::cout << "Numerical regression tests passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
