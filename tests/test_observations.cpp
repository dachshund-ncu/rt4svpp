// Build with: g++ -std=c++17 tests/test_observations.cpp data/*.cpp -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/test_observations
#include "../data/export_table.h"
#include "../data/spectral_container.h"

#include <fitsio.h>

#include <algorithm>
#include <random>
#include <thread>
#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

namespace fs = std::filesystem;

void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template <typename Operation>
void expectError(Operation operation, const std::string& detail)
{
    try {
        operation();
    } catch (const std::exception& error) {
        if (std::string(error.what()).find(detail) != std::string::npos)
            return;
        throw std::runtime_error("Expected '" + detail + "', got: " + error.what());
    }
    throw std::runtime_error("Expected an error containing: " + detail);
}

std::string readFile(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("Cannot open test file " + path.u8string());
    return {std::istreambuf_iterator<char>(file), {}};
}

void writeFile(const fs::path& path, const std::string& text)
{
    std::ofstream file(path, std::ios::binary);
    file << text;
    file.close();
    require(static_cast<bool>(file), "Writing a test fixture failed");
}

void makeAvr(const fs::path& path)
{
    std::vector<std::string> lines(1080, "preserve this AVR record");
    lines[0] = "???";
    lines[1] = "22 56 17 62 1 49";
    lines[3] = "120 30 45 15";
    lines[4] = "date240609";
    lines[6] = "65.5";
    lines[10] = "2048 2 0 -3 6668.51807";
    lines[11] = "test";
    lines[13] = "17 11 29.25";
    const std::array<int, polarizationCount> offsets{17, 287, 557, 827};
    for (std::size_t pol = 0; pol < offsets.size(); ++pol) {
        for (int row = 0; row < 250; ++row) {
            auto& line = lines[offsets[pol] + row];
            line.clear();
            for (int sample = 0; sample < 8; ++sample)
                line += " " + std::to_string(1000 * (1 + pol) + 8 * row + sample);
        }
    }
    std::ofstream output(path);
    for (const auto& line : lines)
        output << line << '\n';
    output.close();
    require(static_cast<bool>(output), "Writing the AVR fixture failed");
}

void checkFitsStatus(int status)
{
    if (status) {
        char message[FLEN_STATUS];
        fits_get_errstatus(status, message);
        throw std::runtime_error(message);
    }
}

void alterFits(const fs::path& path, long rows, double velocity, const char* date = nullptr)
{
    fitsfile* fits = nullptr;
    int status = 0;
    fits_open_diskfile(&fits, path.u8string().c_str(), READWRITE, &status);
    checkFitsStatus(status);
    fits_movabs_hdu(fits, 2, nullptr, &status);
    fits_update_key(fits, TDOUBLE, "VSYS", &velocity, nullptr, &status);
    if (date)
        fits_update_key(fits, TSTRING, "DATE-OBS", const_cast<char*>(date), nullptr, &status);
    if (rows < 2048)
        fits_delete_rows(fits, rows + 1, 2048 - rows, &status);
    int closeStatus = 0;
    fits_close_file(fits, &closeStatus);
    checkFitsStatus(status ? status : closeStatus);
}

void setUnitCards(const fs::path& path, const char* left, const char* right, const char* fallback)
{
    fitsfile* fits = nullptr;
    int status = 0;
    fits_open_diskfile(&fits, path.u8string().c_str(), READWRITE, &status);
    checkFitsStatus(status);
    fits_movabs_hdu(fits, 2, nullptr, &status);
    if (left)
        fits_update_key(fits, TSTRING, "TUNIT1", const_cast<char*>(left), nullptr, &status);
    if (right)
        fits_update_key(fits, TSTRING, "TUNIT2", const_cast<char*>(right), nullptr, &status);
    if (fallback)
        fits_update_key(fits, TSTRING, "BUNIT", const_cast<char*>(fallback), nullptr, &status);
    int closeStatus = 0;
    fits_close_file(fits, &closeStatus);
    checkFitsStatus(status ? status : closeStatus);
}

void testUnits(const fs::path& root, const fs::path& original)
{
    const auto dir = root / "units";
    fs::create_directory(dir);
    auto fixture = [&](const char* name, const char* left, const char* right, const char* fallback = nullptr) {
        const auto path = dir / name;
        fs::copy_file(original, path);
        setUnitCards(path, left, right, fallback);
        return path.u8string();
    };
    const auto kelvin = fixture("kelvin.fits", "K", "K");
    const auto jy = fixture("jy.fits", "Jy", "Jy");
    const auto fallback = fixture("fallback.fits", " ", nullptr, "K");
    const auto conflicting = fixture("conflicting.fits", "K", "Jy");
    const auto partial = fixture("partial.fits", "K", nullptr);
    spectral_container data;
    data.setLoadConfiguration({4,1});
    data.load({original.u8string()});
    require(data.intensityUnit().empty(), "Undeclared unit inferred");
    const auto reference = data.observation(0);
    data.load({kelvin, fallback}, dir, "flagged_obs.dat", observation_io::SelectionKind::Automatic);
    require(data.intensityUnit() == "K", "FITS K or fallback lost");
    require(data.observation(0).flux == reference.flux && data.observation(0).rms == reference.rms,
            "Unit declaration changed scientific data");
    data.setExportFormat(spectral_container::ExportFormat::Csv, ';');
    data.averageOverVelocity4Pols(100, 110, true);
    require(readFile(data.getAverOverVelFileName(100,110)).find("I (K);I_error (K)") != std::string::npos,
            "AOV units missing");
    data.integrate4Pols(100, 110, true);
    require(readFile(data.getIntegrationFileName(100,110)).find("I (K km/s)") != std::string::npos,
            "Integration units missing");
    data.setExportFormat(spectral_container::ExportFormat::Text, ',');
    data.saveSpectrum(1);
    require(readFile(data.getFileNameForAsciiSave(1)).find("# Intensity unit: K") != std::string::npos,
            "Spectrum unit missing");
    // All variants differ only in FITS unit metadata, not samples or axes.
    const auto unknown = fixture("unknown.fits", nullptr, nullptr);
    const auto unknown2 = fixture("unknown2.fits", nullptr, nullptr);
    const auto jy2 = fixture("jy2.fits", "Jy", "Jy");
    const auto load = [&](std::vector<std::string> paths) {
        data.load(paths, dir, "flagged_obs.dat", observation_io::SelectionKind::Automatic);
    };
    load({unknown, unknown2});
    const auto baseAot=spectral_analysis::averageOverTime(data.observations(),0,2);
    const auto baseVar=spectral_analysis::variability(data.observations(),0,2,.1);
    const auto baseIntegral=data.getIntegrate(100,110);
    const auto baseAov=data.averageOverVelocity(100,110);
    const auto basePeak=spectral_analysis::peakMean(data.observation(0),100,110);
    const auto baseNative=data.lightCurveAtVelocity(reference.velocityKmPerSecond[100]);

    struct Case {std::vector<std::string> paths; const char* label; bool ambiguous, conflict;};
    const std::vector<Case> cases={
        {{jy,jy2},"Jy",false,false}, {{kelvin,fallback},"K",false,false},
        {{unknown,unknown2},"",false,false}, {{jy,unknown},"uncertain units",true,false},
        {{kelvin,unknown},"uncertain units",true,false}, {{kelvin,jy},"mixed units",true,true},
        {{conflicting,partial},"mixed units",true,true}, {{partial,kelvin},"uncertain units",true,false}
    };
    for (const auto& c:cases) {
        load(c.paths);
        require(data.size()==2 && data.intensityUnit()==c.label && data.mixedUnits()==c.ambiguous &&
                data.unitDiagnostic().conflicting==c.conflict,"Unit diagnostic classification");
        for (const auto& epoch:data.observations())
            require(epoch.flux==reference.flux && epoch.rms==reference.rms,"Metadata altered native or Stokes samples/RMS");
        data.setRmsWindows(data.rmsWindows());
        const auto aot=spectral_analysis::averageOverTime(data.observations(),0,2);
        const auto variability=spectral_analysis::variability(data.observations(),0,2,.1);
        require(aot.flux==baseAot.flux && aot.rms==baseAot.rms && variability.vi==baseVar.vi &&
                variability.fi==baseVar.fi && variability.reducedChiSquared==baseVar.reducedChiSquared &&
                data.getIntegrate(100,110)==baseIntegral,"Metadata changed cross-epoch/independent science");
        const auto aov=data.averageOverVelocity(100,110);
        const auto native=data.lightCurveAtVelocity(reference.velocityKmPerSecond[100]);
        for (std::size_t i=0;i<data.size();++i) {
            require(aov.epochs[i].flux==baseAov.epochs[i].flux && aov.epochs[i].rms==baseAov.epochs[i].rms &&
                    native.epochs[i].flux==baseNative.epochs[i].flux && native.epochs[i].rms==baseNative.epochs[i].rms,
                    "Metadata changed AOV or native curve");
            const auto peak=spectral_analysis::peakMean(data.observation(i),100,110);
            require(peak.flux==basePeak.flux && peak.velocity==basePeak.velocity,"Metadata changed peak extraction");
        }
        data.setExportFormat(spectral_container::ExportFormat::Csv,';');
        data.averageOverVelocity4Pols(100,110,false);
        data.averOverTime4Pols(1,2);
        data.spectralIndex4Pol(1,2,.1);
        data.integrate4Pols(100,110,false);
        data.extractLCS4Pol(100,110,false);
        data.exportRmsData();
        data.saveDynamicSpectrumToFile(1,2,100,110,false);
        data.saveSpectrum(1);
        if(c.ambiguous) {
            for (const auto& path:{data.getAverOverVelFileName(100,110),data.getIntegrationFileName(100,110),
                                  data.getExtractedFileName(100,110),data.getFileNameForExportedRms(),data.getDynSpecFileName(1,2)})
                require(readFile(path).find("I_unit;V_unit;LHC_unit;RHC_unit;amplitude_unit_status")!=std::string::npos,"Independent export unit provenance missing");
            for (const auto& path:{data.getAverOverTimeFileName(1,2),data.getVIFileName(1,2),data.getFIFileName(1,2),data.getChi2RedFileName(1,2)})
                require(readFile(path).find("# Amplitude unit warning:")!=std::string::npos &&
                        readFile(path).find("# Input units:")!=std::string::npos,"Aggregate export diagnostic missing");
        }
    }
    load({kelvin,jy});
    data.setExportFormat(spectral_container::ExportFormat::Text,',');
    data.averOverTime4Pols(1,1);
    require(readFile(data.getAverOverTimeFileName(1,1)).find("# Intensity unit: K")!=std::string::npos,"Subset export mislabeled");
    data.averageOverVelocity4Pols(100,110,false);
    require(readFile(data.getAverOverVelFileName(100,110)).find("I_unit V_unit LHC_unit RHC_unit")!=std::string::npos,"Mixed fixed-width unit fields absent");
    load({conflicting});
    require(data.observation(0).unit(Lhc)=="K" && data.observation(0).unit(Rhc)=="Jy" &&
            data.observation(0).displayUnit(StokesI)=="mixed units","Circular conflict declarations lost");
    data.saveSpectrum(1);
    require(readFile(data.getFileNameForAsciiSave(1)).find("\"mixed units\" \"mixed units\" \"K\" \"Jy\"")!=std::string::npos,"Native spectrum units lost");
    // Unit declarations do not create missing samples or prevent normal edits.
    data.rotate(1);
    const auto calibration=dir/"unit-calibration.dat";
    writeFile(calibration,"5000 2\n");
    data.loadLHCCaltab(calibration.u8string());data.loadRHCCaltab(calibration.u8string());
    data.calibrateAll();
    require(std::isfinite(data.observation(0).rms[StokesI]) && data.hasEdits(),"Mixed-unit edits rejected");
    require(data.saveModifiedEpochs().size()==1,"Mixed-unit write-back failed");
    data.reload();
    require(data.observation(0).unit(Lhc)=="K" && data.observation(0).unit(Rhc)=="Jy" &&
            std::isfinite(data.observation(0).flux[StokesI][100]),"Write-back lost declarations or Stokes");
    load({partial});
    require(data.observation(0).unit(Rhc).empty() && data.observation(0).displayUnit(StokesI)=="uncertain units","Missing circular unit inferred");
    expectError([&]{data.load({dir.string()+"/missing.fits"});}, "missing");
    require(data.size()==1 && data.observation(0).filename=="partial.fits","Failed load replaced data");

}

