#include "plot.h"
#include "data/velocity_grid.h"

#include <QElapsedTimer>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <functional>
#include <limits>
#include <mutex>
#include <thread>

namespace rt4plot {
namespace {
constexpr std::size_t blockSize=512;
constexpr std::size_t summaryBudget=32*1024*1024;
constexpr std::size_t selectionBudget=32*1024*1024;
constexpr std::size_t viewportLimit=32;
constexpr std::size_t geometryLimit=4096;
constexpr double minusInf=-std::numeric_limits<double>::infinity();
constexpr unsigned maxWorkers=4;
using Interval=std::pair<std::size_t,std::size_t>;

double milliseconds(const QElapsedTimer& t){return t.nsecsElapsed()/1e6;}

Interval nativeOverlap(const Observation& o,Range v){
    VelocityGrid grid(o.velocityKmPerSecond);
    auto [l,h]=grid.overlap(v.lower,v.upper);
    if(l==h)return {};
    auto x=grid.channel(l),y=grid.channel(h-1);
    return {std::min(x,y),std::max(x,y)+1};
}

// Every summary describes exactly one complete native block, at its actual
// displayed divisor. No percentile approximation and no retained sample data.
struct Block {
    double maximum=minusInf;
    static constexpr unsigned invalid=std::numeric_limits<unsigned>::max();
    unsigned finite=invalid;
};
struct RowSummary {
    Id revision=0;
    double divisor=1;
    std::vector<Block> blocks;
};
struct RowSlice {
    const SampleRow* row;
    Block* blocks; // stable during this synchronous query; null = no cache
    std::size_t lo,hi;
    double divisor,rms;
};
template<class F> void scan(const RowSlice&r,std::size_t lo,std::size_t hi,F&&fn){
    const auto visit = [&](const auto& values, std::size_t first, std::size_t end) {
        // A division by 1 preserves signed zero and the exact native value.
        if (r.divisor == 1.)
            for (auto channel = first; channel < end; ++channel) fn(double(values[channel]));
        else
            for (auto channel = first; channel < end; ++channel) fn(double(values[channel]) / r.divisor);
    };
    if (r.row->isDerived()) {
        // The independent Float64 fill can vectorize before the branch-heavy
        // exact rank scan. A single native block is live per worker.
        std::array<double, blockSize> samples;
        for (auto first = lo; first < hi;) {
            const auto count = std::min(samples.size(), hi - first);
            r.row->copyTo(first, count, samples.data());
            visit(samples, 0, count);
            first += count;
        }
    } else {
        r.row->visit([&](const auto& values) { visit(values, lo, hi); });
    }
}

// A worker retains at most K largest values, plus a batch of at most K
// new candidates. Discarding values <= the local kth can never affect the
// numeric global kth. Equal zeros are treated specially at final selection.
struct TopBatch {
    std::size_t k;
    std::vector<double> values;
    double cut=minusInf;
    explicit TopBatch(std::size_t capacity):k(capacity){values.reserve(2*k);}
    void trim(){
        if(values.size()<=k)return;
        std::nth_element(values.begin(),values.begin()+k-1,values.end(),std::greater<double>{});
        cut=values[k-1];values.resize(k);
    }
    void add(double f){
        if(f<=cut)return;
        values.push_back(f);
        if(values.size()==2*k)trim();
    }
};

// One shared pool, not one pool per renderer/frame. The initiating GUI thread
// participates; at most three background workers. Jobs cannot outlive run().
// Preparation and all publication/cache bookkeeping occur on the caller.
class WorkerPool {
public:
    WorkerPool(){
        unsigned n=std::clamp(std::thread::hardware_concurrency(),1u,maxWorkers);
        threads_.reserve(n-1);
        for(unsigned i=1;i<n;++i){
            try{threads_.emplace_back([this,i]{work(i);});}
            catch(const std::system_error&){break;} // fewer workers is safe
        }
    }
    ~WorkerPool(){
        {std::lock_guard<std::mutex> lock(mutex_);stop_=true;}
        wake_.notify_all();
        for(auto& t:threads_)t.join();
    }
    unsigned size()const{return unsigned(threads_.size()+1);}
    void run(unsigned n,std::function<void(unsigned)> task){
        if(n==1){task(0);return;}
        std::lock_guard<std::mutex> serial(dispatch_);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            job_=std::move(task);active_=n;remaining_=n-1;error_=nullptr;++generation_;
        }
        wake_.notify_all();
        invoke(0);
        std::unique_lock<std::mutex> lock(mutex_);
        done_.wait(lock,[&]{return remaining_==0;});
        job_={};if(error_)std::rethrow_exception(error_);
    }
private:
    void invoke(unsigned id){
        try{job_(id);}
        catch(...){std::lock_guard<std::mutex> lock(mutex_);if(!error_)error_=std::current_exception();}
    }
    void work(unsigned id){
        std::size_t seen=0;
        std::unique_lock<std::mutex> lock(mutex_);
        for(;;){
            wake_.wait(lock,[&]{return stop_||seen!=generation_;});
            if(stop_)return;
            seen=generation_;if(id>=active_)continue;
            lock.unlock();invoke(id);lock.lock();
            if(!--remaining_)done_.notify_one();
        }
    }
    std::vector<std::thread> threads_;
    std::mutex dispatch_,mutex_;
    std::condition_variable wake_,done_;
    std::function<void(unsigned)> job_;
    std::exception_ptr error_;
    std::size_t generation_=0;
    unsigned active_=0,remaining_=0;
    bool stop_=false;
};
WorkerPool& pool(){static WorkerPool value;return value;}

// G.1's heap ordering for signed-zero ties (which compare numerically equal),
// and the low-memory fallback for unusually enormous rank buffers. The same
// native traversal order, capacity, strict comparison and heap operations
// preserve even the otherwise immaterial sign of an exactly-zero percentile.
ColorStats legacySelect(const std::vector<RowSlice>& rows,std::size_t k,StatisticsMetrics& metrics){
    ColorStats s;std::vector<double> heap;heap.reserve(k);
    long double rms=0;std::size_t nr=0;
    for(const auto&r:rows){
        auto before=s.finite;metrics.scannedCells+=r.hi-r.lo;
        scan(r,r.lo,r.hi,[&](double f){
            if(!std::isfinite(f))return;
            ++s.finite;
            if(heap.size()<k){heap.push_back(f);std::push_heap(heap.begin(),heap.end(),std::greater<double>{});}
            else if(f>heap.front()){std::pop_heap(heap.begin(),heap.end(),std::greater<double>{});heap.back()=f;std::push_heap(heap.begin(),heap.end(),std::greater<double>{});}
        });
        if(before!=s.finite){rms+=static_cast<long double>(r.rms)/std::abs(r.divisor);++nr;}
    }
    if(s.finite){
        while(heap.size()>s.finite/1000+1){std::pop_heap(heap.begin(),heap.end(),std::greater<double>{});heap.pop_back();}
        s.floor=static_cast<double>(2.L*rms/nr);s.percentile=heap.front();
    }
    metrics.scratchBytes=std::max(metrics.scratchBytes,rows.capacity()*sizeof(RowSlice)+heap.capacity()*sizeof(double)+blockSize*sizeof(double));
    return s;
}

struct Partition {
    TopBatch top;
    std::size_t hits=0,built=0,scanned=0;
    explicit Partition(std::size_t k):top(k){}
};
void scanSlice(const RowSlice&r,Partition& part,double threshold,std::size_t& finite){
    auto& top=part.top;
    // Deep zoom/small rows need neither block allocation nor block loop.
    if(!r.blocks){
        part.scanned+=r.hi-r.lo;
        scan(r,r.lo,r.hi,[&](double f){if(std::isfinite(f)){++finite;if(f>=threshold)top.add(f);}});
        return;
    }
    for(auto l=r.lo;l<r.hi;){
        auto h=std::min(r.hi,(l/blockSize+1)*blockSize);
        Block* b=l%blockSize==0&&h-l==blockSize?&r.blocks[l/blockSize]:nullptr;
        if(b&&b->finite!=Block::invalid){
            ++part.hits;finite+=b->finite;
            if(b->maximum>=threshold&&b->maximum>top.cut){
                part.scanned+=h-l;
                scan(r,l,h,[&](double f){if(std::isfinite(f)&&f>=threshold)top.add(f);});
            }
        }else{
            part.scanned+=h-l;
            Block summary;summary.finite=0;
            scan(r,l,h,[&](double f){
                if(std::isfinite(f)){
                    ++summary.finite;summary.maximum=std::max(summary.maximum,f);
                    if(f>=threshold)top.add(f);
                }
            });
            finite+=summary.finite;if(b){*b=summary;++part.built;}
        }
        l=h;
    }
}
std::optional<ColorStats> select(const std::vector<RowSlice>& rows,std::size_t k,unsigned workers,double threshold,StatisticsMetrics& metrics){
    std::vector<Partition> parts;parts.reserve(workers);
    for(unsigned i=0;i<workers;++i)parts.emplace_back(k);
    std::vector<std::size_t> counts(rows.size());
    auto task=[&](unsigned id){
        // Each row belongs to exactly one partition; no concurrent mutation
        // of summaries or counts. Stable contiguous order within partitions.
        auto& part=parts[id];
        for(auto i=rows.size()*id/workers;i<rows.size()*(id+1)/workers;++i)
            scanSlice(rows[i],part,threshold,counts[i]);
        part.top.trim();
    };
    if(workers==1)task(0);else pool().run(workers,task);

    ColorStats s;std::size_t nr=0,retained=0,storage=0;long double rms=0;
    for(std::size_t i=0;i<rows.size();++i){
        s.finite+=counts[i];
        // Exactly G.1's original epoch order and long-double expression.
        if(counts[i]){rms+=static_cast<long double>(rows[i].rms)/std::abs(rows[i].divisor);++nr;}
    }
    for(auto& part:parts){
        metrics.blockHits+=part.hits;metrics.blocksBuilt+=part.built;metrics.scannedCells+=part.scanned;
        retained+=part.top.values.size();storage+=part.top.values.capacity()*sizeof(double);
    }
    const auto scratch=rows.capacity()*sizeof(RowSlice)+counts.capacity()*sizeof(std::size_t)+storage+parts.capacity()*sizeof(Partition)+workers*blockSize*sizeof(double);
    metrics.scratchBytes=std::max(metrics.scratchBytes,scratch+retained*sizeof(double));
    if(!s.finite)return s;
    auto rank=s.finite/1000; // zero-based rank from the top (nearest-rank 99.9%)
    if(retained<=rank)return {}; // previous-viewport threshold too high
    // Every local K is >= the required global rank+1. Any omitted value
    // has at least K values >= it in its own partition. The union therefore
    // contains a valid global order statistic, including arbitrary ties.
    auto& values=parts.front().top.values;
    if(workers>1){
        values.reserve(retained);
        for(unsigned i=1;i<workers;++i)values.insert(values.end(),parts[i].top.values.begin(),parts[i].top.values.end());
    }
    std::nth_element(values.begin(),values.begin()+rank,values.end(),std::greater<double>{});
    s.percentile=values[rank];s.floor=static_cast<double>(2.L*rms/nr);return s;
}
} // namespace

