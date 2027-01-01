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

InputKind classify(const fs::path& path, bool* compressed = nullptr)
{
    if (!fs::is_regular_file(path))
        throw std::runtime_error("Cannot open input file: " + path.u8string());
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot open input file: " + path.u8string());

    std::array<char, 2880> prefix{};
    input.read(prefix.data(), prefix.size());
    const std::string bytes(prefix.data(), static_cast<std::size_t>(input.gcount()));
    const bool gzip = bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0x1f &&
                      static_cast<unsigned char>(bytes[1]) == 0x8b;
    if (compressed) *compressed = gzip;
    if (bytes.compare(0, 9, "SIMPLE  =") == 0 || gzip)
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

// Positive UTC leap days through 2016 (IERS Bulletin C history).
// Keep aligned with ERFA when a new leap second is announced.
bool utcLeapDay(int date)
{
    static constexpr int days[] = {
        19720630, 19721231, 19731231, 19741231, 19751231, 19761231, 19771231,
        19781231, 19791231, 19810630, 19820630, 19830630, 19850630, 19871231,
        19891231, 19901231, 19920630, 19930630, 19940630, 19951231, 19970630,
        19981231, 20051231, 20081231, 20120630, 20150630, 20161231
    };
    return std::binary_search(std::begin(days), std::end(days), date);
}

// Fractional UTC steps before 1972. ERFA dtf2d stretches the nominal
// day by DAT(next midnight) - 2*DAT(noon) + DAT(midnight), excluding drift.
double historicalUtcStep(int date)
{
    switch (date) {
    case 19591231: return .943482;
    case 19601231: return .005;
    case 19610731: return -.05;
    case 19631031: case 19640331: case 19640831: case 19641231:
    case 19650228: case 19650630: case 19650831: return .1;
    case 19680131: return -.1;
    case 19711231: return .107758;
    default: return 0.;
    }
}

void setDate(Observation& observation)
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
    const int date = calendarYear * 10000 + static_cast<int>(month * 100 + day);
    const bool leapDay = utcLeapDay(date);
    if (second >= 60. && !(leapDay && hour == 23 && minute == 59))
        throw std::runtime_error("Invalid UTC leap second: " + observation.isoTime);

    // Keep midnight integral until the final addition. Subtracting the
    // JD offset after adding seconds merges close observations.
    const double midnight = correction + std::trunc(365.25 * adjustedYear) +
                            std::trunc(30.6001 * (adjustedMonth + 1.)) + day + (1720994.5 - 2400000.5);
    const double seconds = hour * 3600. + minute * 60. + second;
    const double dayLength = leapDay ? 86401. : 86400. + historicalUtcStep(date);
    const double fraction = seconds / dayLength;
    observation.mjd = midnight + fraction;
    observation.jd = midnight + 2400000.5 + fraction;

    // UTC quasi-JD interval from January 1, using the unrounded calendar year.
    double elapsed = day - 1. + fraction;
    for (int index = 0; index < monthIndex; ++index)
        elapsed += calendarDays[index];
    observation.decimalYear = year + elapsed / (leapYear ? 366. : 365.);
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

std::string trimmed(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    value.resize(value.find_last_not_of(" \t\r\n") + 1);
    value.erase(0, first);
    return value;
}

MetadataValue numberText(std::string text)
{
    if (trimmed(text).empty()) return MetadataState::Empty;
    auto input = numberStream(text);
    double value = 0.;
    if (!(input >> value) || !std::isfinite(value)) return MetadataState::Malformed;
    input >> std::ws;
    return input.eof() ? MetadataValue(value) : MetadataValue(MetadataState::Malformed);
}

double numberOrNaN(const MetadataValue* value)
{
    const auto* number = value ? std::get_if<double>(value) : nullptr;
    return number ? *number : std::numeric_limits<double>::quiet_NaN();
}

SpectralAxis inputCalibration(const Observation& observation, double tracking, std::size_t n)
{
    const double rest = observation.restFrequencyMHz;
    const auto* policy = observation.metadataValue("RT4AXIS");
    const auto* ref = observation.metadataValue("RT4REF");
    if (policy && !std::holds_alternative<std::string>(*policy))
        throw std::runtime_error("Malformed RT4AXIS declaration");
    const std::string_view kind = policy ? std::string_view(std::get<std::string>(*policy)) : "rt4-full-band-v2";
    if (kind == "rt4-full-band-v2") {
        if (ref && numberOrNaN(ref) != double(n - n / 2))
            throw std::runtime_error("RT4REF conflicts with one-based FITS tuning row");
        return SpectralAxis::fullBand(n, rest, observation.bandwidthMHz, tracking);
    }
    if (ref) throw std::runtime_error("Unexpected RT4REF on an independently calibrated axis");
    if (kind == "rt4-explicit-v1")
        return {n, rest, 0., 0., 0., "rt4-explicit-v1"};
    if (kind != "rt4-row-centres-v1")
        throw std::runtime_error("Unknown RT4AXIS");
    // Only a declared linear calibration may use the endpoint span.
    auto number = [&](const char* key) {
        const double value = numberOrNaN(observation.metadataValue(key));
        if (!std::isfinite(value))
            throw std::invalid_argument(std::string("Missing or invalid row calibration ") + key);
        return value;
    };
    const double first = number("FRQ_BEG"), last = number("FRQ_END");
    const double low = number("VEL_END"), high = number("VEL_BEG");
    if (last <= first || high <= low || std::abs(number("FREQ1") - rest * 1e6) > 1e-5 ||
        std::abs(last - first - observation.bandwidthMHz) > 1e-9 ||
        std::abs(number("FRQ_MID") - (first + last) / 2) > 1e-9 ||
        std::abs(first - number("FRQ_MIN1")) > 1e-9 || std::abs(last - number("FRQ_MAX1")) > 1e-9 ||
        std::abs(low - number("VEL_MIN1")) > 1e-8 || std::abs(high - number("VEL_MAX1")) > 1e-8 ||
        std::abs(low - SpectralAxis::c * (1 - last / rest)) > 1e-8 ||
        std::abs(high - SpectralAxis::c * (1 - first / rest)) > 1e-8)
        throw std::invalid_argument("Conflicting LHC row calibration");
    return {n, rest, (n - 1.) / 2, (low + high) / 2, (high - low) / (n - 1), "rt4-row-centres-v1"};
}

void setAxes(Observation& observation, double velocity, std::size_t count, fitsfile* file = nullptr)
{
    const auto& axis = observation.inputAxis = inputCalibration(observation, velocity, count);
    std::vector<double> channels(count), velocities(count);
    if (axis.stepKms == 0.) {
        int status = 0, column = 0, type = 0, anyNull = 0;
        long repeat = 0, width = 0;
        char key[] = "RT4VEL1";
        fits_get_colnum(file, CASESEN, key, &column, &status);
        fits_get_coltype(file, column, &type, &repeat, &width, &status);
        char unit[FLEN_VALUE] = {};
        const auto keyUnit = "TUNIT" + std::to_string(column);
        fits_read_key(file, TSTRING, keyUnit.c_str(), unit, nullptr, &status);
        if (status || repeat != 1 || type != TDOUBLE || std::string_view(unit) != "km/s")
            throw std::runtime_error("Expected scalar RT4VEL1 [km/s]");
        double missing = NAN;
        fits_read_col(file, TDOUBLE, column, 1, 1, count, &missing, velocities.data(), &anyNull, &status);
        if (status || anyNull) throw std::runtime_error("Invalid RT4VEL1 column");
        std::reverse(velocities.begin(), velocities.end());
    } else {
        for (std::size_t i = 0; i < count; ++i) velocities[i] = axis.center(i);
        if (file && std::string_view(axis.convention) == "rt4-full-band-v2") {
            const double tune = axis.restMHz * (1. - axis.referenceKms / SpectralAxis::c);
            auto check = [&](const char* key, double expected, double tolerance) {
                if (const auto* value = observation.metadataValue(key))
                    if (observation.axisWarning.empty() && !(std::abs(numberOrNaN(value)-expected) <= tolerance))
                        observation.axisWarning = std::string(key) + " inconsistent with full-band tuning";
            };
            check("RESTFRQ", axis.restMHz * 1e6, 1e-5);
            check("FREQ1", axis.restMHz * 1e6, 1e-5);
            check("FRQ_MID", tune, 1e-8);
            const auto* first = observation.metadataValue("FRQ_BEG");
            const auto* last = observation.metadataValue("FRQ_END");
            if (first && last && observation.axisWarning.empty()) {
                const double span = numberOrNaN(last) - numberOrNaN(first);
                const double bw = observation.bandwidthMHz;
                if (!(std::abs(span-bw) <= 1e-8 || std::abs(span-bw*(count-1)/count) <= 1e-8))
                    observation.axisWarning = "Frequency endpoints inconsistent with FRQ_RANG";
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        channels[i] = i + 1;
        if (!std::isfinite(velocities[i]) || (i && velocities[i] <= velocities[i-1]))
            throw std::runtime_error("Velocity grid must be finite and increasing");
    }
    observation.channels = SharedAxis(std::move(channels));
    observation.velocityKmPerSecond = SharedAxis(std::move(velocities));
}

std::string legacyText(const MetadataValue& value)
{
    if (const auto* string = std::get_if<std::string>(&value)) return *string;
    if (const auto* integer = std::get_if<std::int64_t>(&value)) return std::to_string(*integer);
    if (const auto* number = std::get_if<double>(&value)) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << *number;
        return stream.str();
    }
    return {};
}

void setSource(Observation& observation, const MetadataValue& value)
{
    auto source = legacyText(value);
    // Keep the historical source identity used in export names.
    source.erase(std::remove(source.begin(), source.end(), ' '), source.end());
    if (source.find_first_not_of("\t\r\n") == std::string::npos) source.clear();
    observation.source = std::move(source);
}

template <std::size_t Count>
std::array<MetadataValue, Count> avrFields(const std::string& line)
{
    auto input = numberStream(line);
    std::array<MetadataValue, Count> fields;
    for (auto& field : fields) {
        std::string token;
        field = input >> token ? numberText(std::move(token)) : MetadataValue(MetadataState::Missing);
    }
    return fields;
}

MetadataValue avrPosition(const std::array<MetadataValue, 6>& coordinates, std::size_t start,
                          const std::array<char, 3>& units)
{
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<double>::max_digits10) << std::setfill('0');
    for (std::size_t index = 0; index < units.size(); ++index) {
        const auto& field = coordinates[start + index];
        if (const auto* state = std::get_if<MetadataState>(&field)) return *state;
        const double value = std::get<double>(field);
        if (std::abs(value) > 360.) return MetadataState::Malformed;
        if (index == 0 && std::signbit(value)) output << '-';
        output << std::setw(2) << std::abs(value) << units[index];
    }
    return output.str();
}

void readAvr(Observation& observation)
{
    const auto lines = readLines(fs::u8path(observation.absolutePath));
    if (lines.size() < static_cast<std::size_t>(avrOffsets.back() + avrRowsPerPolarization))
        throw std::runtime_error("Truncated AVR observation");

    const auto tuning = avrFields<5>(lines[10]);
    const auto tuningValue = [&](std::size_t index, const char* field) {
        if (const auto* value = std::get_if<double>(&tuning[index])) return *value;
        throw std::runtime_error(std::string("Invalid or missing AVR ") + field + " in record 11");
    };
    const auto time = readNumbers<3>(lines[13], "time");
    const auto& date = lines[4];
    if (date.size() < 10 || date.substr(4, 6).find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error("Invalid AVR date");
    observation.dateTime = {2000. + std::stoi(date.substr(8, 2)), std::stod(date.substr(6, 2)),
                            std::stod(date.substr(4, 2)), time[0], time[1], time[2]};
    setDate(observation);
    observation.isoTime = avrDate(observation.dateTime);

    // The header count may describe the 2000 recorded samples or the padded grid.
    const double count = tuningValue(0, "channel count");
    if (count != avrChannelCount && count != avrChannelCount - 2 * maskedEdgeChannels)
        throw std::runtime_error("Unsupported AVR channel count");

    observation.format = ObservationFormat::Avr;
    observation.smoothing = Smoothing::NativeRT4;
    observation.systemicVelocityKmPerSecond = tuningValue(3, "tracking velocity");
    observation.restFrequencyMHz = tuningValue(4, "rest frequency");
    observation.bandwidthMHz = tuningValue(1, "bandwidth");
    setAxes(observation, observation.systemicVelocityKmPerSecond, avrChannelCount);

    const auto add = [&](const char* keyword, MetadataValue value) {
        observation.metadata.push_back({observationMetadataField(keyword), std::move(value), 1});
    };
    observation.metadata.reserve(10);
    auto source = trimmed(lines[11]);
    if (source.empty()) add("OBJECT", MetadataState::Empty);
    else {
        setSource(observation, MetadataValue(lines[11]));
        add("OBJECT", std::move(source));
    }
    const auto temperatures = avrFields<1>(lines[6]);
    observation.systemTemperature = numberOrNaN(&temperatures[0]);
    add("TSYS", temperatures[0]);
    const auto pointing = avrFields<4>(lines[3]);
    const auto angle = [&](std::size_t start) -> MetadataValue {
        for (std::size_t i = start; i < start + 2; ++i)
            if (const auto* state = std::get_if<MetadataState>(&pointing[i])) return *state;
        return std::get<double>(pointing[start]) + std::get<double>(pointing[start + 1]) / 60.;
    };
    add("AZ", angle(0));
    const auto elevation = angle(2);
    add("ELEVATION", elevation);
    if (const auto* value = std::get_if<double>(&elevation)) add("Z", 90. - *value);
    else add("Z", elevation);
    const auto coordinates = avrFields<6>(lines[1]);
    add("EQUINOX", 2000.);
    add("SRC_RA", avrPosition(coordinates, 0, {'h', 'm', 's'}));
    add("SRC_DEC", avrPosition(coordinates, 3, {'d', 'm', 's'}));
    add("FRQ_BEG", observation.restFrequencyMHz - observation.bandwidthMHz / 2.);
    add("FRQ_END", observation.restFrequencyMHz + observation.bandwidthMHz / 2.);

    for (std::size_t pol = 0; pol < polarizationCount; ++pol) {
        std::vector<double> flux(avrChannelCount, 0.);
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
        observation.flux[pol] = SampleRow(std::move(flux));
    }

}

// The decoder uses only per-file CFITSIO handles. CCfits has mutable
// process-wide state and is deliberately not called from decoder threads.
void checkFits(int status)
{
    if (!status) return;
    if (status == MEMORY_ALLOCATION) throw std::bad_alloc();
    char message[FLEN_STATUS]{};
    fits_get_errstatus(status, message);
    fits_clear_errmsg();
    throw std::runtime_error(std::string("FITS Error: ") + message);
}

bool malformedFitsValue(int status)
{
    if ((status >= BAD_INTKEY && status <= BAD_C2D) || status == NUM_OVERFLOW) {
        fits_clear_errmsg();
        return true;
    }
    checkFits(status);
    return false;
}

MetadataValue convertFitsValue(fitsfile* file, const char* key, MetadataType expected, char* raw)
{
    if (!raw[0]) return MetadataState::Undefined;

    char type = 0;
    int status = 0;
    fits_get_keytype(raw, &type, &status);
    if (malformedFitsValue(status)) return MetadataState::Malformed;
    if (type == 'C' && expected != MetadataType::Logical) {
        char* longString = nullptr;
        char shortString[FLEN_VALUE]{};
        // An ampersand at the end of the card's value can start CONTINUE.
        const std::string_view value(raw);
        if (value.size() >= 2 && value.substr(value.size() - 2) == "&'")
            fits_read_key_longstr(file, key, &longString, nullptr, &status);
        else
            fits_read_key(file, TSTRING, key, shortString, nullptr, &status);
        const auto release = [](char* pointer) {
            int ignored = 0;
            fits_free_memory(pointer, &ignored);
        };
        const std::unique_ptr<char, decltype(release)> owned(longString, release);
        if (malformedFitsValue(status)) return MetadataState::Malformed;
        std::string text = owned ? owned.get() : shortString;
        if (expected == MetadataType::Number) return numberText(std::move(text));
        if (expected == MetadataType::Integer) {
            text = trimmed(std::move(text));
            if (text.empty()) return MetadataState::Empty;
            std::int64_t integer = 0;
            auto input = numberStream(text);
            if (!(input >> integer)) return MetadataState::Malformed;
            input >> std::ws;
            return input.eof() ? MetadataValue(integer) : MetadataValue(MetadataState::Malformed);
        }
        if (trimmed(text).empty()) return MetadataState::Empty;
        return text;
    }
    if (type == 'I' && (expected == MetadataType::Integer || expected == MetadataType::LegacyText)) {
        LONGLONG value = 0;
        fits_read_key(file, TLONGLONG, key, &value, nullptr, &status);
        if (malformedFitsValue(status)) return MetadataState::Malformed;
        return static_cast<std::int64_t>(value);
    }
    if ((type == 'I' || type == 'F') &&
        (expected == MetadataType::Number || expected == MetadataType::LegacyText)) {
        double value = 0.;
        fits_read_key(file, TDOUBLE, key, &value, nullptr, &status);
        if (malformedFitsValue(status) || !std::isfinite(value)) return MetadataState::Malformed;
        return value;
    }
    if (type == 'L' && expected == MetadataType::Logical) {
        if (std::string_view(raw) == "T") return true;
        if (std::string_view(raw) == "F") return false;
    }
    return MetadataState::Malformed;
}

MetadataValue readFitsValue(fitsfile* file, const char* key, MetadataType expected)
{
    char raw[FLEN_VALUE]{};
    int status = 0;
    fits_read_keyword(file, key, raw, nullptr, &status);
    if (status == KEY_NO_EXIST || status == VALUE_UNDEFINED) {
        fits_clear_errmsg();
        return status == KEY_NO_EXIST ? MetadataState::Missing : MetadataState::Undefined;
    }
    checkFits(status);
    return convertFitsValue(file, key, expected, raw);
}

[[noreturn]] void requiredFitsError(const char* key, const char* reason)
{
    throw std::runtime_error(std::string("Required FITS keyword ") + key +
                             " in spectral extension (HDU 1): " + reason);
}

void requireFitsValue(const char* key, const MetadataValue& value)
{
    if (const auto* state = std::get_if<MetadataState>(&value)) {
        switch (*state) {
        case MetadataState::Missing: requiredFitsError(key, "missing");
        case MetadataState::Undefined: requiredFitsError(key, "undefined");
        case MetadataState::Empty: requiredFitsError(key, "empty");
        case MetadataState::Malformed: requiredFitsError(key, "malformed value");
        }
    }
}

double requiredFitsNumber(fitsfile* file, const char* key)
{
    const auto value = readFitsValue(file, key, MetadataType::Number);
    requireFitsValue(key, value);
    return std::get<double>(value);
}

double fitsColumnScaling(fitsfile* file, const std::string& key, double standardDefault)
{
    const auto value = readFitsValue(file, key.c_str(), MetadataType::Number);
    if (const auto* state = std::get_if<MetadataState>(&value); state && *state == MetadataState::Missing)
        return standardDefault;
    requireFitsValue(key.c_str(), value);
    return std::get<double>(value);
}

bool axisOrTimeKeyword(std::string_view key)
{
    return key == "FREQ" || key == "FRQ_RANG" || key == "VSYS" ||
           key == "DOPP_VTO" || key == "DATE-OBS";
}

// Keep the two-HDU decision in sync with SALSA integration_noise.fits_taper.
// Only RT4SMTH positively declares smoothing. HISTORY can veto a default.
struct SmoothingEvidence {
    bool telescopeSeen = false, conflict = false, incompatible = false;
    bool native = true, left = false, right = false, declared = false;
    std::string telescope;

    void inspect(std::string_view key, std::string_view card, int hdu)
    {
        const auto among = [&](std::initializer_list<std::string_view> names) {
            return std::find(names.begin(), names.end(), key) != names.end();
        };
        const bool factor = among({"DECIM", "DECIMAT", "DECIMATE", "DECIMATED", "DECIMATION",
                                   "RT4DECIM", "REBIN", "REBINNED", "BINNING", "CHANBIN"});
        const bool transform = factor || among({"RESAMP", "RESAMPLE", "RESAMPLED", "RT4RSMP",
                                                "REGRID", "REGRIDDED"});
        if (!transform && !among({"TELESCOP", "INSTRUME", "RT4AXIS", "TTYPE1", "TTYPE2", "RT4SMTH",
                                  "SMOOTH", "SMOOTHED", "SMOOTHING", "HANNING", "HANN", "NSMOOTH",
                                  "HISTORY"})) return;
        std::string value;
        if (key == "HISTORY") value = card.substr(8);
        else {
            int status = 0;
            char record[FLEN_CARD]{}, raw[FLEN_VALUE]{}, comment[FLEN_COMMENT]{};
            std::copy(card.begin(), card.end(), record);
            fits_parse_value(record, raw, comment, &status);
            if (status) fits_clear_errmsg();
            else value = trimmed(raw);
            if (value.size() >= 2 && value.front() == '\'' && value.back() == '\'')
                value = trimmed(value.substr(1, value.size()-2));
        }
        if (key == "RT4SMTH") {
            conflict |= declared;
            declared = true;
            incompatible |= hdu != 1 || value != "HANN1FULL";
        } else if (key == "TTYPE1" || key == "TTYPE2") {
            if (hdu == 1) {
                if (key == "TTYPE1") left = value == "Pol 1";
                else right = value == "Pol 2";
            }
        } else if (key == "RT4AXIS") native &= value == "rt4-full-band-v2";
        else {
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char ch) { return std::toupper(ch); });
            if (key == "TELESCOP") {
                conflict |= telescopeSeen && telescope != value;
                telescopeSeen = true;
                telescope = value;
            } else if (key == "INSTRUME") native &= value == "MYLOVE";
            else if (key == "HISTORY") {
                for (std::string_view text : {"NO RECALIBRATION OR RESAMPLING", "NO SPECTRAL ALIGNMENT OR RESAMPLING",
                                              "NO RESAMPLING", "NO DECIMATION", "NO REGRIDDING"}) {
                    auto pos = value.find(text);
                    if (pos != std::string::npos) value.erase(pos, text.size());
                }
                for (const char* word : {"RESAMPL", "DECIMAT", "REGRID", "REBIN", "UNSMOOTH", "NO SMOOTH",
                                         "NO HANN", "GAUSSIAN SMOOTH", "BOXCAR", "TWICE", "SECOND PASS",
                                         "DOUBLE HANN", "TWO PASS", "TWO-PASS"})
                    incompatible |= value.find(word) != std::string::npos;
            } else if (transform) {
                incompatible |= value != "F" && value != "FALSE" && value != "NO" && value != "NONE" &&
                    value != "0" && value != "0.0" && !(factor && (value == "1" || value == "1.0"));
            } else if (key == "NSMOOTH") incompatible |= value != "1" && value != "1.0";
            else if (!among({"HANNING", "HANN"}) ||
                     (value != "T" && value != "TRUE" && value != "YES" && value != "1"))
                incompatible |= value != "HANN1FULL" && value != "HANN" && value != "HANNING" &&
                                value != "HANNING SINGLE PASS";
        }
    }

    Smoothing resolve(int count) const
    {
        if (conflict) return Smoothing::Conflict;
        if (incompatible) return Smoothing::Unsupported;
        if (declared) return Smoothing::SingleFullRate;
        if (native && telescope == "RT4" && left && right && count == 2048) return Smoothing::NativeRT4;
        return Smoothing::Unknown;
    }
};

