#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "observation_io.h"
#include "spectral_analysis.h"

#include <CCfits/CCfits>
#include <fitsio.h>

#include <algorithm>
#include <cctype>
#include <random>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace observation_io {

namespace {

namespace fs = std::filesystem;
constexpr int avrChannelCount = 2048;
constexpr std::array<int, polarizationCount> avrOffsets{17, 287, 557, 827};
constexpr int avrRowsPerPolarization = 250;
constexpr int avrSamplesPerRow = 8;

enum class InputKind { Fits, Avr, Text };

InputKind classify(const fs::path& path)
{
    if (!fs::is_regular_file(path))
        throw std::runtime_error("Cannot open input file: " + path.u8string());
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open input file: " + path.u8string());

    std::array<char, 2880> prefix{};
    input.read(prefix.data(), prefix.size());
    const std::string bytes(prefix.data(), static_cast<std::size_t>(input.gcount()));
    if (bytes.compare(0, 9, "SIMPLE  =") == 0 ||
        (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0x1f &&
         static_cast<unsigned char>(bytes[1]) == 0x8b))
        return InputKind::Fits;
    if (const auto start = bytes.find_first_not_of(" \t\r\n");
        start != std::string::npos && bytes.compare(start, 3, "???") == 0 &&
        (bytes.size() == start + 3 || std::isspace(static_cast<unsigned char>(bytes[start + 3]))))
        return InputKind::Avr;

    const auto lowercase = [](std::string value) {
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char character) { return std::tolower(character); });
        return value;
    };
    const auto extension = lowercase(path.extension().u8string());
    if (extension == ".fits" || extension == ".fit" || extension == ".fts" || extension == ".fz")
        return InputKind::Fits;
    const auto stem = lowercase(path.stem().u8string());
    if (extension == ".avr" ||
        (extension == ".dat" && stem.size() >= 3 && stem.compare(stem.size() - 3, 3, "avr") == 0))
        throw std::runtime_error("Missing AVR signature: " + path.u8string());
    if (std::any_of(bytes.begin(), bytes.end(), [](unsigned char character) {
            return character < 32 && character != '\n' && character != '\r' && character != '\t';
        }))
        throw std::runtime_error("Unrecognized binary observation: " + path.u8string());
    return InputKind::Text;
}

std::vector<std::string> readLines(const fs::path& path)
{
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error("Cannot open " + path.u8string());
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(line);
    }
    if (!file.eof() || file.bad())
        throw std::runtime_error("Cannot read " + path.u8string());
    return lines;
}

std::istringstream numberStream(const std::string& text)
{
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    return input;
}

template <std::size_t Count>
std::array<double, Count> readNumbers(const std::string& text, const char* field)
{
    auto input = numberStream(text);
    std::array<double, Count> values{};
    for (auto& value : values) {
        if (!(input >> value) || !std::isfinite(value))
            throw std::runtime_error(std::string("Invalid AVR ") + field);
    }
    return values;
}

