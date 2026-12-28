// Build with: g++ -std=c++17 tests/test_numerical.cpp data/*.cpp -lCCfits $(pkg-config --cflags --libs cfitsio) -o build/test_numerical
#include "../data/spectral_container.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {

void expectNear(double actual, double expected, const char* name)
{
    if (!std::isfinite(actual) || std::abs(actual - expected) > 1e-7)
        throw std::runtime_error(std::string(name) + ": expected " + std::to_string(expected) +
                                 ", got " + std::to_string(actual));
}

template <class Operation>
void expectInvalid(Operation operation)
{
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Expected an invalid spectral range or shape to be rejected.");
}

std::vector<double> readCsvRow(const std::string& path, int rowIndex)
{
    std::ifstream input(path);
    std::string row;
    std::getline(input, row); // Header
    for (int index = 0; index <= rowIndex; ++index) {
        if (!std::getline(input, row))
            throw std::runtime_error("Missing CSV row in " + path);
    }
    std::istringstream fields(row);
    std::vector<double> values;
    while (values.size() < 10 && std::getline(fields, row, ','))
        values.push_back(std::stod(row));
    return values;
}

std::vector<Observation> exampleObservations()
{
    const std::array<std::vector<double>, 3> intensity{{{20, 10, 2}, {20, 10, 2}, {60, 10, 4}}};
    const std::array<std::vector<double>, 3> circular{{{20, 10, 2}, {20, 10, -20}, {60, 10, 20}}};
    std::vector<Observation> observations(3);
    for (std::size_t epoch = 0; epoch < observations.size(); ++epoch) {
        auto& observation = observations[epoch];
        observation.source = "test_numerical";
        observation.flux = {intensity[epoch], circular[epoch], intensity[epoch], intensity[epoch]};
        // The large RMS in epoch 1 must not affect indices for epochs 2 and 3.
        observation.rms = epoch == 0 ? std::array<double, 4>{1000, 1000, 1000, 1000} :
                                      std::array<double, 4>{1, 2, 3, 4};
        observation.channels = {1, 2, 3};
        observation.velocityKmPerSecond = {0, 2, 5};
        observation.mjd = 55100 + epoch;
        observation.decimalYear = 2010;
        observation.isoTime = "2010-01-0" + std::to_string(epoch + 1);
    }
    return observations;
}

void testVariability(spectral_container& data)
{
    data.spectralIndex4Pol(2, 3);
    const auto vi = readCsvRow(data.getVIFileName(2, 3), 0);
    const auto fi = readCsvRow(data.getFIFileName(2, 3), 0);
    const auto chi = readCsvRow(data.getChi2RedFileName(2, 3), 0);
    for (int pol = 0; pol < 4; ++pol) {
        const double rms = pol + 1.0;
        expectNear(vi.at(2 + pol), (40.0 - 2.0 * rms) / 80.0, "VI by polarization");
        expectNear(fi.at(2 + pol), std::sqrt(800.0 - rms * rms) / 40.0, "FI by polarization");
        expectNear(chi.at(2 + pol), 800.0 / (rms * rms), "chi-squared with two epochs");
    }
    expectNear(readCsvRow(data.getFIFileName(2, 3), 1).at(2), 0.0, "FI of constant flux");

    data.spectralIndex4Pol(2, 3, 0.1);
    const auto chiWithCalibration = readCsvRow(data.getChi2RedFileName(2, 3), 2);
    expectNear(chiWithCalibration.at(3), 100.0, "calibration uncertainty for signed Stokes V");
    data.spectralIndex4Pol(2, 3, 0.02);
    const double weightLow = 1.0 / 1.16;
    const double weightHigh = 1.0 / 2.44;
    const double excessVariance = (-400.0 * weightLow + 1200.0 * weightHigh - 1.0) *
        2.0 / (weightLow + weightHigh);
    expectNear(readCsvRow(data.getFIFileName(2, 3), 0).at(2),
               std::sqrt(excessVariance) / 40.0, "FI with unequal weights");

    data.spectralIndex4Pol(1, 1);
    for (const auto& path : {data.getVIFileName(1, 1), data.getFIFileName(1, 1),
                             data.getChi2RedFileName(1, 1)}) {
        const auto row = readCsvRow(path, 0);
        for (int pol = 0; pol < 4; ++pol)
            expectNear(row.at(2 + pol), 0.0, "single-epoch variability");
    }
}