bool sameSample(double actual, double expected)
{
    return (std::isnan(actual) && std::isnan(expected)) ||
           std::memcmp(&actual, &expected, sizeof(double)) == 0;
}

void checkExactStokes(const Observation& observation)
{
    for (std::size_t channel = 0; channel < observation.channels.size(); ++channel) {
        const double left = observation.flux[Lhc][channel];
        const double right = observation.flux[Rhc][channel];
        require(sameSample(observation.flux[StokesI][channel], (left + right) / 2.) &&
                sameSample(observation.flux[StokesV][channel], (right - left) / 2.),
                "Derived sample differed from eager Float64 Stokes");
    }
}

void testDerivedRows(const fs::path& input)
{
    const double maximum = std::numeric_limits<double>::max();
    const double infinity = std::numeric_limits<double>::infinity();
    const double smallest = std::numeric_limits<double>::denorm_min();
    const double missing = std::numeric_limits<double>::quiet_NaN();
    const SampleRow left{0., -0., 0., smallest, maximum, -maximum, missing, 1.};
    const SampleRow right{0., -0., -0., smallest, maximum, maximum, 1., missing};
    const auto exact = SampleRow::stokes(left, right);
    const double expectedI[]{0., -0., 0., smallest, infinity, 0., missing, missing};
    const double expectedV[]{0., 0., -0., 0., 0., infinity, missing, missing};
    for (std::size_t channel = 0; channel < left.size(); ++channel) {
        require(sameSample(exact[0][channel], expectedI[channel]) &&
                sameSample(exact[1][channel], expectedV[channel]), "Stokes edge arithmetic changed");
    }
    const auto floatMaximum = std::numeric_limits<float>::max();
    const auto floatTiny = std::numeric_limits<float>::denorm_min();
    const auto mixed = SampleRow::stokes(SampleRow(std::vector<float>{floatMaximum, floatTiny, -0.}),
                                        SampleRow{floatMaximum, 0., -0.});
    require(sameSample(mixed[0][0], static_cast<double>(floatMaximum)) &&
            sameSample(mixed[0][1], static_cast<double>(floatTiny) / 2.) &&
            sameSample(mixed[0][2], -0.), "Stokes computed at native Float32 precision");

    const auto compact = SampleRow::stokes(SampleRow(std::vector<float>{floatMaximum, floatTiny}),
                                         SampleRow(std::vector<float>{floatMaximum, 0.f}));
    require(sameSample(compact[0][0], static_cast<double>(floatMaximum)) &&
            sameSample(compact[0][1], static_cast<double>(floatTiny) / 2.),
            "Two compact circular rows produced Float32 Stokes");

    std::vector<Observation> tiny(2);
    for (std::size_t i = 0; i < tiny.size(); ++i) {
        tiny[i].channels = SharedAxis{1.};
        tiny[i].flux[Lhc] = SampleRow{i == 0 ? 2. * smallest : smallest};
        tiny[i].flux[Rhc] = SampleRow{0.};
        spectral_analysis::deriveStokes(tiny[i]);
    }
    require(sameSample(spectral_analysis::averageOverTime(tiny, 0, 2).flux[StokesI][0], 0.),
            "AOT contracted a subnormal Stokes value across its rounding boundary");

    std::array<double, 4> chunk{{42., 0., 0., 42.}};
    exact[1].copyTo(2, 2, chunk.data() + 1);
    require(sameSample(chunk[1], -0.) && chunk[0] == 42. && chunk[3] == 42.,
            "Chunk lost signed zero or wrote beyond its bounds");
    exact[1].copyTo(left.size(), 0, nullptr);
    expectError([&] { exact[1].copyTo(left.size() - 1, 2, chunk.data()); }, "exceeds the native row");

    spectral_container data;
    data.setStoragePreference(StoragePreference::ExactLazy);
    data.load({input.u8string()});
    const auto revision = data.dataRevision();
    const auto snapshot = data.observation(0);
    data.requestIntegration(spectral_container::IntegrationSelection::full());

    // A copy of the row owns the exact circular revision, even when the
    // dataset changes while a separate consumer scans the captured samples.
    auto reader = std::async(std::launch::async, [row = snapshot.flux[StokesI]] {
        double sum = 0.;
        row.visit([&](const auto& values) {
            for (std::size_t i = 0; i < values.size(); ++i)
                sum += values[i];
        });
        return sum;
    });
    data.rotate(1, 1, true, true, false, false, false);
    const auto edited = data.observation(0).flux[StokesI];
    require(data.dataRevision().flux != revision.flux && data.dataRevision().rms != revision.rms &&
            !data.cachedIntegration(spectral_container::IntegrationSelection::full()) &&
            data.observation(0).fitsStokesEdited && !edited.isDerived() &&
            edited.storageBytes() == edited.size() * sizeof(double) &&
            data.observation(0).flux[StokesV].isDerived(), "Independent I edit ownership or invalidation");
    data.rotate(1, 2, true, false, false, true, false);
    data.rotate(1, 5, false, false, false, false, true);
    require(data.observation(0).flux[StokesI] == edited &&
            data.observation(0).flux[StokesV] == snapshot.flux[StokesV],
            "Circular edits changed unrederived FITS Stokes values");
    data.recalculateIfromPols(true);
    require(!data.observation(0).fitsStokesEdited && data.observation(0).flux[StokesI].isDerived() &&
            data.observation(0).flux[StokesV].isDerived(), "Explicit rederivation kept an override");
    checkExactStokes(data.observation(0));
    data.load({input.u8string()});
    data = data.emptyWithCurrentSettings(true);
    double eagerSum = 0.;
    for (std::size_t i = 0; i < snapshot.channels.size(); ++i)
        eagerSum += (snapshot.flux[Lhc][i] + snapshot.flux[Rhc][i]) / 2.;
    require(sameSample(reader.get(), eagerSum), "Captured Stokes row changed after replacement or close");
}