void setDate(Observation& observation, double fractionalDay)
{
    const auto [year, month, day, hour, minute, second] = observation.dateTime;
    if (year < 1 || year > 9999 || month < 1 || month > 12 ||
        day < 1 || day > 31 || hour < 0 || hour >= 24 ||
        minute < 0 || minute >= 60 || second < 0 || second >= 61 ||
        std::trunc(year) != year || std::trunc(month) != month || std::trunc(day) != day ||
        std::trunc(hour) != hour || std::trunc(minute) != minute)
        throw std::runtime_error("Invalid observation date: " + observation.isoTime);

    const int calendarYear = static_cast<int>(year);
    const bool leapYear = calendarYear % 4 == 0 && (calendarYear % 100 != 0 || calendarYear % 400 == 0);
    const std::array<int, 12> calendarDays{31, leapYear ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const int monthIndex = static_cast<int>(month) - 1;
    if (day > calendarDays[monthIndex])
        throw std::runtime_error("Invalid observation date: " + observation.isoTime);

    const double adjustedYear = month <= 2 ? year - 1. : year;
    const double adjustedMonth = month <= 2 ? month + 12. : month;
    const double century = std::trunc(adjustedYear / 100.);
    const bool gregorian = year > 1582. || (year == 1582. && (month > 10. || (month == 10. && day >= 15.)));
    const double correction = gregorian ? 2. - century + std::trunc(century / 4.) : 0.;
    observation.jd = correction + std::trunc(365.25 * adjustedYear) +
                     std::trunc(30.6001 * (adjustedMonth + 1.)) + fractionalDay + 1720994.5;
    observation.mjd = observation.jd - 2400000.5;

    // Preserve the historical decimal-year convention used in text and CSV exports.
    const bool decimalLeapYear = calendarYear % 4 == 0 &&
                                 (calendarYear % 100 != 0 || calendarYear % 400 != 0);
    double elapsed = 0.;
    for (int index = 0; index < monthIndex; ++index)
        elapsed += index == 1 ? (decimalLeapYear ? 29 : 28) : calendarDays[index];
    elapsed += fractionalDay;
    observation.decimalYear = year + elapsed / (decimalLeapYear ? 366.25 : 365.25);
}

std::array<double, 6> parseFitsDate(const std::string& date)
{
    if (date.size() < 19 || date[4] != '-' || date[7] != '-' ||
        (date[10] != 'T' && date[10] != ' ') || date[13] != ':' || date[16] != ':')
        throw std::runtime_error("Invalid FITS DATE-OBS: " + date);

    const auto digits = [&](std::size_t start, std::size_t length) {
        const auto field = date.substr(start, length);
        if (field.find_first_not_of("0123456789") != std::string::npos)
            throw std::runtime_error("Invalid FITS DATE-OBS: " + date);
        return static_cast<double>(std::stoi(field));
    };
    double seconds = digits(17, 2);
    std::size_t end = date.back() == 'Z' ? date.size() - 1 : date.size();
    if (end > 19) {
        if (date[19] != '.' || end == 20 ||
            date.substr(20, end - 20).find_first_not_of("0123456789") != std::string::npos)
            throw std::runtime_error("Invalid FITS DATE-OBS: " + date);
        auto input = numberStream(date.substr(17, end - 17));
        input >> seconds;
    }
    return {digits(0, 4), digits(5, 2), digits(8, 2), digits(11, 2), digits(14, 2), seconds};
}

std::string avrDate(const std::array<double, 6>& dateTime)
{
    std::ostringstream output;
    output << std::setfill('0') << std::setw(4) << static_cast<int>(dateTime[0]);
    constexpr std::array<char, 5> separators{'-', '-', 'T', ':', ':'};
    for (std::size_t index = 1; index < dateTime.size(); ++index)
        output << separators[index - 1] << std::setw(2) << static_cast<int>(dateTime[index]);
    return output.str();
}

void setAxes(Observation& observation, double velocity, std::size_t count)
{
    constexpr double speedOfLight = 299792.458; // km/s
    const double rest = observation.restFrequencyMHz;
    const double bandwidth = observation.bandwidthMHz;
    if (!std::isfinite(velocity) || std::abs(velocity) >= speedOfLight || rest <= 0. || bandwidth <= 0.)
        throw std::runtime_error("Invalid rest frequency, bandwidth or tracking velocity");

    const double beta = velocity / speedOfLight;
    const double gamma = 1. / std::sqrt(1. - beta * beta);
    const double centre = rest * (gamma * (1. - beta));
    const double start = centre - bandwidth / 2.;
    const double step = bandwidth / count;

    std::vector<double> channels(count), velocities(count);
    for (std::size_t channel = 0; channel < count; ++channel) {
        const double frequency = start + (count - 1 - channel) * step;
        channels[channel] = channel + 1;
        velocities[channel] = -speedOfLight * (frequency / rest - 1.);
    }
    observation.channels = SharedAxis(std::move(channels));
    observation.velocityKmPerSecond = SharedAxis(std::move(velocities));
}

std::string formatPosition(const std::array<double, 6>& coordinates, std::size_t start,
                           const std::array<char, 3>& units)
{
    std::ostringstream output;
    output << std::setfill('0');
    if (coordinates[start] < 0.)
        output << '-';
    for (std::size_t index = 0; index < units.size(); ++index) {
        const double value = std::abs(coordinates[start + index]);
        if (value > 360.)
            throw std::runtime_error("Invalid AVR sky position");
        output << std::setw(2) << static_cast<int>(value) << units[index];
    }
    return output.str();
}

void setSource(Observation& observation, std::string source)
{
    source.erase(std::remove(source.begin(), source.end(), ' '), source.end());
    if (source.empty() || source.find_first_not_of("\t\r\n") == std::string::npos)
        throw std::runtime_error("Missing observation source name");
    observation.source = std::move(source);
}

void readAvr(Observation& observation)
{
    const auto lines = readLines(fs::u8path(observation.absolutePath));
    if (lines.size() < avrOffsets.back() + avrRowsPerPolarization)
        throw std::runtime_error("Truncated AVR observation");

    const auto pointing = readNumbers<4>(lines[3], "pointing");
    const auto coordinates = readNumbers<6>(lines[1], "sky position");
    const auto tuning = readNumbers<5>(lines[10], "tuning");
    const auto time = readNumbers<3>(lines[13], "time");
    const auto& date = lines[4];
    if (date.size() < 10 || date.substr(4, 6).find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error("Invalid AVR date");
    observation.dateTime = {2000. + std::stoi(date.substr(8, 2)), std::stod(date.substr(6, 2)),
                            std::stod(date.substr(4, 2)), time[0], time[1], time[2]};
    const double day = observation.dateTime[2] + (time[0] + time[1] / 60. + time[2] / 3600.) / 24.;
    setDate(observation, day);
    observation.isoTime = avrDate(observation.dateTime);

    // The header count may describe the 2000 recorded samples or the padded grid.
    if (tuning[0] != avrChannelCount && tuning[0] != avrChannelCount - 2 * maskedEdgeChannels)
        throw std::runtime_error("Unsupported AVR channel count");

    observation.format = ObservationFormat::Avr;
    observation.azimuth = pointing[0] + pointing[1] / 60.;
    observation.elevation = pointing[2] + pointing[3] / 60.;
    observation.zenithDistance = 90. - observation.elevation;
    observation.systemTemperature = readNumbers<1>(lines[6], "system temperature")[0];
    observation.systemicVelocityKmPerSecond = tuning[3];
    observation.restFrequencyMHz = tuning[4];
    observation.bandwidthMHz = tuning[1];
    setSource(observation, lines[11]);
    setAxes(observation, tuning[3], avrChannelCount);

    for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
        auto& flux = observation.flux[pol].writable();
        flux.resize(avrChannelCount, 0.);
        std::size_t channel = maskedEdgeChannels;
        for (int row = 0; row < avrRowsPerPolarization; ++row) {
            auto input = numberStream(lines[avrOffsets[pol] + row]);
            for (int sample = 0; sample < avrSamplesPerRow; ++sample) {
                double value;
                if (!(input >> value) || !std::isfinite(value))
                    throw std::runtime_error("Invalid or missing AVR polarization sample at line " +
                                             std::to_string(avrOffsets[pol] + row + 1));
                flux[channel++] = value / 1000.;
            }
            input >> std::ws;
            if (!input.eof())
                throw std::runtime_error("Extra data in AVR sample row");
        }
    }

    observation.equinox = 2000.;
    observation.rightAscension = formatPosition(coordinates, 0, {'h', 'm', 's'});
    observation.declination = formatPosition(coordinates, 3, {'d', 'm', 's'});
    observation.frequencyBeginMHz = tuning[4] - tuning[1] / 2.;
    observation.frequencyEndMHz = tuning[4] + tuning[1] / 2.;
    observation.molecule = "--------";
}

// The decoder uses only per-file CFITSIO handles. CCfits has mutable
// process-wide state and is deliberately not called from decoder threads.
class MissingFitsKeyword : public std::runtime_error
{
public:
    explicit MissingFitsKeyword(const char* key)
        : std::runtime_error(std::string("Missing FITS keyword ") + key) {}
};

void checkFits(int status)
{
    if (!status) return;
    char message[FLEN_STATUS]{};
    fits_get_errstatus(status, message);
    // A reentrant CFITSIO maintains a per-thread error stack.
    fits_clear_errmsg();
    throw std::runtime_error(std::string("FITS Error: ") + message);
}

char fitsKeywordType(fitsfile* file, const char* key)
{
    char raw[FLEN_VALUE]{};
    int status = 0;
    fits_read_keyword(file, key, raw, nullptr, &status);
    if (status == KEY_NO_EXIST) {
        fits_clear_errmsg();
        throw MissingFitsKeyword(key);
    }
    checkFits(status);
    char type = 0;
    fits_get_keytype(raw, &type, &status);
    checkFits(status);
    return type;
}

std::string fitsString(fitsfile* file, const char* key)
{
    char text[FLEN_VALUE]{};
    int status = 0;
    fits_read_key(file, TSTRING, key, text, nullptr, &status);
    checkFits(status);
    return text;
}

double readFitsNumber(fitsfile* file, const char* key)
{
    const auto type = fitsKeywordType(file, key);
    double value;
    if (type == 'C') {
        // Historical numeric-string fallback uses a classic locale and
        // requires the complete value, not just a numeric prefix.
        auto input = numberStream(fitsString(file, key));
        if (!(input >> value))
            throw std::runtime_error(std::string("Invalid FITS keyword ") + key);
        input >> std::ws;
        if (!input.eof())
            throw std::runtime_error(std::string("Invalid FITS keyword ") + key);
    } else if (type == 'I' || type == 'F') {
        int status = 0;
        fits_read_key(file, TDOUBLE, key, &value, nullptr, &status);
        checkFits(status);
    } else {
        throw std::runtime_error(std::string("Invalid FITS keyword ") + key);
    }
    if (!std::isfinite(value))
        throw std::runtime_error(std::string("Nonfinite FITS keyword ") + key);
    return value;
}

double optionalFitsNumber(fitsfile* file, const char* key, double fallback = 0.)
{
    try {
        return readFitsNumber(file, key);
    } catch (const MissingFitsKeyword&) {
        return fallback;
    }
}

std::string readFitsText(fitsfile* file, const char* key)
{
    const auto type = fitsKeywordType(file, key);
    if (type == 'C') return fitsString(file, key);
    if (type == 'I') {
        // Preserve the legacy integer-to-text conversion without passing
        // through a floating formatting step (which would round long IDs).
        LONGLONG value = 0;
        int status = 0;
        fits_read_key(file, TLONGLONG, key, &value, nullptr, &status);
        checkFits(status);
        return std::to_string(value);
    }
    if (type == 'F') {
        // CCfits also permits numeric real keywords to be read as strings.
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << readFitsNumber(file, key);
        return output.str();
    }
    throw std::runtime_error(std::string("Invalid FITS keyword ") + key);
}

// A missing unit is routine for historical observations. Avoid throwing
// CCfits exceptions for every missing card, and require actual string cards.
std::string readFitsUnit(fitsfile* file, const std::string& key)
{
    char raw[FLEN_VALUE]{};
    int status = 0;
    fits_read_keyword(file, key.c_str(), raw, nullptr, &status);
    if (status == KEY_NO_EXIST) {
        fits_clear_errmsg();
        return {};
    }
    checkFits(status);
    char type = 0;
    fits_get_keytype(raw, &type, &status);
    checkFits(status);
    if (type != 'C')
        throw std::runtime_error("Expected a string intensity unit in " + key);
    char text[FLEN_VALUE]{};
    fits_read_key(file, TSTRING, key.c_str(), text, nullptr, &status);
    checkFits(status);
    const std::string value(text);
    const auto first = value.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string{} :
        value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

void readFits(Observation& observation)
{
    fitsfile* handle = nullptr;
    int status = 0;
    fits_open_diskfile(&handle, observation.absolutePath.c_str(), READONLY, &status);
    checkFits(status);
    const auto close = [](fitsfile* file) {
        int ignored = 0;
        fits_close_file(file, &ignored);
    };
    std::unique_ptr<fitsfile, decltype(close)> opened(handle, close);
    int hduType = 0;
    fits_movabs_hdu(handle, 2, &hduType, &status);
    checkFits(status);
    if (hduType != BINARY_TBL)
        throw std::runtime_error("FITS extension 1 must be a binary table");
    long count = 0;
    fits_get_num_rows(handle, &count, &status);
    checkFits(status);
    if (count <= 2 * static_cast<long>(maskedEdgeChannels) || count > std::numeric_limits<int>::max())
        throw std::runtime_error("Unsupported FITS channel count");

    observation.format = ObservationFormat::Fits;
    observation.systemicVelocityKmPerSecond = readFitsNumber(handle, "VSYS");
    observation.restFrequencyMHz = readFitsNumber(handle, "FREQ") / 1000000.;
    observation.bandwidthMHz = readFitsNumber(handle, "FRQ_RANG");
    observation.azimuth = optionalFitsNumber(handle, "AZ");
    observation.zenithDistance = optionalFitsNumber(handle, "Z");
    observation.elevation = 90. - observation.zenithDistance;
    try {
        const double first = readFitsNumber(handle, "TSYS1");
        const double second = readFitsNumber(handle, "TSYS2");
        observation.systemTemperature = (first + second) / 2.;
    } catch (const MissingFitsKeyword&) {
        observation.systemTemperature = optionalFitsNumber(handle, "TSYS");
    }
    observation.dopplerTotalKmPerSecond = readFitsNumber(handle, "DOPP_VTO");
    setSource(observation, readFitsText(handle, "OBJECT"));
    observation.isoTime = readFitsText(handle, "DATE-OBS");
    observation.dateTime = parseFitsDate(observation.isoTime);
    const auto [year, month, day, hour, minute, second] = observation.dateTime;
    setDate(observation, day + hour / 24. + minute / 24. / 60. + second / 24. / 3600.);
    setAxes(observation, observation.systemicVelocityKmPerSecond + observation.dopplerTotalKmPerSecond, count);

    std::array<int, 2> columns{};
    std::array<std::array<char, 6>, 2> names{{{"Pol 1"}, {"Pol 2"}}};
    for (std::size_t i = 0; i < columns.size(); ++i) {
        fits_get_colnum(handle, CASESEN, names[i].data(), &columns[i], &status);
        checkFits(status);
    }
    auto leftUnit = readFitsUnit(handle, "TUNIT" + std::to_string(columns[0]));
    auto rightUnit = readFitsUnit(handle, "TUNIT" + std::to_string(columns[1]));
    if (leftUnit.empty() || rightUnit.empty()) {
        const auto fallback = readFitsUnit(handle, "BUNIT");
        if (leftUnit.empty()) leftUnit = fallback;
        if (rightUnit.empty()) rightUnit = fallback;
    }
    if (leftUnit != rightUnit)
        throw std::runtime_error("Incompatible polarization intensity units (Pol 1: " +
                                 (leftUnit.empty() ? "undeclared" : leftUnit) + ", Pol 2: " +
                                 (rightUnit.empty() ? "undeclared" : rightUnit) + ")");
    observation.intensityUnit = leftUnit;
    for (std::size_t pol = Lhc; pol <= Rhc; ++pol) {
        const int column = columns[pol - Lhc];
        int typeCode = 0;
        long repeat = 0, width = 0;
        fits_get_coltype(handle, column, &typeCode, &repeat, &width, &status);
        checkFits(status);
        if (repeat != 1 || typeCode < 0)
            throw std::runtime_error("Expected scalar samples in FITS polarization column");
        // Direct native Float32 reads are lossless for unscaled E columns.
        // Scaled E, D, and other types retain the original physical TDOUBLE
        // decode, including its treatment of null values and scaling.
        int anyNull = 0;
        const auto decode = [&](auto& flux, int type) {
            using Value = typename std::decay_t<decltype(flux)>::value_type;
            Value nullValue = std::numeric_limits<Value>::quiet_NaN();
            fits_read_col(handle, type, column, 1, 1, count,
                          &nullValue, flux.data(), &anyNull, &status);
            checkFits(status);
            std::fill_n(flux.begin(), maskedEdgeChannels, Value{0});
            std::fill_n(flux.rbegin(), maskedEdgeChannels, Value{0});
            std::reverse(flux.begin(), flux.end());
        };
        if (typeCode == TFLOAT &&
            optionalFitsNumber(handle, ("TSCAL" + std::to_string(column)).c_str(), 1.0) == 1.0 &&
            optionalFitsNumber(handle, ("TZERO" + std::to_string(column)).c_str(), 0.0) == 0.0) {
            std::vector<float> flux(count);
            decode(flux, TFLOAT);
            observation.flux[pol] = SampleRow(std::move(flux));
        } else {
            auto& flux = observation.flux[pol].writable();
            flux.resize(count);
            decode(flux, TDOUBLE);
            if (typeCode == TFLOAT)
                observation.flux[pol].compactIfExact();
        }
    }
    spectral_analysis::deriveStokes(observation);

    observation.equinox = readFitsNumber(handle, "EQUINOX");
    observation.rightAscension = readFitsText(handle, "SRC_RA");
    observation.declination = readFitsText(handle, "SRC_DEC");
    observation.frequencyBeginMHz = readFitsNumber(handle, "FRQ_BEG");
    observation.frequencyEndMHz = readFitsNumber(handle, "FRQ_END");
    observation.dopplerSunKmPerSecond = readFitsNumber(handle, "DOPP_VSU");
    observation.dopplerObserverKmPerSecond = readFitsNumber(handle, "DOPP_VOB");
    observation.molecule = readFitsText(handle, "MOLECULE");
    fits_close_file(opened.release(), &status);
    checkFits(status);
}

class TemporaryDirectory
{
public:
    explicit TemporaryDirectory(const fs::path& parent)
    {
        std::random_device random;
        for (int attempt = 0; attempt < 10; ++attempt) {
            const auto candidate = parent / (".rt4sv-edit-" + std::to_string(random()));
            if (fs::create_directory(candidate)) {
                path = candidate;
                return;
            }
        }
        throw std::runtime_error("Cannot create a temporary directory for write-back");
    }

    ~TemporaryDirectory()
    {
        std::error_code error;
        fs::remove_all(path, error);
    }

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    fs::path path;
};

void writeFits(const fs::path& path, const Observation& observation)
{
    // Open the literal path with CFITSIO and check the write and close separately.
    fitsfile* handle = nullptr;
    int status = 0;
    fits_open_diskfile(&handle, path.u8string().c_str(), READWRITE, &status);
    if (status)
        throw CCfits::FitsError(status);
    const auto closeOnFailure = [](fitsfile* file) {
        int ignoredStatus = 0;
        fits_close_file(file, &ignoredStatus);
    };
    std::unique_ptr<fitsfile, decltype(closeOnFailure)> opened(handle, closeOnFailure);

    fits_movabs_hdu(handle, 2, nullptr, &status);
    const auto count = observation.channels.size() - 2 * maskedEdgeChannels;
    std::array<std::array<char, 6>, 2> names{{{"Pol 1"}, {"Pol 2"}}};
    for (std::size_t pol = Lhc; pol <= Rhc && status == 0; ++pol) {
        int column = 0;
        fits_get_colnum(handle, CASESEN, names[pol - Lhc].data(), &column, &status);
        const auto& flux = observation.flux[pol];
        std::vector<double> samples;
        samples.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            samples.push_back(flux[flux.size() - maskedEdgeChannels - 1 - i]);
        fits_write_col(handle, TDOUBLE, column, maskedEdgeChannels + 1, 1, count, samples.data(), &status);
    }
    if (status == 0) {
        int keywordStatus = 0;
        char card[FLEN_CARD];
        fits_read_card(handle, "CHECKSUM", card, &keywordStatus);
        if (keywordStatus == KEY_NO_EXIST) {
            keywordStatus = 0;
            fits_read_card(handle, "DATASUM", card, &keywordStatus);
        }
        if (keywordStatus == 0)
            fits_write_chksum(handle, &status);
        else if (keywordStatus != KEY_NO_EXIST)
            status = keywordStatus;
        else
            fits_clear_errmsg();
    }
    int closeStatus = 0;
    fits_close_file(opened.release(), &closeStatus);
    if (status || closeStatus)
        throw CCfits::FitsError(status ? status : closeStatus);
}

void writeAvr(const fs::path& original, const fs::path& copy, const Observation& observation)
{
    std::ifstream input(original, std::ios::binary);
    std::ofstream output(copy, std::ios::binary);
    if (!input || !output)
        throw std::runtime_error("Cannot open AVR write-back streams");

    std::size_t polarization = 0;
    int lineNumber = 0;
    std::string line;
    while (std::getline(input, line)) {
        if (polarization < polarizationCount && lineNumber >= avrOffsets[polarization]) {
            const int row = lineNumber - avrOffsets[polarization];
            const auto start = maskedEdgeChannels + row * avrSamplesPerRow;
            auto originalSamples = numberStream(line);
            std::ostringstream updated;
            updated.imbue(std::locale::classic());
            updated << std::fixed << std::setprecision(1);
            bool changed = false;
            for (int sample = 0; sample < avrSamplesPerRow; ++sample) {
                double originalSample;
                if (!(originalSamples >> originalSample))
                    throw std::runtime_error("Cannot verify original AVR sample");
                const double flux = observation.flux[polarization][start + sample];
                changed = changed || originalSample / 1000. != flux;
                updated << std::setw(sample == 0 ? 11 : 10) << flux * 1000.;
                if (updated.tellp() != 11 + sample * 10)
                    throw std::runtime_error("AVR sample exceeds the fixed-width field");
            }
            if (changed) {
                const bool carriageReturn = !line.empty() && line.back() == '\r';
                line = updated.str();
                if (carriageReturn)
                    line += '\r';
            }
            if (row + 1 == avrRowsPerPolarization)
                ++polarization;
        }
        output << line;
        if (!input.eof())
            output << '\n';
        ++lineNumber;
    }
    if (!input.eof() || input.bad() || polarization != polarizationCount)
        throw std::runtime_error("Cannot read original AVR observation");
    output.close();
    if (!output)
        throw std::runtime_error("Cannot write temporary AVR observation");
}

void verifyWrite(const Observation& expected, const Observation& saved)
{
    if (saved.format != expected.format || saved.isoTime != expected.isoTime ||
        saved.source != expected.source || saved.velocityKmPerSecond != expected.velocityKmPerSecond)
        throw std::runtime_error("Write-back verification found different observation metadata");

    // FITS scalar floating-point columns may store 32-bit samples. Check the
    // stored circular polarizations directly to avoid cancellation in Stokes V.
    const bool fits = expected.format == ObservationFormat::Fits;
    for (std::size_t pol = fits ? Lhc : StokesI; pol < polarizationCount; ++pol) {
        for (std::size_t channel = 0; channel < expected.channels.size(); ++channel) {
            const double before = expected.flux[pol][channel];
            const double after = saved.flux[pol][channel];
            const double scale = std::max(std::abs(before), std::abs(after));
            // AVR samples are written to one decimal place in milli-units.
            const double tolerance = fits ? std::numeric_limits<float>::epsilon() * scale :
                                            0.00005 + 2. * std::numeric_limits<double>::epsilon() * scale;
            if (std::abs(before - after) > tolerance)
                throw std::runtime_error("Write-back verification found an unrepresentable polarization sample");
        }
    }
}

void checkRevision(const fs::path& path, const Observation& observation)
{
    if (!fs::is_regular_file(path) || fs::last_write_time(path) != observation.fileTime ||
        fs::file_size(path) != observation.fileSize)
        throw std::runtime_error("Original observation changed on disk. Reload it before editing.");
}

} // namespace

bool supportsParallelReads()
{
    return fits_is_reentrant() != 0;
}

SelectionKind selectionKind(const fs::path& path)
{
    return classify(path) == InputKind::Text ? SelectionKind::List : SelectionKind::Files;
}

std::vector<fs::path> resolveInputs(const std::vector<fs::path>& selection, SelectionKind kind)
{
    if (selection.empty())
        throw std::invalid_argument("No observation inputs were selected.");
    if (kind == SelectionKind::Automatic)
        kind = selection.size() == 1 ? selectionKind(selection.front()) : SelectionKind::Files;
    if (kind == SelectionKind::Files)
        return selection;
    if (selection.size() != 1 || selectionKind(selection.front()) != SelectionKind::List)
        throw std::invalid_argument("Expected a text observation list: " + selection.front().u8string());

    const auto& list = selection.front();
    std::vector<fs::path> paths;
    const auto lines = readLines(list);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const auto& line = lines[index];
        if (line.find_first_not_of(" \t") == std::string::npos)
            continue;
        if (line.find('\0') != std::string::npos)
            throw std::runtime_error(list.u8string() + ": invalid path at line " + std::to_string(index + 1));
        paths.push_back((list.parent_path() / fs::u8path(line)).lexically_normal());
    }
    if (paths.empty())
        throw std::runtime_error("Observation list is empty: " + list.u8string());
    return paths;
}

