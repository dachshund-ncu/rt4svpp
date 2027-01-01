#include "spectral_container.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace {

using CalibrationTable = std::vector<std::pair<double, double>>;

CalibrationTable loadCalibration(const std::string& path)
{
    std::ifstream file(std::filesystem::u8path(path));
    if (!file)
        throw std::runtime_error("Cannot open calibration table: " + path);

    CalibrationTable table;
    std::string line;
    while (std::getline(file, line)) {
        if (const auto comment = line.find('#'); comment != std::string::npos)
            line.erase(comment);
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        row >> std::ws;
        if (row.eof())
            continue;
        double epoch, coefficient;
        if (!(row >> epoch >> coefficient) || !std::isfinite(epoch) ||
            !std::isfinite(coefficient) || coefficient <= 0.)
            throw std::runtime_error("Invalid calibration row in " + path);
        row >> std::ws;
        if (!row.eof())
            throw std::runtime_error("Extra data in calibration row in " + path);
        table.emplace_back(epoch + 50000., coefficient);
    }
    if (file.bad() || table.empty())
        throw std::runtime_error("Cannot read calibration values in " + path);

    std::sort(table.begin(), table.end());
    if (std::adjacent_find(table.begin(), table.end(), [](const auto& left, const auto& right) {
            return left.first == right.first;
        }) != table.end())
        throw std::runtime_error("Duplicate calibration epoch in " + path);
    return table;
}

double coefficientAt(const CalibrationTable& table, double mjd)
{
    if (mjd <= table.front().first)
        return table.front().second;
    if (mjd >= table.back().first)
        return table.back().second;

    const auto day = std::floor(mjd);
    const auto sameDay = std::lower_bound(table.begin(), table.end(), day,
                                          [](const auto& row, double epoch) { return row.first < epoch; });
    if (std::floor(sameDay->first) == day)
        return sameDay->second;

    const auto& [pastEpoch, pastCoefficient] = *std::prev(sameDay);
    const auto& [nextEpoch, nextCoefficient] = *sameDay;
    const double fraction = (mjd - pastEpoch) / (nextEpoch - pastEpoch);
    return pastCoefficient + fraction * (nextCoefficient - pastCoefficient);
}

double applyCoefficient(double sample, double coefficient, bool direction)
{
    return direction ? sample * coefficient : sample / coefficient;
}

} // namespace

void spectral_container::loadLHCCaltab(const std::string& path)
{
    calibration_[0] = loadCalibration(path);
}

void spectral_container::loadRHCCaltab(const std::string& path)
{
    calibration_[1] = loadCalibration(path);
}

void spectral_container::calibrateAll(bool direction)
{
    for(const auto& observation:observations_)
        if(spectral_analysis::hasMissingSamples(observation))
            throw std::invalid_argument("Calibration is unavailable for spectra containing missing samples.");
    for (const auto& observation : observations_)
        if (observation.fitsStokesEdited || observation.stokesOverrides)
            throw std::invalid_argument("Recalculate I and V before calibrating independently edited Stokes.");
    if (calibration_[0].empty() || calibration_[1].empty())
        throw std::runtime_error("Load both circular-polarization calibration tables first.");

    // Validate every factor and resulting sample before mutating any epoch.
    std::vector<std::array<double, 2>> coefficients;
    coefficients.reserve(size());
    for (const auto& observation : observations_) {
        const double left = coefficientAt(calibration_[0], observation.mjd);
        const double right = coefficientAt(calibration_[1], observation.mjd);
        SampleRow::visitStoredPair(observation.flux[Lhc], observation.flux[Rhc],
                                  [&](const auto& lhcSamples, const auto& rhcSamples) {
            for (std::size_t channel = 0; channel < lhcSamples.size(); ++channel) {
                const double lhc = applyCoefficient(lhcSamples[channel], left, direction);
                const double rhc = applyCoefficient(rhcSamples[channel], right, direction);
                if (!std::isfinite(lhc + rhc) || !std::isfinite(rhc - lhc))
                    throw std::runtime_error("Calibration overflow for " + observation.filename);
            }
        });
        coefficients.push_back({left, right});
    }

    invalidateIntegration(true,true);
    for (std::size_t index = 0; index < size(); ++index) {
        auto& observation = observations_[index];
        // Stage only this epoch so a failed allocation leaves its samples,
        // Stokes dependencies and noise at the same revision.
        Observation updated;
        updated.format = observation.format;
        updated.stokesStorage = observation.stokesStorage;
        updated.flux = observation.flux;
        updated.fixedSamples = observation.fixedSamples;
        for (std::size_t pol = Lhc; pol <= Rhc; ++pol) {
            updated.flux[pol].edit([&](auto& samples) {
                for (auto& sample : samples)
                    sample = applyCoefficient(sample, coefficients[index][pol - Lhc], direction);
            });
        }
        spectral_analysis::deriveStokes(updated);
        observation.flux = std::move(updated.flux);
        observation.fixedSamples = std::move(updated.fixedSamples);
        observation.fitsStokesEdited = false;
        observation.stokesOverrides = 0;
        observation.samplesEdited = true;
        observation.retainHandRotations(true);
        refreshDerived(observation);
    }
}
