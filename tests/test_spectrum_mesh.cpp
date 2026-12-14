#include "data/spectrum_mesh.h"
#include "data/temporal_coverage.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace spectrum3d;
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
bool near(double a,double b){return std::abs(a-b)<2e-6;}

NativeRow row(double mjd,std::initializer_list<double> velocity,std::initializer_list<double> amplitudes)
{
    return {0,mjd,SharedAxis(velocity),SampleRow(amplitudes),false};
}

Source fixture(std::vector<NativeRow> all,GapDisplayMode mode=GapDisplayMode::Disabled,double threshold=0.)
{
    const TemporalCoverage coverage(all.size(),[&](std::size_t i){return all[i].mjd;},mode,threshold);
    Source source;
    for(std::size_t i=0;i<coverage.centers().size();++i) {
        const auto observation=coverage.representatives()[i];
        all[observation].observation=observation;
        all[observation].connectPrevious=i && (mode!=GapDisplayMode::Masked || coverage.canConnect(i-1,i));
        source.push_back(std::move(all[observation]));
    }
    return source;
}

Domain bounds(Extent x,Extent y,Extent z={}) {return {x,y,z};}

std::set<std::pair<std::size_t,std::size_t>> connected(const Mesh& mesh)
{
    std::set<std::pair<std::size_t,std::size_t>> pairs;
    for(std::size_t i=0;i<mesh.triangles.size();i+=3) {
        const auto a=mesh.native[mesh.triangles[i]].observation;
        const auto b=mesh.native[mesh.triangles[i+1]].observation;
        const auto c=mesh.native[mesh.triangles[i+2]].observation;
        pairs.emplace(std::min({a,b,c}),std::max({a,b,c}));
    }
    return pairs;
}

void nativeAndDuplicates()
{
    const auto source=fixture({row(60000,{0,1,2},{-2,3,1}),row(60000,{0,1,2},{8,9,10}),
        row(60007,{2,1,0},{5,1,-1})});
    const auto domain=bounds({0,2},{60000,60007});
    const auto surface=build(source,domain,Mode::Surface);
    check(surface.triangles==std::vector<std::uint32_t>{0,1,3,1,4,3,1,2,4,2,5,4},"Matching-grid deterministic winding");
    check(surface.epochs==2 && surface.represented==2 && surface.pairs==1,"Stable duplicate representative");
    check(surface.native[3].observation==2 && surface.native[3].channel==2,"Descending row native provenance");
    check(near(surface.bounds[2].physical(surface.vertices.front().z),-2.) &&
          near(surface.bounds[1].physical(surface.vertices[3].y),60007.),"Signed heights and MJD placement");
    const auto waterfall=build(source,domain,Mode::Waterfall);
    check(waterfall.triangles.empty() && waterfall.lines.size()==8,"Independent waterfall curves");
    auto duplicate=row(60000,{0,1,2},{8,9,10});
    duplicate.observation=1;
    const auto selected=selectedCurve(duplicate,bounds({0,2},{60000,60007},{-2,10}));
    check(selected.lines.size()==4 && selected.native.front().observation==1,"Duplicate has its own native curve");
    const auto single=build(fixture({row(60001,{2},{-3})}),bounds({1,3},{60000,60002}),Mode::Surface);
    check(single.points.size()==1 && single.triangles.empty(),"A solitary finite channel draws a native point");
}

void heterogeneousAndClipping()
{
    const auto shifted=fixture({row(60000,{0,1,2,3,4},{0,1,2,3,4}),
        row(60002,{4.5,2.5,1.5,.5},{4.5,2.5,1.5,.5})});
    const auto restricted=bounds({.75,3.8},{60000.25,60001.75},{1.25,3.25});
    const auto mesh=build(shifted,restricted,Mode::Surface);
    check(mesh.pairs==1 && mesh.epochs==0 && !mesh.triangles.empty(),"A time window inside one strip clips the adjacent spectra");
    for(auto index:mesh.triangles) {
        const auto v=mesh.vertices[index];
        check(std::abs(v.x)<=.500001f && std::abs(v.y)<=.500001f && std::abs(v.z)<=.500001f,"Three physical clips");
        check(near(mesh.bounds[0].physical(v.x),mesh.bounds[2].physical(v.z)),"Boundary interpolation follows the native segment");
    }
    const auto disjoint=fixture({row(60000,{0,1},{0,1}),row(60002,{3,4},{0,1})});
    const auto empty=build(disjoint,bounds({0,4},{60000,60002}),Mode::Surface);
    check(empty.pairs==0 && empty.lines.size()==4,"Disjoint grids remain independent");
    const auto missing=fixture({row(60000,{0,1,2,3,4,5},{0,1,NAN,3,4,5}),
                                row(60002,{0,1,2,3,4,5},{0,1,2,3,4,5})});
    const auto domain=bounds({.5,4.5},{60000,60002});
    const auto holes=build(missing,domain,Mode::Surface);
    check(holes.pairs==1 && !holes.triangles.empty(),"Valid runs still join beside native nulls");
    for(auto index:holes.triangles) {
        const auto velocity=holes.bounds[0].physical(holes.vertices[index].x);
        check(velocity<=1.+1e-6 || velocity>=3.-1e-6,"No triangle vertex across missing intervals");
    }
    Plan overview;
    overview.quality=Quality::Coverage;
    const auto footprint=build(missing,domain,Mode::Surface,overview);
    check(footprint.pairs==1 && !footprint.support.empty(),"Overview accounts for native support");
    for(auto index:footprint.support) {
        const auto velocity=footprint.bounds[0].physical(footprint.vertices[index].x);
        check(velocity<=1.+1e-6 || velocity>=3.-1e-6,"Overview support cannot mark the middle of a native hole");
    }
}

