#include "spectrum_mesh.h"
#include "velocity_grid.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace spectrum3d {
namespace {
struct Limit {};
bool stopped(const std::atomic<bool>* flag) { return flag && flag->load(std::memory_order_relaxed); }

struct Sample {
    double x, y, z;
    NativePoint native;
    mutable std::uint32_t index=std::numeric_limits<std::uint32_t>::max();
};
using Run = std::vector<Sample>;
using Curve = std::vector<Run>;

Sample interpolate(const Sample& a, const Sample& b, double fraction)
{
    const auto mix = [fraction](double x, double y) { return (1.-fraction)*x + fraction*y; };
    return {mix(a.x,b.x),mix(a.y,b.y),mix(a.z,b.z),fraction <= .5 ? a.native : b.native};
}

double fraction(double value, double lower, double upper)
{
    const double span=upper-lower;
    return std::isfinite(span) ? (value-lower)/span : (value*.5-lower*.5)/(upper*.5-lower*.5);
}

Sample intersect(const Sample& a, const Sample& b, double Sample::*axis, double bound)
{
    auto result=interpolate(a,b,fraction(bound,a.*axis,b.*axis));
    result.*axis=bound;
    return result;
}

struct RowSpan {
    VelocityGrid grid;
    std::size_t first=0, end=0;
    RowSpan(const NativeRow& row, Extent velocity) : grid(row.velocity)
    {
        if (!grid.size() || velocity.upper<grid.center(0) || velocity.lower>grid.center(grid.size()-1)) return;
        const auto bounds=[&](double value, bool upper) {
            std::size_t lo=0, hi=grid.size();
            while(lo<hi) {
                const auto mid=lo+(hi-lo)/2;
                if(grid.center(mid)<value || (upper && grid.center(mid)==value)) lo=mid+1;
                else hi=mid;
            }
            return lo;
        };
        first=bounds(velocity.lower,false);
        end=bounds(velocity.upper,true);
        if(first && (first==grid.size() || grid.center(first)>velocity.lower)) --first;
        if(end<grid.size() && (!end || grid.center(end-1)<velocity.upper)) ++end;
    }
    template<class Values> Sample sample(const NativeRow& row, const Values& values, std::size_t i) const
    {
        const auto channel=grid.channel(i);
        return {grid.center(i),row.mjd,values[channel],{row.observation,channel}};
    }
};

// Both detail paths and overview coverage use the same contiguous native
// finite runs, with one neighbor on either side of the velocity viewport.
template<class Values> std::pair<std::size_t,std::size_t> nextRun(
    const RowSpan& span, const Values& values, std::size_t& i, const std::atomic<bool>* cancel)
{
    const auto finite=[&](std::size_t n){return std::isfinite(values[span.grid.channel(n)]);};
    while(i<span.end && !finite(i)) {
        if ((i&4095)==0 && stopped(cancel)) throw Limit{};
        ++i;
    }
    const auto first=i;
    while(i<span.end && finite(i)) {
        if ((i&4095)==0 && stopped(cancel)) throw Limit{};
        ++i;
    }
    return {first,i};
}

struct Extrema {
    Sample low{}, high{};
    bool occupied=false;
    void include(Sample point)
    {
        if(!occupied || point.z<low.z) low=point;
        if(!occupied || point.z>high.z) high=point;
        occupied=true;
    }
};

std::size_t bin(Extent extent, double value, std::size_t bins)
{
    return std::min(bins-1,static_cast<std::size_t>(std::clamp(extent.normalized(value)+.5,0.,1.)*bins));
}

struct Geometry {
    Mesh mesh;
    const Plan& budget;
    std::vector<double> amplitudes;
    bool automaticHeight;
    Extent amplitude;
    Geometry(const Domain& domain, const Plan& plan) : budget(plan), automaticHeight(!domain[2].valid())
    {
        mesh.bounds=domain;
    }
    std::uint32_t add(Sample point)
    {
        if(mesh.vertices.size()>=budget.vertices) throw Limit{};
        const auto index=static_cast<std::uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({float(mesh.bounds[0].normalized(point.x)),float(mesh.bounds[1].normalized(point.y)),
                                 automaticHeight ? 0.f : float(mesh.bounds[2].normalized(point.z))});
        mesh.native.push_back(point.native);
        if(automaticHeight) {
            amplitudes.push_back(point.z);
            amplitude.include(point.z);
        }
        return index;
    }
    std::uint32_t index(const Sample& point)
    {
        if(point.index==std::numeric_limits<std::uint32_t>::max()) point.index=add(point);
        return point.index;
    }
    void triangle(std::uint32_t a, std::uint32_t b, std::uint32_t c)
    {
        if(mesh.triangles.size()/3>=budget.triangles) throw Limit{};
        mesh.triangles.insert(mesh.triangles.end(),{a,b,c});
    }
    void clipTriangle(Sample a, Sample b, Sample c)
    {
        std::array<Sample, 8> in{a,b,c}, out;
        std::size_t n=3;
        const auto clip=[&](double Sample::*axis, double boundary, bool lower) {
            if(!n) return;
            std::size_t used=0;
            const auto inside=[&](const Sample& p){return lower ? p.*axis>=boundary : p.*axis<=boundary;};
            const auto equal=[](const Sample& a,const Sample& b){return a.x==b.x && a.y==b.y && a.z==b.z;};
            const auto append=[&](const Sample& p){if(!used || !equal(out[used-1],p)) out[used++]=p;};
            auto previous=in[n-1];
            for(std::size_t i=0;i<n;++i) {
                const auto current=in[i];
                if(inside(previous)!=inside(current)) append(intersect(previous,current,axis,boundary));
                if(inside(current)) append(current);
                previous=current;
            }
            if(used>1 && equal(out[0],out[used-1])) --used;
            std::copy_n(out.begin(),used,in.begin());
            n=used;
        };
        clip(&Sample::y,mesh.bounds[1].lower,true);
        clip(&Sample::y,mesh.bounds[1].upper,false);
        if(!automaticHeight) {
            clip(&Sample::z,mesh.bounds[2].lower,true);
            clip(&Sample::z,mesh.bounds[2].upper,false);
        }
        if(n<3) return;
        const auto first=index(in[0]);
        auto previous=index(in[1]);
        for(std::size_t i=2;i<n;++i) {
            const auto next=index(in[i]);
            triangle(first,previous,next);
            previous=next;
        }
    }
    bool line(Sample a, Sample b)
    {
        if(!automaticHeight) {
            if(a.z>b.z) std::swap(a,b);
            if(a.z>mesh.bounds[2].upper || b.z<mesh.bounds[2].lower) return false;
            if(a.z<mesh.bounds[2].lower) a=intersect(a,b,&Sample::z,mesh.bounds[2].lower);
            if(b.z>mesh.bounds[2].upper) b=intersect(a,b,&Sample::z,mesh.bounds[2].upper);
        }
        mesh.lines.push_back(add(a));
        mesh.lines.push_back(add(b));
        return true;
    }
    bool curve(const Curve& runs)
    {
        bool represented=false;
        for(const auto& run:runs) {
            if(run.size()==1 && (automaticHeight || mesh.bounds[2].contains(run.front().z))) {
                mesh.points.push_back(index(run.front()));
                represented=true;
            }
            if(run.size()<2) continue;
            const bool inside=automaticHeight || std::all_of(run.begin(),run.end(),
                [&](const Sample& p){return mesh.bounds[2].contains(p.z);});
            if(inside) {
                auto previous=index(run.front());
                for(std::size_t i=1;i<run.size();++i) {
                    const auto next=index(run[i]);
                    mesh.lines.insert(mesh.lines.end(),{previous,next});
                    previous=next;
                }
                represented=true;
            } else {
                for(std::size_t i=1;i<run.size();++i) represented=line(run[i-1],run[i]) || represented;
            }
        }
        return represented;
    }
    void strip(const Run& first,const Run& second)
    {
        const auto inside=[&](const Sample& sample) {
            return mesh.bounds[1].contains(sample.y) && (automaticHeight || mesh.bounds[2].contains(sample.z));
        };
        const bool shared=std::all_of(first.begin(),first.end(),inside) && std::all_of(second.begin(),second.end(),inside);
        if(shared) {
            for(const auto& sample:first) index(sample);
            for(const auto& sample:second) index(sample);
        }
        std::uint32_t i=0,j=0;
        while(i+1<first.size() || j+1<second.size()) {
            if(j+1==second.size() || (i+1<first.size() && first[i+1].x<=second[j+1].x)) {
                if(shared) triangle(first[i].index,first[i+1].index,second[j].index);
                else clipTriangle(first[i],first[i+1],second[j]);
                ++i;
            } else {
                if(shared) triangle(first[i].index,second[j+1].index,second[j].index);
                else clipTriangle(first[i],second[j+1],second[j]);
                ++j;
            }
        }
    }
    Mesh finish()
    {
        if(automaticHeight) {
            if(!amplitude.valid()) amplitude={-1.,1.};
            mesh.bounds[2]=amplitude;
            for(std::size_t i=0;i<amplitudes.size();++i) mesh.vertices[i].z=float(amplitude.normalized(amplitudes[i]));
        }
        for(const auto index:mesh.support) mesh.vertices[index].z=-.5f;
        return std::move(mesh);
    }
};

// Only numerical endpoints are clipped. Buckets keep native extrema in
// ascending order and retain the boundaries of every separate finite run.
Curve readCurve(const NativeRow& row, Geometry& geometry, std::size_t bins, const std::atomic<bool>* cancel)
{
    const auto viewport=geometry.mesh.bounds[0];
    RowSpan span(row,viewport);
    Curve curve;
    std::size_t total=0;
    ++geometry.mesh.rowsRead;
    geometry.mesh.samplesRead+=span.end-span.first;
    row.samples.visit([&](const auto& values){
        const auto at=[&](std::size_t i){return span.sample(row,values,i);};
        auto i=span.first;
        while(i<span.end) {
            const auto [first,end]=nextRun(span,values,i,cancel);
            if(first==end) break;
            auto left=at(first),right=at(end-1);
            if(left.x>viewport.upper || right.x<viewport.lower) continue;
            if(left.x<viewport.lower) left=intersect(left,at(first+1),&Sample::x,viewport.lower);
            if(right.x>viewport.upper) right=intersect(at(end-2),right,&Sample::x,viewport.upper);
            Run run;
            const auto append=[&](Sample sample) {
                if(!run.empty() && sample.x==run.back().x) return;
                if(total>=geometry.budget.vertices) throw Limit{};
                run.push_back(sample);
                ++total;
            };
            append(left);
            Extrema extrema;
            const auto flush=[&] {
                if(!extrema.occupied) return;
                if(extrema.low.x<=extrema.high.x){append(extrema.low);append(extrema.high);}
                else {append(extrema.high);append(extrema.low);}
                extrema.occupied=false;
            };
            std::size_t key=0;
            for(std::size_t j=first;j<end;++j) {
                if((j&4095)==0 && stopped(cancel)) throw Limit{};
                const auto sample=at(j);
                if(!viewport.contains(sample.x)) continue;
                if(!bins) append(sample);
                else {
                    const auto next=bin(viewport,sample.x,bins);
                    if(next!=key) flush();
                    key=next;
                    extrema.include(sample);
                }
            }
            flush();
            append(right);
            curve.push_back(std::move(run));
        }
    });
    return curve;
}

Sample atVelocity(const NativeRow& row,double x)
{
    const VelocityGrid grid(row.velocity);
    std::size_t lo=0, hi=grid.size()-1;
    while(lo+1<hi) {
        const auto mid=lo+(hi-lo)/2;
        if(grid.center(mid)<=x) lo=mid;
        else hi=mid;
    }
    const auto at=[&](std::size_t i){
        const auto channel=grid.channel(i);
        return Sample{grid.center(i),row.mjd,row.samples[channel],{row.observation,channel}};
    };
    const auto a=at(lo), b=at(hi);
    if(x==a.x) return a;
    if(x==b.x) return b;
    return intersect(a,b,&Sample::x,x);
}

Run clipRun(const NativeRow& row,const Run& run,Extent x)
{
    const auto first=std::upper_bound(run.begin(),run.end(),x.lower,[](double v,const Sample& s){return v<s.x;});
    const auto end=std::lower_bound(first,run.end(),x.upper,[](const Sample& s,double v){return s.x<v;});
    Run result;
    result.reserve(std::size_t(end-first)+2);
    result.push_back(run.front().x==x.lower ? run.front() : atVelocity(row,x.lower));
    result.insert(result.end(),first,end);
    result.push_back(run.back().x==x.upper ? run.back() : atVelocity(row,x.upper));
    return result;
}

bool surface(Geometry& out, const NativeRow& earlier, const NativeRow& later, const Curve& left, const Curve& right)
{
    if(!later.connectPrevious || !(earlier.mjd<out.mesh.bounds[1].upper && later.mjd>out.mesh.bounds[1].lower))
        return false;
    bool eligible=false;
    for(std::size_t i=0,j=0;i<left.size() && j<right.size();) {
        const auto& a=left[i]; const auto& b=right[j];
        const Extent overlap{std::max(a.front().x,b.front().x),std::min(a.back().x,b.back().x)};
        if(overlap.lower<overlap.upper) {
            eligible=true;
            const bool clipA=overlap.lower!=a.front().x || overlap.upper!=a.back().x;
            const bool clipB=overlap.lower!=b.front().x || overlap.upper!=b.back().x;
            const auto clippedA=clipA?clipRun(earlier,a,overlap):Run{};
            const auto clippedB=clipB?clipRun(later,b,overlap):Run{};
            out.strip(clipA?clippedA:a,clipB?clippedB:b);
        }
        if(a.back().x<=b.back().x) ++i; else ++j;
    }
    return eligible;
}

Mesh detailed(const Source& source,const Domain& domain,Mode mode,const Plan& plan,std::size_t bins,
              const std::atomic<bool>* cancel)
{
    Geometry out(domain,plan);
    out.mesh.detail=bins?Detail::Spectral:Detail::Native;
    Curve previous;
    const auto finishRow=[&](const NativeRow& row,const Curve& curve) {
        if(!domain[1].contains(row.mjd)) return;
        ++out.mesh.epochs;
        if(!curve.empty()) ++out.mesh.represented;
        out.curve(curve);
    };
    for(std::size_t i=0;i<source.size();++i) {
        if(stopped(cancel)) throw Limit{};
        auto current=readCurve(source[i],out,bins,cancel);
        const bool joins=i && mode==Mode::Surface && surface(out,source[i-1],source[i],previous,current);
        if(joins) ++out.mesh.pairs;
        if(i) finishRow(source[i-1],previous);
        previous=std::move(current);
    }
    if(!source.empty()) finishRow(source.back(),previous);
    return out.finish();
}

template<class Record>
bool coveragePair(const NativeRow& a,const NativeRow& b,Extent velocity,Record record,
                  const std::atomic<bool>* cancel)
{
    const RowSpan x(a,velocity), y(b,velocity);
    auto i=x.first,j=y.first;
    auto first=nextRun(x,a.samples,i,cancel),second=nextRun(y,b.samples,j,cancel);
    bool eligible=false;
    while(first.first<first.second && second.first<second.second) {
        const auto aEnd=x.grid.center(first.second-1), bEnd=y.grid.center(second.second-1);
        const double lower=std::max({x.grid.center(first.first),y.grid.center(second.first),velocity.lower});
        const double upper=std::min({aEnd,bEnd,velocity.upper});
        if(lower<upper) {record(lower,upper);eligible=true;}
        if(aEnd<=bEnd) first=nextRun(x,a.samples,i,cancel);
        else second=nextRun(y,b.samples,j,cancel);
    }
    return eligible;
}

Mesh overview(const Source& source,const Domain& domain,Mode mode,const Plan& plan,const std::atomic<bool>* cancel)
{
    Geometry out(domain,plan);
    out.mesh.detail=Detail::Coverage;
    const auto cols=std::min(plan.velocityBins,std::max<std::size_t>(1,plan.vertices/3));
    const auto rows=std::max<std::size_t>(1,std::min(plan.timeBins,plan.vertices/(3*cols)));
    struct Cell { Extrema amplitude; double supportX=0., supportY=0.; bool supported=false; };
    std::vector<Cell> cells(rows*cols);
    bool priorFinite=false;
    for(std::size_t i=0;i<source.size();++i) {
        if(stopped(cancel)) throw Limit{};
        const auto& row=source[i];
        const RowSpan span(row,domain[0]);
        ++out.mesh.rowsRead;
        out.mesh.samplesRead+=span.end-span.first;
        const bool inside=domain[1].contains(row.mjd);
        if(inside) ++out.mesh.epochs;
        const auto time=bin(domain[1],row.mjd,rows);
        bool hasSamples=false;
        bool allFinite=span.first<span.end;
        row.samples.visit([&](const auto& values){
            const auto at=[&](std::size_t j){return span.sample(row,values,j);};
            const auto record=[&](Sample point) {
                if(!inside) return;
                hasSamples=true;
                if(!out.automaticHeight && !domain[2].contains(point.z)) return;
                cells[time*cols+bin(domain[0],point.x,cols)].amplitude.include(point);
            };
            Sample previous{}, clipped{};
            bool havePrevious=false, haveClipped=false;
            const auto append=[&](Sample point){
                if(haveClipped && !out.automaticHeight) {
                    for(const auto bound:{domain[2].lower,domain[2].upper}) {
                        if(bound>std::min(clipped.z,point.z) && bound<std::max(clipped.z,point.z))
                            record(intersect(clipped,point,&Sample::z,bound));
                    }
                }
                record(point);
                clipped=point;
                haveClipped=true;
            };
            for(auto n=span.first;n<span.end;++n) {
                if((n&4095)==0 && stopped(cancel)) throw Limit{};
                const auto point=at(n);
                if(!std::isfinite(point.z)) {
                    allFinite=havePrevious=haveClipped=false;
                    continue;
                }
                if(!inside) continue;
                if(havePrevious && previous.x<domain[0].lower && point.x>domain[0].lower)
                    append(intersect(previous,point,&Sample::x,domain[0].lower));
                if(domain[0].contains(point.x)) append(point);
                if(havePrevious && previous.x<domain[0].upper && point.x>domain[0].upper)
                    append(intersect(previous,point,&Sample::x,domain[0].upper));
                previous=point;
                havePrevious=true;
            }
        });
        if(hasSamples) ++out.mesh.represented;
        const bool bothFinite=priorFinite && allFinite;
        priorFinite=allFinite;
        if(i && mode==Mode::Surface && row.connectPrevious) {
            const auto& prior=source[i-1];
            const double lower=std::max(domain[1].lower,prior.mjd);
            const double upper=std::min(domain[1].upper,row.mjd);
            if(lower>=upper) continue;
            const auto record=[&](double a,double b) {
                const auto first=bin(domain[0],a,cols), last=bin(domain[0],b,cols);
                const auto near=bin(domain[1],lower,rows), far=bin(domain[1],upper,rows);
                for(std::size_t m=near;m<=far;++m) {
                    for(std::size_t n=first;n<=last;++n) {
                        auto& cell=cells[m*cols+n];
                        if(cell.supported) continue;
                        cell.supportX=std::clamp(domain[0].physical((n+.5)/cols-.5),a,b);
                        cell.supportY=std::clamp(domain[1].physical((m+.5)/rows-.5),lower,upper);
                        cell.supported=true;
                    }
                }
            };
            if(bothFinite) {
                const auto& a=prior.velocity; const auto& b=row.velocity;
                const double left=std::max({std::min(a.front(),a.back()),std::min(b.front(),b.back()),domain[0].lower});
                const double right=std::min({std::max(a.front(),a.back()),std::max(b.front(),b.back()),domain[0].upper});
                if(left<right){record(left,right);++out.mesh.pairs;}
            } else {
                const RowSpan priorSpan(prior,domain[0]);
                out.mesh.samplesRead+=(span.end-span.first)+(priorSpan.end-priorSpan.first);
                if(coveragePair(prior,row,domain[0],record,cancel)) ++out.mesh.pairs;
            }
        }
    }
    for(const auto& cell:cells) {
        if(cell.amplitude.occupied) {
            out.mesh.points.push_back(out.add(cell.amplitude.low));
            const auto& a=cell.amplitude.low; const auto& b=cell.amplitude.high;
            if(a.x!=b.x || a.y!=b.y || a.z!=b.z)
                out.mesh.points.push_back(out.add(b));
        }
        if(cell.supported) out.mesh.support.push_back(out.add({cell.supportX,cell.supportY,
            domain[2].valid()?domain[2].lower:out.amplitude.valid()?out.amplitude.lower:0.,{}}));
    }
    return out.finish();
}
} // namespace

