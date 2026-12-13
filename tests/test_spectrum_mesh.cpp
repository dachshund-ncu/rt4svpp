#include "data/spectrum_mesh.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace spectrum3d;
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
bool near(double a,double b){return std::abs(a-b)<2e-6;}

NativeRow row(double mjd,std::initializer_list<double> velocity,std::initializer_list<double> amplitudes)
{
    return {0,mjd,SharedAxis(velocity),SampleRow(amplitudes),0};
}
Source fixture(std::vector<NativeRow> all,GapDisplayMode mode=GapDisplayMode::Disabled,double threshold=0.)
{
    Source source;
    source.coverage=TemporalCoverage(all.size(),[&](std::size_t i){return all[i].mjd;},mode,threshold);
    for(auto i:source.coverage.representatives()){
        all[i].observation=i;
        source.rows.push_back(std::move(all[i]));
    }
    return source;
}

void sameGrid()
{
    const auto source=fixture({row(60000,{0,1,2},{-2,3,1}),row(60000,{0,1,2},{8,9,10}),
        row(60007,{2,1,0},{5,1,-1})});
    const auto surface=build(source,Mode::Surface,{});
    check(surface.triangles==std::vector<std::uint32_t>{0,1,3,1,4,3,1,2,4,2,5,4},"Matching-grid deterministic winding");
    check(surface.vertices.size()==6 && surface.epochs==2,"Stable duplicate representative");
    check(surface.native[3].observation==2 && surface.native[3].channel==2,"Descending AVR-like row native provenance");
    check(near(surface.bounds[2].physical(surface.vertices.front().z),-2.) &&
          near(surface.bounds[1].physical(surface.vertices[3].y),60007.),"Signed heights and MJD placement");
    const auto waterfall=build(source,Mode::Waterfall,{});
    check(waterfall.triangles.empty() && waterfall.lines.size()==8,"Independent waterfall curves");
    const auto singleton=fixture({row(60000,{0,1},{-3,1})});
    check(build(singleton,Mode::Surface,{}).lines.size()==2,"Singleton surface falls back to native curve");
    const auto oneChannel=fixture({row(60001,{2},{-3})});
    const auto point=build(oneChannel,Mode::Surface,{});
    check(point.points.size()==1 && point.lines.empty() && point.native[point.points[0]].channel==0,
          "A solitary finite channel draws a native point");
}

void heterogeneous()
{
    const auto source=fixture({row(60000,{0,1,4},{0,1,4}),row(60002,{5,3,2},{5,3,2})});
    const auto mesh=build(source,Mode::Surface,{});
    check(mesh.triangles.size()==9 && mesh.vertices.size()==5,"Three zipper triangles over partial overlap");
    for(const auto& v:mesh.vertices){
        const auto velocity=mesh.bounds[0].physical(v.x);
        check(velocity>=2.-1e-6 && velocity<=4.+1e-6,"No extrapolation beyond shared centers");
        check(near(velocity,mesh.bounds[2].physical(v.z)),"Boundary interpolation follows original native line");
    }
    const auto disjoint=fixture({row(60000,{0,1},{0,1}),row(60002,{3,4},{0,1})});
    const auto empty=build(disjoint,Mode::Surface,{});
    check(empty.triangles.empty() && empty.lines.size()==4,"Disjoint grids remain independent");
    const auto missing=fixture({row(60000,{0,1,2,3,4,5},{0,1,NAN,3,4,5}),row(60002,{0,1,2,3,4,5},{0,1,2,3,4,5})});
    const auto holes=build(missing,Mode::Surface,{});
    check(holes.triangles.size()==18,"Native null creates a hole in both incident intervals");
    for(auto index:holes.triangles){
        const double velocity=holes.bounds[0].physical(holes.vertices[index].x);
        check(velocity<=1.+1e-6 || velocity>=3.-1e-6,"No triangle vertex across missing intervals");
    }
    const auto waterfall=build(missing,Mode::Waterfall,{});
    check(waterfall.lines.size()==16,"Missing sample breaks waterfall stroke");
}

