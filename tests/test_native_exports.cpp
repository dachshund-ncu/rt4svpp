// Run with a fresh output directory. Optional additional arguments are FITS
// paths from a single verified source/product, for the monitoring benchmark.
#include "../data/spectral_container.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
using Selection = spectral_container::IntegrationSelection;
using Format = spectral_container::ExportFormat;
using Fields = std::vector<std::string>;
namespace fs = std::filesystem;

void require(bool ok, const std::string& message)
{
    if (!ok) throw std::runtime_error(message);
}

template<class Function>
void timed(const std::string& name, Function fn)
{
    const auto start = std::chrono::steady_clock::now();
    fn();
    std::cout << name << " seconds " << std::chrono::duration<double>(
        std::chrono::steady_clock::now()-start).count() << '\n';
}

// Comma CSV or whitespace-separated TXT with quoted unit strings.
// The synthetic semicolon CSV includes a quoted diagnostic status.
Fields next(std::istream& input, char delimiter)
{
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') continue;
        Fields fields;
        std::istringstream row(line);
        std::string field;
        while (row >> std::ws && row.peek() != EOF) {
            if (row.peek() == '"' || !delimiter) {
                row >> std::quoted(field);
                if (delimiter && row.peek() == delimiter) row.get();
            } else std::getline(row, field, delimiter);
            fields.push_back(field);
        }
        return fields;
    }
    return {};
}

bool same(double a, double b)
{
    return a == b || (std::isnan(a) && std::isnan(b));
}

using Sample = std::array<double,5>; // native velocity, I, V, LHC, RHC
using Diagnostics = std::array<double,5>; // integral, peak, velocity, width, centroid

// Independent reconstruction from the serialized samples. Sum nodal
// weights, enumerate all crossing candidates, then select around the peak.
Diagnostics reconstruct(const std::vector<Sample>& rows, int pol)
{
    Diagnostics result{NAN,NAN,NAN,NAN,NAN};
    if (rows.empty()) return result;
    long double area = 0, moment = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const double v = rows[i][0], s = rows[i][pol+1];
        const double left = i ? rows[i-1][0] : v;
        const double right = i+1 < rows.size() ? rows[i+1][0] : v;
        if (rows.size() > 1) {
            const long double weighted = std::abs(right-left) * .5L * s;
            area += weighted;
            moment += weighted * v;
        }
        if (std::isfinite(s) && (std::isnan(result[1]) || s > result[1] ||
                                 (s == result[1] && v < result[2]))) {
            result[1] = s;
            result[2] = v;
        }
    }
    result[0] = rows.size()>1 ? area : NAN;
    if (std::isfinite(area) && area != 0) result[4] = moment/area;
    if (!(result[1] > 0)) return result;
    const double half = result[1]/2;
    double below = -INFINITY, above = INFINITY;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        const double a = rows[i-1][pol+1]-half, b = rows[i][pol+1]-half;
        if (!std::isfinite(a) || !std::isfinite(b) || a*b > 0 || a == b) continue;
        const double v = (rows[i-1][0]*b - rows[i][0]*a)/(b-a);
        if (v < result[2]) below = std::max(below, v);
        if (v > result[2]) above = std::min(above, v);
    }
    if (std::isfinite(above-below)) result[3] = above-below;
    return result;
}