void testIntegration(spectral_container& data)
{
    // A trapezoidal sum on this axis has channel weights 1, 2.5 and 1.5.
    data.integrate4Pols(1, 3, false);
    const auto row = readCsvRow(data.getIntegrationFileName(1, 3), 1);
    for (int pol = 0; pol < 4; ++pol) {
        expectNear(row.at(2 + 2 * pol), pol == 1 ? 15.0 : 48.0, "nonuniform-axis integral");
        expectNear(row.at(3 + 2 * pol), (pol + 1) * std::sqrt(9.5), "integral uncertainty");
    }
    expectNear(data.getIntegrate(2, 3).at(0).at(1), 18.0, "integration subrange");
    if (!std::isnan(data.getIntegrate(2, 2).at(0).at(1)) ||
        !std::isnan(spectral_analysis::integrationNoise({0}, 2, 1, 1)))
        throw std::runtime_error("Single-channel area and error must be unavailable");
    const SampleRow negative{0.,-4.,-4.};
    expectNear(spectral_analysis::integrate({0.,1.,3.},negative,1,3),-10.,
               "masked zero edge retains its trapezoid weight for a negative spectrum");
    expectNear(spectral_analysis::integrate({5, 2, 0}, {2, 10, 20}, 1, 3), 48.0,
               "descending-axis integral");
    expectInvalid([&] { spectral_analysis::integrate({0, 2}, {2, 4}, 1, 3); });
}

void testFeatureDiagnostics()
{
    for (double peak : {0., 2., 4.99, 5., 5.01}) {
        const auto f = spectral_analysis::measuredFeature({2,1,0}, {0,peak,0}, 1,3,peak,1.,false);
        if (f.peakFlux != peak || std::isfinite(f.centroid) != (peak >= 5.) ||
            std::isfinite(f.fwhm) != (peak >= 5.) || std::isfinite(f.peakVelocity) != (peak >= 5.))
            throw std::runtime_error("Emission threshold");
    }
    if (std::isfinite(spectral_analysis::measuredFeature({1}, {2}, 1,1,NAN,NAN,false).peakVelocity) ||
        std::isfinite(spectral_analysis::measuredFeature({1}, {0}, 1,1,NAN,0,false).peakVelocity) ||
        spectral_analysis::measuredFeature({0,1,2}, {0,-2,0}, 1,3,-2,3,true).centroid != 1.)
        throw std::runtime_error("Missing RMS, zero signal or signed V");
    const auto single = spectral_analysis::measuredFeature({10}, {5}, 1,1,NAN,1.,false);
    if (single.peakVelocity != 10. || !std::isnan(single.centroid) || !std::isnan(single.fwhm))
        throw std::runtime_error("One native peak at threshold must pass without a width or area");
    auto check = [](const std::vector<double>& axis, const SampleRow& flux,
                    double area, double peak, double velocity, double width, double centroid) {
        const int n = static_cast<int>(axis.size());
        const double integral = n ? spectral_analysis::integrate(axis, flux, 1, n) : NAN;
        const auto feature = spectral_analysis::featureDiagnostics(axis, flux, n ? 1 : 0, n, integral);
        // Small integer inputs, at most a few rounded divisions and sums.
        auto verify = [](double actual, double expected, const char* name) {
            if (std::isnan(expected) ? !std::isnan(actual) :
                !std::isfinite(actual) || std::abs(actual - expected) > 1e-13)
                throw std::runtime_error(std::string("Feature ") + name + " got " + std::to_string(actual));
        };
        verify(integral, area, "integral");
        verify(feature.peakFlux, peak, "peak");
        verify(feature.peakVelocity, velocity, "velocity");
        verify(feature.fwhm, width, "width");
        verify(feature.centroid, centroid, "centroid");
    };
    const std::vector<double> axis{-2,-1,0,1,2};
    check(axis, {0,1,2,1,0}, 4,2,0,2,0);
    // Half-height 2 at -2/3 and 1/2. Native weights .5,1,1,1,.5.
    check(axis, {0,1,4,0,0}, 5,4,0,7./6.,-1./5.);
    // Weights .5,1.5,2.5,1.5. Crossings 5/3 and 4.5.
    check({0,1,3,6}, {0,1,4,0}, 11.5,4,3,17./6.,31.5/11.5);
    check({6,3,1,0}, {0,4,1,0}, 11.5,4,3,17./6.,31.5/11.5);
    check({0,1,2}, {0,2,1.5}, 2.75,2,1,NAN,3.5/2.75);
    check({3}, {-2}, NAN,-2,3,NAN,NAN);
    check({}, {}, NAN,NAN,NAN,NAN,NAN);
    check(axis, {0,0,0,0,0}, 0,0,-2,NAN,NAN);
    check(axis, {-4,-2,-1,-2,-4}, -9,-1,0,NAN,0);
    check({0,1,2}, {-1,0,1}, 0,1,2,NAN,NAN);
    check({0,1}, {-1,2}, .5,2,1,NAN,2);
    check(axis, {0,4,0,3,0}, 7,4,-1,1,-1./7.);
    check(axis, {0,4,0,4,0}, 8,4,-1,1,0);
    check({2,1,0,-1,-2}, {0,4,0,4,0}, 8,4,-1,1,0);
    check({0,1,2,3}, {0,2,2,0}, 4,2,1,2,1.5);
    check(axis, {1,1,2,1,1}, 5,2,0,2,0);
    check(axis, {0,NAN,2,1,0}, NAN,2,0,NAN,NAN);
    check(axis, {NAN,1,2,1,0}, NAN,2,0,2,NAN);
    check({0,1}, {NAN,NAN}, NAN,NAN,NAN,NAN,NAN);
    // Translation and broadening at fixed area.
    check(axis, {0,4,0,0,0}, 4,4,-1,1,-1);
    check(axis, {0,0,4,0,0}, 4,4,0,1,0);
    check(axis, {0,0,0,4,0}, 4,4,1,1,1);
}

