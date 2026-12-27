// Run in a new output directory. Optional FITS arguments enable the monitoring check.
#include "../data/time_series_analysis.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <set>
#include <sstream>

namespace {
namespace fs = std::filesystem;
using namespace light_curve;
using Data = spectral_container;
const std::vector<Kind> all{Kind::VelocityIntegral,Kind::VelocityCentroid,Kind::Fwhm,Kind::PeakVelocity};

void require(bool ok, const std::string& reason)
{
    if (!ok) throw std::runtime_error(reason);
}

void near(double value, double expected, double tolerance=1e-13)
{
    if (std::isnan(expected) ? !std::isnan(value) : !(std::abs(value-expected)<=tolerance))
        throw std::runtime_error(std::to_string(value)+" expected "+std::to_string(expected));
}

Observation observation(double t, std::vector<double> axis, std::vector<double> flux)
{
    Observation o;
    o.source="test";
    o.absolutePath="test file "+std::to_string(t);
    o.mjd=t;
    o.intensityUnit="Jy";
    o.velocityKmPerSecond=axis;
    std::iota(axis.begin(),axis.end(),1.);
    o.channels=axis;
    for (auto& row : o.flux) row=flux;
    o.rms.fill(1);
    return o;
}

void compareExports(const Data& data, const Data::IntegrationResult& result,
                    const std::vector<Snapshot>& curves)
{
    // Semicolon-delimited synthetic rows have no embedded delimiters.
    auto read=[](std::istream& stream) {
        std::string line,field;
        std::getline(stream,line);
        std::istringstream input(line);
        std::vector<std::string> fields;
        while (std::getline(input,field,';')) fields.push_back(field);
        return fields;
    };
    data.exportIntegration(result,false,"standalone.csv",true);
    for (const auto& c:curves) {
        const auto path=c.fileName(data);
        c.write(data,path);
        std::ifstream profile(path),standalone("standalone.csv");
        const auto columns=read(profile);
        const auto original=read(standalone);
        const auto field=c.kind==Kind::VelocityIntegral ? "V (Jy km/s)" :
            c.kind==Kind::VelocityCentroid ? "V_centroid_km_s" :
            c.kind==Kind::PeakVelocity ? "V_peak_velocity_km_s" : "V_fwhm_km_s";
        const auto column=std::find(original.begin(),original.end(),field)-original.begin();
        for (std::size_t i=0;i<c.size();++i) {
            const auto row=read(profile),ref=read(standalone);
            require(row.size()==columns.size() && row.at(3)==c.observable().id && row.at(4)=="V","CSV type");
            require(row.at(1)==c.sample(i).observationPath && row.at(6)==c.unit(),"CSV source and unit");
            near(std::stod(row.at(5)),std::stod(ref.at(column)),c.hasUncertainty()?5.01e-8:0);
            near(std::stod(row.at(7)),c.hasUncertainty()?std::stod(ref.at(5)):NAN,5.01e-8);
            require(row.at(8)==(std::isfinite(c.sample(i).uncertainty)?"yes":"no"),"uncertainty availability");
        }
    }
}

void eligibility()
{
    struct Case { std::vector<double> y; double rms; const char* status; };
    const Case cases[] = {
        {{0,0,0},0,"zero_signal"}, {{-1,0,-2},0,"zero_signal"},
        {{-1,0,-2},1,"below_5sigma"}, {{-2,-1,-2},0,"below_5sigma"},
        {{0,1,0},0,"detected"}, {{0,5,0},1,"detected"},
        {{0,4.99,0},1,"below_5sigma"}, {{0,5.01,0},1,"detected"},

        {{NAN,NAN,NAN},0,"unavailable"}
    };
    for (double rms : {double(NAN),-1.}) {
        auto f=spectral_analysis::measuredFeature({0,1,2},{0,1,0},1,3,1,rms,false);
        require(std::string(f.status)=="missing_rms","invalid noise status");
        near(f.peakFlux,1);
        near(f.centroid,NAN);
        near(f.fwhm,NAN);
        near(f.peakVelocity,NAN);
    }
    std::vector<Observation> rows;
    for (const auto& test : cases) {
        rows.push_back(observation(rows.size()+1,{0,1,2},test.y));
        rows.back().rms.fill(test.rms);
    }
    Data data(std::move(rows));
    data.setExportFormat(Data::ExportFormat::Csv,';');
    const auto full=data.integrationResult(Selection::full());
    for (auto pol : {StokesI,Lhc,Rhc,StokesV}) {
        const auto curves=collect(data,*full,1,data.size(),pol,all);
        for (const auto& c : curves) {
            c.write(data,"eligibility.csv");
            std::ifstream in("eligibility.csv");
            std::string line;
            std::getline(in,line);
            for (std::size_t i=0;i<c.size();++i) {
                const auto& test=cases[i];
                const auto& y=test.y;
                std::string status=test.status;
                if (pol==StokesV && i>0 && std::isfinite(y[1])) status="signed_v";
                const auto& f=c.profile->epochs[i].diagnostics;
                require(status==f.status && c.sample(i).observationNumber==i+1,"profile status or ID");
                near(f.peakFlux,y[1]);
                near(curves[0].sample(i).value,y[0]/2+y[1]+y[2]/2);
                const bool valid=status=="signed_v" || status=="detected";
                near(f.centroid,valid ? (y[1]==0 ? 4./3 : 1.) : NAN);
                near(f.fwhm,valid && y[1]>0 ? 1. : NAN);
                near(f.peakVelocity,valid ? 1. : NAN);
                require(bool(std::getline(in,line)) && line.find(status)!=std::string::npos,"CSV status");
                if (!c.hasUncertainty())
                    require(line.find(pol==StokesV ? "signed_v" : "native_positive_peak_ge_5sigma")!=std::string::npos,"CSV detector");
                std::istringstream input(line);
                std::string field;
                for(int j=0;j<=5;++j) std::getline(input,field,';');
                near(std::stod(field),c.sample(i).value);
            }
        }
    }
}

void analytical()
{
    Data data({observation(1,{0,1,2,3},{2,2,2,2}),
               observation(2,{-2,-1,0,1,2},{0,2,4,2,0}),
               observation(3,{0,1,2,3,4},{0,2,4,1,0}),
               observation(4,{4,3,2,1,0},{0,1,4,2,0}),
               observation(5,{0,1,2},{-1,0,1}),
               observation(6,{0,1},{-1,1+1./1024}),
               observation(7,{0,1,2,3,4},{0,4,NAN,4,0}),
               observation(8,{0,1,3,6},{0,1,4,0}),
               observation(9,{3,4},{-3,-2}),
               observation(10,{5,6},{0,0})});
    const auto full=data.integrationResult(Selection::full());
    auto curves=collect(data,*full,1,10,StokesV,all);
    data.setExportFormat(Data::ExportFormat::Csv,';');
    compareExports(data,*full,curves);
    auto check=[&](int i,double integral,double centroid,double width,double peak) {
        near(curves[0].sample(i).value,integral);
        near(curves[1].sample(i).value,centroid);
        near(curves[2].sample(i).value,width);
        near(curves[3].sample(i).value,peak);
        for (int j=1;j<=3;++j) {
            require(curves[j].profile==curves[0].profile && curves[j].unit()=="km/s","shared velocity metadata");
            near(curves[j].sample(i).uncertainty,NAN);
        }
    };
    check(0,6,1.5,NAN,0);
    check(1,8,0,2,0);
    check(2,7,13./7,5./3,2);
    check(3,7,13./7,5./3,2);
    check(4,0,NAN,NAN,2);
    check(5,1./2048,1025,NAN,1);
    check(6,NAN,NAN,NAN,1);
    check(7,11.5,31.5/11.5,17./6,3);
    check(8,-2.5,3.4,NAN,4);
    near(curves[0].sample(0).uncertainty,std::sqrt(2.5));
    require(curves[0].unit()=="Jy km/s","integral unit");
    auto aov=data.averageVelocityInterval(0,3);
    near(aov.epochs[0].flux[StokesV],2);
    require(aov.polarizationUnit(StokesV)=="Jy","amplitude unit");
    const auto interval=data.integrationResult(Selection::velocity(0,3));
    const auto subset=collect(data,*interval,6,10,StokesV,all);
    require(subset[0].size()==5 && subset[0].sample(0).observationNumber==6,"original ordinal");
    require(subset[0].profile->epochs[0].coverage==Selection::Coverage::Partial,"partial coverage");
    near(subset[0].sample(3).value,NAN);
    near(subset[0].sample(3).uncertainty,NAN);
    near(subset[1].sample(3).value,NAN);
    near(subset[3].sample(3).value,3);
    for (const auto& c:subset) near(c.sample(4).value,NAN);
    near(subset[0].sample(4).uncertainty,NAN);
    const auto only=collect(data,*interval,1,1,Lhc,{Kind::VelocityIntegral});
    near(only.front().profile->epochs[0].diagnostics.peakFlux,NAN);
    for (const auto& curve:curves) {
        auto prepared=time_series::prepare(std::make_shared<const Snapshot>(curve),{1,10,true,true,.12});
        require(prepared.selection.weighted==curve.hasUncertainty() &&
                prepared.selection.calibration==curve.hasUncertainty(),"uncertainty capability");
        require(prepared.unit==curve.unit(),"periodicity unit");
        for (const auto& s:prepared.samples) {
            const auto m=curve.sample(s.sourceIndex);
            near(m.value,s.amplitude);
            near(m.mjd,s.mjd);
            near(s.effective,curve.hasUncertainty()?std::hypot(m.uncertainty,.12*m.value):NAN);
        }
        if (curve.kind==Kind::PeakVelocity) require(prepared.samples.size()==9,"peak availability");
        if (curve.kind==Kind::Fwhm) require(prepared.samples.size()==4,"width availability");
    }
    auto reject=[](auto operation) {
        try { operation(); } catch(const std::invalid_argument&) { return; }
        throw std::runtime_error("invalid selection accepted");
    };
    reject([&]{collect(data,*full,0,1,Lhc,all);});
    reject([&]{collect(data,*full,3,2,Lhc,all);});
    reject([&]{collect(data,*full,1,11,Lhc,all);});
    reject([&]{collect(data,*full,1,2,Lhc,{});});
    reject([&]{data.integrationResult(Selection::velocity(1,-1));});
    auto unknown=observation(2,{0,1,2,3},{1,1,1,1});
    unknown.intensityUnit.clear();
    data=Data({unknown});
    reject([&]{collect(data,*full,1,1,Lhc,all);});
    require(collect(data,*data.integrationResult(Selection::full()),1,1,Lhc,all)[0].unit()=="undeclared km/s","undeclared");
    data.setExportFormat(Data::ExportFormat::Text,',');
    curves[0].write(data,"old.txt");
    std::ifstream in("old.txt");
    std::string text((std::istreambuf_iterator<char>(in)),{});
    require(text.find("test file 1.000000")!=std::string::npos && text.find("Jy km/s")!=std::string::npos,
            "snapshot replaced at export");
}

void drifting()
{
    std::vector<Observation> rows;
    for (int i=0;i<32;++i) {
        const double center=-.734+i*.047;
        std::vector<double> axis,flux;
        for (int j=-500;j<=500;++j) {
            double v=j*.01;
            axis.push_back(v);
            flux.push_back(4*std::exp(-.5*std::pow((v-center)/.4,2)));
        }
        rows.push_back(observation(i,axis,flux));
        rows.back().rms.fill(.5);
    }
    Data data(std::move(rows));
    const auto curves=collect(data,*data.integrationResult(Selection::full()),1,32,StokesI,all);
    for (int i=0;i<32;++i) {
        const double center=-.734+i*.047;
        near(curves[0].sample(i).value,1.6*std::sqrt(2*std::acos(-1.)),1e-12);
        near(curves[1].sample(i).value,center,1e-12);
        near(curves[2].sample(i).value,.8*std::sqrt(2*std::log(2.)),.0002);
        near(curves[3].sample(i).value,center,.00500001);
    }
}

void monitor(const std::vector<std::string>& paths)
{
    Data data;
    data.load(paths);
    std::set<std::vector<double>> grids;
    for (const auto& obs : data.observations()) grids.insert(obs.velocityKmPerSecond.values());
    std::cout<<"inputs "<<paths.size()<<" admitted "<<data.size()<<" grids "<<grids.size()<<'\n';
    data.setExportFormat(Data::ExportFormat::Csv,',');
    data.setIncludeVelocityInfo(true);
    std::vector<Snapshot> retained;
    int window=0;
    for (auto sel : {Selection::velocity(-4.25,-3.9),Selection::velocity(-2.7,-2.25),Selection::velocity(-8,3)}) {
        const auto stem=std::to_string(++window);
        auto result=data.integrationResult(sel);
        data.exportIntegration(*result,false,stem+"-standalone.csv",true);
        using Clock=std::chrono::steady_clock;
        const auto start=Clock::now();
        for (auto pol : {StokesI,StokesV,Lhc,Rhc}) {
            auto batch=collect(data,*result,1,data.size(),pol,all);
            retained.insert(retained.end(),batch.begin(),batch.end());
        }
        std::cout<<stem<<" cold ms "<<data.integrationMetrics().lastMs<<" collect 16 ms "
                 <<std::chrono::duration<double,std::milli>(Clock::now()-start).count()<<'\n';
        for (auto it=retained.end()-16;it!=retained.end();++it) {
            const auto& c=*it;
            auto base=stem+"-"+polarizationName(c.polarization)+"-"+c.observable().id;
            c.write(data,base+".csv");
            // A narrow window can omit every half-height crossing.
            std::set<double> epochs;
            for (std::size_t i=0; i<c.size(); ++i)
                if (std::isfinite(c.sample(i).value)) epochs.insert(c.sample(i).mjd);
            if (epochs.size()<4) {
                std::cout << base << ": insufficient finite epochs for GLS: " << epochs.size() << '\n';
                continue;
            }
            for (bool weighted : {false,true}) {
                if (weighted && !c.hasUncertainty()) continue;
                auto p=time_series::prepare(std::make_shared<const Snapshot>(c),
                    {0,100000,weighted,weighted,.12});
                const auto grid=time_series::makeGrid(p,100,800,4);
                auto scan=time_series::scan(std::move(p),grid,2);
                if (c.kind==Kind::VelocityIntegral && c.polarization==StokesI) {
                    std::ofstream trials(base+(weighted?"-weighted-gls.csv":"-gls.csv"));
                    trials << std::setprecision(17) << "frequency,power\n";
                    for (const auto& trial:scan.trials)
                        trials << trial.frequency << ',' << trial.power << '\n';
                }
                const auto period=1/scan.trials.at(scan.peaks.at(0)).frequency;
                time_series::exportResult(scan,time_series::ExportKind::Folded,period,scan.input.origin,false,
                    base,base+(weighted?"-weighted.csv":"-fold.csv"),',',false);
            }
        }
    }
    require(data.integrationMetrics().started==3,"unexpected reintegration");
}
}

int main(int argc,char** argv)
{
    try {
        require(argc>=2 && fs::create_directory(argv[1]),"Supply a fresh output directory");
        fs::current_path(argv[1]);
        eligibility();
        analytical();
        drifting();
        if (argc>2) monitor({argv+2,argv+argc});
        std::cout<<"Profile curves passed\n";
    } catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