void testPrecisionStorage(const fs::path& root, const fs::path& original)
{
    const auto compact = observation_io::read(original);
    require(compact.flux[Lhc].compact() && compact.flux[Rhc].compact() &&
            !compact.flux[StokesI].compact() && !compact.flux[StokesV].compact(),
            "Native E storage policy failed");
    for (auto pol : {StokesI, StokesV})
        require(compact.flux[pol].isDerived() && compact.flux[pol].storageBytes() == 0,
                "FITS decode retained an eager Stokes array");
    checkExactStokes(compact);
    require(compact.flux[Lhc].storageBytes() == 2048 * sizeof(float),
            "Native E samples are not compact");
    auto shifted = compact;
    shifted.flux[Lhc].edit([](auto& row) { row[100] += 1e-12; });
    require(!shifted.flux[Lhc].compact() && shifted.flux[Lhc][100] != compact.flux[Lhc][100],
            "Edit did not promote precision");
    const auto wide = root / "wide-precision.fits";
    fs::copy_file(original, wide);
    fitsfile* handle = nullptr;
    int status = 0;
    fits_open_diskfile(&handle, wide.u8string().c_str(), READWRITE, &status);
    checkFitsStatus(status);
    fits_movabs_hdu(handle, 2, nullptr, &status);
    // Replace Pol 1 with a native D column, retaining all metadata.
    std::vector<double> samples(2048);
    fits_read_col(handle, TDOUBLE, 1, 1, 1, 2048, nullptr, samples.data(), nullptr, &status);
    samples[100] += 1e-9;
    fits_delete_col(handle, 1, &status);
    fits_insert_col(handle, 1, const_cast<char*>("Pol 1"), const_cast<char*>("D"), &status);
    fits_write_col(handle, TDOUBLE, 1, 1, 1, 2048, samples.data(), &status);
    int closeStatus = 0;
    fits_close_file(handle, &closeStatus);
    checkFitsStatus(status ? status : closeStatus);
    const auto precise = observation_io::read(wide);
    require(!precise.flux[Lhc].compact() && precise.flux[Lhc][1947] == samples[100],
            "Native Float64 lost precision");
    checkExactStokes(precise);
    const auto scaled = root / "scaled-precision.fits";
    fs::copy_file(original, scaled);
    status = 0;
    fits_open_diskfile(&handle, scaled.u8string().c_str(), READWRITE, &status);
    checkFitsStatus(status);
    fits_movabs_hdu(handle, 2, nullptr, &status);
    double scale = 1.000000001;
    fits_update_key(handle, TDOUBLE, "TSCAL1", &scale, nullptr, &status);
    closeStatus = 0;
    fits_close_file(handle, &closeStatus);
    checkFitsStatus(status ? status : closeStatus);
    const auto physical = observation_io::read(scaled);
    require(!physical.flux[Lhc].compact() && physical.flux[Lhc][100] == compact.flux[Lhc][100]*scale,
            "Scaled E physical values lost precision");
    checkExactStokes(physical);
    spectral_container data;
    data.load({original.u8string(), wide.u8string(), scaled.u8string()});
    require(&data.observation(0).channels.values() == &data.observation(1).channels.values() &&
            &data.observation(0).velocityKmPerSecond.values() == &data.observation(1).velocityKmPerSecond.values(),
            "Exact grids are not shared");
}

void testAdaptiveStorage(const fs::path& root, const fs::path& input)
{
    constexpr auto GiB = std::uint64_t{1} << 30;
    using P = StoragePreference;
    using S = ExactStorage;
    StorageEstimate tiny;
    auto layout = observation_io::inspectLayout(input);
    require(layout && layout->channels == 2048 && layout->circularBytesPerChannel == 8,
            "Native E column estimate");
    auto wide = observation_io::inspectLayout(root / "wide-precision.fits");
    require(wide && wide->channels == 2048 && wide->circularBytesPerChannel == 12,
            "Native mixed E/D column estimate");
    tiny.add(*layout);
    tiny.add(*wide);
    tiny.add({2048, 0, true});
    require(tiny.circular == 2048 * 20 && tiny.fullStokes == 2048 * 32 &&
            tiny.independent == 2048 * 32 && tiny.axesUpperBound == 3 * 2048 * 16,
            "Mixed precision estimate arithmetic");

    const MemoryInformation roomy{32 * GiB, 18 * GiB, {}, {}, {}, false};
    const MemoryInformation small{8 * GiB, 7 * GiB, {}, {}, {}, false};
    const auto fullDecision = chooseStorage(P::Automatic, roomy, tiny, 0);
    require(fullDecision.effective == S::Full && fullDecision.availableBudget.has_value(),
            "Automatic should use full for a small dataset with headroom");
    require(chooseStorage(P::Automatic, small, tiny, 0).effective == S::Lazy &&
            chooseStorage(P::Automatic, {}, tiny, 0).effective == S::Lazy &&
            chooseStorage(P::ExactLazy, roomy, tiny, 0).effective == S::Lazy &&
            chooseStorage(P::ExactFull, {}, tiny, 0).effective == S::Full,
            "Low/unknown-memory resolution or explicit priority");
    auto restricted = roomy;
    restricted.physicalLimit = 12 * GiB;
    restricted.limitHeadroom = GiB / 4;
    require(chooseStorage(P::Automatic, restricted, tiny, 0).effective == S::Lazy &&
            chooseStorage(P::ExactFull, restricted, tiny, 0).warnFull &&
            chooseStorage(P::Automatic, roomy, tiny, 30 * GiB).effective == S::Lazy,
            "Restricted or staged memory budget");
    auto incomplete = tiny;
    incomplete.complete = false;
    require(chooseStorage(P::Automatic, roomy, incomplete, 0).effective == S::Lazy,
            "Incomplete preflight should leave Auto lazy");
    const auto native = systemMemoryInformation();
#if defined(__linux__)
    require(native.total && native.available && *native.available <= *native.total,
            "Linux physical memory provider did not return usable bytes");
#endif

    spectral_container eager, lazy;
    eager.setMemoryProvider([&] { return roomy; });
    lazy.setStoragePreference(P::ExactLazy);
    const std::vector<std::string> paths{input.u8string()};
    eager.load(paths);
    lazy.load(paths);
    require(eager.storageDecision()->effective == S::Full && lazy.storageDecision()->effective == S::Lazy &&
            !eager.observation(0).flux[StokesI].isDerived() && lazy.observation(0).flux[StokesI].isDerived(),
            "Resolved mode was not applied to FITS");
    const auto compare = [&] {
        for (std::size_t p = 0; p < polarizationCount; ++p) {
            require(sameSample(eager.observation(0).rms[p], lazy.observation(0).rms[p]), "Noise mode parity");
            for (std::size_t c = 0; c < eager.commonChannelCount(); ++c)
                require(sameSample(eager.observation(0).flux[p][c], lazy.observation(0).flux[p][c]), "Exact Full/Lazy sample parity");
        }
    };
    compare();
    require(eager.storagePayload().fullStokes == 2048 * 16 && lazy.storagePayload().fullStokes == 0,
            "Actual Stokes ownership");
    for (auto* data : {&eager, &lazy}) {
        data->setNoiseConfiguration(data->rmsWindows(), NoiseEstimator::LegacyRms);
        data->rotate(1, 1, true, true, false, false, false);
        data->rotate(1, 2, true, false, false, true, false);
        require(data->storagePayload().overrides == 2048 * 8, "Edited I payload accounting");
    }
    require(eager.storagePayload().snapshots == 0 && lazy.storagePayload().snapshots == 2048 * 4,
            "Frozen compact circular snapshot accounting");
    compare();
    for (auto* data : {&eager, &lazy}) data->recalculateIfromPols();
    compare();
    require(!eager.observation(0).flux[StokesV].isDerived() && lazy.observation(0).flux[StokesV].isDerived(),
            "Rederivation lost the dataset representation");

    eager.setLoadConfiguration({1, 1});
    eager.setStoragePreference(P::ExactFull);
    const auto revision = eager.dataRevision();
    const auto cohort = std::vector<std::string>(4, input.u8string());
    expectError([&] {
        eager.load(cohort, [](std::size_t done, std::size_t) { if (done == 1) throw std::bad_alloc(); });
    }, "Exact Full could not allocate");
    require(eager.size() == 1 && eager.hasEdits() && eager.dataRevision() == revision &&
            eager.storageDecision()->effective == S::Full, "Explicit failure changed the active dataset");

    eager.setStoragePreference(P::Automatic);
    std::vector<std::size_t> progress;
    eager.load(cohort, [&](std::size_t done, std::size_t) {
        progress.push_back(done);
        if (done == 1) throw std::bad_alloc();
    });
    require(progress == std::vector<std::size_t>{0,1,2,3,4} &&
            eager.storageDecision()->requested == P::Automatic && eager.storageDecision()->effective == S::Lazy &&
            eager.storageDecision()->active > 0 && eager.size() == 4 && !eager.hasEdits(),
            "Automatic retry did not publish the lazy dataset with monotone progress");
    std::cout << "Adaptive exact storage, ownership, platform memory and allocation recovery passed.\n";
}

void testSnapshotExports(const fs::path& root, const fs::path& original)
{
    const auto dir = root / "snapshot-exports";
    fs::create_directory(dir);
    spectral_container data;
    data.load({original.u8string()}, dir, "flagged_obs.dat", observation_io::SelectionKind::Automatic);
    data.setExportFormat(spectral_container::ExportFormat::Csv, ';');
    const auto capture = data.averageOverVelocity(100, 110);
    data.averageOverVelocity4Pols(100, 110, true);
    const auto automatic = readFile(data.getAverOverVelFileName(100, 110));
    const auto custom = (dir / "custom.csv").u8string();
    data.exportVelocityAverage(capture, true, custom);
    require(readFile(custom) == automatic, "Explicit destination changed export data");
    data.rotate(1);
    data.exportVelocityAverage(capture, true, custom);
    require(readFile(custom) == automatic, "Collected result changed after edit");
    const auto spectrum = (dir / "custom-spectrum.csv").u8string();
    data.averOverTime4Pols(1, 1, spectrum);
    require(fs::exists(spectrum) && !fs::exists(data.getAverOverTimeFileName(1, 1)),
            "Export ignored explicit path");
}

