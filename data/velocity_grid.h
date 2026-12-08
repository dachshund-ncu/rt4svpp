#ifndef RT4SV_VELOCITY_GRID_H
#define RT4SV_VELOCITY_GRID_H

#include "spectral_storage.h"

// Non-owning geometry over a validated strictly monotone native axis.
// Physical rows are ascending, native channel order is never modified.
class VelocityGrid
{
public:
    explicit VelocityGrid(const SharedAxis& axis) : axis_(axis) {}
    std::size_t size() const { return axis_.size(); }
    bool ascending() const { return size() < 2 || axis_.front() < axis_.back(); }
    std::size_t channel(std::size_t row) const { return ascending() ? row : size()-1-row; }
    std::size_t row(std::size_t native) const { return channel(native); }
    double center(std::size_t rowIndex) const { return axis_[channel(rowIndex)]; }
    double edge(std::size_t i) const
    {
        if (size() == 1) return center(0) + (i ? .5 : -.5);
        if (!i) return center(0) - (center(1)-center(0))/2;
        if (i == size()) return center(i-1) + (center(i-1)-center(i-2))/2;
        return center(i-1) + (center(i)-center(i-1))/2;
    }
    // Internal midpoint ties go to the higher physical velocity; both outer
    // edges are included. Uncovered velocities never clamp to an edge.
    int nearest(double velocity) const
    {
        if (!size() || !(velocity >= edge(0) && velocity <= edge(size()))) return -1;
        std::size_t lo=0, hi=size();
        while (lo+1<hi) {
            const auto mid=lo+(hi-lo)/2;
            if (velocity < edge(mid)) hi=mid; else lo=mid;
        }
        return static_cast<int>(channel(lo));
    }
    // Ascending physical rows whose bins overlap the open viewport interval.
    std::pair<std::size_t,std::size_t> overlap(double low, double high) const
    {
        if (!size() || !(high>low) || high<=edge(0) || low>=edge(size())) return {0,0};
        const auto first=edgeBound(low,true);
        return {first ? first-1 : 0, edgeBound(high,false)};
    }
    // Inclusive native center interval. Returns 1-based inclusive local
    // indices, or {0,0} if no sample falls inside. No tolerance or clamping.
    std::pair<int,int> centers(double low, double high) const
    {
        if (!(low<=high)) return {0,0};
        auto bound=[&](double v,bool upper) {
            std::size_t l=0,h=size();
            while(l<h) {
                auto m=l+(h-l)/2;
                if (center(m)<v || (upper && center(m)==v)) l=m+1; else h=m;
            }
            return l;
        };
        auto a=bound(low,false), b=bound(high,true);
        if(a==b) return {0,0};
        auto ca=channel(a), cb=channel(b-1);
        return {static_cast<int>(std::min(ca,cb)+1),static_cast<int>(std::max(ca,cb)+1)};
    }
private:
    std::size_t edgeBound(double v,bool upper) const
    {
        std::size_t l=0,h=size()+1;
        while(l<h) {
            auto m=l+(h-l)/2;
            if(edge(m)<v || (upper && edge(m)==v)) l=m+1; else h=m;
        }
        return std::min(l,size());
    }
    const SharedAxis& axis_;
};
#endif
