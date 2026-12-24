// Arguments: reference CSV, fresh output directory, optional absolute FITS paths.
#include "../data/time_series_analysis.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace ts = time_series;
namespace fs = std::filesystem;
using namespace light_curve;
using Data = spectral_container;

void check(bool valid) {
    if (!valid) throw std::runtime_error("Cycle normalization regression");
}
bool same(double a, double b) { return a==b || (std::isnan(a) && std::isnan(b)); }

void exercise(Snapshot snapshot, const std::string& name, double period, double anchor)
{
    auto p=ts::prepare(std::make_shared<const Snapshot>(snapshot), {0,100000,true,true,.12});
    auto grid=ts::makeGrid(p,100,800,4);
    auto result=ts::scan(std::move(p),grid,2);
    const auto original=result.trials;
    const auto& input=result.input;
    auto expected=ts::normalizeCycles(input,period,anchor);
    double low=1,high=0;
    for (auto r:expected.rows) if (std::isfinite(r.value)) {
        low=std::min(low,r.value);
        high=std::max(high,r.value);
        if (!snapshot.hasUncertainty()) check(std::isnan(r.effective) && std::isnan(r.stored));
    }
    for (double offset:{0.,.1,.25,.5,.75,1.}) {
        auto reference=anchor+period*offset;
        auto points=ts::fold(input,period,reference);
        auto n=ts::normalizeCycles(input,period,anchor);
        for (auto pt:points) {
            auto a=n.rows.at(pt.sampleIndex), b=expected.rows.at(pt.sampleIndex);
            check(a.cycle==b.cycle && same(a.value,b.value) && same(a.stored,b.stored) && same(a.effective,b.effective));
            const auto& c=n.cycles[a.cycle];
            const auto& d=expected.cycles[b.cycle];
            check(c.index==d.index && c.minimum==d.minimum && c.maximum==d.maximum && c.count==d.count);
        }
        if (offset==.25 || name.find("fixture")==0)
            ts::exportResult(result,ts::ExportKind::Folded,period,reference,false,name,
                name+"-"+std::to_string(int(offset*100))+".csv",',',true,ts::CycleExport{anchor,offset});
    }
    for (std::size_t i=0;i<original.size();++i) {
        auto a=original[i], b=result.trials[i];
        check(a.frequency==b.frequency && same(a.power,b.power) && same(a.fap,b.fap) &&
              same(a.window,b.window) && same(a.weightedWindow,b.weightedWindow));
    }
    std::cout<<name<<" admitted "<<input.samples.size()<<" cycles "<<expected.cycles.size()
             <<" singleton "<<expected.singletons<<" constant "<<expected.constants
             <<" normalized "<<expected.available<<" range "<<low<<" "<<high<<'\n';
}