// Scan only the two known HDUs, with a temporary header local to this handle.
// Check card names before parsing values so absent optional fields require no
// CFITSIO lookup, and unrelated cards never become observation storage.
void readFitsMetadata(fitsfile* file, Observation& observation, int hdu, SmoothingEvidence& evidence)
{
    int status = 0, count = 0;
    char* header = nullptr;
    fits_hdr2str(file, 0, nullptr, 0, &header, &count, &status);
    const auto release = [](char* pointer) {
        int ignored = 0;
        fits_free_memory(pointer, &ignored);
    };
    const std::unique_ptr<char, decltype(release)> owned(header, release);
    checkFits(status);

    const auto& fields = observationMetadataFields();
    std::vector<bool> seen(fields.size(), false);
    std::vector<std::pair<const MetadataField*, std::string_view>> selected;
    selected.reserve(std::min(fields.size(), static_cast<std::size_t>(count)));
    for (int i = 0; i < count; ++i) {
        const std::string_view card(header + 80 * i, 80);
        if (card.substr(0, 8) == "HISTORY ") evidence.inspect("HISTORY", card, hdu);
        if (card[8] != '=' && card.substr(0, 9) != "HIERARCH ") continue;
        auto key = card.substr(0, 8);
        if (key == "HIERARCH") {
            const auto equal = card.find('=', 9);
            const auto first = card.find_first_not_of(' ', 9);
            if (equal == std::string_view::npos || first >= equal) continue;
            key = card.substr(first, equal - first);
        }
        const auto last = key.find_last_not_of(' ');
        if (last == std::string_view::npos) continue;
        key.remove_suffix(key.size() - last - 1);
        evidence.inspect(key, card, hdu);
        const auto* field = observationMetadataField(key, hdu);
        if (!field || key == "ELEVATION" ||
            (hdu == 1 && (field->hdu != hdu || axisOrTimeKeyword(key)))) continue;
        const auto index = static_cast<std::size_t>(field - fields.data());
        if (!seen[index]) {
            seen[index] = true;
            selected.emplace_back(field, card);
        }
    }
    observation.metadata.reserve(observation.metadata.size() + selected.size() + (hdu == 1 ? 5 : 0));
    // Keep conversion reads in header order so CFITSIO's key cursor can
    // advance through the header, including the per-polarization groups.
    for (const auto& [field, record] : selected) {
        char card[FLEN_CARD]{}, raw[FLEN_VALUE]{}, comment[FLEN_COMMENT]{};
        std::copy(record.begin(), record.end(), card);
        fits_parse_value(card, raw, comment, &status);
        if (status == VALUE_UNDEFINED) {
            fits_clear_errmsg();
            status = 0;
        }
        auto value = malformedFitsValue(status) ? MetadataValue(MetadataState::Malformed) :
                     convertFitsValue(file, field->keyword, field->type, raw);
        observation.metadata.push_back({field, std::move(value), hdu});
        status = 0;
    }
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
    observation.systemicVelocityKmPerSecond = requiredFitsNumber(handle, "VSYS");
    observation.restFrequencyMHz = requiredFitsNumber(handle, "FREQ") / 1000000.;
    observation.bandwidthMHz = requiredFitsNumber(handle, "FRQ_RANG");
    observation.dopplerTotalKmPerSecond = requiredFitsNumber(handle, "DOPP_VTO");
    const auto date = readFitsValue(handle, "DATE-OBS", MetadataType::Text);
    requireFitsValue("DATE-OBS", date);
    observation.isoTime = std::get<std::string>(date);
    try {
        observation.dateTime = parseFitsDate(observation.isoTime);
        setDate(observation);
    } catch (const std::runtime_error&) {
        requiredFitsError("DATE-OBS", "invalid UTC timestamp");
    }
    if (observation.restFrequencyMHz <= 0.) requiredFitsError("FREQ", "rest frequency must be positive");
    if (observation.bandwidthMHz <= 0.) requiredFitsError("FRQ_RANG", "bandwidth must be positive");
    const double tracking = observation.systemicVelocityKmPerSecond + observation.dopplerTotalKmPerSecond;
    if (!std::isfinite(tracking) || std::abs(tracking) >= 299792.458)
        requiredFitsError("VSYS / DOPP_VTO", "combined tracking speed must be below the speed of light");
    SmoothingEvidence evidence;
    readFitsMetadata(handle, observation, 1, evidence);
    setAxes(observation, tracking, count, handle);
    if (const auto* source = observation.metadataValue("OBJECT")) setSource(observation, *source);
    const double first = numberOrNaN(observation.metadataValue("TSYS1"));
    const double second = numberOrNaN(observation.metadataValue("TSYS2"));
    if (std::isfinite(first) && std::isfinite(second)) {
        const double mean = (first + second) / 2.;
        if (std::isfinite(mean)) observation.systemTemperature = mean;
    } else {
        observation.systemTemperature = numberOrNaN(observation.metadataValue("TSYS"));
    }

    std::array<int, 2> columns{};
    std::array<std::array<char, 6>, 2> names{{{"Pol 1"}, {"Pol 2"}}};
    for (std::size_t i = 0; i < columns.size(); ++i) {
        fits_get_colnum(handle, CASESEN, names[i].data(), &columns[i], &status);
        checkFits(status);
    }
    const auto fallback = observation.metadataValue("BUNIT");
    const auto effectiveUnit = [&](std::size_t i) {
        const auto key = "TUNIT" + std::to_string(columns[i]);
        const auto value = readFitsValue(handle, key.c_str(), MetadataType::Text);
        auto& origin = observation.fitsUnitSources[i];
        origin.column = columns[i];
        if (const auto* unit = std::get_if<std::string>(&value))
            return trimmed(*unit);
        origin.unavailableColumn = std::get<MetadataState>(value);
        if (fallback) {
            if (const auto* unit = std::get_if<std::string>(fallback)) {
                origin.tableFallback = true;
                return trimmed(*unit);
            }
        }
        return std::string{};
    };
    auto leftUnit = effectiveUnit(0);
    auto rightUnit = effectiveUnit(1);
    if (leftUnit != rightUnit)
        observation.circularUnits = std::array<std::string, 2>{leftUnit, rightUnit};
    else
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
            fitsColumnScaling(handle, "TSCAL" + std::to_string(column), 1.0) == 1.0 &&
            fitsColumnScaling(handle, "TZERO" + std::to_string(column), 0.0) == 0.0) {
            std::vector<float> flux(count);
            decode(flux, TFLOAT);
            observation.flux[pol] = SampleRow(std::move(flux));
        } else {
            std::vector<double> flux(count);
            decode(flux, TDOUBLE);
            observation.flux[pol] = SampleRow(std::move(flux));
            if (typeCode == TFLOAT)
                observation.flux[pol].compactIfExact();
        }
    }
    spectral_analysis::deriveStokes(observation);

    fits_movabs_hdu(handle, 1, nullptr, &status);
    checkFits(status);
    readFitsMetadata(handle, observation, 0, evidence);
    observation.smoothing = evidence.resolve(count);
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

