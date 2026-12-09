// Build with: g++ -std=c++17 tests/test_observations.cpp data/*.cpp -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/test_observations
#include "../data/export_table.h"
#include "../data/spectral_container.h"

#include <fitsio.h>

#include <algorithm>
#include <thread>
#include <chrono>
#include <cmath>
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

void testPrecisionStorage(const fs::path& root, const fs::path& original)
{
    const auto compact = observation_io::read(original);
    require(compact.flux[Lhc].compact() && compact.flux[Rhc].compact() &&
            !compact.flux[StokesI].compact() && !compact.flux[StokesV].compact(),
            "Native E storage policy failed");
    require(compact.flux[Lhc].storageBytes() == 2048 * sizeof(float),
            "Native E samples are not compact");
    auto shifted = compact;
    shifted.flux[Lhc].writable()[100] += 1e-12;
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
    spectral_container data;
    data.load({original.u8string(), wide.u8string(), scaled.u8string()});
    require(&data.observation(0).channels.values() == &data.observation(1).channels.values() &&
            &data.observation(0).velocityKmPerSecond.values() == &data.observation(1).velocityKmPerSecond.values(),
            "Exact grids are not shared");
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
    expectError([&] { data.load({invalidDate.u8string()}); }, "Invalid observation date");
    expectError([&] { data.load({missingSample.u8string()}); }, "Invalid polarization samples");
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
            mixed.observation(1).channels.size() == 64 && mixed.rmsWindows().back() <= 64,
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
    require(original.format == ObservationFormat::Avr && original.isoTime == "2009-06-24T17:11:29" &&
            original.dateTime[5] == 29.25 && original.flux[StokesV][24] == 2. &&
            original.flux[StokesI][23] == 0. && original.flux[Rhc][2023] == 5.999,
            "AVR metadata, polarization offsets or units are incorrect");
    avrData.rotate(1, 1, true, true, false, false, false);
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
            edited.rms[Lhc] == spectral_analysis::rms(edited.flux[Lhc], fitsData.rmsWindows()),
            "RMS or normalization was stale after rotation");
    const auto permissions = fs::status(late).permissions();
    fs::permissions(late, fs::perms::owner_read);
    expectError([&] { fitsData.saveModifiedEpochs(); }, "read-only");
    require(fitsData.hasEdits() && readFile(late) == lateBytes, "Read-only save changed the source or retry state");
    fs::permissions(late, permissions);
    require(fitsData.saveModifiedEpochs() == std::vector<std::string>{late.u8string()} &&
            !fitsData.hasEdits() && readFile(early) == earlyBytes && readFile(late) != lateBytes &&
            rawFitsEdges(late) == rawEdges, "Saving the last sorted FITS epoch changed the wrong data");
    fitsData.reload();
    checkEditedReload(edited, fitsData.observation(1));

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
    data.setNormalizationCoeffs(100, 100);
    data.calibrateAll();
    const auto& calibrated = data.observation(0);
    const double factor = 1. + (original.mjd - 55005.) / 4. * 2.;
    require(calibrated.flux[Lhc][24] == original.flux[Lhc][24] * factor &&
            calibrated.flux[Rhc][24] == original.flux[Rhc][24] * 2. &&
            calibrated.flux[StokesI][24] == (calibrated.flux[Lhc][24] + calibrated.flux[Rhc][24]) / 2. &&
            calibrated.flux[StokesV][24] == (calibrated.flux[Rhc][24] - calibrated.flux[Lhc][24]) / 2.,
            "Calibration interpolation, endpoint or polarization conversion is wrong");
    require(calibrated.dirty() && calibrated.rms[StokesV] ==
            spectral_analysis::rms(calibrated.flux[StokesV], data.rmsWindows()) &&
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
            a.systemTemperature == b.systemTemperature && a.azimuth == b.azimuth &&
            a.elevation == b.elevation && a.zenithDistance == b.zenithDistance &&
            a.restFrequencyMHz == b.restFrequencyMHz && a.bandwidthMHz == b.bandwidthMHz &&
            a.systemicVelocityKmPerSecond == b.systemicVelocityKmPerSecond &&
            a.equinox == b.equinox && a.frequencyBeginMHz == b.frequencyBeginMHz &&
            a.frequencyEndMHz == b.frequencyEndMHz &&
            a.dopplerSunKmPerSecond == b.dopplerSunKmPerSecond &&
            a.dopplerObserverKmPerSecond == b.dopplerObserverKmPerSecond &&
            a.dopplerTotalKmPerSecond == b.dopplerTotalKmPerSecond &&
            a.channels == b.channels && a.velocityKmPerSecond == b.velocityKmPerSecond &&
            a.flux == b.flux && a.rms == b.rms && a.normalization == b.normalization,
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
    // Reference values measured against the unchanged CCfits reader.
    require(record.source == "123456789" && record.molecule == "12.3457" &&
            record.systemicVelocityKmPerSecond == -3.125,
            "Legacy FITS keyword conversion changed");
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
        testSnapshotExports(output, early);
        testLoading(output, early, late);
        testGrids(output, early, late);
        testLegacyNumericKeywords(output, early);
        testParallelLoading(output, early, late);
        testWriteBack(output, early, late);
        testCalibration(output);
        testExportErrors(output, early);
        std::cout << "Observation loading, editing, write-back and export regression tests passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