void verify(spectral_container& data, Selection selection, bool iso, char delimiter, bool archive)
{
    const bool full = selection.mode == Selection::Mode::FullNative;
    const std::string stem = std::string(full ? "full" : "bounded") + (iso ? "-iso" : "");
    const std::string ext = delimiter ? ".csv" : ".txt";
    const auto path = stem+ext;
    const auto integrated = stem+"-integral"+ext;
    data.setExportFormat(delimiter ? Format::Csv : Format::Text, delimiter);
    data.setIncludeVelocityInfo(true);
    spectral_container::DynamicExportSummary summary;
    timed(path, [&] {
        summary = data.saveNativeDynamicSpectrum(1, data.size(), selection, iso, path);
    });
    require(summary.destination == path && summary.selected == data.size() &&
            summary.selection == selection, "Summary identity");
    std::cout << "bytes " << fs::file_size(path) << " rows " << summary.rows
              << " full " << summary.fullyCovered << " partial " << summary.partial.size()
              << " empty " << summary.empty.size() << '\n';
    std::shared_ptr<const spectral_container::IntegrationResult> result;
    timed("cold integration and export", [&] {
        result = data.integrationResult(selection);
        data.exportIntegration(*result, iso, stem+"-plain"+ext);
    });
    timed("cached integration with diagnostics", [&] {
        data.exportIntegration(*result, iso, integrated, true);
    });
    std::ifstream samples(path), integrals(integrated), plain(stem+"-plain"+ext);
    const auto header = delimiter ? next(samples,delimiter) : Fields{};
    const auto names = delimiter ? next(integrals,delimiter) : Fields{};
    if (delimiter) {
        const auto old = next(plain,delimiter);
        require(names.size() == old.size()+21 && std::equal(old.begin(),old.end()-21,names.begin()) &&
                std::equal(old.end()-21,old.end(),names.end()-21) &&
                names[old.size()-21].find("I_peak_flux") == 0 &&
                names[old.size()-1] == "emission_threshold_sigma" && names[old.size()]=="requested_model",
                "Appended CSV schema");
    }
    const std::size_t units = data.mixedUnits() ? (delimiter ? 5 : 4) : 0;
    std::uint64_t total = 0;
    std::size_t partial = 0, empty = 0, minimum = SIZE_MAX, maximum = 0;
    Diagnostics differences{};
    for (std::size_t i = 0; i < data.size(); ++i) {
        const auto& obs = data.observation(i);
        const auto& axis = obs.velocityKmPerSecond;
        std::ifstream single;
        if (!archive) {
            data.saveSpectrum(i+1, "single"+ext);
            single.open("single"+ext);
            if (delimiter) next(single,delimiter);
        }
        std::vector<Sample> rows;
        for (std::size_t j = 0; j < axis.size(); ++j) {
            const auto reference = archive ? Fields{} : next(single,delimiter);
            if (!full && (axis[j] < selection.lower || axis[j] > selection.upper)) continue;
            const auto fields = next(samples,delimiter);
            require(fields.size() == 13+iso+units && (!delimiter || header.size()==fields.size()),
                    "Sample column count");
            require(std::stoul(fields[0]) == i+1 && (!iso || fields[1]==obs.isoTime) &&
                    std::stod(fields[1+iso]) == obs.mjd && std::stod(fields[2+iso]) == obs.decimalYear,
                    "Epoch identity or time");
            require(std::stod(fields[3+iso]) == obs.channels[j] && std::stod(fields[4+iso]) == axis[j],
                    "Native boundary, order or channel identity");
            Sample sample{std::stod(fields[4+iso])};
            for (int p = 0; p < 4; ++p) {
                sample[p+1] = std::stod(fields[5+iso+2*p]);
                require(same(sample[p+1], obs.flux[p][j]) &&
                        std::stod(fields[6+iso+2*p]) == obs.rms[p], "Amplitude or RMS mismatch");
                if (units) require(fields[13+iso+p] == obs.displayUnit(p), "Native unit mismatch");
            }
            if (!archive) {
                for (int k = 0; k < 10; ++k) {
                    const auto a = std::stod(reference.at(k)), b = std::stod(fields[3+iso+k]);
                    require(same(a,b) || std::abs(a-b) <= 5.01e-8, "Single Spectrum mismatch");
                }
            }
            rows.push_back(sample);
        }
        total += rows.size();
        minimum = std::min(minimum, rows.size());
        maximum = std::max(maximum, rows.size());
        const auto fields = next(integrals,delimiter);
        const auto original = next(plain,delimiter);
        const int offset = 10 + iso + units;
        require(fields.size() == original.size()+21 && std::stod(fields[original.size()-1]) == 5. &&
                std::equal(original.begin(),original.end()-21,fields.begin()) &&
                std::equal(original.end()-21,original.end(),fields.end()-21)
                && (!delimiter || names.size() == fields.size()), "Integration prefix or column count");
        const auto bounds = std::minmax_element(axis.begin(),axis.end());
        const bool clipped = !full && (selection.lower < *bounds.first || selection.upper > *bounds.second);
        const std::string status = rows.empty() ? "unavailable" : full ? "full_native" : clipped ? "partial" : "covered";
        require(std::stoul(fields.at(offset+5)) == rows.size() && fields.at(offset+6)==status, "Coverage");
        if (rows.empty() || clipped) {
            const auto& entry = rows.empty() ? summary.empty.at(empty++) : summary.partial.at(partial++);
            require(entry.number == int(i+1) && entry.mjd == obs.mjd, "Summary epoch");
        }
        if (!rows.empty()) {
            require(std::stod(fields[offset+3]) == std::min(rows.front()[0], rows.back()[0]) &&
                    std::stod(fields[offset+4]) == std::max(rows.front()[0], rows.back()[0]), "Integral endpoints");
        }
        for (int p = 0; p < 4; ++p) {
            auto expected = reconstruct(rows,p);
            if (!std::isfinite(obs.rms[p]) || (p!=StokesV && (expected[1]<=0 || expected[1]<5*obs.rms[p])) ||
                std::all_of(rows.begin(),rows.end(),[p](const auto& r){return r[p+1]==0.;}))
                expected[2]=expected[3]=expected[4]=NAN;
            for (int k = 0; k < 5; ++k) {
                const double actual = std::stod(fields.at(k ? offset+6+p*5+k : 2+iso+2*p));
                if (same(actual, expected[k])) continue;
                const double error = std::abs(actual-expected[k]);
                // Seven fixed decimals for legacy M0. Double sums vs long
                // double nodal weights, including cancellation in signed V.
                const double tolerance = k == 0 ? 5.01e-8 : k == 4 ? 1e-10 * std::max(1.,std::abs(actual)) :
                                         k == 3 ? 1e-12 : 0.;
                require(std::isfinite(error) && error <= tolerance,
                        "Reconstruction epoch " + std::to_string(i+1) + " pol " + std::to_string(p) +
                        " field " + std::to_string(k) + " got " + std::to_string(actual) +
                        " expected " + std::to_string(expected[k]));
                differences[k] = std::max(differences[k],error);
            }
        }
    }
    require(next(samples,delimiter).empty() && next(integrals,delimiter).empty() &&
            total==summary.rows && empty==summary.empty.size() && partial==summary.partial.size() &&
            data.size()-empty==summary.contributing && data.size()-empty-partial==summary.fullyCovered,
            "Excess rows or summary totals");
    std::cout << "channels " << minimum << " to " << maximum << " maximum differences";
    for (double d : differences) std::cout << ' ' << d;
    std::cout << '\n';
}