void Extent::include(double value)
{
    if(!std::isfinite(value)) return;
    lower=std::min(lower,value);
    upper=std::max(upper,value);
}
double Extent::normalized(double value) const
{
    return !valid() || lower==upper ? 0. : fraction(value,lower,upper)-.5;
}
double Extent::physical(double value) const
{
    if(!valid()) return 0.;
    const double f=value+.5;
    return (1.-f)*lower+f*upper;
}
std::size_t Mesh::bytes() const
{
    return vertices.capacity()*sizeof(Position)+native.capacity()*sizeof(NativePoint)+
        (points.capacity()+lines.capacity()+triangles.capacity()+support.capacity())*sizeof(std::uint32_t);
}

std::pair<std::size_t,std::size_t> rowWindow(const std::vector<double>& centers,Extent time,Mode mode)
{
    if(!time.valid() || centers.empty() || time.upper<centers.front() || time.lower>centers.back()) return {0,0};
    auto first=std::lower_bound(centers.begin(),centers.end(),time.lower)-centers.begin();
    auto last=std::upper_bound(centers.begin(),centers.end(),time.upper)-centers.begin();
    if(mode==Mode::Surface) {
        if(first && (std::size_t(first)==centers.size() || centers[first]>time.lower)) --first;
        if(std::size_t(last)<centers.size() && (!last || centers[last-1]<time.upper)) ++last;
    }
    return {std::size_t(first),std::size_t(last)};
}