std::optional<SpectralLayout> inspectLayout(const std::filesystem::path& path)
{
    try {
        bool compressed = false;
        const auto kind = classify(path, &compressed);
        if (kind == InputKind::Avr)
            return SpectralLayout{avrChannelCount, 0, true};
        // Opening a gzip FITS can decompress the payload. Leave this case
        // to the real loader and mark the preflight estimate incomplete.
        if (kind != InputKind::Fits || compressed) return {};
        fitsfile* handle = nullptr;
        int status = 0;
        fits_open_diskfile(&handle, path.u8string().c_str(), READONLY, &status);
        const auto close = [](fitsfile* file) {
            int ignored = 0;
            fits_close_file(file, &ignored);
        };
        const std::unique_ptr<fitsfile, decltype(close)> opened(handle, close);
        checkFits(status);
        int hdu = 0;
        long count = 0;
        fits_movabs_hdu(handle, 2, &hdu, &status);
        fits_get_num_rows(handle, &count, &status);
        checkFits(status);
        if (hdu != BINARY_TBL || count <= 2 * static_cast<long>(maskedEdgeChannels) ||
            count > std::numeric_limits<int>::max()) return {};
        unsigned circularBytes = 0;
        for (auto name : {std::string("Pol 1"), std::string("Pol 2")}) {
            int column = 0, type = 0;
            long repeat = 0, width = 0;
            fits_get_colnum(handle, CASESEN, name.data(), &column, &status);
            fits_get_coltype(handle, column, &type, &repeat, &width, &status);
            checkFits(status);
            if (repeat != 1 || type < 0) return {};
            const bool nativeFloat = type == TFLOAT &&
                fitsColumnScaling(handle, "TSCAL" + std::to_string(column), 1.) == 1. &&
                fitsColumnScaling(handle, "TZERO" + std::to_string(column), 0.) == 0.;
            circularBytes += nativeFloat ? sizeof(float) : sizeof(double);
        }
        return SpectralLayout{static_cast<std::uint64_t>(count), circularBytes, false};
    } catch (const std::runtime_error&) {
        // The real load remains responsible for the original diagnostic.
        return {};
    }
}