void makeMissingFitsSample(const fs::path& path)
{
    fitsfile* fits = nullptr;
    int status = 0;
    fits_open_diskfile(&fits, path.u8string().c_str(), READWRITE, &status);
    checkFitsStatus(status);
    fits_movabs_hdu(fits, 2, nullptr, &status);
    fits_write_col_null(fits, 1, 149, 1, 1, &status);
    int closeStatus = 0;
    fits_close_file(fits, &closeStatus);
    checkFitsStatus(status ? status : closeStatus);
}

std::array<double, 2> rawFitsEdges(const fs::path& path)
{
    fitsfile* fits = nullptr;
    int status = 0;
    fits_open_diskfile(&fits, path.u8string().c_str(), READONLY, &status);
    checkFitsStatus(status);
    fits_movabs_hdu(fits, 2, nullptr, &status);
    std::array<double, 2> edges{};
    fits_read_col(fits, TDOUBLE, 1, 1, 1, 1, nullptr, &edges.front(), nullptr, &status);
    fits_read_col(fits, TDOUBLE, 1, 2048, 1, 1, nullptr, &edges.back(), nullptr, &status);
    int closeStatus = 0;
    fits_close_file(fits, &closeStatus);
    checkFitsStatus(status ? status : closeStatus);
    return edges;
}

void checkEditedReload(const Observation& edited, const Observation& reloaded)
{
    require(reloaded.filename == edited.filename && reloaded.mjd == edited.mjd &&
            reloaded.properties() == edited.properties() && reloaded.velocityKmPerSecond == edited.velocityKmPerSecond,
            "Write-back changed metadata or the file identity");
    require(reloaded.flux == edited.flux, "Write-back changed polarization samples");
    require(reloaded.rms == edited.rms && !reloaded.dirty(), "Reload left stale derived data or edit state");
}

void testRotation(const fs::path& root, const fs::path& fixture)
{
    const auto path = root / "rotation.fits";
    fs::copy_file(fixture, path);
    fitsfile* handle = nullptr;
    int status = 0;
    fits_open_file(&handle, path.string().c_str(), READWRITE, &status);
    fits_movabs_hdu(handle, 2, nullptr, &status);
    double impulse = 1234.5;
    fits_write_col(handle, TDOUBLE, 1, 2048 - maskedEdgeChannels, 1, 1, &impulse, &status);
    fits_close_file(handle, &status);
    require(!status, "Could not stage rotation impulse");
    for (unsigned selection : {1u, 2u, 4u, 8u, 15u}) {
        spectral_container data;
        data.load({path.u8string()});
        require(data.canReload(), "Rotation regression requires a file-backed input");
        const auto initial = data.observation(0);
        const int n = int(initial.channels.size());
        require(initial.flux[Lhc][maskedEdgeChannels] == impulse, "Invalid native impulse");
        int total = 0;
        const auto step = [&](int k) {
            data.rotate(1, std::abs(k), k >= 0, selection&1, selection&2, selection&4, selection&8);
            total = ((total + k) % n + n) % n;
            const auto& row = data.observation(0);
            require(row.velocityKmPerSecond == initial.velocityKmPerSecond, "Rotation changed velocity");
            for (int i = 0; i < n; ++i) {
                const int source = (i + total) % n;
                const double left = initial.flux[Lhc][selection&4 ? source : i];
                const double right = initial.flux[Rhc][selection&8 ? source : i];
                const double expected[] = {
                    selection&1 ? initial.flux[StokesI][source] : (left + right) / 2.,
                    selection&2 ? initial.flux[StokesV][source] : (right - left) / 2., left, right};
                for (int pol = 0; pol < 4; ++pol)
                    require(row.flux[pol][i] == expected[pol], "Native modulo permutation mismatch");
                require(row.fixed(Lhc, i) == initial.fixed(Lhc, selection&4 ? source : i),
                        "Rotated fixed sample lost its provenance");
            }
        };
        step(0); step(n);
        require(!data.hasEdits(), "Identity operation dirtied file");
        for (int k : {1, -1, 10, -5, 20, -25, 10, 20, 30, -60, 8195, -8195}) step(k);
        std::mt19937 random(106);
        for (int i = 0; i < 80; ++i) step(int(random()%100001)-50000);
        step(-total);
        require(data.observation(0).flux == initial.flux, "Not reversible");
        if (selection == 15) {
            data.saveModifiedEpochs();
            require(data.observation(0).flux == initial.flux, "Returned impulse changed on write");
            step(1);
            const auto edges = rawFitsEdges(path);
            data.saveModifiedEpochs();
            require(rawFitsEdges(path) == edges && data.observation(0).flux[Lhc][maskedEdgeChannels-1] == 0.,
                    "Physical or decoded FITS edge changed unexpectedly");
            const auto saved = data.observation(0);
            data.reload();
            checkEditedReload(saved, data.observation(0));
            require(data.saveModifiedEpochs().empty(), "Repeated save reapplied edit");
        }
    }
}

void testRotationHistory(const fs::path& root, const fs::path& fixture)
{
    std::vector<std::string> paths;
    for (const auto* name : {"c.fits", "b.fits", "a.fits"}) {
        paths.push_back((root / name).u8string());
        fs::copy_file(fixture, paths.back());
    }
    spectral_container data;
    data.load(paths);
    const auto initial = data.observation(0);
    data.rotate(1, 5);
    const auto first = data.observation(0).flux;
    data.rotate(2, 3);
    data.rotate(1, 2, false);
    data.rotate(3, 8195);
    data.undoRotation(2);
    require(!data.observation(1).dirty() && data.observation(2).dirty(), "Duplicate MJD confused histories");
    data.undoRotation(1);
    require(data.observation(0).flux == first, "Wrong observation stack");
    data.undoRotation(1);
    require(data.observation(0).flux == initial.flux, "Second undo");
    data.undoAllRotations();
    data.rotateRange(1, 3, 5, 15);
    data.undoRotation(2);
    require(data.observation(0).flux == first && data.observation(1).flux == initial.flux &&
            data.observation(2).flux == first, "Range was undone as a unit");
    std::vector<Observation> expected;
    for (unsigned mask : {1u, 2u, 4u, 15u, 8u}) {
        expected.push_back(data.observation(0));
        data.rotateRange(1, 1, mask == 2 ? -8195 : 17, mask);
    }
    for (auto it = expected.rbegin(); it != expected.rend(); ++it) {
        data.undoRotation(1);
        const auto& row = data.observation(0);
        require(row.flux == it->flux && row.fixedSamples == it->fixedSamples &&
                row.fitsStokesEdited == it->fitsStokesEdited && row.stokesOverrides == it->stokesOverrides,
                "Mixed inverse lost independent I/V");
    }
    require(data.saveModifiedEpochs(1).size() == 1 && data.observation(2).dirty(), "Single save changed other epoch");
    const auto saved = data.observation(0);
    require(saved.flux[Lhc][23] == 0 && saved.flux[Lhc][24] == initial.flux[Lhc][29], "Final edge mask");
    data.rotate(1, 3);
    data.undoRotation(1);
    require(data.undoRotation(1).empty() && data.observation(0).flux == saved.flux, "Crossed save boundary");
    data.rotateRange(3, 3, 4, 1);
    data.rotateRange(3, 3, -6, 8);
    data.recalculateIfromPols();
    data.undoRotation(3);
    require(!data.observation(2).fitsStokesEdited && data.observation(2).flux == first,
            "Undo resurrected explicitly discarded I/V");
    data.undoAllRotations();
    require(!data.hasEdits() && data.observation(0).flux == saved.flux &&
            data.observation(2).flux == initial.flux, "Lost individual baselines");
    data.reload();
    require(data.undoAllRotations().empty() && data.observation(0).flux == saved.flux, "Reload inherited history");
}

