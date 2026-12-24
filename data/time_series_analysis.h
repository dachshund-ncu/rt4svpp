#ifndef RT4SV_TIME_SERIES_ANALYSIS_H
#define RT4SV_TIME_SERIES_ANALYSIS_H

#include "light_curve.h"
#include <memory>
#include <limits>
#include <functional>

namespace time_series {
using Snapshot = light_curve::Snapshot;
constexpr double missing = std::numeric_limits<double>::quiet_NaN();

struct Selection {
    double lower = 0, upper = 0;
    bool weighted = true, calibration = false;
    double fraction = .1;
};
struct Statistics {
    std::size_t source = 0, interval = 0, invalid = 0, invalidTime = 0, duplicates = 0, unique = 0;
    double baseline = 0;
};
struct Sample {
    std::size_t sourceIndex;
    double mjd, amplitude, rms, effective, weight;
};
struct Prepared {
    std::shared_ptr<const Snapshot> source;
    Polarization polarization = StokesI;
    std::string unit;
    AmplitudeUnitSummary unitDiagnostic;
    Selection selection;
    Statistics statistics;
    std::vector<Sample> samples;
    double origin = 0, varianceTime = 0;
};
struct Grid {
    double minimum, maximum, step;
    std::size_t count;
    double frequency(std::size_t i) const { return i+1 == count ? maximum : minimum + i*step; }
};
struct Model {
    double origin = 0, frequency = 0, offset = missing, cosine = missing, sine = missing, power = missing;
    double evaluatePhase(double phase, double reference) const;
};
struct Trial { double frequency, power, window, weightedWindow, fap; };
struct Result {
    Prepared input;
    Grid grid{};
    std::vector<Trial> trials;
    std::vector<std::size_t> peaks; // descending power, stable frequency tie
    std::array<double,3> thresholds{missing,missing,missing};
    std::size_t workers = 1;
    double scanMs = 0, peakMs = 0, fapMs = 0;
};
struct Folded { std::size_t sampleIndex; double phase; };
using Cancel = std::function<bool()>;
using Progress = std::function<void(std::size_t,std::size_t)>;

Prepared prepare(std::shared_ptr<const Snapshot> source, const Selection& selection);
Prepared prepare(std::shared_ptr<const spectral_container::VelocityAverage> source, Polarization pol,
                 const Selection& selection);
std::pair<double,double> suggestedPeriods(const Prepared& input);
Grid makeGrid(const Prepared& input, double minimumPeriod, double maximumPeriod, double samplesPerPeak);
Model fit(const Prepared& input, double frequency);
std::pair<double,double> window(const Prepared& input, double frequency);
double fap(const Prepared& input, double power, double maximumFrequency);
double threshold(const Prepared& input, double probability, double maximumFrequency);
Result scan(Prepared input, Grid grid, std::size_t workers = 0, Cancel cancelled = {}, Progress progress = {});
std::vector<Folded> fold(const Prepared& input, double period, double reference);
enum class ExportKind { Periodogram, Window, Folded };
void exportResult(const Result&, ExportKind, double period, double reference, bool weightedWindow,
                  const std::string& label, const std::string& path, char separator, bool velocityInfo);
}
#endif
