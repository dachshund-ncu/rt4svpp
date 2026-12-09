#include "statistics_candidates.h"
#include "gpu_synthetic.h"
#include <QCoreApplication>
#include <iostream>
#include <iomanip>
#include <random>
#include <cstring>
#include <ctime>
#include <limits>
using namespace rt4plot;
using namespace rt4plot::test;
static void equal(ColorStats a,ColorStats b){
    if(a.finite!=b.finite||a.floor!=b.floor||a.percentile!=b.percentile)throw std::runtime_error("statistics mismatch");
}
static void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static void exactEqual(ColorStats a,ColorStats b){
    equal(a,b);
    require(std::signbit(a.percentile)==std::signbit(b.percentile),"Signed zero changed from G.1");
    require(a.range(false)==b.range(false)&&a.range(true)==b.range(true),"Color range changed");
}
// Independent brute-force oracle: build temporal and physical bin edges from
// records, test strictly positive interval overlap for every native sample,
// sort ALL displayed finite numbers. No shared interval or selection code.
static ColorStats sortedOracle(const spectral_container& data,Range t,Range v,Polarization p,bool norm){
    std::vector<const Observation*> reps;
    for(auto&o:data.observations())if(reps.empty()||o.mjd!=reps.back()->mjd)reps.push_back(&o);
    std::vector<double> values;long double rms=0;size_t nr=0;ColorStats s;
    for(size_t i=0;i<reps.size();++i){
        auto&o=*reps[i];double center=o.mjd;
        double l=i?reps[i-1]->mjd+(center-reps[i-1]->mjd)/2:
            center-(reps.size()==1?.5:(reps[1]->mjd-center)/2);
        double h=i+1<reps.size()?center+(reps[i+1]->mjd-center)/2:
            center+(reps.size()==1?.5:(center-reps[i-1]->mjd)/2);
        if(!(std::max(l,t.lower)<std::min(h,t.upper)))continue;
        double divisor=norm?o.normalization[p]:1.;if(!std::isfinite(divisor)||divisor==0)continue;
        auto n=o.channels.size();bool reverse=o.velocityKmPerSecond.front()>o.velocityKmPerSecond.back();
        auto x=[&](size_t c){return o.velocityKmPerSecond[reverse?n-1-c:c];};
        auto before=values.size();
        for(size_t c=0;c<n;++c){
            double a=c?x(c-1)+(x(c)-x(c-1))/2:x(0)-(x(1)-x(0))/2;
            double b=c+1<n?x(c)+(x(c+1)-x(c))/2:x(n-1)+(x(n-1)-x(n-2))/2;
            if(!(std::max(a,v.lower)<std::min(b,v.upper)))continue;
            double f=norm?o.flux[p][reverse?n-1-c:c]/divisor:o.flux[p][reverse?n-1-c:c];
            if(std::isfinite(f))values.push_back(f);
        }
        if(values.size()!=before){rms+=static_cast<long double>(o.rms[p])/std::abs(divisor);++nr;}
    }
    s.finite=values.size();if(s.finite){std::sort(values.begin(),values.end());s.percentile=values[values.size()-1-values.size()/1000];s.floor=static_cast<double>(2.L*rms/nr);}return s;
}
static spectral_container pathological(size_t epochs,size_t width,bool hetero,bool zeros=false){
    std::mt19937_64 rng(0x107);std::vector<Observation> rows;
    const double tiny=std::numeric_limits<double>::denorm_min(),huge=std::numeric_limits<double>::max(),nan=std::numeric_limits<double>::quiet_NaN();
    for(size_t i=0;i<epochs;++i){
        size_t n=hetero?width+i%7:width;Observation o;
        o.mjd=59000+double(i-((i%5)==1))/8.; // adjacent exact duplicates and gaps
        o.jd=o.mjd+2400000.5;
        std::vector<double> v(n),channels(n);for(size_t c=0;c<n;++c){v[c]=(hetero?double(i%9)*3:0)+double(c)/n+double(c)*double(c)/n/n;channels[c]=c+1;}
        if(hetero&&i%3==0)std::reverse(v.begin(),v.end());
        o.velocityKmPerSecond=SharedAxis(std::move(v));o.channels=SharedAxis(std::move(channels));
        for(unsigned p=0;p<4;++p){
            std::vector<double> values(n);
            for(size_t c=0;c<n;++c){
                double f=double(int(rng()%1201)-600)/13.;
                if(c%41==0)f=nan;
                if(c%61==0)f=-0.;
                if(c%67==0)f=0.;
                if(c%17==0)f=7;
                if(p<2&&c%499==0)f=(c%2?huge:-huge);
                if(p<2&&c%509==0)f=(c%2?tiny:-tiny);
                if(zeros)f=c%3==0?-1.:c%2?-0.:0.;
                values[c]=f;
            }
            if(!zeros){const double divisors[]={-2.,0.,nan,1.,-1.,tiny,huge,2.5};
                double a=divisors[(i+p)%8];values[0]=p>=2&&std::abs(a)>std::numeric_limits<float>::max()?2.:a;}
            if(!zeros&&i%11==3&&p==1)std::fill(values.begin(),values.end(),nan);
            if(p>=2){std::vector<float> native(values.begin(),values.end());o.flux[p]=SampleRow(std::move(native));}
            else o.flux[p]=SampleRow(std::move(values));
            o.rms[p]=(i%2?.000000000001:1.+i*.01+p*.13);
        }
        rows.push_back(std::move(o));
    }
    return spectral_container(std::move(rows));
}
static size_t verify(){
    size_t checks=0;Pool pool(12);std::mt19937_64 rng(20261209);
    auto check=[&](const spectral_container& data,const DatasetView& d,Range t,Range v,Polarization p,bool n,StatisticsCache& cache,Blocks& blocks,bool everyWorker){
        auto baseline=g1Statistics(d,t,v,p,n);auto oracle=sortedOracle(data,t,v,p,n);equal(baseline,oracle);
        auto input=prepare(d,t,v,p,n);
        for(size_t workers:{1,2,4,8,12}){
            if(!everyWorker&&workers!=1&&workers!=4)continue;
            equal(select<Heap>(input,pool,workers),oracle);equal(select<Batch>(input,pool,workers),oracle);checks+=2;
        }
        equal(select<All>(input,pool,1),oracle);equal(blocks.run(input,pool,4),oracle);checks+=2;
        StatisticsMetrics m;exactEqual(cache.calculate(d,t,v,p,n,m),baseline);++checks;
        StatisticsMetrics hit;exactEqual(cache.calculate(d,t,v,p,n,hit),baseline);
        require(hit.hits==1&&hit.scannedCells==0,"Identical viewport did not hit");++checks;
    };
    for(bool hetero:{false,true}){
        auto data=pathological(31,2051,hetero);data.setNormalizationCoeffs(1,1);DatasetView d;d.publish(data);StatisticsCache cache;
        for(unsigned p=0;p<4;++p)for(bool n:{false,true}){
            Blocks blocks(d.size());auto t=d.timeRange(),v=d.velocityRange();
            check(data,d,t,v,Polarization(p),n,cache,blocks,true);
            for(int i=0;i<24;++i){
                auto frac=[&]{return double(rng()%10000)/10000.;};
                Range tx{t.lower+t.span()*frac()*.65,t.upper-t.span()*frac()*.3};
                Range vy{v.lower+v.span()*frac()*.65,v.upper-v.span()*frac()*.3};
                if(i%6==0){auto& o=d.record(i%d.size());double x=o.velocityKmPerSecond[33];vy={x,x+1e-10};tx={o.mjd-1e-10,o.mjd+1e-10};}
                if(i==1)vy={v.upper+1,v.upper+2};
                if(i==2){tx=d.timeCell(0);vy={d.record(0).velocityKmPerSecond[0],d.record(0).velocityKmPerSecond[1]};if(vy.upper<vy.lower)std::swap(vy.lower,vy.upper);}
                check(data,d,tx,vy,Polarization(p),n,cache,blocks,false);
            }
        }
        // Normalization change must invalidate the result, not unrelated raw blocks.
        data.clearNormalization();d.displayChanged();
        StatisticsMetrics m;exactEqual(cache.calculate(d,d.timeRange(),d.velocityRange(),StokesI,true,m),g1Statistics(d,d.timeRange(),d.velocityRange(),StokesI,true));
        require(m.misses&&m.invalidated,"Normalization invalidation missing");
    }
    for(size_t w:{999,1000,1001,1999,2000,2001}){
        auto data=pathological(1,w,false,true);DatasetView d;d.publish(data);StatisticsCache cache;Blocks blocks(d.size());
        check(data,d,d.timeRange(),d.velocityRange(),StokesI,false,cache,blocks,true);
        // Exactly one signed zero, and viewport edges cutting through a cell.
        auto x=data.observation(0).velocityKmPerSecond[1];
        check(data,d,d.timeRange(),{x-1e-12,x+1e-12},StokesI,false,cache,blocks,false);
    }
    // An intentionally unusable previous viewport hint must trigger an
    // exact retry, not clamp the rank or value to that hint.
    {
        Observation o;o.mjd=60000;o.jd=2460000.5;std::vector<double> axis(4096),ch(4096),values(4096,1.);
        for(size_t i=0;i<axis.size();++i){axis[i]=double(i);ch[i]=i+1;if(i<2048)values[i]=100.;}
        o.velocityKmPerSecond=SharedAxis(axis);o.channels=SharedAxis(ch);
        for(auto& row:o.flux)row=SampleRow(values);
        spectral_container data({std::move(o)});DatasetView d;d.publish(data);StatisticsCache cache;Blocks blocks(d.size());
        check(data,d,d.timeRange(),d.velocityRange(),StokesI,false,cache,blocks,true);
        Range low{2050.25,4095.2};StatisticsMetrics m;
        exactEqual(cache.calculate(d,d.timeRange(),low,StokesI,false,m),g1Statistics(d,d.timeRange(),low,StokesI,false));
        require(m.retries==1&&m.blockHits>0,"Ineligible hint did not trigger exact retry");++checks;
        check(data,d,d.timeRange(),low,StokesI,false,cache,blocks,true);
    }
    // Real parallel execution and edit invalidation, without editing inputs.
    auto data=gpu_test::synthetic(501,4096,false,20261209);DatasetView d;d.publish(data);StatisticsCache cache;Blocks blocks(d.size());
    auto t=d.timeRange(),v=d.velocityRange();check(data,d,t,v,StokesI,false,cache,blocks,true);
    // Change one row using the authoritative edit API and publish its revision.
    data.rotate(1,173,true,true,true,true,true);d.rowsChanged(0,15);
    StatisticsMetrics edit;auto edited=cache.calculate(d,t,v,StokesI,false,edit);
    exactEqual(edited,g1Statistics(d,t,v,StokesI,false));equal(edited,sortedOracle(data,t,v,StokesI,false));
    require(edit.blocksInvalidated==8&&edit.blocksBuilt==8&&edit.blockHits>8&&edit.misses==1,"Affected row blocks not selectively refreshed");
    std::cout<<"edit: invalidated_blocks="<<edit.blocksInvalidated<<" rebuilt_blocks="<<edit.blocksBuilt<<" reused_blocks="<<edit.blockHits<<" lookup_ms="<<edit.lookupMs<<" invalidation_ms="<<edit.invalidationMs<<" scratch="<<edit.scratchBytes<<" cache="<<edit.cacheBytes<<'\n';
    // Raw block data remain valid after an RMS-only metadata change.
    data.setRmsWindows({100,200,1900,2000});d.displayChanged();StatisticsMetrics rms;
    exactEqual(cache.calculate(d,t,v,StokesI,false,rms),g1Statistics(d,t,v,StokesI,false));
    require(rms.blocksBuilt==0&&rms.blocksInvalidated==0&&rms.blockHits>0&&rms.invalidated,"RMS-only change rebuilt raw summaries");
    // Palette/log/crosshair changes reuse raw statistics and update range only.
    Scene scene;scene.source=&d;scene.camera={{t,false},{v,false}};
    FrameMetrics f;scene.palette=Palette::Hot;scene.logColor=true;
    require(cache.get(scene,f)==g1Statistics(d,t,v,StokesI,false).range(true)&&f.statistics.hits==1,"Style invalidated raw statistics");
    scene.interaction.selectNative(d,0,199,StokesI,false);FrameMetrics cross;
    require(cache.get(scene,cross)==g1Statistics(d,t,v,StokesI,false).range(true)&&cross.statistics.hits==1,"Crosshair invalidated raw statistics");
    // Bounded result LRU: more than 32 distinct requests evict the oldest.
    for(int i=0;i<40;++i){auto x=t;x.upper-=t.span()*(i+1)*.01;StatisticsMetrics m;exactEqual(cache.calculate(d,x,v,StokesI,false,m),g1Statistics(d,x,v,StokesI,false));}
    StatisticsMetrics evicted;exactEqual(cache.calculate(d,t,v,StokesI,false,evicted),g1Statistics(d,t,v,StokesI,false));require(evicted.misses==1&&evicted.blockHits>0,"Viewport LRU not bounded");
    // Owner/epoch replacement and empty dataset: no stale results or block pointers.
    d.clear();data=gpu_test::synthetic(21,2048,true,789);d.publish(data);StatisticsMetrics replaced;
    exactEqual(cache.calculate(d,d.timeRange(),d.velocityRange(),StokesI,false,replaced),g1Statistics(d,d.timeRange(),d.velocityRange(),StokesI,false));
    require(replaced.invalidated&&replaced.blockHits==0,"Replacement reused prior summaries");
    d.clear();StatisticsMetrics empty;exactEqual(cache.calculate(d,t,v,StokesI,false,empty),{});++checks;
    d.publish(data);StatisticsMetrics again;cache.calculate(d,d.timeRange(),d.velocityRange(),StokesI,false,again);
    d.clear();cache.collectObsolete(&d);StatisticsMetrics cleared;exactEqual(cache.calculate(d,t,v,StokesI,false,cleared),{});
    require(cleared.cacheBytes<again.cacheBytes&&cleared.invalidated==0,"Explicit close did not release summaries");++checks;
    return checks;
}
double quant(std::vector<double> v,double q){std::sort(v.begin(),v.end());return v[size_t(std::ceil(v.size()*q))-1];}
template<class F> void measure(const char*name,size_t workers,const std::vector<Camera>& cameras,const std::vector<ColorStats>& expected,F fn){
    auto wall=Clock::now();auto cpu=std::clock();std::vector<double> times;for(size_t i=0;i<cameras.size();++i){auto start=Clock::now();auto s=fn(cameras[i]);times.push_back(elapsed(start));equal(s,expected[i]);}
    std::cout<<name<<','<<workers<<','<<times.front()<<','<<quant(times,.5)<<','<<quant(times,.95)<<','<<quant(times,.99)<<','<<(100000.*(std::clock()-cpu)/CLOCKS_PER_SEC/elapsed(wall))<<std::endl;
}
// Optional large-memory stress, designed for the same 10k wideband capacity
// check as G.1. Eight mode summaries would exceed the fixed cache budget.
static void pressure(){
    auto data=gpu_test::synthetic(10000,16384,false,20261209);DatasetView d;d.publish(data);StatisticsCache cache;
    auto t=d.timeRange(),v=d.velocityRange();size_t peak=0,scanned=0;
    for(bool n:{false,true}){
        if(n){data.setNormalizationCoeffs(100,100);d.displayChanged();}
        for(unsigned p=0;p<4;++p){
            StatisticsMetrics m;auto start=Clock::now();auto result=cache.calculate(d,t,v,Polarization(p),n,m);auto ms=elapsed(start);
            exactEqual(result,g1Statistics(d,t,v,Polarization(p),n));peak=std::max(peak,m.cacheBytes);
            require(m.cacheBytes<33*1024*1024,"Summary cache exceeded fixed byte cap");
            std::cout<<"pressure n="<<n<<" pol="<<p<<" cells="<<result.finite<<" cache="<<m.cacheBytes<<" scratch="<<m.scratchBytes<<" cold_ms="<<ms<<std::endl;
            auto x=t;x.lower+=x.span()*.05;auto y=v;y.upper-=y.span()*.03;StatisticsMetrics overlap;
            exactEqual(cache.calculate(d,x,y,Polarization(p),n,overlap),g1Statistics(d,x,y,Polarization(p),n));
            require(overlap.cacheBytes<33*1024*1024,"Overlap cache exceeded bound");scanned+=overlap.scannedCells;
        }
    }
    require(peak>31*1024*1024,"Pressure fixture failed to reach cache limit");
    d.clear();cache.collectObsolete(&d);StatisticsMetrics m;exactEqual(cache.calculate(d,t,v,StokesI,false,m),{});
    require(m.cacheBytes<64*1024,"Explicit release retained dataset summaries");
    std::cout<<"pressure verified, peak="<<peak<<" overlap_scanned="<<scanned<<" after_clear="<<m.cacheBytes<<std::endl;
}
static void profileGeometryG1(const DatasetView&d,Range t,Range v){
    std::vector<double> times;times.reserve(100);volatile size_t guard=0;
    for(int r=0;r<100;++r){
        auto start=Clock::now();auto [a,b]=bins(d.timeEdges(),t);
        std::vector<std::pair<size_t,size_t>> ranges;
        std::unordered_map<size_t,std::pair<size_t,size_t>> cached;size_t count=0;
        // The untouched G.1 interval loop, measured by itself.
        for(auto i=a;i<b;++i){auto e=d.representatives()[i];VelocityGrid grid(d.record(e).velocityKmPerSecond);auto[id,newId]=cached.try_emplace(d.axisId(e));if(newId)id->second=grid.overlap(v.lower,v.upper);
            auto [l,h]=id->second;if(l==h)ranges.emplace_back(0,0);else{auto x=grid.channel(l),y=grid.channel(h-1);ranges.emplace_back(std::min(x,y),std::max(x,y)+1);count+=h-l;}}
        guard=count+ranges.size();times.push_back(elapsed(start));
    }
    std::cerr<<"G1 geometry p50_ms="<<quant(times,.5)<<" p95_ms="<<quant(times,.95)<<" p99_ms="<<quant(times,.99)<<" guard="<<guard<<std::endl;
}
static void profileOriginal(const Input& in){
    size_t k=in.count/1000+1,finite=0,replacements=0;std::vector<double> heap;
    auto t=Clock::now();heap.reserve(k);auto allocation=elapsed(t);
    std::vector<size_t> rowCounts(in.rows.size());
    t=Clock::now();
    for(size_t i=0;i<in.rows.size();++i){
        auto& r=in.rows[i];auto before=finite;
        visit(r,[&](double f){
            if(!std::isfinite(f))return;
            ++finite;
            if(heap.size()<k){heap.push_back(f);std::push_heap(heap.begin(),heap.end(),std::greater<double>());}
            else if(f>heap.front()){++replacements;std::pop_heap(heap.begin(),heap.end(),std::greater<double>());heap.back()=f;std::push_heap(heap.begin(),heap.end(),std::greater<double>());}
        });
        rowCounts[i]=finite-before;
    }
    auto scanHeap=elapsed(t);auto preTrim=heap.size();t=Clock::now();
    while(heap.size()>finite/1000+1){std::pop_heap(heap.begin(),heap.end(),std::greater<double>());heap.pop_back();}
    auto trim=elapsed(t);
    volatile long double guard=0;t=Clock::now();
    for(int repeat=0;repeat<100;++repeat){long double rms=0;size_t n=0;
        for(size_t i=0;i<in.rows.size();++i)if(rowCounts[i]){rms+=static_cast<long double>(in.rows[i].rms)/std::abs(in.rows[i].divisor);++n;}
        if(n)guard=2.L*rms/n;
    }
    auto rms=elapsed(t)/100;
    volatile double dispatchGuard=0;t=Clock::now();
    for(int repeat=0;repeat<100;++repeat)for(auto& row:in.rows)row.samples->visit([&](const auto& native){dispatchGuard=double(native[row.lo]);});
    auto dispatch=elapsed(t)/100;
    std::cerr<<"G1 stages: allocation_ms="<<allocation<<" scan_heap_ms="<<scanHeap<<" initial_k="<<k<<" heap_replacements="<<replacements
        <<" trim_ms="<<trim<<" discarded_at_trim="<<preTrim-heap.size()<<" rms_accumulate_ms="<<rms<<" row_dispatch_one_sample_ms="<<dispatch
        <<" candidate_heap_bytes="<<k*sizeof(double)<<" all_values_bytes="<<in.count*sizeof(double)<<" guard="<<guard<<','<<dispatchGuard<<std::endl;
}
int main(int argc,char**argv){
    QCoreApplication app(argc,argv);if(argc>1&&std::string(argv[1])=="--pressure"){pressure();return 0;}if(argc==1||std::string(argv[1])=="--verify"){auto checks=verify();std::cout<<"Exact candidate/oracle comparisons: "<<checks<<std::endl;return 0;}int n=argc>1?atoi(argv[1]):4000,w=argc>2?atoi(argv[2]):2048;bool hetero=argc>3&&atoi(argv[3]);auto data=gpu_test::synthetic(n,w,hetero,argc>4?strtoull(argv[4],nullptr,10):20261209);DatasetView d;d.publish(data);
    Camera full{{d.timeRange(),false},{d.velocityRange(),false}};
    std::vector<Camera> cameras{full};for(int i=0;i<20;++i){auto c=full;c.x.zoom(.95-i*.025,.5);c.y.zoom(.97-i*.025,.5);cameras.push_back(c);}
    for(int i=0;i<20;++i){auto c=full;c.x.zoom(.6,.5);c.y.zoom(.7,.5);c.x.pan(.22*std::sin(i*.17));c.y.pan(.18*std::cos(i*.19));cameras.push_back(c);}
    for(int i=0;i<6;++i){auto c=full;c.x.zoom(std::pow(.1,i+1),.51);c.y.zoom(std::pow(.1,i+1),.47);cameras.push_back(c);}
    std::vector<ColorStats> expected;std::vector<double> base;auto wall=Clock::now();auto cpu=std::clock();for(auto c:cameras){auto start=Clock::now();expected.push_back(g1Statistics(d,c.x.range,c.y.range,StokesI,false));base.push_back(elapsed(start));}
    std::cout<<"method,workers,cold_ms,p50_ms,p95_ms,p99_ms,cpu_percent_one_core\nG1,1,"<<base.front()<<','<<quant(base,.5)<<','<<quant(base,.95)<<','<<quant(base,.99)<<','<<(100000.*(std::clock()-cpu)/CLOCKS_PER_SEC/elapsed(wall))<<std::endl;
    // Profile each stage without per-sample timing calls.
    auto start=Clock::now();auto in=prepare(d,full.x.range,full.y.range,StokesI,false);auto geom=elapsed(start);size_t finite=0;double sum=0;
    start=Clock::now();for(auto&r:in.rows)visit(r,[&](double f){sum+=f;});auto traverse=elapsed(start);
    start=Clock::now();for(auto&r:in.rows)visit(r,[&](double f){finite+=std::isfinite(f);});auto filter=elapsed(start);
    start=Clock::now();for(auto r:in.rows){r.divisor=1.2345;visit(r,[&](double f){finite+=std::isfinite(f);});}auto normalized=elapsed(start);
    auto raw=prepare(d,full.x.range,full.y.range,Lhc,false);start=Clock::now();for(auto&r:raw.rows)visit(r,[&](double f){finite+=std::isfinite(f);});auto floatFilter=elapsed(start);
    std::cerr<<"profile: cells="<<in.count<<" geometry_ms="<<geom<<" native_sum_ms="<<traverse<<" finite_filter_ms="<<filter<<" normalized_filter_ms="<<normalized<<" float_filter_ms="<<floatFilter<<" guard="<<finite<<','<<sum<<std::endl;
    profileGeometryG1(d,full.x.range,full.y.range);
    profileOriginal(in);
    Pool pool(12);for(size_t workers:{1,2,4,8,12}){
        std::vector<double> dispatchTimes;dispatchTimes.reserve(1000);
        for(int i=0;i<1000;++i){auto start=Clock::now();pool.run(workers,[](size_t){});dispatchTimes.push_back(elapsed(start));}
        size_t k=in.count/1000+1;
        std::cerr<<"dispatch workers="<<workers<<" p50_ms="<<quant(dispatchTimes,.5)<<" p95_ms="<<quant(dispatchTimes,.95)<<" p99_ms="<<quant(dispatchTimes,.99)
            <<" heap_candidate_bound_bytes="<<2*k*workers*sizeof(double)<<" batch_candidate_bound_bytes="<<3*k*workers*sizeof(double)<<std::endl;
        auto input=[&](Camera c){return prepare(d,c.x.range,c.y.range,StokesI,false);};
        measure("heap",workers,cameras,expected,[&](Camera c){return select<Heap>(input(c),pool,workers);});
        measure("batch",workers,cameras,expected,[&](Camera c){return select<Batch>(input(c),pool,workers);});
        Blocks blocks(d.size());measure("blocks",workers,cameras,expected,[&](Camera c){return blocks.run(input(c),pool,workers);});std::cerr<<"block bytes "<<workers<<' '<<blocks.bytes()<<std::endl;
    }
    measure("nth",1,cameras,expected,[&](Camera c){return select<All>(prepare(d,c.x.range,c.y.range,StokesI,false),pool,1);});
    StatisticsCache selected;size_t persistent=0,scratch=0,hits=0,blockHits=0,scanned=0,retries=0,workers=0;
    measure("selected",4,cameras,expected,[&](Camera c){StatisticsMetrics m;auto result=selected.calculate(d,c.x.range,c.y.range,StokesI,false,m);
        persistent=std::max(persistent,m.cacheBytes);scratch=std::max(scratch,m.scratchBytes);hits+=m.hits;blockHits+=m.blockHits;scanned+=m.scannedCells;retries+=m.retries;workers=std::max(workers,m.workers);return result;});
    std::cerr<<"selected peak_cache_bytes="<<persistent<<" peak_scratch_bytes="<<scratch<<" workers="<<workers<<" hits="<<hits<<" block_hits="<<blockHits<<" scanned_cells="<<scanned<<" retries="<<retries<<std::endl;
}