void testLoading(const fs::path& root, const fs::path& early, const fs::path& late)
{
    const auto tied = root / "tied.fits";
    fs::copy_file(late, tied);
    const auto list = root / "list.txt";
    writeFile(list, late.filename().u8string() + "\r\n\r\n" + early.filename().u8string() +
                    "\n" + tied.filename().u8string() + "\n");

    spectral_container data;
    require(data.empty() && !data.canReload(), "A default dataset has observations or a reload selection");
    expectError([&] { data.reload(); }, "No observation inputs");
    std::vector<std::size_t> progress;
    data.load({list.u8string()}, [&](std::size_t current, std::size_t total) {
        require(total == 3, "Progress must count all selected files");
        if (current == 3)
            require(data.empty(), "Progress saw a partially published load");
        progress.push_back(current);
    });
    require(progress == std::vector<std::size_t>{0, 1, 2, 3}, "Incorrect load progress");
    require(data.size() == 3 && data.commonChannelCount() == 2048 && data.canReload(),
            "The observation list did not load");
    const auto& first = data.observation(0);
    require(first.filename == early.filename().u8string() && fs::u8path(first.absolutePath) == early &&
            first.isoTime == "2009-06-24T17:11:29" && first.mjd < data.observation(1).mjd,
            "Chronological sort detached the filename, path or time");
    require(data.observation(1).filename == late.filename().u8string() &&
            data.observation(2).filename == tied.filename().u8string(), "Sorting did not preserve equal-MJD input order");
    require(first.properties().find(first.isoTime) != std::string::npos &&
            first.properties().find(first.filename) != std::string::npos &&
            std::abs(first.restFrequencyMHz - 6668.51807) < 1e-7 && first.bandwidthMHz == 2. &&
            first.channels.front() == 1. && first.channels.back() == 2048.,
            "Observation metadata or axes were not preserved");
    for (std::size_t channel = 24; channel < first.channels.size() - 24; ++channel) {
        const double left = first.flux[Lhc][channel];
        const double right = first.flux[Rhc][channel];
        require(first.flux[StokesI][channel] == (left + right) / 2. &&
                first.flux[StokesV][channel] == (right - left) / 2., "Incorrect FITS polarization convention");
    }

    data.setNormalizationCoeffs(100, 105);
    data.rotate(3);
    const auto oldFlux = data.observation(2).flux;
    const auto oldNormalization = data.observation(2).normalization;
    require(data.hasEdits() && data.observation(2).dirty() && !data.observation(1).dirty(),
            "An edit targeted the wrong observation");

    const auto empty = root / "empty.txt";
    const auto broken = root / "bad.fits";
    const auto brokenAvr = root / "bad.avr";
    const auto missing = root / "missing.fits";
    writeFile(empty, "\r\n");
    writeFile(broken, "SIMPLE  =");
    writeFile(brokenAvr, "???\n");
    expectError([&] { data.load({}); }, "No observation inputs");
    expectError([&] { data.load({empty.u8string()}); }, empty.u8string());
    expectError([&] { data.load({broken.u8string()}); }, broken.u8string());
    expectError([&] { data.load({brokenAvr.u8string()}); }, "Truncated AVR");
    expectError([&] { data.load({early.u8string(), missing.u8string()}); }, missing.u8string());
    expectError([&] {
        data.load({late.u8string()}, [](std::size_t current, std::size_t) {
            if (current != 0)
                throw std::runtime_error("interrupted");
        });
    }, "interrupted");
    require(data.size() == 3 && data.observation(2).flux == oldFlux &&
            data.observation(2).normalization == oldNormalization && data.observation(2).dirty(),
            "A failed load changed the current observations, normalization or edit state");

    spectral_container invalidFlags;
    invalidFlags.setFlaggedFile(early.u8string());
    expectError([&] { invalidFlags.load({early.u8string()}); }, "Flag file refers to an input observation");
    const auto flags = root / "flagged_obs.dat";
    writeFile(flags, late.filename().u8string()); // The flag action must add a newline first.
    data.flag(1);
    require(readFile(flags) == late.filename().u8string() + "\n" + early.filename().u8string() + "\n",
            "Flagging attached the basename to another entry");
    writeFile(flags, readFile(flags) + tied.filename().u8string() + "\n");
    expectError([&] { data.reload(); }, "All selected observations are flagged");
    require(data.size() == 3 && data.hasEdits(), "An all-flagged reload changed the current dataset");
    spectral_container allFlagged;
    expectError([&] { allFlagged.load({list.u8string()}); }, "All selected observations are flagged");
    require(allFlagged.empty(), "An all-flagged first load published a dataset");

    writeFile(flags, early.filename().u8string() + "\n");
    progress.clear();
    data.reload([&](std::size_t current, std::size_t total) {
        require(total == 3, "Progress skipped a flagged epoch");
        progress.push_back(current);
    });
    require(data.size() == 2 && !data.hasEdits() && data.observation(0).filename == late.filename().u8string() &&
            data.observation(1).normalization[StokesI] == 1. &&
            progress == std::vector<std::size_t>{0, 1, 2, 3}, "Flagged reload or derived state reset failed");
    writeFile(flags, "");
    data.reload();
    require(data.size() == 3 && data.observation(0).filename == early.filename().u8string(),
            "Reload failed to recover a previously flagged observation");

    writeFile(list, late.filename().u8string() + "\n");
    data.reload();
    require(data.size() == 1 && data.observation(0).filename == late.filename().u8string(),
            "Reload failed to re-read the original observation list");
}

void testGrids(const fs::path& root, const fs::path& early, const fs::path& late)
{
    const auto shifted = root / "shifted.fits";
    const auto shorter = root / "short.fits";
    const auto invalidDate = root / "invalid-date.fits";
    const auto missingSample = root / "missing-sample.fits";
    fs::copy_file(late, shifted);
    fs::copy_file(late, shorter);
    fs::copy_file(late, invalidDate);
    fs::copy_file(late, missingSample);
    makeMissingFitsSample(missingSample);
    alterFits(shifted, 2048, -2.);
    alterFits(shorter, 64, -3.);
    alterFits(invalidDate, 2048, -3., "2009-02-30T17:11:29");

    spectral_container data;
    data.load({early.u8string(), shifted.u8string()});
    expectError([&] { data.averOverTime4Pols(1, 2); }, "shifted.fits");
    expectError([&] { data.spectralIndex4Pol(1, 2); }, "shifted.fits");
    expectError([&] { data.load({invalidDate.u8string()}); }, "DATE-OBS in spectral extension (HDU 1): invalid UTC timestamp");
    spectral_container clipped;
    clipped.load({missingSample.u8string()});
    require(clipped.observation(0).clipping[Lhc][1].nonfinite==1 &&
            std::isfinite(clipped.observation(0).rms[Lhc]), "Missing noise sample handling");
    require(data.size() == 2 && data.observation(1).filename == shifted.filename().u8string(),
            "A malformed date replaced the active dataset");

    expectError([&] { data.setRmsWindows({0, 100, 300, 500}); }, "Channel range");
    expectError([&] { data.setRmsWindows({1, 5, 5, 8}); }, "disjoint");
    data.setRmsWindows({100, 200, 300, 400});
    expectError([&] { data.load({shorter.u8string()}); }, "short.fits");
    require(data.commonChannelCount() == 2048 && data.rmsWindows()[0] == 100,
            "Invalid RMS configuration changed the active dataset");

    spectral_container mixed;
    mixed.load({early.u8string(), shorter.u8string()});
    require(mixed.commonChannelCount() == 64 && mixed.observation(0).channels.size() == 2048 &&
            mixed.observation(1).channels.size() == 64 && std::isnan(mixed.observation(1).rms[Lhc]) &&
            mixed.observation(0).clipping[Lhc][1].last == 2023,
            "Mixed widths or short default RMS windows are invalid");
    expectError([&] { mixed.averOverTime4Pols(1, 2); }, "channel counts");
    expectError([&] { mixed.averageOverVelocity4Pols(1, 65, false); }, "Channel range");
    expectError([&] { mixed.getIntegrate(1, 65); }, "Channel range");
    expectError([&] { mixed.setNormalizationCoeffs(1, 65); }, "Channel range");
}

void testWriteBack(const fs::path& root, const fs::path& early, const fs::path& late)
{
    const auto avr = root / fs::u8path(u8"generated-\u0141.AVR.DAT");
    makeAvr(avr);
    spectral_container avrData;
    avrData.load({avr.u8string()});
    const auto& original = avrData.observation(0);
    require(original.smoothing == Smoothing::NativeRT4 && chooseIntegral(IntegralModel::Auto, original.smoothing).effective == IntegralModel::Hanning, "Native AVR lacks PI-confirmed Hanning");
    require(original.format == ObservationFormat::Avr && original.isoTime == "2009-06-24T17:11:29" &&
            original.dateTime[5] == 29.25 && original.flux[StokesV][24] == 2. &&
            original.flux[StokesI][23] == 0. && original.flux[Rhc][2023] == 5.999,
            "AVR metadata, polarization offsets or units are incorrect");
    require(!original.flux[StokesI].isDerived() && !original.flux[StokesV].isDerived() &&
            original.flux[StokesI][24] != (original.flux[Lhc][24] + original.flux[Rhc][24]) / 2.,
            "AVR Stokes were reconstructed instead of read independently");
    avrData.rotate(1, 1, true, true, false, false, false);
    require(avrData.observation(0).flux[StokesI][23] == 1., "AVR rotation erased a sample");
    require(avrData.observation(0).flux[StokesI][24] == 1.001 &&
            avrData.observation(0).flux[StokesV][24] == 2., "AVR Stokes I edit changed another polarization");
    require(avrData.saveModifiedEpochs() == std::vector<std::string>{avr.u8string()}, "AVR save reported wrong paths");
    const auto savedAvr = avrData.observation(0);
    avrData.reload();
    checkEditedReload(savedAvr, avrData.observation(0));
    require(readFile(avr).find("preserve this AVR record") != std::string::npos,
            "AVR write-back discarded unrelated records");

    spectral_container fitsData;
    fitsData.load({late.u8string(), early.u8string()});
    const auto earlyBytes = readFile(early);
    const auto lateBytes = readFile(late);
    const auto rawEdges = rawFitsEdges(late);
    expectError([&] { fitsData.rotate(3); }, "Epoch range");
    fitsData.rotate(2, 1, true, false, true, false, false);
    expectError([&] { fitsData.saveModifiedEpochs(); }, "Recalculate I and V");
    require(fitsData.hasEdits() && readFile(late) == lateBytes, "FITS Stokes rejection changed the source file");
    fitsData.recalculateIfromPols();
    require(!fitsData.hasEdits(), "Discarding a FITS Stokes-only edit left a pending file change");
    fitsData.setNormalizationCoeffs(100, 100);

    const double unrotated = fitsData.observation(1).flux[Lhc][100];
    fitsData.rotate(2, 1, true, false, false, true, false);
    const auto edited = fitsData.observation(1);
    require(edited.flux[Lhc][99] == unrotated && edited.normalization[Lhc] == unrotated &&
            edited.rms[Lhc] == spectral_analysis::rms(edited.flux[Lhc], fitsData.rmsWindows(), fitsData.noiseEstimator()),
            "RMS or normalization was stale after rotation");
    const auto permissions = fs::status(late).permissions();
    fs::permissions(late, fs::perms::owner_read);
    expectError([&] { fitsData.saveModifiedEpochs(); }, "read-only");
    require(fitsData.hasEdits() && readFile(late) == lateBytes, "Read-only save changed the source or retry state");
    fs::permissions(late, permissions);
    require(fitsData.saveModifiedEpochs() == std::vector<std::string>{late.u8string()} &&
            !fitsData.hasEdits() && readFile(early) == earlyBytes && readFile(late) != lateBytes &&
            rawFitsEdges(late) == rawEdges, "Saving the last sorted FITS epoch changed the wrong data");
    const auto published = fitsData.observation(1);
    fitsData.reload();
    checkEditedReload(published, fitsData.observation(1));
    for (std::size_t channel = 0; channel < edited.channels.size(); ++channel) {
        const bool edge = channel < maskedEdgeChannels || channel + maskedEdgeChannels >= edited.channels.size();
        for (std::size_t pol = 0; pol < polarizationCount; ++pol)
            require(fitsData.observation(1).flux[pol][channel] == (edge ? 0. : edited.flux[pol][channel]),
                    "Read-back differs from final mask");
    }

    fitsData.rotate(1);
    fitsData.rotate(2);
    std::ofstream changed(late, std::ios::binary | std::ios::app);
    changed << "external change";
    changed.close();
    const auto changedBytes = readFile(late);
    expectError([&] { fitsData.saveModifiedEpochs(); }, "1 observation(s) saved before failure");
    require(readFile(late) == changedBytes && !fitsData.observation(0).dirty() && fitsData.observation(1).dirty(),
            "Failed write overwrote the externally changed source or lost retry state");
    require(fitsData.hasEdits(), "Failed write cleared pending edits");
    for (const auto& entry : fs::directory_iterator(root))
        require(entry.path().filename().u8string().find(".rt4sv-edit-") != 0, "A write left staging files");
}