void testNativeIntegration(const std::filesystem::path& directory)
{
    using Selection=spectral_container::IntegrationSelection;
    const std::vector<std::vector<double>> axes{{0,2,5},{5,3,2,0},{3,4,7,9},{20,21},{2,10},{0,1,4}};
    std::vector<Observation> observations;
    for(std::size_t i=0;i<axes.size();++i){
        Observation o;
        o.source="native_integral";o.filename="native-"+std::to_string(i);
        o.mjd=55000+i;o.decimalYear=2010;o.velocityKmPerSecond=axes[i];
        std::vector<double> channels;
        for(std::size_t c=0;c<axes[i].size();++c)channels.push_back(c+1.);
        o.channels=channels;
        for(std::size_t pol=0;pol<4;++pol){
            std::vector<double> flux;
            for(double v:axes[i])flux.push_back(2.+pol+pol*v);
            if(i==5&&pol==2)flux[1]=NAN;
            o.flux[pol]=std::move(flux);
            o.rms[pol]=pol+1.;
        }
        observations.push_back(std::move(o));
    }
    spectral_container data(observations,directory);
    const auto full=data.integrationResult(Selection::full());
    const auto interval=Selection::velocity(1.,5.);
    const auto selected=data.integrationResult(interval);
    // Independent analytical integral (constant and linear spectra) and
    // explicitly enumerated sum of squared trapezoid weights.
    const double fullLow[]={0,0,3,20,2,0},fullHigh[]={5,5,9,21,10,4};
    const double fullWeight2[]={9.5,6.5,11.5,.5,32,6.5};
    const double low[]={2,2,3,NAN,2,1},high[]={5,5,4,NAN,2,4};
    const double weight2[]={4.5,3.5,.5,NAN,0,4.5};
    for(std::size_t i=0;i<axes.size();++i)for(std::size_t pol=0;pol<4;++pol){
        const auto analytic=[&](double a,double b){return (2.+pol)*(b-a)+pol*(b*b-a*a)/2.;};
        if(i==5&&pol==2){if(!std::isnan((*full->flux)[pol][i])||!std::isnan((*selected->flux)[pol][i]))throw std::runtime_error("Missing amplitude not propagated");}
        else{
            expectNear((*full->flux)[pol][i],analytic(fullLow[i],fullHigh[i]),"native full analytical");
            if(i!=3 && i!=4)expectNear((*selected->flux)[pol][i],analytic(low[i],high[i]),"native interval analytical");
        }
        expectNear((*full->errors)[pol][i],(pol+1)*std::sqrt(fullWeight2[i]),"native full uncertainty");
        if(i!=3 && i!=4 && !(i==5 && pol==2))expectNear((*selected->errors)[pol][i],(pol+1)*std::sqrt(weight2[i]),"native interval uncertainty");
        else if(!std::isnan((*selected->flux)[pol][i])||!std::isnan((*selected->errors)[pol][i]))throw std::runtime_error("Missing velocity coverage must be NaN");
    }
    const auto singleton=data.integrationResult(Selection::velocity(2,2));
    if (!std::isnan((*singleton->flux)[0][0]) || !std::isnan((*singleton->errors)[0][0]))
        throw std::runtime_error("Singleton selected by velocity");
    if(!std::isnan((*singleton->flux)[0][2]))throw std::runtime_error("Singleton no coverage");
    expectInvalid([&]{data.integrationResult(Selection::velocity(5,1));});
    expectInvalid([&]{data.integrationResult(Selection::velocity(NAN,1));});
    expectInvalid([&]{data.getIntegrate(1,2);}); // legacy grid contract still enforced
    data.setExportFormat(spectral_container::ExportFormat::Csv,',');
    data.setIncludeVelocityInfo(true);
    const auto path=data.getIntegrationFileName(interval);
    data.exportIntegration(*selected,false,path);
    std::ifstream in(path);std::string row;std::getline(in,row);
    if(row.find("integration_mode,requested_lower_km_s,requested_upper_km_s,actual_lower_km_s,actual_upper_km_s,native_channel_count,coverage")==std::string::npos)throw std::runtime_error("Missing integration provenance header");
    std::getline(in,row);
    if(row.find(",velocity_interval,1,5,2,5,2,covered")==std::string::npos)throw std::runtime_error("Incorrect covered export provenance");
    std::getline(in,row);std::getline(in,row);
    if(row.find(",velocity_interval,1,5,3,4,2,partial")==std::string::npos)throw std::runtime_error("Incorrect partial export provenance");
    std::getline(in,row);
    if(row.find(",velocity_interval,1,5,nan,nan,0,unavailable")==std::string::npos)throw std::runtime_error("Incorrect unavailable export provenance");
    data.exportIntegration(*full,false,data.getIntegrationFileName(Selection::full()));
    std::ifstream fullFile(data.getIntegrationFileName(Selection::full()));std::getline(fullFile,row);std::getline(fullFile,row);
    if(row.find(",full_native,0,5,0,5,3,full_native")==std::string::npos)throw std::runtime_error("Incorrect full native export provenance");
}