Observation read(const std::filesystem::path& path, ExactStorage mode)
{
    try {
        Observation observation;
        observation.stokesStorage = mode;
        observation.zeroedEdges = maskedEdgeChannels;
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
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        throw std::runtime_error(path.u8string() + ": " + error.what());
    }
}

bool write(Observation& observation)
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
        // Writers own only the interior. FITS retains the original physical
        // edge cells, AVR omits them. Both readers return zero at those cells.
        Observation product = observation;
        const bool fits = product.format == ObservationFormat::Fits;
        for (std::size_t pol = fits ? Lhc : StokesI; pol < polarizationCount; ++pol)
            product.flux[pol].edit([](auto& samples) {
                std::fill_n(samples.begin(), maskedEdgeChannels, 0.);
                std::fill_n(samples.rbegin(), maskedEdgeChannels, 0.);
            });
        product.zeroedEdges = maskedEdgeChannels;
        product.fixedSamples = {};
        if (fits) {
            spectral_analysis::deriveStokes(product);
            fs::copy_file(path, copy);
            writeFits(copy, product);
        } else {
            writeAvr(path, copy, product);
        }
        auto saved = read(copy, observation.stokesStorage);
        verifyWrite(product, saved);
        fs::permissions(copy, permissions);
        checkRevision(path, observation);
#ifdef _WIN32
        if (!MoveFileExW(copy.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw std::system_error(GetLastError(), std::system_category(), "Cannot replace observation");
#else
        fs::rename(copy, path);
#endif
        const bool changed = observation.flux != saved.flux || observation.zeroedEdges != saved.zeroedEdges;
        observation.zeroedEdges = saved.zeroedEdges;
        observation.fixedSamples = {};
        observation.flux = std::move(saved.flux);
        observation.fileTime = saved.fileTime;
        observation.fileSize = saved.fileSize;
        std::vector<RotationStep>().swap(observation.rotations);
        observation.samplesEdited = false;
        observation.stokesOverrides = 0;
        return changed;
    } catch (const CCfits::FitsException& error) {
        throw std::runtime_error(observation.absolutePath + ": " + error.message());
    } catch (const std::exception& error) {
        throw std::runtime_error(observation.absolutePath + ": " + error.what());
    }
}

} // namespace observation_io