void testCalibration(const fs::path& root)
{
    const auto avr = root / "calibration.AVR.DAT";
    makeAvr(avr);
    const auto lhcCalibration = root / "LHC.cal";
    const auto rhcCalibration = root / "RHC.cal";
    const auto invalidCalibration = root / "invalid.cal";
    writeFile(lhcCalibration, "# MJD minus 50000, coefficient\n5005 1\n5009 3\n");
    writeFile(rhcCalibration, "5006 2\n");
    writeFile(invalidCalibration, "5006 0\n");

    spectral_container data;
    data.load({avr.u8string()});
    expectError([&] { data.calibrateAll(); }, "both circular-polarization");
    data.loadLHCCaltab(lhcCalibration.u8string());
    data.loadRHCCaltab(rhcCalibration.u8string());
    expectError([&] { data.loadLHCCaltab(invalidCalibration.u8string()); }, "Invalid calibration row");
    const auto original = data.observation(0);
    data.rotate(1, 1, true, true, false, false, false);
    expectError([&] { data.calibrateAll(); }, "independently edited");
    require(data.observation(0).flux[StokesI][23] == original.flux[StokesI][24],
            "Calibration overwrote independent AVR Stokes");
    data.reload();
    data.setNormalizationCoeffs(100, 100);
    data.rotate(1, 5);
    data.calibrateAll();
    data.undoAllRotations();
    const auto& calibrated = data.observation(0);
    const double factor = 1. + (original.mjd - 55005.) / 4. * 2.;
    require(calibrated.flux[Lhc][24] == original.flux[Lhc][24] * factor &&
            calibrated.flux[Rhc][24] == original.flux[Rhc][24] * 2. &&
            calibrated.flux[StokesI][24] == (calibrated.flux[Lhc][24] + calibrated.flux[Rhc][24]) / 2. &&
            calibrated.flux[StokesV][24] == (calibrated.flux[Rhc][24] - calibrated.flux[Lhc][24]) / 2.,
            "Calibration interpolation, endpoint or polarization conversion is wrong");
    require(!calibrated.flux[StokesI].isDerived() && !calibrated.flux[StokesV].isDerived(),
            "Calibrated AVR rows are independently owned");
    require(calibrated.dirty() && calibrated.rms[StokesV] ==
            spectral_analysis::rms(calibrated.flux[StokesV], data.rmsWindows(), data.noiseEstimator()) &&
            calibrated.normalization[StokesI] == calibrated.flux[StokesI][99],
            "Calibration left stale RMS, normalization or edit state");

    const double expectedSample = calibrated.flux[Lhc][24];
    data.saveModifiedEpochs();
    require(std::abs(data.observation(0).flux[Lhc][24] - expectedSample) <= 0.00005,
            "AVR write-back exceeded its sample precision");
    const auto saved = data.observation(0);
    data.reload();
    checkEditedReload(saved, data.observation(0));

    writeFile(lhcCalibration, "5006 1000000000000\n");
    data.loadLHCCaltab(lhcCalibration.u8string());
    data.calibrateAll();
    const auto bytes = readFile(avr);
    expectError([&] { data.saveModifiedEpochs(); }, "fixed-width field");
    require(data.hasEdits() && readFile(avr) == bytes, "A failed staged AVR write changed the original file");
}

void compareRecords(const Observation& a, const Observation& b)
{
    require(a.absolutePath == b.absolutePath && a.filename == b.filename &&
            a.fileTime == b.fileTime && a.fileSize == b.fileSize && a.format == b.format &&
            a.properties() == b.properties() && a.jd == b.jd && a.mjd == b.mjd &&
            a.decimalYear == b.decimalYear && a.dateTime == b.dateTime &&
            a.intensityUnit == b.intensityUnit && a.circularUnits == b.circularUnits &&
            (a.systemTemperature == b.systemTemperature ||
             (std::isnan(a.systemTemperature) && std::isnan(b.systemTemperature))) &&
            a.restFrequencyMHz == b.restFrequencyMHz && a.bandwidthMHz == b.bandwidthMHz &&
            a.systemicVelocityKmPerSecond == b.systemicVelocityKmPerSecond &&
            a.dopplerTotalKmPerSecond == b.dopplerTotalKmPerSecond &&
            a.channels == b.channels && a.velocityKmPerSecond == b.velocityKmPerSecond &&
            a.flux == b.flux && std::equal(a.rms.begin(), a.rms.end(), b.rms.begin(), sameSample) && a.normalization == b.normalization,
            "Parallel decode changed scientific record or ordering");
    for (std::size_t pol = 0; pol < polarizationCount; ++pol)
        require(a.flux[pol].compact() == b.flux[pol].compact(), "Parallel storage precision changed");
}

void testLegacyNumericKeywords(const fs::path& root, const fs::path& original)
{
    const auto path = root/"numeric-keywords.fits";
    fs::copy_file(original,path);
    fitsfile* file = nullptr;
    int status = 0;
    fits_open_diskfile(&file,path.u8string().c_str(),READWRITE,&status);
    checkFitsStatus(status);
    fits_movabs_hdu(file,2,nullptr,&status);
    int source = 123456789;
    double molecule = 12.345678912;
    char velocity[] = "-3.125";
    fits_update_key(file,TINT,"OBJECT",&source,nullptr,&status);
    fits_update_key(file,TDOUBLE,"MOLECULE",&molecule,nullptr,&status);
    fits_update_key(file,TSTRING,"VSYS",velocity,nullptr,&status);
    int closeStatus = 0;
    fits_close_file(file,&closeStatus);
    checkFitsStatus(status ? status : closeStatus);
    const auto record = observation_io::read(path);
    const auto* transition = record.metadataValue("MOLECULE");
    // Source identity and numeric-string tuning follow the legacy reader.
    // Descriptive real values retain their full precision in the new model.
    require(record.source == "123456789" && transition && std::get<double>(*transition) == molecule &&
            record.systemicVelocityKmPerSecond == -3.125,
            "Legacy FITS keyword conversion changed");
}

template <typename Edit>
void editHeader(const fs::path& path, int hdu, Edit edit)
{
    fitsfile* file = nullptr;
    int status = 0;
    fits_open_diskfile(&file, path.u8string().c_str(), READWRITE, &status);
    checkFitsStatus(status);
    fits_movabs_hdu(file, hdu, nullptr, &status);
    edit(file, status);
    int closeStatus = 0;
    fits_close_file(file, &closeStatus);
    checkFitsStatus(status ? status : closeStatus);
}

struct SavedFitsMetadata
{
    std::vector<std::vector<std::string>> cards;
    std::string extraImage;
};

SavedFitsMetadata fitsMetadataAndExtraImage(const fs::path& path)
{
    SavedFitsMetadata result;
    fitsfile* file = nullptr;
    int status = 0, hdus = 0;
    fits_open_diskfile(&file, path.u8string().c_str(), READONLY, &status);
    fits_get_num_hdus(file, &hdus, &status);
    for (int hdu = 1; hdu <= hdus; ++hdu) {
        fits_movabs_hdu(file, hdu, nullptr, &status);
        int count = 0;
        fits_get_hdrspace(file, &count, nullptr, &status);
        auto& cards = result.cards.emplace_back();
        for (int i = 1; i <= count; ++i) {
            char card[FLEN_CARD]{};
            fits_read_record(file, i, card, &status);
            const std::string value(card);
            if (value.compare(0, 8, "CHECKSUM") && value.compare(0, 7, "DATASUM"))
                cards.push_back(value);
        }
        if (hdu == 3) {
            LONGLONG head = 0, data = 0, end = 0;
            fits_get_hduaddrll(file, &head, &data, &end, &status);
            result.extraImage = readFile(path).substr(head, end - head);
        }
    }
    fits_close_file(file, &status);
    checkFitsStatus(status);
    return result;
}

