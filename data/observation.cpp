#include "observation.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_map>

namespace {

using Group = MetadataGroup;
using Type = MetadataType;

const std::vector<MetadataField> fields{
    {"OBJECT", "Source", "", Group::Pointing, Type::LegacyText, 1, true},
    {"DATE-OBS", "UTC", "", Group::Time, Type::Text},
    {"MJD-OBS", "Declared MJD", "d", Group::Time, Type::Number},
    {"SRC_RA", "Right ascension", "", Group::Pointing, Type::LegacyText, 1, true},
    {"SRC_DEC", "Declination", "", Group::Pointing, Type::LegacyText, 1, true},
    {"EQUINOX", "Equinox", "", Group::Pointing, Type::Number, 1, true},
    {"RADESYS", "Celestial reference frame", "", Group::Pointing, Type::Text},
    {"RADECSYS", "Legacy celestial reference frame", "", Group::Pointing, Type::Text},
    {"AZ", "Azimuth", "°", Group::Pointing, Type::Number, 1, true},
    {"Z", "Zenith distance", "°", Group::Pointing, Type::Number, 1, true},
    {"ELEVATION", "Elevation", "°", Group::Pointing, Type::Number}, // AVR derived field
    {"FREQ", "Rest frequency", "MHz", Group::Spectral, Type::Number},
    {"RESTFRQ", "Declared rest frequency", "Hz", Group::Spectral, Type::Number},
    {"OBSFREQ", "Declared observing frequency", "Hz", Group::Spectral, Type::Number},
    {"FRQ_RANG", "Declared bandwidth", "MHz", Group::Spectral, Type::Number},
    {"FRQ_BEG", "Declared frequency start", "MHz", Group::Spectral, Type::Number, 1, true},
    {"FRQ_MID", "Center frequency", "MHz", Group::Spectral, Type::Number},
    {"FRQ_END", "Declared frequency end", "MHz", Group::Spectral, Type::Number, 1, true},
    {"VEL_BEG", "Velocity at first FITS row", "km/s", Group::Spectral, Type::Number},
    {"VEL_END", "Velocity at last FITS row", "km/s", Group::Spectral, Type::Number},
    {"VSYS", "Systemic velocity", "km/s", Group::Spectral, Type::Number},
    {"DOPP_VTO", "Total Doppler term", "km/s", Group::Spectral, Type::Number},
    {"DOPP_VSU", "Solar Doppler term", "km/s", Group::Spectral, Type::Number, 1, true},
    {"DOPP_VOB", "Observer Doppler term", "km/s", Group::Spectral, Type::Number, 1, true},
    {"MOLECULE", "Transition", "", Group::Spectral, Type::LegacyText, 1, true},
    {"RT4AXIS", "Input axis convention", "", Group::Spectral, Type::Text},
    {"RT4REF", "Tuning row (one-based FITS)", "", Group::Spectral, Type::Number},
    {"GRIDMATCH", "Declared matching grids", "", Group::Spectral, Type::Logical},
    {"TELESCOP", "Telescope", "", Group::Instrument, Type::Text},
    {"INSTRUME", "Instrument", "", Group::Instrument, Type::Text},
    {"ROTVER", "ACF rotation convention", "", Group::Instrument, Type::Text},
    {"TUNMODE", "Requested reduction mode", "", Group::Instrument, Type::Text},
    {"RT4TUNE", "Tuning table version", "", Group::Instrument, Type::Integer},
    {"TUNREF1", "LHC reference scan", "", Group::Instrument, Type::Integer},
    {"TUNREF2", "RHC reference scan", "", Group::Instrument, Type::Integer},
    {"TUNBBC1", "LHC reference hardware BBC", "", Group::Instrument, Type::Integer},
    {"TUNBBC2", "RHC reference hardware BBC", "", Group::Instrument, Type::Integer},
    {"TUNVAR1", "LHC tuning varies", "", Group::Instrument, Type::Logical},
    {"TUNVAR2", "RHC tuning varies", "", Group::Instrument, Type::Logical},
    {"SIDE1", "LHC effective sideband(s)", "", Group::Instrument, Type::Text},
    {"SIDE2", "RHC effective sideband(s)", "", Group::Instrument, Type::Text},
    {"LO1RAW1", "LHC reference RAW LO1", "Hz", Group::Instrument, Type::Number},
    {"LO1RAW2", "RHC reference RAW LO1", "Hz", Group::Instrument, Type::Number},
    {"LO1EFF1", "LHC reference effective LO1", "Hz", Group::Instrument, Type::Number},
    {"LO1EFF2", "RHC reference effective LO1", "Hz", Group::Instrument, Type::Number},
    {"BBCFR1", "LHC reference LO2", "Hz", Group::Instrument, Type::Number},
    {"BBCFR2", "RHC reference LO2", "Hz", Group::Instrument, Type::Number},
    {"FVIDEO1", "LHC reference signed video frequency", "Hz", Group::Instrument, Type::Number},
    {"FVIDEO2", "RHC reference signed video frequency", "Hz", Group::Instrument, Type::Number},
    {"BACKEND", "Backend", "", Group::Instrument, Type::Text},
    {"OBSERVER", "Observer", "", Group::Instrument, Type::Text},
    {"SCAN_TYP", "Scan type", "", Group::Instrument, Type::Text},
    {"TSYS", "Declared aggregate Tsys", "K", Group::Polarization, Type::Number},
    {"TSYS1", "LHC Tsys", "K", Group::Polarization, Type::Number, 1, true},
    {"TSYS2", "RHC Tsys", "K", Group::Polarization, Type::Number, 1, true},
    {"BUNIT", "Table intensity unit", "", Group::Polarization, Type::Text},
    {"BBC1", "LHC BBC slot", "", Group::Polarization, Type::Integer},
    {"BBC2", "RHC BBC slot", "", Group::Polarization, Type::Integer},
    {"BBCID1", "LHC BBC hardware ID", "", Group::Polarization, Type::Integer},
    {"BBCID2", "RHC BBC hardware ID", "", Group::Polarization, Type::Integer},
    {"FREQ1", "LHC rest frequency", "Hz", Group::Polarization, Type::Number},
    {"FREQ2", "RHC rest frequency", "Hz", Group::Polarization, Type::Number},
    {"FRQ_MIN1", "LHC frequency minimum", "MHz", Group::Polarization, Type::Number},
    {"FRQ_MIN2", "RHC frequency minimum", "MHz", Group::Polarization, Type::Number},
    {"FRQ_MAX1", "LHC frequency maximum", "MHz", Group::Polarization, Type::Number},
    {"FRQ_MAX2", "RHC frequency maximum", "MHz", Group::Polarization, Type::Number},
    {"VEL_MIN1", "LHC velocity minimum", "km/s", Group::Polarization, Type::Number},
    {"VEL_MIN2", "RHC velocity minimum", "km/s", Group::Polarization, Type::Number},
    {"VEL_MAX1", "LHC velocity maximum", "km/s", Group::Polarization, Type::Number},
    {"VEL_MAX2", "RHC velocity maximum", "km/s", Group::Polarization, Type::Number},
    {"CALMETH1", "LHC calibration method", "", Group::Polarization, Type::Text},
    {"CALMETH2", "RHC calibration method", "", Group::Polarization, Type::Text},
    {"CALCOEF1", "LHC calibration factor", "Jy/K", Group::Polarization, Type::Number},
    {"CALCOEF2", "RHC calibration factor", "Jy/K", Group::Polarization, Type::Number},
    {"CALTAB1", "LHC calibration table", "", Group::Polarization, Type::Text},
    {"CALTAB2", "RHC calibration table", "", Group::Polarization, Type::Text},
    {"CALSHA1", "LHC calibration checksum", "", Group::Polarization, Type::Text},
    {"CALSHA2", "RHC calibration checksum", "", Group::Polarization, Type::Text},
    {"CALGEN1", "LHC calibration generation", "", Group::Polarization, Type::Text},
    {"CALGEN2", "RHC calibration generation", "", Group::Polarization, Type::Text},
    {"CALOBS1", "LHC calibration observation MJD", "d", Group::Polarization, Type::Number},
    {"CALOBS2", "RHC calibration observation MJD", "d", Group::Polarization, Type::Number},
    {"CALMJD1A", "LHC calibration lower MJD", "d", Group::Polarization, Type::Number},
    {"CALMJD2A", "RHC calibration lower MJD", "d", Group::Polarization, Type::Number},
    {"CALMJD1B", "LHC calibration upper MJD", "d", Group::Polarization, Type::Number},
    {"CALMJD2B", "RHC calibration upper MJD", "d", Group::Polarization, Type::Number},
    {"ORIGIN", "Observation origin", "", Group::Provenance, Type::Text},
    {"ORIGIN", "Producer origin", "", Group::Provenance, Type::Text, 0},
    {"SOFTWARE", "Reduction software", "", Group::Provenance, Type::Text, 0},
    {"VERSION", "Producer version", "", Group::Provenance, Type::LegacyText, 0},
    {"AUTHOR", "Producer author", "", Group::Provenance, Type::Text, 0},
    {"CONTACT", "Producer contact", "", Group::Provenance, Type::Text, 0},
};

std::string numberText(double value, int precision)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(precision) << value;
    return stream.str();
}

