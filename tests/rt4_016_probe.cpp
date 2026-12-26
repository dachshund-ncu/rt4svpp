// RT4-016. Input rows and calendar oracle produced by rt4-docs.
#include "data/observation_io.h"
#include "data/time_series_analysis.h"
#include "UI/decimal_year_axis.h"
#include <QDateTime>
#include <QTimeZone>
#include <cassert>
#include <cmath>
#include <iomanip>
#include <iostream>

namespace ts = time_series;

static auto period(double start)
{
    auto input = std::make_shared<spectral_container::VelocityAverage>();
    input->mode = spectral_container::VelocityAverage::Mode::NearestVelocity;
    input->intensityUnit = "K";
    for (int i = 0; i <= 80; ++i) {
        spectral_container::VelocityAverageEpoch row{};
        row.mjd = start + i;
        row.observationNumber = i + 1;
        row.flux.fill(5. + std::sin(i * std::acos(-1.) / 4.));
        row.rms.fill(.1);
        input->epochs.push_back(row);
    }
    const auto p = ts::prepare(input, StokesI, {start, start + 80., true, false, 0.});
    const auto result = ts::scan(p, {.05, .2, .0025, 61}, 1);
    const double days = 1. / result.trials.at(result.peaks.at(0)).frequency;
    assert(std::abs(days - 8.) < 1e-10);
    const auto fold = ts::fold(p, days, start);
    const auto norm = ts::normalizeCycles(p, days, start);
    std::vector<double> values;
    for (const auto& trial : result.trials) values.push_back(trial.power);
    for (std::size_t i = 0; i < 80; ++i) {
        assert(fold.at(i).phase == (i % 8) / 8.);
        assert(std::isfinite(norm.rows.at(i).value));
        values.push_back(norm.rows[i].value);
    }
    return values;
}

int main()
{
    assert(period(51544.) == period(65402.));
    std::vector<Observation> rows;
    std::string path, iso;
    qint64 seconds, millis;
    double mjd;
    std::cout << std::setprecision(17);
    while (std::cin >> path >> iso >> seconds >> millis >> mjd) {
        if (iso == "invalid") {
            try { observation_io::read(path); }
            catch (const std::runtime_error& e) {
                if (std::string(e.what()).find("DATE-OBS") != std::string::npos) continue;
                throw;
            }
            throw std::runtime_error("Invalid UTC was accepted");
        }
        auto row = observation_io::read(path);
        assert(row.isoTime == iso && std::abs(row.mjd - mjd) < 1.5e-11);
        const auto day = QDate::fromString(QString::fromStdString(iso.substr(0, 10)), Qt::ISODate);
        assert(day.isValid());
        const auto year = decimal_year_axis::year(row.mjd);
        assert(std::abs(decimal_year_axis::time(year) - row.mjd) < 1.1e-10);
        if (iso.substr(17, 2) != "60") {
            const auto time = QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::utc());
            assert(time.date() == day && time.toSecsSinceEpoch() == seconds);
            assert(time.addMSecs(millis).toMSecsSinceEpoch() == seconds * 1000 + millis);
            const auto elapsed = day.dayOfYear() + (seconds - QDate(1970, 1, 1).daysTo(day) * 86400LL
                                                     + millis / 1000.) / 86400.;
            assert(std::abs(row.decimalYear - day.year() - elapsed / (day.daysInYear() + .25)) < 4e-11);
        }
        std::cout << path << ' ' << row.mjd << ' ' << row.jd << ' ' << year << '\n';
        rows.push_back(std::move(row));
    }
    assert(rows.size() > 25);
    spectral_container data(rows);
    data.setExportFormat(spectral_container::ExportFormat::Csv, ',');
    data.averageOverVelocity4Pols(538, 538, true, "desktop.csv");
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b){return a.mjd < b.mjd;});
    assert(data.size() == rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i)
        assert(data.observation(i).filename == rows[i].filename);
}