void testMetadata(const fs::path& root, const fs::path& early, const fs::path& late)
{
    const auto path = root / "metadata.fits";
    fs::copy_file(early, path);
    const std::string longTable =
        "Calibration provenance: northern maser survey / release 1.40 / observing campaign "
        "with an apostrophe ' and an ampersand & inside the full table identity";
    constexpr LONGLONG hardware = 9007199254740993LL;
    editHeader(path, 1, [&](fitsfile* file, int& status) {
        double conflict = 22235080000.;
        fits_update_key(file, TDOUBLE, "FREQ", &conflict, nullptr, &status);
        fits_update_key_longstr(file, "SOFTWARE", longTable.c_str(), nullptr, &status);
    });
    editHeader(path, 2, [&](fitsfile* file, int& status) {
        double zero = 0.;
        auto id = hardware;
        char blank[] = " ", bad[] = "unavailable", zeroText[] = " 0.000 ";
        char kelvin[] = "K", jy[] = "Jy";
        fits_delete_key(file, "DOPP_VSU", &status);
        fits_update_key_null(file, "DOPP_VOB", nullptr, &status);
        fits_update_key(file, TSTRING, "OBSERVEr", blank, nullptr, &status);
        fits_update_key(file, TSTRING, "EQUINOX", bad, nullptr, &status);
        fits_update_key(file, TSTRING, "AZ", zeroText, nullptr, &status);
        fits_update_key_null(file, "TSYS1", nullptr, &status);
        fits_update_key(file, TDOUBLE, "TSYS2", &zero, nullptr, &status);
        fits_update_key(file, TLONGLONG, "BBCID1", &id, nullptr, &status);
        fits_update_key_longstr(file, "CALTAB1", longTable.c_str(), nullptr, &status);
        fits_update_key_null(file, "CALCOEF1", nullptr, &status);
        fits_update_key_null(file, "TUNIT1", nullptr, &status);
        fits_update_key(file, TSTRING, "TUNIT2", jy, nullptr, &status);
        fits_update_key(file, TSTRING, "BUNIT", kelvin, nullptr, &status);
        int mismatch = 0;
        fits_update_key(file, TLOGICAL, "HIERARCH GRIDMATCH", &mismatch, nullptr, &status);
        fits_write_chksum(file, &status);
        long length = 8;
        fits_create_img(file, BYTE_IMG, 1, &length, &status);
        char name[] = "Preserved image";
        fits_update_key(file, TSTRING, "EXTNAME", name, nullptr, &status);
        std::array<unsigned char, 8> image{1, 21, 65, 99, 23, 8, 200, 201};
        fits_write_img(file, TBYTE, 1, length, image.data(), &status);
        fits_write_chksum(file, &status);
    });

    const auto original = observation_io::read(early);
    const auto modified = observation_io::read(path);
    const auto field = [&](const char* key, int hdu = 1) -> const MetadataValue& {
        const auto* value = modified.metadataValue(key, hdu);
        require(value != nullptr, key);
        return *value;
    };
    require(!modified.metadataValue("DOPP_VSU") &&
            field("DOPP_VOB") == MetadataValue(MetadataState::Undefined) &&
            field("OBSERVER") == MetadataValue(MetadataState::Empty) &&
            field("EQUINOX") == MetadataValue(MetadataState::Malformed) &&
            field("AZ") == MetadataValue(0.), "Optional value states were conflated");
    require(field("TSYS1") == MetadataValue(MetadataState::Undefined) &&
            field("TSYS2") == MetadataValue(0.) && std::isnan(modified.systemTemperature),
            "Partial system temperature fabricated a measurement");
    require(field("BBCID1") == MetadataValue(static_cast<std::int64_t>(hardware)) &&
            field("CALTAB1") == MetadataValue(longTable) && field("SOFTWARE", 0) == MetadataValue(longTable) &&
            field("CALCOEF1") == MetadataValue(MetadataState::Undefined) && field("GRIDMATCH") == MetadataValue(false),
            "Typed metadata or FITS long-string continuation changed");
    require(field("FREQ", 0) == MetadataValue(22235080000.) && modified.restFrequencyMHz == original.restFrequencyMHz &&
            modified.flux == original.flux && modified.velocityKmPerSecond == original.velocityKmPerSecond &&
            modified.mjd == original.mjd, "Primary metadata affected Desktop science");
    require(modified.unit(Lhc) == "K" && modified.unit(Rhc) == "Jy" &&
            modified.fitsUnitSources[0].tableFallback &&
            modified.fitsUnitSources[0].unavailableColumn == MetadataState::Undefined,
            "An undefined column unit did not follow extension BUNIT precedence");
    const auto properties = modified.propertyRows();
    require(std::any_of(properties.begin(), properties.end(), [](const auto& row) {
        return row.label == "FREQ (primary)" && row.provenance.find("Differs") != std::string::npos;
    }), "HDU conflict was not shown in properties");

    const auto direct = root / "direct-tsys.fits";
    fs::copy_file(path, direct);
    editHeader(direct, 2, [](fitsfile* file, int& status) {
        double zero = 0.;
        fits_update_key(file, TDOUBLE, "TSYS", &zero, nullptr, &status);
    });
    const auto complete = root / "complete-tsys.fits";
    fs::copy_file(direct, complete);
    editHeader(complete, 2, [](fitsfile* file, int& status) {
        double twenty = 20.;
        fits_update_key(file, TDOUBLE, "TSYS1", &twenty, nullptr, &status);
    });
    const auto noSource = root / "no-source.fits";
    fs::copy_file(late, noSource);
    editHeader(noSource, 2, [](fitsfile* file, int& status) {
        fits_delete_key(file, "OBJECT", &status);
        fits_delete_key(file, "SRC_RA", &status);
        fits_delete_key(file, "SRC_DEC", &status);
    });
    require(observation_io::read(noSource).source.empty(), "Missing descriptive source prevented loading");

    std::vector<std::string> inputs{path.u8string(), direct.u8string(), complete.u8string()};
    spectral_container data;
    data.setLoadConfiguration({4, 1});
    data.load(inputs);
    require(data.size() == 3 && data.observation(0).mjd == modified.mjd &&
            std::isnan(data.observation(0).systemTemperature) && data.observation(1).systemTemperature == 0. &&
            data.observation(2).systemTemperature == 10., "System temperature aggregation or ordering changed");
    data.setExportFormat(spectral_container::ExportFormat::Csv, ',');
    const auto csv = root / "metadata-tsys.csv";
    data.exportTsysData(csv.u8string());
    std::istringstream csvRows(readFile(csv));
    std::string heading, missing, zero, mean;
    std::getline(csvRows, heading);
    std::getline(csvRows, missing);
    std::getline(csvRows, zero);
    std::getline(csvRows, mean);
    require(heading == "MJD,Tsys" && missing.back() == ',' &&
            zero == missing + "0.0000000" && mean == missing + "10.0000000",
            "CSV Tsys missing or zero encoding lost epoch alignment");
    data.setExportFormat(spectral_container::ExportFormat::Text, ',');
    const auto txt = root / "metadata-tsys.txt";
    data.exportTsysData(txt.u8string());
    require(readFile(txt).find("           NA\n") != std::string::npos, "Fixed-width Tsys lacks missing marker");

    const auto before = fitsMetadataAndExtraImage(path);
    const auto edges = rawFitsEdges(path);
    data.rotate(1, 1, true, false, false, true, false);
    require(data.saveModifiedEpochs() == std::vector<std::string>{path.u8string()}, "Metadata fixture edit did not save");
    const auto after = fitsMetadataAndExtraImage(path);
    require(before.cards == after.cards && !before.extraImage.empty() && before.extraImage == after.extraImage &&
            edges == rawFitsEdges(path), "FITS write-back changed metadata, extra HDU or raw edge samples");
    const auto saved = observation_io::read(path);
    require(saved.flux[Rhc] == modified.flux[Rhc] && saved.flux[Lhc] != modified.flux[Lhc],
            "FITS write-back changed the untouched polarization or lost the edit");

    const auto missingFreq = root / "missing-freq.fits";
    fs::copy_file(path, missingFreq);
    editHeader(missingFreq, 2, [](fitsfile* file, int& status) {
        fits_delete_key(file, "FREQ", &status);
    });
    const auto undefinedDate = root / "undefined-date.fits";
    fs::copy_file(path, undefinedDate);
    editHeader(undefinedDate, 2, [](fitsfile* file, int& status) {
        fits_update_key_null(file, "DATE-OBS", nullptr, &status);
    });
    const auto malformedDoppler = root / "malformed-doppler.fits";
    fs::copy_file(path, malformedDoppler);
    editHeader(malformedDoppler, 2, [](fitsfile* file, int& status) {
        char value[] = "2.0 km/s";
        fits_update_key(file, TSTRING, "DOPP_VTO", value, nullptr, &status);
    });
    expectError([&] { observation_io::read(missingFreq); }, "FREQ in spectral extension (HDU 1): missing");
    expectError([&] { observation_io::read(undefinedDate); }, "DATE-OBS in spectral extension (HDU 1): undefined");
    expectError([&] { observation_io::read(malformedDoppler); }, "DOPP_VTO in spectral extension (HDU 1): malformed");
    const auto selected = data.observation(0).properties();
    for (std::size_t workers : {1U, 4U}) {
        data.setLoadConfiguration({workers, 1});
        expectError([&] { data.load({path.u8string(), undefinedDate.u8string(), missingFreq.u8string()}); },
                    undefinedDate.u8string() + ": Required FITS keyword DATE-OBS");
        require(data.size() == 3 && data.observation(0).properties() == selected,
                "Invalid required metadata changed the published dataset");
    }

    const auto avr = root / "optional.avr";
    makeAvr(avr);
    std::istringstream stream(readFile(avr));
    std::string line, changed;
    for (int i = 1; std::getline(stream, line); ++i) {
        if (i == 2) line = "bad 56 17 62 1 49.125";
        if (i == 4) line = "0 0 bad 15";
        if (i == 7) line = "";
        if (i == 12) line = " ";
        changed += line + '\n';
    }
    writeFile(avr, changed);
    const auto legacy = observation_io::read(avr);
    require(legacy.source.empty() && std::isnan(legacy.systemTemperature) &&
            *legacy.metadataValue("AZ") == MetadataValue(0.) &&
            *legacy.metadataValue("SRC_RA") == MetadataValue(MetadataState::Malformed) &&
            *legacy.metadataValue("SRC_DEC") == MetadataValue(std::string("62d01m49.125s")),
            "An unavailable AVR diagnostic discarded usable pointing or spectra");
    std::cout << "Typed FITS/AVR metadata, Tsys gaps, precedence and write-back passed.\n";
}

