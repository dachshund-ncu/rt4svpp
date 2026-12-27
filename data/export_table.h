#ifndef RT4SVPP_EXPORT_TABLE_H
#define RT4SVPP_EXPORT_TABLE_H

#include <charconv>
#include <filesystem>
#include <array>
#include "observation.h"
#include "noise.h"
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <string>
#include <initializer_list>
#include <locale>
#include <ostream>
#include <string_view>

// A successful export includes the stream's final flush and close.
class ExportFile : public std::ofstream
{
public:
    explicit ExportFile(const std::string& path) : path_(path)
    {
        const auto nativePath = std::filesystem::u8path(path);
        if (std::filesystem::is_symlink(std::filesystem::symlink_status(nativePath)))
            throw std::runtime_error("Cannot write export through a symbolic link: " + path);
        open(nativePath, std::ios::binary);
        if (!*this)
            throw std::runtime_error("Cannot open export: " + path);
    }

    void finish()
    {
        close();
        if (!*this)
            throw std::runtime_error("Cannot write export: " + path_);
    }

private:
    std::string path_;
};

// Writes the same fields to a CSV table or to the existing fixed-width layout.
class ExportTable
{
public:
    ExportTable(std::ostream& output, char separator)
        : output(output), separator(separator)
    {
        if (isCsv())
            output.imbue(std::locale::classic());
    }

    bool isCsv() const { return separator != '\0'; }

    void columns(std::initializer_list<std::string_view> names)
    {
        for (const auto name : names)
            text(name);
    }

    // Preserve historical headings for undeclared intensities. Known units
    // annotate the existing fields without disturbing column order or data.
    void fluxColumns(const std::string& unit = {})
    {
        for (const auto* name : {"I", "I_error", "V", "V_error", "LHC", "LHC_error", "RHC", "RHC_error"})
            text(unit.empty() ? name : std::string(name) + " (" + unit + ")");
    }

    // Mixed tables preserve the native unit of each individual result.
    void unitColumns(bool integrated = false)
    {
        if (isCsv()) {
            columns({"I_unit", "V_unit", "LHC_unit", "RHC_unit"});
            if (!csvUnitStatus.empty()) text("amplitude_unit_status");
        } else output << "# Last four fields: I_unit V_unit LHC_unit RHC_unit"
                    << (integrated ? " (integrated amplitudes)" : "") << '\n';
    }

    void rowUnits(const std::array<std::string,4>& units, bool integrated = false)
    {
        for (auto unit : units) {
            if (integrated) unit += " km/s";
            if (isCsv()) text(unit);
            else output << std::quoted(unit) << ' ';
        }
        if (isCsv() && !csvUnitStatus.empty()) text(csvUnitStatus);
    }

    void unitWarning(const AmplitudeUnitSummary& summary)
    {
        if (!summary.mixed()) return;
        if (isCsv()) {
            csvUnitStatus = summary.conflicting
                ? (summary.undeclared ? "conflicting and missing; no conversion" : "conflicting; no conversion")
                : "declared and undeclared; no conversion";
        } else output << "# Amplitude unit warning: " << summary.warning() << '\n';
    }

    // Aggregate results cannot attach a single input declaration to each
    // channel. Preserve exact input epoch identity and circular declarations
    // in a mixed-only metadata preamble (also for CSV).
    void inputUnitProvenance(const AmplitudeUnitSummary& summary,
                             const std::vector<Observation>& observations, int first, int last)
    {
        if (!summary.mixed()) return;
        output << "# Amplitude unit warning: " << summary.warning() << '\n';
        output << "# Input units: epoch observation_path LHC_unit RHC_unit\n";
        for (int i=first-1; i<last; ++i) {
            const auto& record=observations.at(i);
            output << "# " << i+1 << ' ' << std::quoted(record.absolutePath) << ' '
                   << std::quoted(record.displayUnit(Lhc)) << ' ' << std::quoted(record.displayUnit(Rhc)) << '\n';
        }
    }

    void axisProvenance(const std::vector<Observation>& observations, std::size_t begin, std::size_t end)
    {
        if (isCsv() || begin >= end) return;
        const std::string_view first = observations.at(begin).inputAxis.convention;
        bool mixed = false;
        for (auto i = begin + 1; i < end; ++i)
            mixed |= first != observations.at(i).inputAxis.convention;
        output << "# velocity_axis = " << (mixed ? "mixed" : first) << '\n';
        if (mixed)
            for (auto i = begin; i < end; ++i)
                output << "# axis_epoch " << i+1 << ' ' << observations[i].inputAxis.convention << '\n';
    }

    void noiseProvenance(NoiseEstimator estimator, const std::array<int, 4>& windows,
                         bool commentPreamble = false)
    {
        if (estimator == NoiseEstimator::Clipped && (!isCsv() || commentPreamble)) {
            output << "# noise_estimator = " << noiseEstimatorId(estimator)
                   << "\n# Regional median/MAD, 3 sigma, up to 5 passes. See RMS CSV for per-epoch windows.\n";
            return;
        }
        if (estimator != NoiseEstimator::Pooled || (isCsv() && !commentPreamble))
            return;
        output << "# noise_estimator = " << noiseEstimatorId(estimator)
               << "\n# noise_region_policy = rt4svpp_native_noise_windows_v1 (one-based inclusive "
               << windows[0] << "–" << windows[1] << ", " << windows[2] << "–" << windows[3] << ")\n";
    }

    void intensityComment(const std::string& unit)
    {
        if (!isCsv() && !unit.empty())
            output << "# Intensity unit: " << unit << '\n';
    }

    void text(std::string_view value, int width = 0)
    {
        if (!isCsv()) {
            output << std::setw(width) << value << ' ';
            return;
        }

        separateField();
        if (value.find(separator) == std::string_view::npos &&
            value.find_first_of("\"\r\n") == std::string_view::npos) {
            output << value;
            return;
        }

        output << '"';
        for (const char character : value) {
            if (character == '"')
                output << '"';
            output << character;
        }
        output << '"';
    }

    void timeCoordinate(double value, int width)
    {
        if (!isCsv()) {
            number(value, width);
            return;
        }
        // Shortest round-trip representation, independent of flux precision.
        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof buffer, value);
        if (result.ec != std::errc{})
            throw std::runtime_error("Cannot format time coordinate");
        text(std::string_view(buffer, result.ptr - buffer));
    }

    template <typename Number>
    void number(Number value, int width, bool textPadding = true)
    {
        if (isCsv()) {
            separateField();
            output << value;
        } else {
            output << std::setw(width) << value;
            if (textPadding)
                output << ' ';
        }
    }

    void endRow()
    {
        output << '\n';
        firstField = true;
    }

private:
    void separateField()
    {
        if (!firstField)
            output << separator;
        firstField = false;
    }

    std::ostream& output;
    char separator;
    bool firstField = true;
    std::string csvUnitStatus;
};

#endif