Observation read(const std::filesystem::path& path)
{
    try {
        Observation observation;
        observation.absolutePath = path.u8string();
        observation.filename = path.filename().u8string();
        observation.fileTime = fs::last_write_time(path);
        observation.fileSize = fs::file_size(path);
        switch (classify(path)) {
        case InputKind::Fits: readFits(observation); break;
        case InputKind::Avr: readAvr(observation); break;
        case InputKind::Text: throw std::runtime_error("Expected a FITS or AVR observation");
        }
        spectral_analysis::validateObservation(observation);
        if (observation.fileTime != fs::last_write_time(path) || observation.fileSize != fs::file_size(path))
            throw std::runtime_error("Observation changed while it was being read");
        return observation;
    } catch (const std::exception& error) {
        throw std::runtime_error(path.u8string() + ": " + error.what());
    }
}

void write(Observation& observation)
{
    try {
        spectral_analysis::validateObservation(observation);
        if(spectral_analysis::hasMissingSamples(observation))
            throw std::invalid_argument("Write-back is unavailable for spectra containing missing samples.");
        const auto width = observation.channels.size();
        if ((observation.format == ObservationFormat::Fits && width <= 2 * maskedEdgeChannels) ||
            (observation.format == ObservationFormat::Avr && width != avrChannelCount))
            throw std::runtime_error("Unsupported observation channel count for write-back.");
        if (observation.fitsStokesEdited)
            throw std::runtime_error("FITS stores LHC and RHC. Recalculate I and V from LHC and RHC before saving.");

        const auto path = fs::canonical(fs::u8path(observation.absolutePath));
        checkRevision(path, observation);
        const auto permissions = fs::status(path).permissions();
        constexpr auto writeBits = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
        if ((permissions & writeBits) == fs::perms::none)
            throw std::runtime_error("Original observation is read-only.");
        const TemporaryDirectory temporary(path.parent_path());
        const auto copy = temporary.path / path.filename();
        if (observation.format == ObservationFormat::Fits) {
            fs::copy_file(path, copy);
            writeFits(copy, observation);
        } else {
            writeAvr(path, copy, observation);
        }
        auto saved = read(copy);
        verifyWrite(observation, saved);
        fs::permissions(copy, permissions);
        checkRevision(path, observation);
#ifdef _WIN32
        if (!MoveFileExW(copy.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw std::system_error(GetLastError(), std::system_category(), "Cannot replace observation");
#else
        fs::rename(copy, path);
#endif
        observation.flux = std::move(saved.flux);
        observation.fileTime = saved.fileTime;
        observation.fileSize = saved.fileSize;
        observation.samplesEdited = false;
    } catch (const CCfits::FitsException& error) {
        throw std::runtime_error(observation.absolutePath + ": " + error.message());
    } catch (const std::exception& error) {
        throw std::runtime_error(observation.absolutePath + ": " + error.what());
    }
}

} // namespace observation_io