void gapsAndLod()
{
    const auto source=fixture({row(60000,{0,1},{1,2}),row(60001,{0,1},{1,2}),row(60002,{0,1},{1,2}),
        row(60042,{0,1},{1,2}),row(60043,{0,1},{1,2})},GapDisplayMode::Masked,10.);
    const auto masked=build(source,Mode::Surface,{});
    check(masked.triangles.size()==18,"Three adjacent strips and no strip across 40-day gap");
    const auto summaries=summarize(source);
    const auto coarse=build(source,Mode::Surface,{4,4,24,16},&summaries,2);
    for(std::size_t i=0;i<coarse.triangles.size();i+=3){
        std::size_t lo=5,hi=0;
        for(int p=0;p<3;++p){auto n=coarse.native[coarse.triangles[i+p]].observation;lo=std::min(lo,n);hi=std::max(hi,n);}
        check(hi<3 || lo>=3,"LOD cannot reconnect the authoritative masked gap");
    }
    check(near(masked.bounds[1].upper-masked.bounds[1].lower,43.),"Uncompressed MJD axis");
    auto marked=source;
    marked.coverage.configure(GapDisplayMode::Markers,10.);
    check(build(marked,Mode::Surface,{}).triangles.size()==24,"Marker mode keeps valid surface strips");
    auto disabled=source;
    disabled.coverage.configure(GapDisplayMode::Disabled,10.);
    check(build(disabled,Mode::Surface,{}).triangles.size()==24,"Disabled gaps retain valid surface strips");

    const double center=60000.;
    const double step=std::nextafter(center,INFINITY)-center;
    const auto rounded=fixture({row(center,{0,1},{1,2}),row(center+step,{0,1},{1,2}),
        row(center+step*4,{0,1},{1,2}),row(center+step*5,{0,1},{1,2}),
        row(center+step*9,{0,1},{1,2})},GapDisplayMode::Masked,step);
    check(rounded.coverage.gaps().size()==2,"Exactly-threshold separations remain adjacent at rounded MJD");
    const auto smallSpan=build(rounded,Mode::Surface,{});
    check(smallSpan.triangles.size()==12,"Two rounded temporal gaps leave two valid surface strips");
    check(smallSpan.vertices[0].y<smallSpan.vertices[2].y,"Small native MJD offsets survive local display encoding");

    std::vector<NativeRow> rows;
    constexpr std::size_t count=192,width=128;
    for(std::size_t t=0;t<count;++t){
        std::vector<double> velocity(width),amplitude(width);
        for(std::size_t c=0;c<width;++c)velocity[c]=double(c);
        if(t==57){amplitude[31]=200.;amplitude[93]=31.;}
        if(t==71)amplitude[53]=-4.;
        if(t==91)amplitude[19]=NAN;
        rows.push_back({t,61000.+t,SharedAxis(std::move(velocity)),SampleRow(std::move(amplitude)),0});
    }
    const auto dense=fixture(rows);
    const auto extrema=summarize(dense);
    const auto view=build(dense,Mode::Waterfall,{16,12,512,512},&extrema);
    check(std::any_of(view.native.begin(),view.native.end(),[](auto n){return n.observation==57&&n.channel==31;}),"Single-epoch narrow transient survives both LOD dimensions");
    check(std::any_of(view.native.begin(),view.native.end(),[](auto n){return n.observation==57&&n.channel==93;}),"Separate component in the same spectrum survives spectral LOD");
    check(std::any_of(view.native.begin(),view.native.end(),[](auto n){return n.observation==71&&n.channel==53;}),"Weak signed extremum survives LOD");
    check(view.vertices.size()<=512 && view.epochs<=16,"Bounded display budget");
    const auto wire=build(dense,Mode::Surface,{16,12,1024,512},&extrema);
    for(std::size_t i=0;i<wire.triangles.size();i+=3){
        auto minimum=count, maximum=std::size_t{0};
        auto low=double(width),high=0.;
        for(std::size_t p=i;p<i+3;++p){const auto j=wire.triangles[p];minimum=std::min(minimum,wire.native[j].observation);maximum=std::max(maximum,wire.native[j].observation);const auto x=wire.bounds[0].physical(wire.vertices[j].x);low=std::min(low,x);high=std::max(high,x);}
        if(minimum<91 && maximum>91) check(high<=18.+1e-5 || low>=20.-1e-5,"Skipped native hole remains excluded");
    }
    const auto selection=selectedCurve(rows[90],view.bounds,32);
    check(!selection.lines.empty() && selection.native.front().observation==90,"Selected omitted observation has native overlay");
}
}

int main()
{
    sameGrid();heterogeneous();gapsAndLod();
    std::cout<<"Independent Waterfall, Surface, gap and LOD references passed\n";
}