std::string valueText(const MetadataValue& value, int precision)
{
    if (const auto* number = std::get_if<double>(&value)) return numberText(*number, precision);
    if (const auto* integer = std::get_if<std::int64_t>(&value)) return std::to_string(*integer);
    if (const auto* logical = std::get_if<bool>(&value)) return *logical ? "Yes" : "No";
    if (const auto* string = std::get_if<std::string>(&value)) return *string;
    switch (std::get<MetadataState>(value)) {
    case MetadataState::Missing: return "Unavailable (missing)";
    case MetadataState::Undefined: return "Unavailable (undefined)";
    case MetadataState::Empty: return "Unavailable (empty)";
    case MetadataState::Malformed: return "Unavailable (malformed)";
    }
    return {};
}

const char* avrProvenance(std::string_view keyword)
{
    if (keyword == "OBJECT") return "AVR record 12";
    if (keyword == "DATE-OBS") return "AVR records 5 and 14";
    if (keyword == "SRC_RA" || keyword == "SRC_DEC") return "AVR record 2";
    if (keyword == "EQUINOX") return "AVR coordinate convention";
    if (keyword == "TSYS") return "AVR record 7";
    if (keyword == "AZ" || keyword == "Z" || keyword == "ELEVATION") return "AVR record 4";
    return "AVR tuning record 11";
}

} // namespace