void gapsAndPrecision()
{
    const std::vector<NativeRow> rows{row(60000,{0,1},{1,2}),row(60001,{0,1},{1,2}),row(60002,{0,1},{1,2}),
        row(60042,{0,1},{1,2}),row(60043,{0,1},{1,2})};
    const auto domain=bounds({0,1},{60000,60043});
    for(auto mode:{GapDisplayMode::Disabled,GapDisplayMode::Markers,GapDisplayMode::Masked}) {
        const auto mesh=build(fixture(rows,mode,10.),domain,Mode::Surface);
        const auto pairs=connected(mesh);
        check(pairs.size()==(mode==GapDisplayMode::Masked?3:4),"Shared temporal connectivity");
        check(pairs.count({2,3})==(mode!=GapDisplayMode::Masked),"Only masking breaks the eligible pair");
        check(mesh.represented==5,"Masking preserves each observed curve");
    }
    const auto oneGap=fixture(rows,GapDisplayMode::Masked,10.);
    const auto hidden=build(oneGap,bounds({0,1},{60020,60021}),Mode::Surface);
    check(hidden.epochs==0 && hidden.pairs==0 && hidden.vertices.empty(),"A physical interval in a mask stays empty");

    const double center=60000., step=std::nextafter(center,INFINITY)-center;
    const std::vector<double> times{center,center+step,center+step*4,center+step*5,center+step*9};
    std::vector<NativeRow> narrow;
    for(auto time:times) narrow.push_back(row(time,{1,2},{-2,2}));
    const auto mesh=build(fixture(narrow,GapDisplayMode::Masked,step),bounds({1,2},{times[0],times[4]}),Mode::Surface);
    check(mesh.pairs==2 && mesh.vertices[0].y<mesh.vertices[2].y,"Float64 MJD offsets survive local encoding");
    check(rowWindow(times,{times[1],times[2]},Mode::Surface)==std::make_pair(std::size_t(1),std::size_t(3)),
          "Observed time endpoints need no extraneous rows");
    check(rowWindow({0.,10.,20.,30.},{11.,19.},Mode::Waterfall)==std::make_pair(std::size_t(2),std::size_t(2)),
          "Waterfall never uses unobserved temporal positions");
    check(rowWindow({0.,10.,20.,30.},{11.,19.},Mode::Surface)==std::make_pair(std::size_t(1),std::size_t(3)),
          "Surface includes only the pair that can clip to a boundary");
}

void dense()
{
    constexpr std::size_t count=1240,width=20;
    std::vector<double> velocity(width);
    for(std::size_t i=0;i<width;++i)velocity[i]=double(i);
    const SharedAxis axis(velocity);
    Source source;
    for(std::size_t i=0;i<count;++i) {
        std::vector<float> samples(width,0.f);
        if(i==793){samples[13]=200.f;samples[3]=-4.f;}
        const auto time=60000.+i+(i>=350?90.:0.)+(i>=965?145.:0.);
        source.push_back({i,time,axis,SampleRow(std::move(samples)),i && i!=350 && i!=965});
    }
    const auto domain=bounds({0,19},{source.front().mjd,source.back().mjd});
    for(auto mode:{Mode::Waterfall,Mode::Surface}) {
        const auto exact=build(source,domain,mode);
        check(exact.detail==Detail::Native && exact.represented==count,"More than 512 rows stay native when geometry fits");
        if(mode==Mode::Surface) {
            const auto pairs=connected(exact);
            check(pairs.size()==count-3,"Every eligible adjacent pair has indexed triangles");
            for(const auto& [first,last]:pairs) check(last==first+1,"Surface never skips intervening epochs");
        }
        Plan small;
        small.vertices=1200;
        small.triangles=700;
        const auto reduced=build(source,domain,mode,small);
        check(reduced.detail==Detail::Coverage && reduced.vertices.size()<=small.vertices &&
              reduced.epochs==count && reduced.represented==count,"Bounded overview accounts for every epoch");
        check(reduced.pairs==(mode==Mode::Surface?count-3:0),"Overview counts every adjacent eligible patch");
        for(const auto channel:{3U,13U})
            check(std::any_of(reduced.native.begin(),reduced.native.end(),[&](NativePoint p){
                return p.observation==793 && p.channel==channel;
            }),"Overview preserves a narrow signed spike and one-epoch flare");
        const auto restricted=bounds({12.75,13.25},{source[790].mjd,source[795].mjd});
        const Source subset(source.begin()+790,source.begin()+796);
        const auto refined=build(subset,restricted,mode,small);
        check(refined.detail==Detail::Native && refined.rowsRead==6 && refined.samplesRead<=18 &&
              refined.represented==6,"Narrow viewport gets native geometry and reads only local channels");
    }
    Plan automatic;
    automatic.vertices=48000;
    automatic.triangles=23000;
    const auto spectral=build(source,domain,Mode::Surface,automatic);
    check(spectral.detail==Detail::Spectral && spectral.pairs==count-3 &&
          spectral.represented==count && connected(spectral).size()==count-3,
          "Spectral reduction keeps all adjacent strips");
    const std::atomic<bool> cancelled{true};
    check(build(source,domain,Mode::Surface,{},&cancelled).vertices.empty(),"Cancel before publishing stale work");
}
}

int main()
{
    nativeAndDuplicates();
    heterogeneousAndClipping();
    gapsAndPrecision();
    dense();
    std::cout<<"Independent physical viewport, complete adjacency and bounded overview references passed\n";
}
