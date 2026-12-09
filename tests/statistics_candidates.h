#pragma once
// Experimental exact selectors used only by the developer study.
#include "g1_statistics_reference.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <functional>
#include <numeric>
namespace rt4plot::test {
using Clock=std::chrono::steady_clock;
inline double elapsed(Clock::time_point start){return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
struct Row {const SampleRow* samples; size_t lo,hi; double divisor,rms;size_t epoch;};
struct Input {std::vector<Row> rows;size_t count=0;};
inline Input prepare(const DatasetView& d,Range t,Range v,Polarization p,bool norm){
    Input out;
    auto [a,b]=bins(d.timeEdges(),t);
    std::unordered_map<size_t,std::pair<size_t,size_t>> intervals;
    for(size_t i=a;i<b;++i){
        size_t e=d.representatives()[i];const auto&o=d.record(e);
        auto [it,fresh]=intervals.try_emplace(d.axisId(e));
        if(fresh){VelocityGrid g(o.velocityKmPerSecond);auto [l,h]=g.overlap(v.lower,v.upper);if(l!=h){auto x=g.channel(l),y=g.channel(h-1);it->second={std::min(x,y),std::max(x,y)+1};}}
        auto [l,h]=it->second;out.count+=h-l;
        double divisor=norm?o.normalization[p]:1.;
        if(l<h&&std::isfinite(divisor)&&divisor!=0)out.rows.push_back({&o.flux[p],l,h,divisor,o.rms[p],e});
    }
    return out;
}
template<class F> inline void visit(const Row&r,F&&fn){
    r.samples->visit([&](const auto&v){
        if(r.divisor==1.){for(size_t c=r.lo;c<r.hi;++c)fn(double(v[c]));}
        else {for(size_t c=r.lo;c<r.hi;++c)fn(double(v[c])/r.divisor);}
    });
}
struct Heap {
    size_t k;std::vector<double> values;
    explicit Heap(size_t n):k(n){values.reserve(k);}
    void add(double f){
        if(values.size()<k){values.push_back(f);if(values.size()==k)std::make_heap(values.begin(),values.end(),std::greater<double>());return;}
        if(f<=values[0])return;
        size_t i=0;
        while(2*i+1<k){size_t j=2*i+1;if(j+1<k&&values[j+1]<values[j])++j;if(!(values[j]<f))break;values[i]=values[j];i=j;}
        values[i]=f;
    }
};
struct Batch {
    size_t k;std::vector<double> values;double cut=-std::numeric_limits<double>::infinity();
    explicit Batch(size_t n):k(n){values.reserve(2*k);}
    void trim(){if(values.size()>k){std::nth_element(values.begin(),values.begin()+k-1,values.end(),std::greater<double>());cut=values[k-1];values.resize(k);}}
    void add(double f){if(f<=cut)return;values.push_back(f);if(values.size()==2*k)trim();}
};
struct All {
    std::vector<double> values;
    explicit All(size_t n){values.reserve(n);}
    void add(double f){values.push_back(f);}
};
class Pool {
    std::vector<std::thread> threads;std::mutex mutex;std::condition_variable ready,done;
    size_t generation=0,remaining=0,active=0;bool stop=false;std::function<void(size_t)> job;std::exception_ptr error;
public:
    explicit Pool(size_t n){threads.reserve(n-1);for(size_t id=1;id<n;++id)threads.emplace_back([this,id]{size_t seen=0;std::unique_lock<std::mutex> lock(mutex);for(;;){ready.wait(lock,[&]{return stop||generation!=seen;});if(stop)return;seen=generation;if(id>=active)continue;lock.unlock();try{job(id);}catch(...){lock.lock();if(!error)error=std::current_exception();lock.unlock();}lock.lock();if(!--remaining)done.notify_one();}});}
    ~Pool(){{std::lock_guard<std::mutex> l(mutex);stop=true;}ready.notify_all();for(auto&t:threads)t.join();}
    void run(size_t n,std::function<void(size_t)> fn){
        if(n==1){fn(0);return;}
        {std::lock_guard<std::mutex> l(mutex);job=std::move(fn);active=n;remaining=n-1;error=nullptr;++generation;}ready.notify_all();
        try{job(0);}catch(...){std::lock_guard<std::mutex> l(mutex);if(!error)error=std::current_exception();}
        std::unique_lock<std::mutex> l(mutex);done.wait(l,[&]{return !remaining;});job={};if(error)std::rethrow_exception(error);
    }
};
inline ColorStats finish(const Input& in,const std::vector<size_t>& counts,std::vector<double>& values){
    ColorStats s;long double rms=0;size_t nr=0;
    for(size_t i=0;i<in.rows.size();++i){s.finite+=counts[i];if(counts[i]){rms+=static_cast<long double>(in.rows[i].rms)/std::abs(in.rows[i].divisor);++nr;}}
    if(s.finite){size_t k=s.finite/1000;std::nth_element(values.begin(),values.begin()+k,values.end(),std::greater<double>());s.percentile=values[k];s.floor=static_cast<double>(2.L*rms/nr);}return s;
}
template<class Collector> ColorStats select(const Input& in,Pool&pool,size_t workers){
    size_t k=in.count/1000+1;std::vector<Collector> parts;parts.reserve(workers);
    for(size_t i=0;i<workers;++i)parts.emplace_back(std::is_same_v<Collector,All>?in.count:k);
    std::vector<size_t> counts(in.rows.size());
    pool.run(workers,[&](size_t id){auto& part=parts[id];for(size_t i=in.rows.size()*id/workers;i<in.rows.size()*(id+1)/workers;++i){size_t count=0;visit(in.rows[i],[&](double f){if(std::isfinite(f)){++count;part.add(f);}});counts[i]=count;}
        if constexpr(std::is_same_v<Collector,Batch>)part.trim();});
    auto& values=parts[0].values;
    if(workers>1){size_t total=0;for(auto& part:parts)total+=part.values.size();values.reserve(total);}
    for(size_t i=1;i<workers;++i)values.insert(values.end(),parts[i].values.begin(),parts[i].values.end());
    return finish(in,counts,values);
}
// Exact max/finite-count summaries, complete 512-channel blocks, with
// provisional threshold from the last viewport. If too few survivors,
// repeat without hint. Cache is experiment-local, single dataset/pol/divisor.
struct Block {double max=-std::numeric_limits<double>::infinity();size_t finite=0;bool valid=false;};
class Blocks {
    static constexpr size_t W=512;
    std::vector<std::vector<Block>> rows;
    double hint=-std::numeric_limits<double>::infinity();
public:
    explicit Blocks(size_t n):rows(n){}
    size_t bytes()const{size_t n=rows.capacity()*sizeof(rows[0]);for(auto&r:rows)n+=r.capacity()*sizeof(Block);return n;}
    ColorStats run(const Input& in,Pool&pool,size_t workers){
        size_t k=in.count/1000+1;
        for(auto&r:in.rows)if(rows[r.epoch].empty())rows[r.epoch].resize(r.samples->size()/W);
        auto pass=[&](double threshold){
            std::vector<Batch> parts;for(size_t i=0;i<workers;++i)parts.emplace_back(k);
            std::vector<size_t> counts(in.rows.size());
            pool.run(workers,[&](size_t id){auto& part=parts[id];for(size_t i=in.rows.size()*id/workers;i<in.rows.size()*(id+1)/workers;++i){
                auto&r=in.rows[i];auto& summaries=rows[r.epoch];size_t count=0;
                for(size_t l=r.lo;l<r.hi;){size_t h=std::min(r.hi,(l/W+1)*W);Row slice=r;slice.lo=l;slice.hi=h;
                    Block* b=l%W==0&&h-l==W?&summaries[l/W]:nullptr;
                    if(b&&b->valid&&(b->max<threshold||b->max<=part.cut)){count+=b->finite;}
                    else if(b&&b->valid){count+=b->finite;visit(slice,[&](double f){if(std::isfinite(f)&&f>=threshold)part.add(f);});}
                    else {Block local;visit(slice,[&](double f){if(std::isfinite(f)){++local.finite;local.max=std::max(local.max,f);if(f>=threshold)part.add(f);}});count+=local.finite;if(b){local.valid=true;*b=local;}}
                    l=h;
                }counts[i]=count;
            }part.trim();});
            auto& v=parts[0].values;
            if(workers>1){size_t total=0;for(auto& part:parts)total+=part.values.size();v.reserve(total);}
            for(size_t i=1;i<workers;++i)v.insert(v.end(),parts[i].values.begin(),parts[i].values.end());
            size_t finite=std::accumulate(counts.begin(),counts.end(),size_t(0));if(finite&&v.size()<=finite/1000)return std::optional<ColorStats>{};return std::optional<ColorStats>{finish(in,counts,v)};
        };
        auto result=pass(hint);if(!result)result=pass(-std::numeric_limits<double>::infinity());hint=result->percentile-std::abs(result->percentile)*.2;return *result;
    }
};
}