const std::vector<MetadataField>& observationMetadataFields() { return fields; }

const MetadataField* observationMetadataField(std::string_view keyword, int hdu)
{
    struct Index {
        std::unordered_map<std::string_view, const MetadataField*> primary, extension;
        Index() {
            for (const auto& field : fields) {
                auto& map = field.hdu == 0 ? primary : extension;
                map.emplace(field.keyword, &field);
            }
        }
    };
    static const Index index;
    if (hdu == 0) {
        const auto primary = index.primary.find(keyword);
        if (primary != index.primary.end()) return primary->second;
    }
    const auto extension = index.extension.find(keyword);
    return extension == index.extension.end() ? nullptr : extension->second;
}

const MetadataValue* Observation::metadataValue(std::string_view keyword, int hdu) const
{
    const auto* field = observationMetadataField(keyword, hdu);
    const auto found = std::find_if(metadata.begin(), metadata.end(), [field, hdu](const auto& card) {
        return card.field == field && card.hdu == hdu;
    });
    return found == metadata.end() ? nullptr : &found->value;
}

std::vector<ObservationProperty> Observation::propertyRows() const
{
    std::vector<ObservationProperty> rows;
    rows.reserve(metadata.size() + 16);
    const bool fits = format == ObservationFormat::Fits;
    const auto add = [&](Group group, std::string label, const MetadataValue& value,
                         std::string_view unit = {}, std::string provenance = {}) {
        std::string display = valueText(value, 12);
        std::string exact = valueText(value, std::numeric_limits<double>::max_digits10);
        if (!unit.empty() && !std::holds_alternative<MetadataState>(value)) {
            display += " " + std::string(unit);
            exact += " " + std::string(unit);
        }
        rows.push_back({group, std::move(label), std::move(display), std::move(exact), std::move(provenance)});
    };
    const auto declaration = [&](const char* key, int hdu) {
        if (!fits) return std::string(avrProvenance(key));
        return std::string(key) + (hdu == 0 ? " · Primary HDU" : " · Spectral extension (HDU 1)");
    };
    add(Group::Identity, "Filename", filename);
    add(Group::Identity, "Absolute path", absolutePath);
    add(Group::Identity, "Format", std::string(fits ? "FITS binary table" : "AVR"));
    add(Group::Time, "UTC", isoTime, {}, declaration("DATE-OBS", 1));
    add(Group::Time, "MJD", mjd, "d", "Derived from observation UTC");
    add(Group::Spectral, "Channels", static_cast<std::int64_t>(channels.size()));
    add(Group::Spectral, "Rest frequency", restFrequencyMHz, "MHz", declaration("FREQ", 1));
    add(Group::Spectral, "Declared bandwidth", bandwidthMHz, "MHz", declaration("FRQ_RANG", 1));
    add(Group::Spectral, "Systemic velocity", systemicVelocityKmPerSecond, "km/s", declaration("VSYS", 1));
    if (fits)
        add(Group::Spectral, "Total Doppler term", dopplerTotalKmPerSecond, "km/s", declaration("DOPP_VTO", 1));
    if (!axisWarning.empty()) add(Group::Spectral, "Calibration warning", axisWarning);
    if (inputAxis.count && inputAxis.stepKms == 0.) {
        add(Group::Spectral, "Velocity convention", std::string(inputAxis.convention));
    } else if (inputAxis.count) {
        add(Group::Spectral, "Velocity convention", std::string(inputAxis.convention));
        add(Group::Spectral, "Reference channel (one-based)", inputAxis.referenceIndex + 1.);
        add(Group::Spectral, "Reference velocity", inputAxis.referenceKms, "km/s");
        add(Group::Spectral, "Velocity step", inputAxis.stepKms, "km/s");
    }
    if (velocityKmPerSecond.size()) {
        const double first = velocityKmPerSecond.front(), last = velocityKmPerSecond.back();
        add(Group::Spectral, "Desktop velocity minimum", std::min(first, last), "km/s", "Physical channel center");
        add(Group::Spectral, "Desktop velocity maximum", std::max(first, last), "km/s", "Physical channel center");
    }

    const auto knownNumber = [&](const char* keyword) {
        const auto* value = metadataValue(keyword);
        return value && std::holds_alternative<double>(*value);
    };
    const bool perPolarizationTsys = knownNumber("TSYS1") && knownNumber("TSYS2");
    add(Group::Polarization, "System temperature",
        std::isfinite(systemTemperature) ? MetadataValue(systemTemperature) : MetadataValue(MetadataState::Missing),
        "K", perPolarizationTsys ? "Mean of TSYS1 and TSYS2 · Spectral extension (HDU 1)" : declaration("TSYS", 1));
    for (std::size_t pol = Lhc; pol <= Rhc; ++pol) {
        const auto unit = this->unit(pol);
        const auto index = pol - Lhc;
        const auto& origin = fitsUnitSources[index];
        const auto key = "TUNIT" + std::to_string(origin.column);
        std::string provenance;
        if (origin.column > 0) {
            provenance = declaration(key.c_str(), 1);
            if (origin.unavailableColumn)
                provenance += "\n" + valueText(*origin.unavailableColumn, 0);
            if (origin.tableFallback)
                provenance += "\nEffective declaration: " + declaration("BUNIT", 1);
        }
        add(Group::Polarization, pol == Lhc ? "LHC intensity unit" : "RHC intensity unit",
            unit.empty() ? MetadataValue(std::string("Undeclared")) : MetadataValue(unit), {}, std::move(provenance));
    }
    if (unitDiagnostic().mixed())
        add(Group::Polarization, "Amplitude units", unitDiagnostic().warning());

    for (const auto& field : fields) {
        const auto* value = metadataValue(field.keyword, field.hdu);
        const std::string_view key(field.keyword);
        if (observationMetadataField(key, field.hdu) != &field) continue;
        if (!fits && !value &&
            (key == "TSYS1" || key == "TSYS2" || key == "DOPP_VSU" || key == "DOPP_VOB"))
            continue;
        if (value || field.showWhenMissing) {
            std::string label(field.label);
            if (!fits && key == "FRQ_BEG") label = "Tuning lower frequency";
            if (!fits && key == "FRQ_END") label = "Tuning upper frequency";
            add(field.group, std::move(label), value ? *value : MetadataValue(MetadataState::Missing),
                field.unit, declaration(field.keyword, field.hdu));
        }
    }
    for (const auto& card : metadata) {
        if (card.hdu == card.field->hdu) continue;
        const auto* authoritative = metadataValue(card.field->keyword);
        const std::string_view key(card.field->keyword);
        // Required extension values live directly in the scientific record.
        MetadataValue required = MetadataState::Missing;
        if (key == "DATE-OBS") required = isoTime;
        if (key == "FREQ") required = restFrequencyMHz;
        if (key == "FRQ_RANG") required = bandwidthMHz;
        if (key == "VSYS") required = systemicVelocityKmPerSecond;
        if (key == "DOPP_VTO") required = dopplerTotalKmPerSecond;
        if (!authoritative && !std::holds_alternative<MetadataState>(required)) authoritative = &required;
        const auto matches = [&] {
            if (!authoritative) return false;
            if (key == "FREQ") {
                const auto* frequency = std::get_if<double>(&card.value);
                return frequency && *frequency / 1e6 == restFrequencyMHz;
            }
            return *authoritative == card.value;
        };
        if (matches()) continue;
        const bool conflict = authoritative && !std::holds_alternative<MetadataState>(*authoritative) &&
                              !std::holds_alternative<MetadataState>(card.value);
        add(Group::Provenance, std::string(card.field->keyword) + " (primary)",
            card.value, key == "FREQ" ? "Hz" : card.field->unit,
            declaration(card.field->keyword, card.hdu) +
            (conflict ? "\nDiffers from the spectral extension declaration." :
                        "\nIndependent declaration. Desktop uses the spectral extension."));
    }
    std::stable_sort(rows.begin(), rows.end(), [](const auto& left, const auto& right) {
        return left.group < right.group;
    });
    return rows;
}

std::string Observation::properties() const
{
    std::string text;
    for (const auto& row : propertyRows()) text += row.label + " = " + row.exact + '\n';
    return text;
}