void synthetic()
{
    const std::vector<std::vector<double>> axes{
        {10,11,12,13,14,15,16,17}, {-3,-2,-1,0,1,2,3}, {2,1.375,0,-1,-2},
        {-1.25,0,0.7500000000000001,4}, {-3,2}, {-9,-5}, {-4,-3,3,4}};
    std::vector<Observation> records;
    for (const auto& axis : axes) {
        Observation obs;
        obs.mjd = 50000.123456789 + records.size();
        obs.isoTime = "1995-10-1"+std::to_string(records.size())+"T02:57:47";
        obs.decimalYear = 1995.75 + records.size()/365.;
        obs.source = "synthetic";
        obs.intensityUnit = records.empty() ? "" : records.size()==2 ? "Jy" : "K";
        obs.velocityKmPerSecond = axis;
        std::vector<double> channels(axis.size());
        std::iota(channels.begin(),channels.end(),1.);
        obs.channels = channels;
        for (int p = 0; p < 4; ++p) {
            std::vector<double> row;
            for (double v : axis) {
                if (p == 0) row.push_back(4-2*std::abs(v));
                if (p == 1) row.push_back(v);
                if (p == 2) row.push_back(6-4*std::abs(v+1));
                if (p == 3) row.push_back(-1.125-v*v);
            }
            if (records.size()==3 && p==3) row[1] = NAN;
            obs.flux[p] = row;
            obs.rms[p] = .1234567890123456 + p;
        }
        records.push_back(std::move(obs));
    }
    spectral_container data(records);
    const auto interval = Selection::velocity(-2,2);
    for (const auto selection : {interval, Selection::full()})
        for (bool iso : {false,true})
            for (char delimiter : {'\0', iso ? ';' : ','})
                verify(data, selection, iso, delimiter, false);
    const auto subset = data.saveNativeDynamicSpectrum(3,5,interval,false,"subset.csv");
    std::ifstream sub("subset.csv");
    next(sub,';');
    require(subset.selected == 3 && next(sub,';').at(0) == "3", "Subset renumbered");
    const auto unchanged = fs::file_size("subset.csv");
    const auto none = data.saveNativeDynamicSpectrum(1,7,Selection::velocity(20,21),false,"subset.csv");
    require(!none.rows && none.empty.size()==7 && fs::file_size("subset.csv")==unchanged, "Empty overwrite");
    auto reject = [](auto operation) {
        try { operation(); } catch (const std::invalid_argument&) { return; }
        throw std::runtime_error("Expected validation failure");
    };
    for (auto invalid : {Selection::velocity(1,-1),Selection::velocity(NAN,0),
                         Selection::velocity(0,INFINITY),Selection::channels(1,2)})
        reject([&]{data.saveNativeDynamicSpectrum(1,7,invalid,false,"bad.csv");});
    reject([&]{data.saveNativeDynamicSpectrum(0,7,interval,false,"bad.csv");});
    reject([&]{data.saveDynamicSpectrumToFile(1,7,1,8,false,"bad.csv");});
    reject([&]{data.saveDynamicSpectrumToFile(1,7,1,2,false,"bad.csv");});
    require(!fs::exists("bad.csv"), "Invalid export created output");
    records[0].velocityKmPerSecond = {0,1,2,3,3,5,6,7};
    reject([&]{spectral_container invalid(records);});
    spectral_container homogeneous({records[1],records[1],records[1]});
    homogeneous.setExportFormat(Format::Csv,',');
    homogeneous.saveDynamicSpectrumToFile(2,3,2,6,false,"legacy.csv");
    std::ifstream legacy("legacy.csv");
    require(next(legacy,',').at(5)=="I (K)" && next(legacy,',').at(0)=="1", "Legacy schema");
    homogeneous.exportIntegration(*homogeneous.integrationResult(interval),false,"known.csv",true);
    std::ifstream known("known.csv");
    require(next(known,',').at(10)=="I_peak_flux (K)" && next(known,',').size()==31+21, "Peak unit");
}