Mesh build(const Source& source,const Domain& domain,Mode mode,Plan plan,const std::atomic<bool>* cancel)
{
    if(!domain[0].valid() || !domain[1].valid()) return {};
    plan.vertices=std::clamp<std::size_t>(plan.vertices,3,180000);
    plan.triangles=std::min<std::size_t>(plan.triangles,100000);
    plan.velocityBins=std::clamp<std::size_t>(plan.velocityBins,1,160);
    plan.timeBins=std::clamp<std::size_t>(plan.timeBins,1,280);
    const auto start=std::chrono::steady_clock::now();
    const auto timed=[&](Mesh result){
        result.geometryMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return result;
    };
    if(plan.quality!=Quality::Coverage) {
        if(!stopped(cancel)) {
            try {return timed(detailed(source,domain,mode,plan,0,cancel));}
            catch(const Limit&) {}
        }
        if(plan.quality==Quality::Automatic && !source.empty() && !stopped(cancel)) {
            const auto perEpoch=mode==Mode::Surface
                ? std::min(plan.vertices/6,plan.triangles/4)/source.size()
                : plan.vertices/(2*source.size());
            // The waterfall needs two run endpoints in addition to the
            // extrema selected from the bins. Runs with extra holes are
            // checked against the actual geometry budget during the build.
            const auto bins=std::min(plan.velocityBins,
                mode==Mode::Waterfall && perEpoch ? perEpoch-1 : perEpoch);
            if(bins) {
                try {return timed(detailed(source,domain,mode,plan,bins,cancel));}
                catch(const Limit&) {}
            }
        }
    }
    if(!stopped(cancel)) {
        try {return timed(overview(source,domain,mode,plan,cancel));}
        catch(const Limit&) {}
    }
    return {};
}

Mesh selectedCurve(const NativeRow& row,const Domain& domain,std::size_t vertices)
{
    if(!domain[0].valid() || !domain[1].contains(row.mjd) || !domain[2].valid()) return {};
    Plan budget;
    budget.vertices=std::clamp<std::size_t>(vertices,8,8192);
    Geometry out(domain,budget);
    try {
        const RowSpan span(row,domain[0]);
        const auto bins=span.end-span.first>budget.vertices/2 ? budget.vertices/8 : 0;
        out.curve(readCurve(row,out,bins,nullptr));
        return out.finish();
    } catch(const Limit&) {return {};}
}
} // namespace spectrum3d