void testParallelLoading(const fs::path& root, const fs::path& early, const fs::path& late)
{
    const auto avr = root / "parallel.avr";
    makeAvr(avr);
    const auto flags = root / "parallel.flags";
    writeFile(flags, "tied.fits\n");
    const std::vector<fs::path> profiles{late, early, root/"wide-precision.fits", root/"scaled-precision.fits",
        root/"short.fits", root/"shifted.fits", avr, root/"tied.fits"};
    std::vector<std::string> inputs;
    for (int repeat = 0; repeat < 12; ++repeat)
        for (const auto& path : profiles) inputs.push_back(path.u8string());
    spectral_container sequential, parallel;
    sequential.setLoadConfiguration({1,1});
    parallel.setLoadConfiguration({4,3});
    auto run = [&](spectral_container& data, spectral_container::ProgressCallback progress) {
        data.load(inputs, root, flags.u8string(), observation_io::SelectionKind::Files, progress);
    };
    run(sequential, spectral_container::ProgressCallback{});
    std::size_t last = 0;
    const auto coordinator = std::this_thread::get_id();
    run(parallel, [&](std::size_t done, std::size_t total) {
        require(std::this_thread::get_id() == coordinator, "Progress ran on a decoder thread");
        require(total == inputs.size() && done >= last && done <= total, "Nonmonotonic progress");
        last = done;
    });
    require(last == inputs.size() && parallel.size() == sequential.size() &&
        parallel.commonChannelCount() == 64 && parallel.rmsWindows() == sequential.rmsWindows(),
        "Parallel membership or RMS windows changed");
    if (observation_io::supportsParallelReads() && std::thread::hardware_concurrency() >= 2)
        require(parallel.lastLoadMetrics().workers >= 2, "Reentrant runtime did not use multiple workers");
    else
        require(parallel.lastLoadMetrics().workers == 1, "Unsafe runtime did not fall back");
    for (std::size_t i = 0; i < parallel.size(); ++i) {
        compareRecords(sequential.observation(i), parallel.observation(i));
        for (std::size_t j = 0; j < i; ++j) {
            const auto& a = parallel.observation(i);
            const auto& b = parallel.observation(j);
            if (a.velocityKmPerSecond == b.velocityKmPerSecond)
                require(&a.velocityKmPerSecond.values() == &b.velocityKmPerSecond.values(),
                        "Worker axes were not deduplicated");
        }
    }

    // Same-grid scientific exports use the unchanged algorithms and exact rows.
    inputs.clear();
    for (int i = 0; i < 20; ++i) inputs.push_back((i%2 ? early : late).u8string());
    const auto aDir = root/"sequential-exports", bDir = root/"parallel-exports";
    fs::create_directory(aDir); fs::create_directory(bDir);
    auto exportAll = [&](spectral_container& data, const fs::path& dir) {
        data.load(inputs, dir, flags.u8string(), observation_io::SelectionKind::Files);
        data.setExportFormat(spectral_container::ExportFormat::Csv, ';');
        data.averageOverVelocity4Pols(100,110,true);
        data.averOverTime4Pols(1,20);
        data.integrate4Pols(100,110,true);
        data.spectralIndex4Pol(1,20,.1);
        data.saveDynamicSpectrumToFile(1,20,100,110,true);
    };
    exportAll(sequential,aDir); exportAll(parallel,bDir);
    for (const auto& file : fs::directory_iterator(aDir))
        require(readFile(file.path()) == readFile(bDir/file.path().filename()), "Parallel export differs");
    const auto prior = parallel.observation(0);
    const auto priorSize = parallel.size();
    // Earlier input failure wins even if a later worker fails first.
    const auto missing = root/"missing.fits";
    const auto bad = root/"bad.fits";
    inputs.assign(64, early.u8string());
    inputs[7] = missing.u8string();
    inputs[9] = bad.u8string();
    parallel.setLoadConfiguration({4,2});
    for (int i = 0; i < 4; ++i)
        expectError([&] { parallel.load(inputs,root,flags.u8string(),observation_io::SelectionKind::Files); }, missing.u8string());
    require(parallel.size() == priorSize, "Failed parallel load published partial records");
    compareRecords(prior, parallel.observation(0));

    auto resourceCount = [](const fs::path& path) {
        if (!fs::is_directory(path)) return std::size_t{0};
        return static_cast<std::size_t>(std::distance(fs::directory_iterator(path), fs::directory_iterator{}));
    };
    const auto fds = resourceCount("/proc/self/fd"), threads = resourceCount("/proc/self/task");
    inputs.assign(1024,early.u8string());
    bool cancelled = false;
    last = 0;
    const auto start = std::chrono::steady_clock::now();
    expectError([&] {
        parallel.load(inputs,root,flags.u8string(),observation_io::SelectionKind::Files,
            [&](std::size_t done, std::size_t total) {
                require(done >= last && done < total, "Cancelled load reported completion");
                last = done;
                if (done > 0) cancelled = true;
            }, [&] { return cancelled; });
    }, "cancelled");
    require(last > 0 && last < inputs.size() && parallel.size() == priorSize,
            "Cancellation did not preserve existing dataset");
    compareRecords(prior,parallel.observation(0));
    // Legacy throwing callback must also stop the decoder pool and join.
    expectError([&] {
        parallel.load(inputs,root,flags.u8string(),observation_io::SelectionKind::Files,
            [](std::size_t done, std::size_t) { if (done) throw std::runtime_error("interrupted"); });
    }, "interrupted");
    require(resourceCount("/proc/self/fd") == fds && resourceCount("/proc/self/task") == threads,
            "Cancellation leaked file descriptors or threads");
    inputs.resize(128);
    for (int repeat = 0; repeat < 3; ++repeat) {
        parallel.load(inputs,root,flags.u8string(),observation_io::SelectionKind::Files);
        require(parallel.size() == inputs.size(), "Repeat load lost records");
        parallel = parallel.emptyWithCurrentSettings(true);
        require(parallel.empty() && resourceCount("/proc/self/fd") == fds &&
                resourceCount("/proc/self/task") == threads, "Repeat load/close leaked workers or handles");
    }
    std::cout << "Parallel loading equivalence and lifecycle passed; cancellation elapsed "
              << std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()
              << " ms, reentrant=" << observation_io::supportsParallelReads() << '\n';
}

void testExportErrors(const fs::path& root, const fs::path& early)
{
    spectral_container fromDisk;
    fromDisk.load({early.u8string()});
    spectral_container data(fromDisk.observations(), root);
    const auto path = data.getAverOverVelFileName(100, 110);
    fs::create_directory(fs::u8path(path));
    expectError([&] { data.averageOverVelocity4Pols(100, 110, false); }, path);
    const auto timePath = data.getAverOverTimeFileName(1, 1);
    fs::create_directory(fs::u8path(timePath));
    expectError([&] { data.averOverTime4Pols(1, 1); }, timePath);
    if (fs::exists("/dev/full")) {
        expectError([] {
            ExportFile output("/dev/full");
            output << "fail at close";
            output.finish();
        }, "Cannot write export: /dev/full");
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::cerr << "Usage: test_observations <sample-data-directory> <new-output-directory>\n";
        return 2;
    }
    try {
        const auto fixtures = fs::absolute(argv[1]);
        const auto output = fs::absolute(argv[2]).lexically_normal();
        require(fs::create_directory(output), "Test output directory must be new");
        const auto early = output / "cepa_55006716_AVR.fits";
        const auto lateFixture = "cepa_55008703_AVR.fits";
        const auto late = output / fs::u8path(u8"cepa-\u0141.fits");
        fs::copy_file(fixtures / early.filename(), early);
        fs::copy_file(fixtures / lateFixture, late);
        testUnits(output, early);
        testPrecisionStorage(output, early);
        testDerivedRows(early);
        testAdaptiveStorage(output, early);
        testSnapshotExports(output, early);
        testLoading(output, early, late);
        testGrids(output, early, late);
        testLegacyNumericKeywords(output, early);
        testMetadata(output, early, late);
        testParallelLoading(output, early, late);
        testRotation(output, early);
        testRotationHistory(output, early);
        testWriteBack(output, early, late);
        testCalibration(output);
        testExportErrors(output, early);
        std::cout << "Observation loading, editing, write-back and export regression tests passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