void testIntegralModels(spectral_container& data)
{
    const auto old=data.integrationResult(1,2);
    data.setIntegralModel(IntegralModel::Hanning);
    const auto corrected=data.integrationResult(1,2);
    if (old->flux != corrected->flux || corrected->revision.rms != old->revision.rms)
        throw std::runtime_error("Changing only the uncertainty recomputed native samples or RMS");
    expectNear((*corrected->errors)[0][0],(*old->errors)[0][0]*std::sqrt(5./3.),"Hanning override");
    data.setIntegralModel(IntegralModel::Auto);
    for (int n : {2,3,5,10,20,50,160}) {
        std::vector<double> axis;
        for (int i=0; i<n; ++i) axis.push_back(-i);
        const auto f=spectral_analysis::integralFactors(axis,1,n);
        expectNear(f.hanning/f.independent,std::sqrt(n==2?5./3.:n==3?35./18.:(16.*n-31)/(6*n-9)),"exact ratio");
    }
}

void testTimeAveraging(spectral_container& data)
{
    data.averOverTime4Pols(2, 3);
    auto row = readCsvRow(data.getAverOverTimeFileName(2, 3), 0);
    expectNear(row.at(2), 40.0, "time average flux");
    expectNear(row.at(3), 2.5, "time average with unequal RMS");
    expectNear(row.at(5), std::sqrt(2.0), "time average with equal RMS");
    data.averOverTime4Pols(1, 3);
    row = readCsvRow(data.getAverOverTimeFileName(1, 3), 0);
    expectNear(row.at(3), 13.0 / 3.0, "time average full range");
    data.averOverTime4Pols(3, 3);
    row = readCsvRow(data.getAverOverTimeFileName(3, 3), 0);
    expectNear(row.at(3), 4.0, "single epoch RMS");
}

