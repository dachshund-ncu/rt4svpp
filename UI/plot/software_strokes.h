#ifndef RT4SV_PLOT_SOFTWARE_STROKES_H
#define RT4SV_PLOT_SOFTWARE_STROKES_H

#include "plot.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace rt4plot {

// Paint using one temporary band under the caller's scratch budget. Return
// false for a paint device that needs vector strokes or cannot fit one row.
bool paintNativeStrokeBand(QPainter&, const Scene&, const Viewport&, std::size_t scratch,
                           const Trace* begin, const Trace* end);

std::pair<std::size_t,std::size_t> visiblePolylinePoints(const Polyline&, const Camera&);

// Keep the first, last and extrema of each dense physical pixel column in
// source order. Both painter routes use the same display envelope and gaps.
template<typename PointSink, typename GapSink>
void visitConnectedPoints(const Polyline& line, const Camera& camera, const Viewport& viewport,
                          std::size_t first, std::size_t last, PointSink point, GapSink gap)
{
    const bool dense=last-first>std::size_t(std::max(1,viewport.physicalPlot.width()))*4;
    std::array<std::pair<std::size_t,QPointF>,4> envelope;
    int column=0;
    bool have=false;
    auto emitEnvelope=[&]{
        if(!have)return;
        std::sort(envelope.begin(),envelope.end(),[](auto a,auto b){return a.first<b.first;});
        std::size_t previous=std::numeric_limits<std::size_t>::max();
        for(const auto& item:envelope){
            if(item.first!=previous)point(item.second);
            previous=item.first;
        }
        have=false;
    };
    for(auto i=first;i<last;++i){
        const auto q=viewport.pixel(camera,line.point(i));
        if(!std::isfinite(q.x())||!std::isfinite(q.y())){
            emitEnvelope();
            gap();
            continue;
        }
        if(!dense){point(q);continue;}
        const int x=int(std::clamp(std::floor(q.x()*viewport.dpr),-1e8,1e8));
        if(!have||x!=column){
            emitEnvelope();
            column=x;
            for(auto& item:envelope)item={i,q};
            have=true;
        }else{
            envelope[3]={i,q};
            if(q.y()<envelope[1].second.y())envelope[1]={i,q};
            if(q.y()>envelope[2].second.y())envelope[2]={i,q};
        }
    }
    emitEnvelope();
}

// Paint consecutive supported solid lines in scene order, stopping when an
// error-bar or marker overlay needs to be painted.
std::size_t paintSolidPolylines(QPainter&, const Camera&, const Viewport&, std::size_t scratch,
                                const Polyline* begin, const Polyline* end);

} // namespace rt4plot

#endif
