#include "data/time_series_analysis.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <thread>
#include <stdexcept>
namespace ts=time_series;
namespace fs=std::filesystem;
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<double> values(const std::string& line){std::istringstream in(line);std::string field;std::vector<double> v;while(in>>field)v.push_back(std::stod(field));return v;}
std::vector<std::vector<double>> rows(const fs::path& path){std::ifstream in(path);require(bool(in),"open "+path.string());std::string line;std::vector<std::vector<double>> v;while(std::getline(in,line))v.push_back(values(line));return v;}
void near(double a,double b,double tol,const std::string& message){require(std::abs(a-b)<=tol,message+" "+std::to_string(a)+" != "+std::to_string(b));}
auto fixture(const std::vector<std::vector<double>>& rows)
{
    auto v=std::make_shared<spectral_container::VelocityAverage>();v->mode=spectral_container::VelocityAverage::Mode::NearestVelocity;v->intensityUnit="K";v->lowerVelocity=v->upperVelocity=v->centralVelocity=1.2;
    for(const auto& row:rows){
        spectral_container::VelocityAverageEpoch e{};e.mjd=row[0];e.flux.fill(row[1]);e.rms.fill(row[2]);e.observationNumber=v->epochs.size()+1;e.observationPath="epoch-"+std::to_string(e.observationNumber);e.native={2,2,1,1.2,1.2,1.2};v->epochs.push_back(e);
    }return v;
}
void verify(const fs::path& root)
{
    double powerError=0,windowError=0,fapError=0,modelRelative=0,phaseError=0,levelError=0;
    double powerRelative=0,windowRelative=0,fapRelative=0;
    int count=0;
    for(const auto& entry:fs::directory_iterator(root)) {
        if(!entry.is_directory())continue;auto d=entry.path();if(!fs::exists(d/"config.tsv"))continue;
        const auto config=rows(d/"config.tsv").front();const auto source=fixture(rows(d/"source.tsv"));
        ts::Selection sel{config[0],config[1],bool(config[2]),bool(config[3]),config[4]};
        auto p=ts::prepare(source,StokesI,sel);const auto& stats=p.statistics;
        require(stats.source==config[8]&&stats.interval==config[9]&&stats.invalid==config[10]&&stats.duplicates==config[11]&&stats.unique==config[12],d.string()+" sample counts");
        near(stats.baseline,config[13],1e-12,"baseline");
        ts::Grid grid{config[5],config[6],(config[6]-config[5])/(config[7]-1),std::size_t(config[7])};
        auto r=ts::scan(p,grid,1);auto again=ts::scan(ts::prepare(source,StokesI,sel),grid,4);
        auto expected=rows(d/"trials.tsv");
        require(r.trials.size()==expected.size(),"trial count");
        for(std::size_t i=0;i<r.trials.size();++i) {
            auto a=r.trials[i],b=again.trials[i];auto e=expected[i];
            require(a.frequency==b.frequency&&a.power==b.power&&a.window==b.window&&a.weightedWindow==b.weightedWindow&&a.fap==b.fap,"deterministic arrays");
            near(a.frequency,e[0],1e-15,"freq");
            powerError=std::max(powerError,std::abs(a.power-e[1]));near(a.power,e[1],2e-9,"power "+d.string());
            windowError=std::max({windowError,std::abs(a.window-e[2]),std::abs(a.weightedWindow-e[3])});
            near(a.window,e[2],2e-9,"window");near(a.weightedWindow,e[3],2e-9,"weighted window");
            if(std::abs(e[1])>1e-10)powerRelative=std::max(powerRelative,std::abs((a.power-e[1])/e[1]));
            if(std::abs(e[2])>1e-10)windowRelative=std::max(windowRelative,std::abs((a.window-e[2])/e[2]));
            if(std::abs(e[3])>1e-10)windowRelative=std::max(windowRelative,std::abs((a.weightedWindow-e[3])/e[3]));
            if(std::abs(e[4])>1e-10)fapRelative=std::max(fapRelative,std::abs((a.fap-e[4])/e[4]));
            fapError=std::max(fapError,std::abs(a.fap-e[4]));near(a.fap,e[4],2e-8,"FAP");
        }
        for(int i=0;i<3;++i){levelError=std::max(levelError,std::abs(r.thresholds[i]-config[16+i]));near(r.thresholds[i],config[16+i],1e-8,"FAP level");}
        near(1/r.trials[r.peaks.front()].frequency,config[14],1e-8,"peak period");
        auto f=ts::fold(p,config[14],config[15]);auto model=ts::fit(p,1/config[14]);auto admitted=rows(d/"admitted.tsv");
        require(f.size()==admitted.size(),"fold count");
        double magnitude=0;for(auto e:admitted)magnitude=std::max(magnitude,std::abs(e[3]));
        for(std::size_t i=0;i<f.size();++i) {
            auto e=admitted[i];require(p.samples[i].sourceIndex==e[0]&&p.samples[i].sourceIndex==again.input.samples[i].sourceIndex,"stable admission identity");
            near(p.samples[i].effective,e[1],1e-12*std::max(1.,std::abs(e[1])),"effective");
            phaseError=std::max(phaseError,std::abs(f[i].phase-e[2]));near(f[i].phase,e[2],2e-12,"phase");
            auto residual=std::abs(model.evaluatePhase(f[i].phase,config[15])-e[3])/magnitude;
            modelRelative=std::max(modelRelative,residual);require(residual<2e-9,"model");
        }
        require(ts::window(p,0)==std::make_pair(1.,1.),"zero window");
        ++count;
    }
    require(count==18,"fixture count");
    auto d=fixture({{6,1,0},{6,2,1},{6,9,.01},{7,0,1},{8,-2,1},{9,3,1},{10,2,1},{ts::missing,1,1},{11,ts::missing,1}});
    auto p=ts::prepare(d,StokesI,{6,11,true,false,.1});
    require(p.samples.size()==5&&p.samples.front().sourceIndex==1&&p.statistics.duplicates==1&&p.statistics.invalid==3&&p.statistics.invalidTime==1,"validity precedes dedup");
    require(d->epochs.size()==9,"source untouched");
    auto unweighted=ts::prepare(d,StokesI,{6,11,false,true,.1});require(unweighted.samples.front().sourceIndex==0,"unweighted zero RMS admitted");
    auto folded=ts::fold(p,2,8);require(folded.front().phase==0&&folded[1].phase==.5,"negative/exact phase");
    auto result=ts::scan(p,{.06,.44,.01,39},1);
    ts::exportResult(result,ts::ExportKind::Folded,2,8,false,"dedup", (root/"folded.csv").string(),';',true);
    ts::exportResult(result,ts::ExportKind::Periodogram,2,8,false,"dedup", (root/"periodogram.txt").string(),0,true);
    ts::exportResult(result,ts::ExportKind::Window,2,8,true,"dedup", (root/"window.csv").string(),',',true);
    auto reject=[](auto fn){bool yes=false;try{fn();}catch(const std::exception&){yes=true;}require(yes,"expected failure");};
    reject([&]{ts::scan(ts::prepare(fixture({{1,1,1},{2,1,1},{3,1,1},{4,1,1}}),StokesI,{1,4}),{.1,.4,.1,4});});
    const auto uniform=fixture({{1,1,1},{2,2,1},{3,3,1},{4,4,1},{5,7,1},{6,2,1},{7,1,1},{8,3,1}});
    const auto normal=ts::scan(ts::prepare(uniform,StokesI,{1,8}),{.07,.43,.12,4},1);
    for (const auto& pair:std::vector<std::pair<std::string,std::string>>{{"Jy","Jy"},{"K","K"},{"",""},{"Jy",""},{"K",""},{"Jy","K"}}) {
        auto mixed=std::make_shared<spectral_container::VelocityAverage>(*uniform);
        for (std::size_t i=0;i<mixed->epochs.size();++i) {
            std::array<std::string,4> units; units.fill(i%2?pair.first:pair.second);
            if(i==0) {units[Lhc]=pair.first;units[Rhc]=pair.second;}
            mixed->epochs[i].units=units;
        }
        auto prepared=ts::prepare(mixed,StokesI,{1,8});
        require(prepared.samples.size()==8 && prepared.statistics.invalid==0,"Units excluded samples");
        const auto result=ts::scan(prepared,{.07,.43,.12,4},1);
        require(result.peaks==normal.peaks && result.thresholds==normal.thresholds,"Units changed GLS peaks/FAP thresholds");
        for(std::size_t i=0;i<normal.trials.size();++i) {
            const auto a=normal.trials[i],b=result.trials[i];
            require(a.frequency==b.frequency && a.power==b.power && a.window==b.window &&
                    a.weightedWindow==b.weightedWindow && a.fap==b.fap,"Units changed GLS/window/FAP");
        }
        const auto folded=ts::fold(prepared,2.3,1.2),baseline=ts::fold(normal.input,2.3,1.2);
        for(std::size_t i=0;i<folded.size();++i)require(folded[i].phase==baseline[i].phase && folded[i].sampleIndex==baseline[i].sampleIndex,"Units changed phases");
        if(pair.first!=pair.second) {
            require(prepared.unit==(pair.second.empty()?"uncertain units":"mixed units"),"GLS unit label");
            ts::exportResult(result,ts::ExportKind::Folded,2.3,1.2,false,"mixed",(root/"mixed-folded.csv").string(),',',true);
            std::ifstream in(root/"mixed-folded.csv");std::string exported((std::istreambuf_iterator<char>(in)),{});
            require(exported.find("amplitude_unit_warning")!=std::string::npos && exported.find("I_unit,V_unit,LHC_unit,RHC_unit")!=std::string::npos,"Mixed folded export provenance");
        }
    }
    // Metadata differences must not affect numerical validity or deduplication.
    auto mixedDuplicates=std::make_shared<spectral_container::VelocityAverage>(*d);
    for(std::size_t i=0;i<mixedDuplicates->epochs.size();++i) {
        std::array<std::string,4> units;units.fill(i%2?"Jy":"");mixedDuplicates->epochs[i].units=units;
    }
    auto mixedPrepared=ts::prepare(mixedDuplicates,StokesI,{6,11,true,false,.1});
    require(mixedPrepared.statistics.invalid==p.statistics.invalid && mixedPrepared.statistics.duplicates==p.statistics.duplicates &&
            mixedPrepared.samples.size()==p.samples.size(),"Metadata altered validity or deduplication");
    for(std::size_t i=0;i<p.samples.size();++i)require(mixedPrepared.samples[i].sourceIndex==p.samples[i].sourceIndex,"Metadata changed dedup identity");
    reject([&]{ts::makeGrid(p,0,2,5);});reject([&]{ts::makeGrid(p,.000001,2,100);});
    reject([&]{ts::scan(p,{.1,.4,.1,4},4,[]{return true;});});
    require(std::isnan(ts::fit(p,1).power),"singular integer-time fit");
    auto daily=ts::prepare(fixture({{1,1,1},{2,2,1},{3,4,1},{4,3,1}}),StokesI,{1,4});
    near(ts::window(daily,1).first,1.,1e-15,"daily window alias");
    near(ts::window(daily,.5).first,0.,1e-15,"Nyquist window cancellation");
    require(std::isnan(ts::fap(daily,.5,1.0)),"FAP unavailable for four unique samples");
    auto four=ts::scan(daily,{.07,.43,.12,4},1);
    require(!four.peaks.empty()&&std::isnan(four.thresholds[0]),"four-sample GLS valid but FAP unavailable");
    auto gaps=ts::scan(daily,{.2,1.,.2,5},1);
    auto gapsAgain=ts::scan(daily,{.2,1.,.2,5},4);
    require(std::isnan(gaps.trials.back().power)&&std::isnan(gapsAgain.trials.back().power)&&gaps.trials.back().window==1.,"undefined alias fit retained as deterministic gap");
    auto onlyOne=ts::prepare(fixture({{5,1,1},{5,2,1},{5,3,1},{5,4,1}}),StokesI,{5,5});
    require(onlyOne.statistics.unique==1&&onlyOne.statistics.duplicates==3&&onlyOne.samples[0].amplitude==1,"zero-baseline exact dedup");
    reject([&]{ts::scan(onlyOne,{.1,.4,.1,4});});
    std::cout<<std::setprecision(17)<<"{\"cases\":"<<count<<",\"max_power_abs\":"<<powerError<<",\"max_window_abs\":"<<windowError<<",\"max_fap_abs\":"<<fapError<<",\"max_threshold_abs\":"<<levelError<<",\"max_model_relative_to_max\":"<<modelRelative<<",\"max_phase_abs\":"<<phaseError<<",\"max_power_relative_above_1e_10\":"<<powerRelative<<",\"max_window_relative_above_1e_10\":"<<windowRelative<<",\"max_fap_relative_above_1e_10\":"<<fapRelative<<"}\n";
}
long memoryKiB(const std::string& key)
{
    std::ifstream in("/proc/self/status");std::string line;
    while(std::getline(in,line))if(line.rfind(key+":",0)==0){std::istringstream row(line.substr(key.size()+1));long n;row>>n;return n;}
    return -1;
}
int main(int argc,char** argv)
{
    try {
        if(argc==2){verify(argv[1]);return 0;}
        if(argc!=4)return 2;
        auto n=std::stoull(argv[1]),m=std::stoull(argv[2]),workers=std::stoull(argv[3]);
        std::vector<std::vector<double>> source;
        for(std::size_t i=0;i<n;++i){double t=double(i)*1.71+std::sin(i*.13)*.3;source.push_back({55000+t,2*std::sin(t*.17)+.3*std::cos(t*.284),.1+.02*(i%8)});}
        auto snapshot=fixture(source);
        auto start=std::chrono::steady_clock::now();
        auto p=ts::prepare(snapshot,StokesI,{54000,100000});
        auto prep=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        auto r=ts::scan(std::move(p),{.0001,.45,(.45-.0001)/(m-1),m},workers);
        start=std::chrono::steady_clock::now();
        auto f=ts::fold(r.input,1/r.trials[r.peaks.front()].frequency,r.input.origin);
        auto fold=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        std::cout<<"{\"samples\":"<<n<<",\"frequencies\":"<<m<<",\"workers\":"<<r.workers<<",\"prepare_ms\":"<<prep<<",\"scan_ms\":"<<r.scanMs<<",\"fap_ms\":"<<r.fapMs<<",\"peak_ms\":"<<r.peakMs<<",\"fold_ms\":"<<fold<<",\"retained_rss_kib\":"<<memoryKiB("VmRSS")<<",\"peak_rss_kib\":"<<memoryKiB("VmHWM")<<"}\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