struct StatisticsCache::Impl {
    struct ViewResult {Range t,v;Polarization pol;bool normalized;Id coverage;ColorStats stats;};
    Id owner=0,generation=0,display=0;
    std::vector<ViewResult> results;
    std::array<std::vector<RowSummary>,8> summaries;
    std::array<double,8> hints;
    std::size_t summaryBytes=0;
    Range geometryRange;
    bool geometryValid=false;
    std::unordered_map<std::size_t,Interval> geometry;
    Impl(){results.reserve(viewportLimit);hints.fill(minusInf);}
    std::size_t bytes()const{
        // Logical owned capacities plus a conservative allowance for the
        // bounded unordered_map nodes and its actual bucket array.
        return sizeof(Impl)+summaryBytes+results.capacity()*sizeof(ViewResult)
            +geometry.size()*(sizeof(std::pair<const std::size_t,Interval>)+3*sizeof(void*))
            +geometry.bucket_count()*sizeof(void*);
    }
    void release(){
        results.clear();
        for(auto& mode:summaries)std::vector<RowSummary>().swap(mode);
        summaryBytes=0;geometry.clear();geometryValid=false;hints.fill(minusInf);
        owner=generation=display=0;
    }
    void reset(const DatasetView& d,StatisticsMetrics&m){
        QElapsedTimer timer;timer.start();
        auto book=d.revisions();
        if(owner!=book->owner||generation!=book->generation){
            m.invalidated+=results.size();release();
            owner=book->owner;generation=book->generation;display=book->display;
        }else if(display!=book->display){
            // RMS and normalizers may have changed anywhere. Results are
            // conservative; complete-block summaries survive wherever the
            // row revision and exact divisor match at their next use.
            m.invalidated+=results.size();results.clear();display=book->display;
        }
        m.invalidationMs+=milliseconds(timer);
    }
    Block* rowBlocks(const DatasetView& d,unsigned mode,std::size_t epoch,Polarization p,const Observation&o,double divisor,
                    std::size_t lo,std::size_t hi,StatisticsMetrics&m){
        if(hi-lo<blockSize||(lo+blockSize-1)/blockSize>=hi/blockSize)return nullptr;
        auto& table=summaries[mode];
        if(table.empty()){
            if(d.size()>(summaryBudget-summaryBytes)/sizeof(RowSummary))return nullptr;
            table.resize(d.size());
            auto bytes=table.capacity()*sizeof(RowSummary);
            if(bytes>summaryBudget-summaryBytes){std::vector<RowSummary>().swap(table);return nullptr;}
            summaryBytes+=bytes;
        }
        auto& row=table[epoch];auto revision=d.revisions()->rows[epoch][p];
        if(row.blocks.empty()){
            auto n=o.flux[p].size()/blockSize;
            if(n>(summaryBudget-summaryBytes)/sizeof(Block))return nullptr;
            row.blocks.resize(n);
            auto bytes=row.blocks.capacity()*sizeof(Block);
            if(bytes>summaryBudget-summaryBytes){std::vector<Block>().swap(row.blocks);return nullptr;}
            summaryBytes+=bytes;
        }else if(row.revision!=revision||row.divisor!=divisor){
            QElapsedTimer timer;timer.start();
            m.blocksInvalidated+=std::count_if(row.blocks.begin(),row.blocks.end(),[](Block b){return b.finite!=Block::invalid;});
            std::fill(row.blocks.begin(),row.blocks.end(),Block{});
            m.invalidationMs+=milliseconds(timer);
        }
        row.revision=revision;row.divisor=divisor;return row.blocks.data();
    }
    ColorStats compute(const DatasetView& d,Range t,Range v,Polarization p,bool norm,StatisticsMetrics&m){
        const unsigned mode=unsigned(p)+4*unsigned(norm);
        if(!geometryValid||!(geometryRange==v)){geometry.clear();geometryRange=v;geometryValid=true;}
        if(!t.valid())return {};
        const auto& coverage=d.temporalCoverage();
        auto [a,b]=coverage.overlapping({t.lower,t.upper});
        const bool masked=coverage.hasMaskedCoverage();
        std::vector<RowSlice> rows;rows.reserve(b-a);
        std::size_t count=0,validCells=0;
        for(auto i=a;i<b;++i){
            if(masked){
                const auto cell=coverage.visibleCell(i);
                if(!(cell.lower<cell.upper))continue;
            }
            auto e=d.representatives()[i];const auto& o=d.record(e);
            auto id=d.axisId(e);auto it=geometry.find(id);Interval interval;
            if(it==geometry.end()){
                interval=nativeOverlap(o,v);
                if(geometry.size()<geometryLimit)geometry.emplace(id,interval);
            }else interval=it->second;
            auto [lo,hi]=interval;count+=hi-lo;
            double divisor=norm?o.normalization[p]:1.;
            if(lo==hi||!std::isfinite(divisor)||divisor==0)continue;
            auto* blocks=rowBlocks(d,mode,e,p,o,divisor,lo,hi,m);
            rows.push_back({&o.flux[p],blocks,lo,hi,divisor,o.rms[p]});validCells+=hi-lo;
        }
        m.scratchBytes=std::max(m.scratchBytes,rows.capacity()*sizeof(RowSlice));
        if(rows.empty())return {};
        auto k=count/1000+1;
        // Native row metadata is O(visible epochs), not O(samples).
        // Candidate buffers are limited to 32 MiB, barring a single G.1
        // heap fallback of exactly K doubles for extraordinarily huge inputs.
        unsigned workers=1;
        if(validCells>=500'000&&rows.size()>1){
            workers=std::min<unsigned>(pool().size(),unsigned(std::min<std::size_t>(rows.size(),validCells/500'000+1)));
            while(workers>1&&k>selectionBudget/(3*sizeof(double)*workers))--workers;
        }
        m.workers=workers;
        if(k>selectionBudget/(3*sizeof(double)))return legacySelect(rows,k,m);
        // Hint only prunes candidates, never finite counts/RMS. If fewer
        // than rank+1 candidates survive, retry with no hint. Complete-block
        // maxima prove that discarded blocks contain no eligible candidate.
        auto s=select(rows,k,workers,hints[mode],m);
        if(!s){++m.retries;s=select(rows,k,workers,minusInf,m);}
        if(!s)throw std::logic_error("Exact statistics selection invariant");
        if(s->finite&&s->percentile==0){++m.retries;*s=legacySelect(rows,k,m);}
        if(s->finite)hints[mode]=s->percentile-std::abs(s->percentile)*.2;
        else hints[mode]=minusInf;
        return *s;
    }
};

StatisticsCache::StatisticsCache():impl_(std::make_unique<Impl>()){}
StatisticsCache::~StatisticsCache()=default;
void StatisticsCache::collectObsolete(const DatasetView* d){
    if(d)d->checkThread();
    if(!d||impl_->owner!=d->revisions()->owner||impl_->generation!=d->generation())impl_->release();
    // Row revisions and scalar metadata are checked lazily on the next
    // exact request. No old-generation block allocation survives close.
}
ColorStats StatisticsCache::calculate(const DatasetView& d,Range t,Range v,Polarization p,bool norm,StatisticsMetrics&m){
    d.checkThread();
    auto& cache=*impl_;QElapsedTimer lookup;lookup.start();
    cache.reset(d,m);
    auto it=std::find_if(cache.results.begin(),cache.results.end(),[&](const Impl::ViewResult& e){return e.t==t&&e.v==v&&e.pol==p&&e.normalized==norm&&e.coverage==d.coverageRevision();});
    m.lookupMs+=milliseconds(lookup);
    if(it!=cache.results.end()){
        ++m.hits;auto result=*it;std::rotate(it,it+1,cache.results.end());m.cacheBytes=cache.bytes();return result.stats;
    }
    ++m.misses;
    auto result=cache.compute(d,t,v,p,norm,m);
    if(cache.results.size()==viewportLimit)cache.results.erase(cache.results.begin());
    cache.results.push_back({t,v,p,norm,d.coverageRevision(),result});
    m.cacheBytes=cache.bytes();return result;
}
ColorStats exactStatistics(const DatasetView& d,Range t,Range v,Polarization p,bool norm){
    // Stateless convenience for callers that do not own a view cache.
    StatisticsCache cache;StatisticsMetrics metrics;return cache.calculate(d,t,v,p,norm,metrics);
}
Range StatisticsCache::get(const Scene&s,FrameMetrics&m){
    if(!s.map||!s.source||!s.exactColor)return s.fixedColor.valid()&&(!s.logColor||s.fixedColor.lower>0)?s.fixedColor:(s.logColor?Range{.1,1}:Range{0,1});
    QElapsedTimer timer;timer.start();
    auto stats=calculate(*s.source,s.camera.x.range,s.camera.y.range,s.pol,s.normalized,m.statistics);
    m.statsMs+=milliseconds(timer);return stats.range(s.logColor);
}
void StatisticsMetrics::accumulate(const StatisticsMetrics& m){
    hits+=m.hits;misses+=m.misses;invalidated+=m.invalidated;blockHits+=m.blockHits;blocksBuilt+=m.blocksBuilt;
    blocksInvalidated+=m.blocksInvalidated;scannedCells+=m.scannedCells;retries+=m.retries;
    workers=std::max(workers,m.workers);cacheBytes=m.cacheBytes;
    scratchBytes=std::max(scratchBytes,m.scratchBytes);lookupMs+=m.lookupMs;invalidationMs+=m.invalidationMs;
}
} // namespace rt4plot