void monitoring(const Fields& inputs)
{
    spectral_container data;
    timed("load", [&]{ data.load(inputs); });
    std::set<std::vector<double>> grids;
    for (const auto& obs : data.observations()) grids.insert(obs.velocityKmPerSecond.values());
    const auto& first = data.observation(0);
    const auto& last = data.observation(data.size()-1);
    std::cout << "inputs " << inputs.size() << " admitted " << data.size() << " grids " << grids.size()
              << " from " << first.isoTime << ' ' << first.mjd << " to " << last.isoTime << ' ' << last.mjd << '\n';
    verify(data,Selection::velocity(-8,3),true,',',true);
    verify(data,Selection::full(),true,',',true);
    spectral_container uniform(std::vector<Observation>(256,first));
    uniform.setExportFormat(Format::Csv,',');
    timed("legacy homogeneous", [&]{
        uniform.saveDynamicSpectrumToFile(1,256,1,first.channels.size(),true,"homogeneous-legacy.csv");
    });
    timed("native homogeneous", [&]{
        uniform.saveNativeDynamicSpectrum(1,256,Selection::full(),true,"homogeneous-native.csv");
    });
}
} // namespace

int main(int argc, char** argv)
{
    try {
        require(argc >= 2, "Usage: test_native_exports NEW_OUTPUT_DIRECTORY [ABSOLUTE_FITS_PATHS...]");
        require(fs::create_directory(argv[1]), "Use a fresh output directory");
        fs::current_path(argv[1]);
        std::cout << std::setprecision(17) << std::unitbuf;
        if (argc == 2) synthetic();
        else monitoring(Fields(argv+2,argv+argc));
        std::cout << "Native export reconstruction passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
