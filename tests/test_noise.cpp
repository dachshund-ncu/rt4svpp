#include "data/spectral_analysis.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
std::vector<std::string> split(const std::string& value, char delimiter)
{
    std::istringstream input(value);
    std::vector<std::string> fields;
    std::string field;
    while (std::getline(input, field, delimiter))
        fields.push_back(field);
    return fields;
}
}

int main(int argc, char** argv)
{
    try {
        if (argc != 2)
            throw std::invalid_argument("Provide the independent noise fixture TSV.");
        std::ifstream input(argv[1]);
        if (!input)
            throw std::runtime_error("Cannot open the shared noise fixtures.");
        std::string line;
        std::getline(input, line);
        int checked = 0;
        while (std::getline(input, line)) {
            const auto fields = split(line, '\t');
            std::vector<double> samples;
            for (const auto& value : split(fields.at(3), ','))
                samples.push_back(std::stod(value));
            std::vector<spectral_analysis::ChannelRange> regions;
            if (fields.at(2) != "-") {
                for (const auto& region : split(fields.at(2), ',')) {
                    const auto parts = split(region, ':');
                    regions.push_back({std::stoi(parts.at(0)), std::stoi(parts.at(1))});
                }
            }
            const auto expected = std::stod(fields.at(4));
            const SampleRow row = fields.at(1) == "f32"
                ? SampleRow(std::vector<float>(samples.begin(), samples.end()))
                : SampleRow(std::move(samples));
            const auto actual = spectral_analysis::pooledNoise(row, regions.data(), regions.size());
            if (std::isnan(expected) ? !std::isnan(actual) :
                !std::isfinite(actual) || std::abs(actual - expected) > std::abs(expected) * 3.e-15)
                throw std::runtime_error("Fixture mismatch in " + fields.at(0));
            ++checked;
        }
        if (checked != 26)
            throw std::runtime_error("Incomplete shared fixture file.");
        std::cout << checked << " independent pooled noise references passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
