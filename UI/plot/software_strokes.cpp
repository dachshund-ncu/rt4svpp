#include "software_strokes.h"
#include "data/velocity_grid.h"

#include <QPaintEngine>
#include <QSemaphore>
#include <QThreadPool>
#include <QThread>
#include <QScopeGuard>
#include <algorithm>
#include <array>
#include <cmath>

namespace rt4plot {
namespace {

constexpr int dashResolution = 128;

unsigned byteMultiply(unsigned value, unsigned alpha)
{
    const unsigned rb = (value & 0x00ff00ffu) * alpha + 0x00800080u;
    const unsigned ag = ((value >> 8) & 0x00ff00ffu) * alpha + 0x00800080u;
    return (((rb + ((rb >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu) |
           ((ag + ((ag >> 8) & 0x00ff00ffu)) & 0xff00ff00u);
}

struct Ink {
    std::array<QRgb, 256> premultiplied;

    explicit Ink(const QColor& color)
    {
        const auto rgba = color.rgba();
        for (unsigned coverage = 0; coverage < premultiplied.size(); ++coverage)
            premultiplied[coverage] = qPremultiply((rgba & 0x00ffffffu) |
                (((qAlpha(rgba) * coverage + 127) / 255) << 24));
    }

    void blend(QRgb& pixel, unsigned coverage) const
    {
        const auto source = premultiplied[coverage];
        if (qAlpha(source) == 255 || !pixel) pixel = source;
        else pixel = source + byteMultiply(pixel, 255 - qAlpha(source));
    }
};

template<int period>
struct DashMask {
    std::array<unsigned char, 3 * period * dashResolution + 1> alpha;

    explicit DashMask(double dpr)
    {
        constexpr int cycle=period*dashResolution;
        for (int i=0;i<cycle;++i) {
            const double p = double(i) / dashResolution;
            auto distanceToInterval = [p](double begin, double end) {
                return std::min(p - begin, end - p);
            };
            // Include the translated first mark to antialias the period seam.
            double distance = std::max(distanceToInterval(0, 4), distanceToInterval(period, period + 4));
            if constexpr (period == 9) distance = std::max(distance, distanceToInterval(6, 7));
            alpha[i] = static_cast<unsigned char>(std::clamp(.5 + distance * dpr, 0., 1.) * 255. + .5);
        }
        std::copy_n(alpha.begin(),cycle,alpha.begin()+cycle);
        std::copy_n(alpha.begin(),cycle,alpha.begin()+2*cycle);
        alpha.back()=alpha.front();
    }

    unsigned coverage(double phase) const
    {
        // The major-axis phase is within one period. The perpendicular
        // coordinate can move it by less than a period at supported widths.
        return alpha[int((phase + period) * dashResolution + .5)];
    }
};

struct Raster {
    QRgb* pixels;
    int width, height, stride;
};

struct RasterSegment {
    QPointF a, b;
    double length, phase; // projected physical length and logical dash phase
};

double wrap(double phase, int period)
{
    const double result = phase - period * std::floor(phase / period);
    return result < period ? std::max(0., result) : 0.;
}

int boundedCeil(double edge, int limit)
{
    const double position = std::clamp(edge, 0., double(limit));
    const int whole = int(position);
    return whole + (position > whole);
}

int boundedEnd(double edge, int limit)
{
    return int(std::clamp(edge + 1., 0., double(limit)));
}

template<bool vertical, int period>
void scan(const Raster& tile, const RasterSegment& segment, double radius, double dpr,
          const Ink& ink, const DashMask<period>* dash)
{
    auto major = [](QPointF p) { return vertical ? p.y() : p.x(); };
    auto minor = [](QPointF p) { return vertical ? p.x() : p.y(); };
    const bool reverse = major(segment.a) > major(segment.b);
    const auto a = reverse ? segment.b : segment.a;
    const auto b = reverse ? segment.a : segment.b;
    const double x0 = major(a), x1 = major(b), y0 = minor(a), y1 = minor(b);
    const int sizeMajor = vertical ? tile.height : tile.width;
    const int sizeMinor = vertical ? tile.width : tile.height;
    const double extent = radius + .5;
    if (x1 + extent < .5 || x0 - extent >= sizeMajor ||
        std::min(y0, y1) >= sizeMinor + extent || std::max(y0, y1) < -extent) return;
    const int start = boundedCeil(x0 - extent - .5, sizeMajor);
    const int stop = boundedEnd(x1 + extent - .5, sizeMajor);
    if (start >= stop) return;

    const double dx = x1 - x0, dy = y1 - y0;
    const double directionMajor = segment.length > 0 ? dx / segment.length : 1.;
    const double directionMinor = segment.length > 0 ? dy / segment.length : 0.;
    const double slope = directionMinor / directionMajor;
    const double reach = extent / directionMajor;
    const double advance = 1. / directionMajor;
    const double screenSign = reverse ? -1. : 1.;
    const double phaseStep = screenSign * advance / dpr;
    const double phaseMinor = screenSign * directionMinor / dpr;
    double along = (start + .5 - x0) * advance;
    double center = y0 + (start + .5 - x0) * slope;
    double phase = 0.;
    if constexpr (period != 0)
        phase = wrap(segment.phase + ((reverse ? segment.length : 0.) + screenSign * along) / dpr, period);

    for (int x = start; x < stop; ++x, along += advance, center += slope) {
        const int first = boundedCeil(center - reach - .5, sizeMinor);
        const int last = boundedEnd(center + reach - .5, sizeMinor);
        if (first < last) {
            QRgb* pixel = vertical ? tile.pixels + x * tile.stride + first :
                                    tile.pixels + first * tile.stride + x;
            const int stride = vertical ? 1 : tile.stride;
            // Most pixels are between the caps. Avoid a square root and
            // longitudinal tests for that interior span.
            const bool inside = along >= reach && along <= segment.length - reach;
            double offset = first + .5 - center;
            double perpendicular = offset * directionMajor;
            double dashPosition = phase + offset * phaseMinor;
            for (int y = first; y < last; ++y, offset += 1., perpendicular += directionMajor, dashPosition += phaseMinor) {
                double distance = std::abs(perpendicular);
                if (!inside) {
                    const double position = along + offset * directionMinor;
                    const double outside = std::max({-position, position - segment.length, 0.});
                    if (outside > 0.) distance = std::sqrt(distance * distance + outside * outside);
                }
                const double coverage = extent - distance;
                if (coverage <= 0.) continue;
                unsigned alpha = unsigned(std::min(1., coverage) * 255. + .5);
                if constexpr (period != 0)
                    alpha = (alpha * dash->coverage(dashPosition) + 127) / 255;
                if (alpha) ink.blend(pixel[(y - first) * stride], alpha);
            }
        }
        if constexpr (period != 0) {
            phase += phaseStep;
            if (phase < 0.) phase += period;
            else if (phase >= period) phase -= period;
        }
    }
}

using Channels = std::pair<std::size_t, std::size_t>;

struct Projection {
    const Camera& camera;
    double width, height, bottom, xStep, yStep;

    Projection(const Camera& axes, const Viewport& viewport)
        : camera(axes), width(viewport.physicalPlot.width()), height(viewport.physicalPlot.height()),
          bottom(height - (viewport.logicalWidgetRect ? height / viewport.logicalPlot().height() : 0.)),
          xStep(width / camera.x.range.span()), yStep(height / camera.y.range.span()) {}

    QPointF point(double velocity, double value) const
    {
        const double x = camera.x.logarithmic ? camera.x.fraction(velocity)*width : (velocity-camera.x.range.lower)*xStep;
        return {x, screenY(value)};
    }

    double screenY(double value) const
    {
        return camera.y.logarithmic ? bottom-camera.y.fraction(value)*height : bottom-(value-camera.y.range.lower)*yStep;
    }

    Channels channels(const Observation& observation, double left, double right) const
    {
        VelocityGrid grid(observation.velocityKmPerSecond);
        const auto bounds = grid.overlap(camera.x.coord(left/width),camera.x.coord(right/width));
        if (bounds.first == bounds.second) return {};
        const auto a=grid.channel(bounds.first), b=grid.channel(bounds.second-1);
        auto first=std::min(a,b);
        if(first)--first;
        return {first,std::min(observation.channels.size(),std::max(a,b)+2)};
    }
};

struct TracePlan {
    const Observation& observation;
    const Trace& trace;
    double divisor, radius;
    Channels visible;
    std::size_t phaseOffset;
};

double segmentLength(QPointF delta)
{
    const double squared = delta.x()*delta.x()+delta.y()*delta.y();
    return std::isfinite(squared) ? std::sqrt(squared) : std::hypot(delta.x(),delta.y());
}

bool finite(QPointF point)
{
    return std::isfinite(point.x()) && std::isfinite(point.y());
}

void preparePhase(const Projection& projection, const TracePlan& plan, double dpr, double* offsets)
{
    double phase=0.;
    const int period=plan.trace.style==Qt::DashLine?6:9;
    QPointF previous;
    bool valid=false;
    const auto [first,last]=plan.visible;
    plan.observation.flux[plan.trace.pol].visit([&](const auto& values){
        for(auto channel=first;channel<last;++channel){
            const auto point=projection.point(plan.observation.velocityKmPerSecond[channel],
                                              double(values[channel])/plan.divisor);
            if(valid&&finite(point)){
                const auto length=segmentLength(point-previous);
                phase=std::isfinite(length)?wrap(phase+length/dpr,period):0.;
            }else phase=0.;
            offsets[channel-first]=phase;
            valid=finite(point);
            previous=point;
        }
    });
}

template<int period>
void traceBand(const Projection& projection, const TracePlan& plan, Raster tile, QPoint origin,
               double dpr, Channels channels, const DashMask<period>* dash, const double* offsets)
{
    const auto [first,last]=channels;
    const Ink ink(plan.trace.color);
    double phase=0.;
    if constexpr(period!=0) if(offsets)phase=offsets[first-plan.visible.first];
    QPointF previous;
    bool valid=false;
    plan.observation.flux[plan.trace.pol].visit([&](const auto& values){
        for(auto channel=first;channel<last;++channel){
            const auto point=projection.point(plan.observation.velocityKmPerSecond[channel],
                                              double(values[channel])/plan.divisor);
            if(!finite(point)){
                valid=false;
                phase=0.;
                continue;
            }
            if(valid){
                const auto delta=point-previous;
                const double length=segmentLength(delta);
                if(std::isfinite(length)){
                    const RasterSegment segment{previous-origin,point-origin,length,phase};
                    if(std::abs(delta.x())>=std::abs(delta.y()))
                        scan<false,period>(tile,segment,plan.radius,dpr,ink,dash);
                    else
                        scan<true,period>(tile,segment,plan.radius,dpr,ink,dash);
                    if constexpr(period!=0){
                        phase=offsets?offsets[channel-plan.visible.first]:phase+length/dpr;
                        if(phase>=period)phase=wrap(phase,period);
                    }
                }else phase=0.;
            }
            previous=point;
            valid=true;
        }
    });
}

QThreadPool& rasterWorkers()
{
    static QThreadPool pool;
    static const bool configured=[] {pool.setMaxThreadCount(3);return true;}();
    Q_UNUSED(configured);
    return pool;
}

bool supportsStrokeRaster(const QPainter& painter, const Camera& camera, const Viewport& viewport)
{
    const auto* engine=painter.paintEngine();
    return engine&&!viewport.physicalPlot.isEmpty()&&viewport.dpr>=.5&&std::isfinite(viewport.dpr)&&
        camera.x.valid()&&camera.y.valid()&&
        (engine->type()==QPaintEngine::Raster||engine->type()==QPaintEngine::OpenGL2);
}

int rasterStripes(std::size_t segments, const Viewport& viewport)
{
    const int maximum=std::clamp(QThread::idealThreadCount(),1,4);
    const auto work=std::min<std::size_t>(segments,100000)*std::min(viewport.dpr,4.);
    return std::min(std::clamp(int(work/700),1,maximum),std::max(1,viewport.physicalPlot.width()/64));
}

template<typename PaintStripe>
bool paintBands(QPainter& painter, const Viewport& viewport, std::size_t scratch,
                int firstRow, int lastRow, int stripes, PaintStripe paintStripe)
{
    if(firstRow>=lastRow)return true;
    const auto size=viewport.physicalPlot.size();
    const auto rowBytes=std::size_t(size.width())*sizeof(QRgb);
    const auto height=std::min(std::size_t(lastRow-firstRow),scratch/rowBytes);
    QImage band(size.width(),int(height),QImage::Format_ARGB32_Premultiplied);
    if(band.isNull())return false;
    const auto origin=viewport.physicalPlot.topLeft();
    const auto dpr=viewport.dpr;
    for(int top=firstRow;top<lastRow;top+=band.height()){
        const int rows=std::min(lastRow-top,band.height());
        band.fill(Qt::transparent);
        auto* const pixels=reinterpret_cast<QRgb*>(band.bits());
        const int stride=int(band.bytesPerLine()/sizeof(QRgb));
        auto rasterize=[&](int stripe){
            const int left=size.width()*stripe/stripes, right=size.width()*(stripe+1)/stripes;
            paintStripe(Raster{pixels+left,right-left,rows,stride},QPoint(left,top));
        };
        // Workers receive immutable inputs and disjoint pixel columns.
        // Finish each stripe before any QPainter call or GUI edit.
        if(stripes==1)rasterize(0);
        else{
            const auto done=std::make_shared<QSemaphore>();
            int launched=0;
            const auto join=qScopeGuard([&]{done->acquire(launched);});
            for(int stripe=1;stripe<stripes;++stripe){
                if(rasterWorkers().tryStart([&rasterize,stripe,done]{rasterize(stripe);done->release();}))++launched;
                else rasterize(stripe);
            }
            rasterize(0);
        }
        const QRectF target(origin.x()/dpr,(origin.y()+top)/dpr,band.width()/dpr,rows/dpr);
        painter.drawImage(target,band,QRect(0,0,band.width(),rows));
    }
    return true;
}

} // namespace

bool paintNativeStrokeBand(QPainter& painter, const Scene& scene, const Viewport& viewport,
                           std::size_t scratch, const Trace* begin, const Trace* end)
{
    const auto size = viewport.physicalPlot.size();
    if (!supportsStrokeRaster(painter,scene.camera,viewport) ||
        std::any_of(begin,end,[](const Trace& trace){
            return !std::isfinite(trace.width) || trace.width > 8. ||
                (trace.style!=Qt::SolidLine&&trace.style!=Qt::DashLine&&trace.style!=Qt::DashDotLine);
        }))
        return false;
    const auto rowBytes=std::size_t(size.width())*sizeof(QRgb);
    const auto planBytes=std::size_t(end-begin)*sizeof(TracePlan);
    if(planBytes>scratch/4||rowBytes>scratch-planBytes)return false;

    const Projection projection(scene.camera,viewport);
    std::vector<TracePlan> plans;
    plans.reserve(end-begin);
    std::size_t segments=0, dashVertices=0;
    for(auto trace=begin;trace!=end;++trace){
        if(!trace->validFor(*scene.source))continue;
        const auto& observation=scene.source->record(trace->epoch);
        const double divisor=scene.normalized?observation.normalization[trace->pol]:1.;
        if(!std::isfinite(divisor)||divisor==0.)continue;
        const double radius=trace->width*viewport.dpr/2.;
        const auto visible=projection.channels(observation,-radius-1,size.width()+radius+1);
        const auto count=visible.second-visible.first;
        if(count<2)continue;
        plans.push_back({observation,*trace,divisor,radius,visible,dashVertices});
        segments+=count-1;
        if(trace->style!=Qt::SolidLine)dashVertices+=count;
    }
    int stripes=rasterStripes(segments,viewport);
    if(dashVertices>(scratch-planBytes-rowBytes)/sizeof(double)/4)stripes=1;
    std::vector<double> phases(stripes>1?dashVertices:0);
    if(!phases.empty()){
        for(const auto& plan:plans)
            if(plan.trace.style!=Qt::SolidLine)
                preparePhase(projection,plan,viewport.dpr,phases.data()+plan.phaseOffset);
    }
    int firstRow=0,lastRow=size.height();
    if(plans.size()<=4){
        // A sparse plot usually touches only a fraction of the canvas.
        // Straight segments stay between their endpoint extrema, expanded
        // by the cap and antialias fringe.
        double low=size.height(),high=0.;
        for(const auto& plan:plans){
            const auto [first,last]=plan.visible;
            const double extent=plan.radius+.5;
            plan.observation.flux[plan.trace.pol].visit([&](const auto& values){
                for(auto channel=first;channel<last;++channel){
                    const double value=double(values[channel])/plan.divisor;
                    const double y=projection.screenY(value);
                    if(std::isfinite(y)){low=std::min(low,y-extent);high=std::max(high,y+extent);}
                }
            });
        }
        firstRow=int(std::clamp(low,0.,double(size.height())));
        lastRow=boundedEnd(high,size.height());
        if(firstRow>=lastRow)return true;
    }
    const double dpr=viewport.dpr;
    const DashMask<6> dashed(dpr);
    const DashMask<9> dashDot(dpr);
    return paintBands(painter,viewport,scratch-planBytes-phases.size()*sizeof(double),firstRow,lastRow,stripes,
        [&](Raster tile,QPoint origin){
            for(const auto& plan:plans){
                auto channels=plan.visible;
                if(stripes>1){
                    const double pad=plan.radius+1;
                    const auto clipped=projection.channels(plan.observation,origin.x()-pad,origin.x()+tile.width+pad);
                    channels={std::max(channels.first,clipped.first),std::min(channels.second,clipped.second)};
                    if(channels.first>=channels.second)continue;
                }
                const auto* offsets=phases.empty()||plan.trace.style==Qt::SolidLine?
                    nullptr:phases.data()+plan.phaseOffset;
                if(plan.trace.style==Qt::DashLine)
                    traceBand<6>(projection,plan,tile,origin,dpr,channels,&dashed,offsets);
                else if(plan.trace.style==Qt::DashDotLine)
                    traceBand<9>(projection,plan,tile,origin,dpr,channels,&dashDot,offsets);
                else
                    traceBand<0>(projection,plan,tile,origin,dpr,channels,nullptr,nullptr);
            }
        });
}

std::pair<std::size_t,std::size_t> visiblePolylinePoints(const Polyline& line, const Camera& camera)
{
    if(!line.sorted)return {0,line.count};
    auto bound=[&](double key,bool upper){
        std::size_t a=0,b=line.count;
        while(a<b){
            const auto mid=a+(b-a)/2;
            const double x=line.point(mid).x();
            if(x<key||(upper&&x==key))a=mid+1;
            else b=mid;
        }
        return a;
    };
    auto first=bound(camera.x.range.lower,false),last=bound(camera.x.range.upper,true);
    if(first)--first;
    if(last<line.count)++last;
    return {first,last};
}

std::size_t paintSolidPolylines(QPainter& painter, const Camera& camera, const Viewport& viewport,
                                std::size_t scratch, const Polyline* begin, const Polyline* end)
{
    if(!supportsStrokeRaster(painter,camera,viewport))return 0;
    struct Plan {
        const Polyline& line;
        std::size_t first,last;
        double radius;
    };
    const auto size=viewport.physicalPlot.size();
    const auto rowBytes=std::size_t(size.width())*sizeof(QRgb);
    if(rowBytes>scratch/2)return 0;
    const auto planLimit=std::min(std::size_t(end-begin),scratch/(16*sizeof(Plan)));
    const auto pointLimit=scratch/(2*sizeof(QPointF));
    std::vector<Plan> plans;
    plans.reserve(planLimit);
    std::size_t maxPoints=0;
    for(auto line=begin;line!=end&&plans.size()<planLimit;++line){
        if(!line->connected||!line->point||!line->count||line->style!=Qt::SolidLine||
           !(line->width>1&&line->width<=8.))break;
        const auto [first,last]=visiblePolylinePoints(*line,camera);
        if(last-first>pointLimit-maxPoints)break;
        plans.push_back({*line,first,last,line->width*viewport.dpr/2.});
        maxPoints+=last-first;
        if(line->uncertainty||line->markerRadius>0)break;
    }
    if(plans.empty())return 0;

    const auto logical=viewport.logicalPlot();
    const auto scaleX=size.width()/logical.width(), scaleY=size.height()/logical.height();
    const auto missing=std::numeric_limits<double>::quiet_NaN();
    double low=size.height(),high=0.;
    std::vector<QPointF> points;
    points.reserve(maxPoints);
    for(auto& plan:plans){
        const auto offset=points.size();
        const double extent=plan.radius+.5;
        // Providers may borrow Qt or application objects. Project on the GUI
        // thread and let the workers read only the bounded point buffer.
        visitConnectedPoints(plan.line,camera,viewport,plan.first,plan.last,
            [&](QPointF point){
                const double y=(point.y()-logical.top())*scaleY;
                low=std::min(low,y-extent);
                high=std::max(high,y+extent);
                points.emplace_back((point.x()-logical.left())*scaleX,y);
            },[&]{points.emplace_back(missing,missing);});
        plan.first=offset;
        plan.last=points.size();
    }

    const int firstRow=int(std::clamp(low,0.,double(size.height())));
    const int lastRow=boundedEnd(high,size.height());
    const auto preparedBytes=plans.capacity()*sizeof(Plan)+points.capacity()*sizeof(QPointF);
    if(preparedBytes>scratch-rowBytes)return 0;
    const auto bandScratch=scratch-preparedBytes;
    const bool painted=paintBands(painter,viewport,bandScratch,firstRow,lastRow,
        rasterStripes(points.size(),viewport),[&](Raster tile,QPoint origin){
            for(const auto& plan:plans){
                const Ink ink(plan.line.color);
                const double left=origin.x()-plan.radius-1, right=origin.x()+tile.width+plan.radius+1;
                for(auto i=plan.first+1;i<plan.last;++i){
                    const auto a=points[i-1],b=points[i];
                    if(!finite(a)||!finite(b)||(a.x()<left&&b.x()<left)||(a.x()>right&&b.x()>right))continue;
                    const auto delta=b-a;
                    const double length=segmentLength(delta);
                    if(!std::isfinite(length))continue;
                    const RasterSegment segment{a-origin,b-origin,length,0.};
                    if(std::abs(delta.x())>=std::abs(delta.y()))
                        scan<false,0>(tile,segment,plan.radius,viewport.dpr,ink,nullptr);
                    else
                        scan<true,0>(tile,segment,plan.radius,viewport.dpr,ink,nullptr);
                }
            }
        });
    return painted?plans.size():0;
}

} // namespace rt4plot
