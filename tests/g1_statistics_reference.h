#pragma once
// Frozen G.1 algorithm, for exact regression comparison only.
#include "UI/plot/plot.h"
#include "data/velocity_grid.h"
#include <algorithm>
#include <cmath>
namespace rt4plot::test {
inline std::pair<std::size_t,std::size_t> bins(const std::vector<double>& e,Range r) {
    if(e.size()<2 || r.upper<=e.front() || r.lower>=e.back())return {0,0};
    return {std::size_t(std::upper_bound(e.begin(),e.end(),r.lower)-e.begin()-1),
            std::size_t(std::lower_bound(e.begin(),e.end(),r.upper)-e.begin())};
}
inline ColorStats g1Statistics(const DatasetView&d,Range t,Range v,Polarization p,bool norm){
    ColorStats result;
    auto [a,b]=bins(d.timeEdges(),t);std::vector<std::pair<std::size_t,std::size_t>> ranges;
    std::unordered_map<std::size_t,std::pair<std::size_t,std::size_t>> cached;std::size_t count=0;
    for(auto i=a;i<b;++i){auto e=d.representatives()[i];VelocityGrid grid(d.record(e).velocityKmPerSecond);auto[id,newId]=cached.try_emplace(d.axisId(e));if(newId)id->second=grid.overlap(v.lower,v.upper);
        auto [l,h]=id->second;if(l==h)ranges.emplace_back(0,0);else{auto x=grid.channel(l),y=grid.channel(h-1);ranges.emplace_back(std::min(x,y),std::max(x,y)+1);count+=h-l;}}
    if(!count)return result;
    std::vector<double> heap;const auto capacity=count/1000+1;heap.reserve(capacity);std::greater<double> order;
    long double rms=0;std::size_t rmsCount=0;
    for(auto i=a;i<b;++i){auto [l,h]=ranges[i-a];if(l==h)continue;const auto&o=d.record(d.representatives()[i]);double divisor=norm?o.normalization[p]:1.;if(!std::isfinite(divisor)||divisor==0)continue;
        auto before=result.finite;
        o.flux[p].visit([&](const auto&row){for(auto c=l;c<h;++c){double f=norm?static_cast<double>(row[c])/divisor:row[c];if(!std::isfinite(f))continue;++result.finite;
            if(heap.size()<capacity){heap.push_back(f);std::push_heap(heap.begin(),heap.end(),order);}else if(f>heap.front()){std::pop_heap(heap.begin(),heap.end(),order);heap.back()=f;std::push_heap(heap.begin(),heap.end(),order);}}});
        if(before!=result.finite){rms+=static_cast<long double>(o.rms[p])/std::abs(divisor);++rmsCount;}
    }
    if(!result.finite)return result;
    while(heap.size()>result.finite/1000+1){std::pop_heap(heap.begin(),heap.end(),order);heap.pop_back();}
    result.floor=rmsCount?static_cast<double>(2.L*rms/rmsCount):0;result.percentile=heap.front();return result;
}
}