void fixtures(std::istream& csv)
{
    Data::VelocityAverage table{};
    table.intensityUnit="Jy";
    auto profile=std::make_shared<Profile>();
    std::string line;
    std::getline(csv,line);
    std::vector<std::pair<double,double>> reference;
    while (std::getline(csv,line)) {
        std::istringstream row(line);
        auto number=[&]{std::string value;std::getline(row,value,',');return std::stod(value);};
        Data::VelocityAverageEpoch e{};
        e.mjd=number();
        e.flux.fill(number());
        e.rms.fill(number());
        e.observationNumber=table.epochs.size()+3;
        e.observationPath="epoch-"+std::to_string(e.observationNumber);
        table.epochs.push_back(e);
        ProfileEpoch r{};
        r.mjd=e.mjd;
        r.integral=e.flux[0];
        r.uncertainty=e.rms[0];
        r.diagnostics.centroid=r.diagnostics.peakVelocity=r.integral;
        r.diagnostics.fwhm=1.+r.integral*.001;
        r.observationPath=e.observationPath;
        r.observationNumber=e.observationNumber;
        r.amplitudeUnit.add("Jy");
        profile->epochs.push_back(r);
        reference.push_back({number(),number()});
    }
    for (auto kind : {Kind::SingleVelocity,Kind::VelocityAverage,Kind::VelocityIntegral,
                      Kind::VelocityCentroid,Kind::Fwhm,Kind::PeakVelocity}) {
        Snapshot s{kind,StokesI,{},nullptr,profile};
        if (kind==Kind::SingleVelocity || kind==Kind::VelocityAverage) {
            table.mode=kind==Kind::SingleVelocity ? Data::VelocityAverage::Mode::NearestVelocity :
                                                   Data::VelocityAverage::Mode::VelocityInterval;
            s=Snapshot::fromAmplitude(std::make_shared<const Data::VelocityAverage>(table),StokesI);
        }
        auto p=ts::prepare(std::make_shared<const Snapshot>(s),{0,100000,true,false,0});
        auto n=ts::normalizeCycles(p,10,60000);
        check(n.cycles.size()==8 && n.singletons==1 && n.constants==1 && n.available==17);
        for (std::size_t i=0;i<p.samples.size();++i) {
            const auto& sample=p.samples[i];
            const auto& expected=reference.at(sample.sourceIndex);
            const auto& row=n.rows[i];
            const auto& c=n.cycles[row.cycle];
            check(c.index==expected.first && (same(row.value,expected.second) || std::abs(row.value-expected.second)<1e-12));
            if (!s.hasUncertainty() || !std::isfinite(row.value)) check(std::isnan(row.stored) && std::isnan(row.effective));
            else check(row.stored==sample.rms/c.range() && row.effective==row.stored);
        }
        auto restricted=ts::prepare(std::make_shared<const Snapshot>(s),{60000,60005,false,false,0});
        auto slice=ts::normalizeCycles(restricted,10,60000);
        check(slice.cycles.size()==1 && slice.available==3 && restricted.samples[2].sourceIndex==12);
        exercise(s,std::string("fixture-")+s.observable().id,10,60000);
    }
    ts::Prepared edges;
    check(ts::normalizeCycles(edges,1,0).rows.empty());
    const double t=60000+2.3;
    for (double x:{std::nextafter(t,0.),t,std::nextafter(t,1e6)})
        edges.samples.push_back({0,x,x,0,0,1});
    auto n=ts::normalizeCycles(edges,2.3,60000);
    check(n.cycles.size()==2 && n.cycles[0].index==0 && n.cycles[1].index==1 && n.cycles[1].count==2);
    for (double bad:{-1.,0.,ts::missing,1e-30}) {
        try { ts::normalizeCycles(edges,bad,60000); check(false); }
        catch (const std::invalid_argument&) {}
    }
}

int main(int argc,char** argv)
{
    check(argc>=3);
    std::ifstream csv(argv[1]);
    check(csv && fs::create_directory(argv[2]));
    fs::current_path(argv[2]);
    fixtures(csv);
    if (argc>3) {
        Data data;
        data.load(std::vector<std::string>(argv+3,argv+argc));
        std::cout<<argc-3<<" paths, "<<data.size()<<" epochs\n";
        auto amplitude=[&](Data::VelocityAverage a) {
            return Snapshot::fromAmplitude(std::make_shared<const Data::VelocityAverage>(std::move(a)),StokesI);
        };
        exercise(amplitude(data.lightCurveAtVelocity(-4.1)),"single",1828,60000);
        int i=0;
        for (auto sel:{Selection::velocity(-4.25,-3.9),Selection::velocity(-2.7,-2.25),Selection::velocity(-8,3)}) {
            const auto prefix=std::to_string(++i)+"-";
            exercise(amplitude(data.averageVelocityInterval(sel.lower,sel.upper)),prefix+"average",1828,60000);
            auto batch=collect(data,*data.integrationResult(sel),1,data.size(),StokesI,
                {Kind::VelocityIntegral,Kind::VelocityCentroid,Kind::Fwhm,Kind::PeakVelocity});
            for (const auto& s:batch) exercise(s,prefix+s.observable().id,1828,60000);
        }
    }
}