void testVelocityExportMetadata(const std::filesystem::path& directory)
{
    auto observations = exampleObservations();
    observations[1].mjd = observations[0].mjd;
    observations[1].velocityKmPerSecond = {10, 12, 15};
    observations[1].flux[StokesI].edit([](auto& row) { row[1] = std::numeric_limits<double>::quiet_NaN(); });
    for (std::size_t i = 0; i < observations.size(); ++i) {
        observations[i].intensityUnit = "Jy";
        observations[i].absolutePath = "epoch-" + std::to_string(i + 1) + ".fits";
    }
    spectral_container data(observations, directory);
    data.setExportFormat(spectral_container::ExportFormat::Csv, ';');
    data.setIncludeVelocityInfo(true);
    data.averageOverVelocity4Pols(1, 2, true);
    const auto path = data.getAverOverVelFileName(1, 2);
    const auto require = [](bool condition, const char* description) {
        if (!condition) throw std::runtime_error(description);
    };
    require(std::filesystem::path(path).extension() == ".csv", "CSV extension");
    std::ifstream stream(path);
    std::string line;
    std::getline(stream, line);
    require(line.find("time_in_isoformat;MJD;year;I (Jy);I_error (Jy)") == 0, "ISO/unit column order");
    require(line.find("native_first_channel;native_last_channel;native_channel_count;sampled_min (km/s);sampled_max (km/s);sampled_mean (km/s)") != std::string::npos,
            "Native provenance headings");
    for (std::size_t i = 0; i < observations.size(); ++i) {
        require(static_cast<bool>(std::getline(stream, line)), "Missing export row");
        std::istringstream row(line);
        std::vector<std::string> columns;
        std::string field;
        while (std::getline(row, field, ';')) columns.push_back(field);
        require(columns.size() == 26, "Unexpected AOV row width");
        require(columns[0] == observations[i].isoTime, "Observation timestamp");
        expectNear(std::stod(columns[1]), observations[i].mjd, "Duplicate MJD");
        if (i == 1)
            require(std::isnan(std::stod(columns[3])), "Missing sample must remain NaN");
        else
            expectNear(std::stod(columns[3]), (observations[i].flux[0][0]+observations[i].flux[0][1])/2,
                       "Local-channel mean");
        require(columns[11] == std::to_string(i + 1) && columns[12] == observations[i].absolutePath &&
                columns[13] == "legacy_channels", "Stable row provenance");
        require(columns[20] == "1" && columns[21] == "2" && columns[22] == "2", "Native channel bounds");
        expectNear(std::stod(columns[23]), observations[i].velocityKmPerSecond[0], "Native minimum");
        expectNear(std::stod(columns[24]), observations[i].velocityKmPerSecond[1], "Native maximum");
        expectNear(std::stod(columns[25]), (observations[i].velocityKmPerSecond[0]+observations[i].velocityKmPerSecond[1])/2,
                   "Native mean velocity");
    }
    require(!std::getline(stream, line), "Unexpected extra AOV row");
    expectInvalid([&] { data.validateCommonGrid(1, 2); });

    // Physical selection has no coverage in epoch 2, unlike CLI local channels.
    const auto interval = data.averageVelocityInterval(0, 2);
    require(interval.epochs[1].native.count == 0 && std::isnan(interval.epochs[1].native.mean) &&
            std::isnan(interval.epochs[1].flux[StokesI]), "Missing physical coverage");
    data.setExportFormat(spectral_container::ExportFormat::Text, ',');
    data.exportVelocityAverage(interval, true);
    const auto txtPath = data.getVelocityAverageFileName(interval);
    require(std::filesystem::path(txtPath).extension() == ".txt", "TXT extension");
    std::ifstream text(txtPath);
    const std::string contents{std::istreambuf_iterator<char>(text), {}};
    require(contents.find("# Intensity unit: Jy") != std::string::npos &&
            contents.find("native_channel_count") != std::string::npos &&
            contents.find("nan") != std::string::npos, "TXT missing data and units");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "Usage: test_numerical <output-directory>\n";
        return 2;
    }
    try {
        auto observations = exampleObservations();
        spectral_container data(observations, argv[1]);
        data.setExportFormat(spectral_container::ExportFormat::Csv, ',');
        testVariability(data);
        testIntegration(data);
        const auto legacy=data.integrationResult(1,3);
        const auto native=data.integrationResult(spectral_container::IntegrationSelection::full());
        if(*legacy->flux!=*native->flux||*legacy->errors!=*native->errors)throw std::runtime_error("Homogeneous full native differs from legacy");
        testFeatureDiagnostics();
        testNativeIntegration(argv[1]);

        observations[0].rms[StokesI] = 12.;
        observations[1].rms[StokesI] = 3.;
        observations[2].rms[StokesI] = 4.;
        spectral_container timeData(observations, argv[1]);
        timeData.setExportFormat(spectral_container::ExportFormat::Csv, ',');
        testIntegralModels(timeData);
        testTimeAveraging(timeData);
        testVelocityExportMetadata(argv[1]);

        expectNear(spectral_analysis::peakMean(data.observation(0), 1, 3).flux[StokesI],
                   32.0 / 3.0, "three-channel peak mean");
        expectNear(spectral_analysis::peakMean(data.observation(0), 2, 3).velocity,
                   3.5, "two-channel velocity mean");
        observations.back().flux[StokesV].pop_back();
        expectInvalid([&] { spectral_container invalidShape(observations, argv[1]); });
        expectInvalid([&] { data.setNormalizationCoeffs(1, 4); });
        std::cout << "Numerical regression tests passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
