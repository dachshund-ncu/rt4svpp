#include "plot.h"
#include "spectrum3d.h"
#include "software_strokes.h"
#include <QPaintEngine>
#include <QElapsedTimer>
#include "data/velocity_grid.h"
#include <QDate>
#include <QFontMetrics>
#include <QLocale>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace rt4plot {
namespace { constexpr double nan=std::numeric_limits<double>::quiet_NaN();
double logDistance(double a,double b){double ratio=(b-a)/a;return std::isfinite(ratio)&&ratio>-.5&&ratio<.5?std::log1p(ratio):std::log(b)-std::log(a);}

}
Id nextIdentity(){static std::atomic<Id> id{1};return id.fetch_add(1);}
bool Range::valid()const{return std::isfinite(lower)&&std::isfinite(upper)&&upper>lower&&std::isfinite(span());}
bool Axis::valid()const{return range.valid()&&(!logarithmic||range.lower>0);}
double Axis::fraction(double v)const {
    if(!valid()||!std::isfinite(v)||(logarithmic&&v<=0))return nan;
    return logarithmic?logDistance(range.lower,v)/logDistance(range.lower,range.upper):(v-range.lower)/range.span();
}
double Axis::coord(double f)const {
    if(!valid())return nan;
    return logarithmic?(std::abs(logDistance(range.lower,range.upper))<.5?range.lower*std::exp(f*logDistance(range.lower,range.upper)):std::exp(std::log(range.lower)+f*logDistance(range.lower,range.upper))):range.lower+f*range.span();
}
void Axis::zoom(double f,double center){if(f>0&&std::isfinite(f)){Range r{coord(center*(1-f)),coord(center+(1-center)*f)};if(r.valid()&&(!logarithmic||r.lower>0))range=r;}}
void Axis::pan(double f){Range r{coord(f),coord(1+f)};if(r.valid()&&(!logarithmic||r.lower>0))range=r;}
QSize Viewport::framebuffer()const{return {qRound(logical.width()*dpr),qRound(logical.height()*dpr)};}
Viewport Viewport::layout(QSize size,double dpr,bool axes){
    Viewport v{size,dpr,{},std::nullopt};
    const QSize fb=v.framebuffer();int l=axes?qRound(75*dpr):0,r=axes?qRound(90*dpr):0,t=axes?qRound(16*dpr):0,b=axes?qRound(50*dpr):0;
    v.physicalPlot=QRect(l,t,std::max(0,fb.width()-l-r),std::max(0,fb.height()-t-b));return v;
}
QRectF Viewport::logicalPlot()const{if(logicalWidgetRect)return *logicalWidgetRect;return {physicalPlot.x()/dpr,physicalPlot.y()/dpr,physicalPlot.width()/dpr,physicalPlot.height()/dpr};}
QPointF Viewport::pixel(const Camera& c,QPointF p)const {auto r=logicalPlot();return {r.left()+r.width()*c.x.fraction(p.x()),r.bottom()-(logicalWidgetRect?1:0)-r.height()*c.y.fraction(p.y())};}
QPointF Viewport::coordinate(const Camera& c,QPointF p)const {auto r=logicalPlot();return {c.x.coord((p.x()-r.left())/r.width()),c.y.coord((r.bottom()-(logicalWidgetRect?1:0)-p.y())/r.height())};}
QPointF Viewport::physicalCenter(const Camera& c,int x,int y)const {if(logicalWidgetRect){auto r=*logicalWidgetRect;return coordinate(c,{r.left()+(x+.5)*r.width()/physicalPlot.width(),r.top()+(y+.5)*r.height()/physicalPlot.height()});}return {c.x.coord((x+.5)/physicalPlot.width()),c.y.coord(1-(y+.5)/physicalPlot.height())};}
std::vector<Tick> ticks(Axis axis,int count) {
    std::vector<Tick> result;if(!axis.valid())return result;
    count=std::clamp(count,2,20);
    if(axis.logarithmic){
        int lo=int(std::ceil(std::log10(axis.range.lower))),hi=int(std::floor(std::log10(axis.range.upper)));
        int step=std::max(1,(hi-lo+count-1)/count);
        for(int i=lo;i<=hi;i+=step){double x=std::pow(10.,i);if(std::isfinite(x))result.push_back({x,QString::number(x,'g',6)});}
    } else {
        double n=axis.range.span()/count,dec=std::pow(10.,std::floor(std::log10(n)));
        if(dec>0&&std::isfinite(dec)){double q=n/dec, step=dec*(q<=1.5?1:q<=2.25?2:q<=3.75?2.5:q<=7.5?5:10);
            double start=std::ceil(axis.range.lower/step)*step;
            for(int i=0;i<2*count+3;++i){double x=start+i*step;if(x>axis.range.upper)break;if(x>=axis.range.lower&&(result.empty()||x>result.back().value))result.push_back({x,QString::number(x,'g',15)});}
        }
    }
    if(result.empty()){auto x=axis.coord(.5);result.push_back({x,QString::number(x,'g',16)});}return result;
}
std::vector<Tick> decimalYearTicks(Range r,int count){
    auto year=[](double x){if(!std::isfinite(x)||std::abs(x)>1e11)return nan;auto d=QDate::fromJulianDay(2400001+qint64(std::floor(x)));if(!d.isValid()||d.year()<1)return nan;return d.year()+(x-double(QDate(d.year(),1,1).toJulianDay()-2400001))/d.daysInYear();};
    std::vector<Tick> out;for(auto t:ticks({{year(r.lower),year(r.upper)},false},count)){int y=int(std::floor(t.value));QDate d(y,1,1);double x=double(d.toJulianDay()-2400001)+(t.value-y)*d.daysInYear();if(x>=r.lower&&x<=r.upper)out.push_back({x,t.label});}return out;
}
const PaletteTable& paletteTable(Palette palette) {
    static const auto tables=[]{
        using Stop=std::pair<double,QRgb>;
        std::array<std::vector<Stop>,6> s={{
            {{0,qRgb(0,0,100)},{.15,qRgb(0,50,255)},{.35,qRgb(0,255,255)},{.65,qRgb(255,255,0)},{.85,qRgb(255,30,0)},{1,qRgb(100,0,0)}},
            {{0,qRgb(0,0,0)},{1,qRgb(255,255,255)}},
            {{0,qRgb(0,0,50)},{.15,qRgb(20,0,120)},{.33,qRgb(200,30,140)},{.6,qRgb(255,100,0)},{.85,qRgb(255,255,40)},{1,qRgb(255,255,255)}},
            {{0,qRgb(50,255,255)},{.18,qRgb(10,70,255)},{.28,qRgb(10,10,190)},{.5,qRgb(0,0,0)},{.72,qRgb(190,10,10)},{.82,qRgb(255,70,10)},{1,qRgb(255,255,50)}},
            {{0,qRgb(50,0,0)},{.2,qRgb(180,10,0)},{.4,qRgb(245,50,0)},{.6,qRgb(255,150,10)},{.8,qRgb(255,255,50)},{1,qRgb(255,255,255)}},
            {{0,qRgb(0,0,50)},{.2,qRgb(0,10,180)},{.4,qRgb(0,50,245)},{.6,qRgb(10,150,255)},{.8,qRgb(50,255,255)},{1,qRgb(255,255,255)}}
        }};
        std::array<PaletteTable,6> result{};
        for(unsigned p=0;p<s.size();++p)for(int i=0;i<350;++i){
            double x=i*(1./349.);
            auto hi=std::lower_bound(s[p].begin(),s[p].end(),x,[](const Stop&a,double b){return a.first<b;});
            if(hi==s[p].begin())result[p][i]=hi->second;
            else if(hi==s[p].end())result[p][i]=s[p].back().second;
            else {auto lo=hi-1;double t=(x-lo->first)/(hi->first-lo->first);
                auto lerp=[&](int a,int b){return int((1-t)*a+t*b);};
                result[p][i]=qRgb(lerp(qRed(lo->second),qRed(hi->second)),lerp(qGreen(lo->second),qGreen(hi->second)),lerp(qBlue(lo->second),qBlue(hi->second)));}
        }return result;
    }();return tables.at(static_cast<unsigned>(palette));
}
namespace {
struct ColorClassifier
{
    Range range;
    bool log;
    double factor;

    ColorClassifier(Range colorRange, bool logScale)
        : range(colorRange), log(logScale),
          factor(log ? 349. / std::log(range.upper / range.lower) : 349. / range.span()) {}

    int operator()(double value) const
    {
        if (!std::isfinite(value)) return -1;
        if (value <= range.lower) return 0;
        if (value >= range.upper) return 349;
        const double index = log ? std::log(value / range.lower) * factor
                                 : (value - range.lower) * factor;
        return !(index > 0) ? 0 : index >= 349 ? 349 : int(index);
    }
};
}
int colorIndex(double v,Range r,bool log){
    return ColorClassifier(r,log)(v);
}
bool ResourceKey::operator==(const ResourceKey&k)const{return owner==k.owner&&generation==k.generation&&revision==k.revision&&index==k.index&&chunk==k.chunk&&pol==k.pol&&kind==k.kind;}
std::size_t KeyHash::operator()(const ResourceKey&k)const{
    std::size_t h=0;for(auto x:{k.owner,k.generation,k.revision,Id(k.index),Id(k.chunk),Id(k.pol),Id(k.kind)})h^=std::hash<Id>{}(x)+0x9e3779b9+(h<<6)+(h>>2);return h;
}
DatasetView::DatasetView():thread_(QThread::currentThread()),book_(std::make_shared<RevisionBook>()){book_->owner=nextIdentity();clear();}
DatasetView::~DatasetView(){clear();}
void DatasetView::checkThread()const{if(thread_!=QThread::currentThread())throw std::logic_error("Plot data accessed outside owner thread");}
void DatasetView::clear(){checkThread();data_=nullptr;book_->generation=nextIdentity();book_->display=nextIdentity();book_->payload=nextIdentity();book_->rows.clear();time_.clear();coverageRevision_=0;axes_.clear();velocity_={};}
void DatasetView::publish(const spectral_container& d){
    checkThread();
    TemporalCoverage time(d.size(),[&](std::size_t i){return d.observation(i).mjd;},time_.mode(),time_.threshold());
    std::vector<std::size_t> axes;
    std::vector<std::array<Id,polarizationCount>> rows(d.size());
    std::unordered_map<const double*,std::size_t> ids;Range extent;
    for(std::size_t i=0;i<d.size();++i){const auto&o=d.observation(i);
        auto[it,_]=ids.emplace(o.velocityKmPerSecond.values().data(),ids.size());axes.push_back(it->second);
        VelocityGrid g(o.velocityKmPerSecond);if(!i)extent={g.edge(0),g.edge(g.size())};else{extent.lower=std::min(extent.lower,g.edge(0));extent.upper=std::max(extent.upper,g.edge(g.size()));}
    }
    data_=&d;book_->generation=nextIdentity();book_->display=nextIdentity();book_->payload=nextIdentity();book_->rows=std::move(rows);
    time_=std::move(time);coverageRevision_=time_.hasMaskedCoverage()?nextIdentity():0;axes_=std::move(axes);velocity_=extent;
}
void DatasetView::rowsChanged(std::size_t epoch,unsigned mask){checkThread();for(unsigned p=0;p<4;++p)if(mask&(1u<<p))book_->rows.at(epoch)[p]=nextIdentity();book_->payload=nextIdentity();displayChanged();}
void DatasetView::displayChanged(){checkThread();book_->display=nextIdentity();}
const Observation& DatasetView::record(std::size_t i)const{checkThread();if(!data_)throw std::logic_error("Unpublished dataset");return data_->observation(i);}
ResourceKey DatasetView::sampleKey(std::size_t i,Polarization p,std::size_t c)const{return {book_->owner,book_->generation,book_->rows.at(i).at(p),i,c,p,ResourceKind::Sample};}
ResourceKey DatasetView::axisKey(std::size_t i,std::size_t c)const{return {book_->owner,book_->generation,0,axes_.at(i),c,0,ResourceKind::Axis};}
bool current(const ResourceKey&k,const RevisionBook&b){return k.owner==b.owner&&k.generation==b.generation&&(k.kind==ResourceKind::Axis||(k.index<b.rows.size()&&k.pol<4&&k.revision==b.rows[k.index][k.pol]));}
Range DatasetView::timeRange()const{const auto& edges=time_.edges();return edges.empty()?Range{}:Range{edges.front(),edges.back()};}
Range DatasetView::timeCell(std::size_t e)const{auto cell=time_.cell(time_.distinctIndex(record(e).mjd));return {cell.lower,cell.upper};}
Range DatasetView::visibleTimeCell(std::size_t e)const{auto cell=time_.visibleCell(time_.distinctIndex(record(e).mjd));return {cell.lower,cell.upper};}
bool DatasetView::setTemporalCoverage(GapDisplayMode mode,double threshold){
    checkThread();
    if (!time_.configure(mode,threshold)) return false;
    coverageRevision_=time_.hasMaskedCoverage()?nextIdentity():0;
    return true;
}
int DatasetView::epochAt(double t)const{const auto epoch=time_.observationAt(t);return epoch?int(*epoch):-1;}
int DatasetView::channelAt(std::size_t e,double v)const{return VelocityGrid(record(e).velocityKmPerSecond).nearest(v);}
double DatasetView::sample(std::size_t e,std::size_t ch,Polarization p,bool n)const{
    const auto&o=record(e);double v=o.flux[p][ch],d=n?o.normalization[p]:1.;if(!std::isfinite(d)||d==0)return nan;v/=d;return std::isfinite(v)?v:nan;
}
std::optional<NativeHit> hit(const DatasetView&d,double t,double v,Polarization p,bool n){int e=d.epochAt(t);if(e<0)return {};int ch=d.channelAt(e,v);if(ch<0)return {};const auto&o=d.record(e);return NativeHit{std::size_t(e),std::size_t(ch),o.mjd,o.velocityKmPerSecond[ch],d.sample(e,ch,p,n),d.generation(),d.revisions()->owner};}
void Interaction::select(const DatasetView&d,QPointF p,Polarization pol,bool n){selectionWithoutChannel.reset();selection=hit(d,p.x(),p.y(),pol,n);}
void Interaction::move(const DatasetView&d,QPointF p,Polarization pol,bool n){hover=hit(d,p.x(),p.y(),pol,n);}
void Interaction::selectNative(const DatasetView&d,std::size_t e,std::size_t c,Polarization p,bool n){selectionWithoutChannel.reset();if(e>=d.size()){selection.reset();return;}const auto&o=d.record(e);if(c>=o.channels.size()){selection.reset();return;}selection=NativeHit{e,c,o.mjd,o.velocityKmPerSecond[c],d.sample(e,c,p,n),d.generation(),d.revisions()->owner};}
void Interaction::refresh(const DatasetView&d,Polarization p,bool n){for(auto* h:{&selection,&hover}){if(!*h)continue;auto&v=**h;if(v.generation!=d.generation()||v.owner!=d.revisions()->owner||v.epoch>=d.size()||v.channel>=d.record(v.epoch).channels.size()){h->reset();continue;}v.value=d.sample(v.epoch,v.channel,p,n);}}
Range ColorStats::range(bool log)const{
    if(!finite)return log?Range{.1,1}:Range{0,1};
    double lo=floor,hi=percentile;
    if(log&&lo==0)lo=hi>0?std::max(hi*1e-3,1e-280):.1;
    if(hi<=lo)hi=lo+std::max(lo*.1,1e-12);
    Range r{lo,hi};return r.valid()&&(!log||lo>0)&&r.lower> -1e250&&r.upper<1e250&&r.span()>1e-280&&r.span()<1e250&&!(r.lower>0&&std::isinf(r.upper/r.lower))&&!(r.upper<0&&std::isinf(r.lower/r.upper))?r:(log?Range{.1,1}:Range{0,1});
}
QImage softwareMap(const Scene&s,const Viewport&v,Range color,std::size_t scratch,double* geometryMs){
    auto size=v.physicalPlot.size();QImage image(size,QImage::Format_ARGB32_Premultiplied);if(image.isNull())return image;image.fill(Qt::transparent);
    if(!s.source||!s.source->size())return image;
    QElapsedTimer geometry;geometry.start();
    auto&d=*s.source;const auto&lut=paletteTable(s.palette);
    // Cache only viewport pixel maps, bounded by a fixed software scratch
    // ceiling. If many distinct grids exceed it, query their native edges on
    // demand. Exact classification, no science matrix.
    struct Column {const Observation* observation=nullptr;const std::vector<int>* mapping=nullptr;double divisor=1;};
    std::vector<Column> columns(size.width());
    std::unordered_map<std::size_t,std::vector<int>> mappings;
    std::vector<double> velocities(size.height());
    for(int y=0;y<size.height();++y)velocities[y]=v.physicalCenter(s.camera,0,y).y();
    const std::size_t maxMappings=scratch/(sizeof(int)*std::max(1,size.height()));
    for(int x=0;x<size.width();++x){
        int e=d.epochAt(v.physicalCenter(s.camera,x,0).x());if(e<0)continue;
        const auto&o=d.record(e);double divisor=s.normalized?o.normalization[s.pol]:1.;
        if(!std::isfinite(divisor)||divisor==0)continue;
        auto it=mappings.find(d.axisId(e));
        if(it==mappings.end()&&mappings.size()<maxMappings){it=mappings.try_emplace(d.axisId(e)).first;auto& map=it->second;map.reserve(size.height());VelocityGrid grid(o.velocityKmPerSecond);for(double vel:velocities)map.push_back(grid.nearest(vel));}
        columns[x]={&o,it==mappings.end()?nullptr:&it->second,divisor};
    }
    if(geometryMs)*geometryMs+=geometry.nsecsElapsed()/1e6;
    const ColorClassifier classify(color, s.logColor);
    const auto stride = image.bytesPerLine() / sizeof(QRgb);
    auto* pixels = reinterpret_cast<QRgb*>(image.bits());
    // Resolve the native representation once per column within a short band.
    // The band also keeps destination writes local across neighboring epochs.
    constexpr int bandHeight = 32;
    for (int firstY = 0; firstY < size.height(); firstY += bandHeight) {
        const int endY = std::min(firstY + bandHeight, size.height());
        for (int x = 0; x < size.width();) {
            const auto& column = columns[x];
            int endX = x + 1;
            while (endX < size.width() && columns[endX].observation == column.observation)
                ++endX;
            if (const auto* record = column.observation) {
                const VelocityGrid grid(record->velocityKmPerSecond);
                record->flux[s.pol].visit([&](const auto& values) {
                    for (int y = firstY; y < endY; ++y) {
                        const int channel = column.mapping ? (*column.mapping)[y] : grid.nearest(velocities[y]);
                        if (channel < 0) continue;
                        const double value = values[channel] / column.divisor;
                        const int index = classify(value);
                        if (index >= 0)
                            std::fill_n(pixels + y * stride + x, endX - x, lut[index]);
                    }
                });
            }
            x = endX;
        }
    }
    return image;
}

AxisLayout prepareAxes(const Scene&s,const Viewport&v,const QFont&font){
    AxisLayout a;if(!s.axes&&!s.grid)return a;auto r=v.logicalPlot();QFontMetrics metrics(font);
    a.x=ticks(s.camera.x);int longest=60;for(auto t:a.x)longest=std::max(longest,metrics.horizontalAdvance(t.label)+12);
    a.labelWidth=longest;a.x=ticks(s.camera.x,std::max(2,int(r.width()/longest)));a.y=ticks(s.camera.y,std::max(2,int(r.height()/std::max(36,metrics.height()*3))));if(s.upperTicks)a.upper=s.upperTicks(s.camera.x.range,std::max(2,int(r.width()/longest)));return a;
}
void paintAxisDecorations(QPainter& p,const std::vector<AxisDecoration>& axes,QSize viewport)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing,false);
    for (const auto& a:axes) {
        const bool horizontal=a.side==AxisSide::Top||a.side==AxisSide::Bottom;
        const bool start=a.side==AxisSide::Left||a.side==AxisSide::Top;
        const double direction=start?-1:1;
        const double origin=(horizontal?(start?a.rect.top():a.rect.bottom()):(start?a.rect.left():a.rect.right()))+direction*a.offset;
        const double baseline=origin+(a.side==AxisSide::Top?-1:a.side==AxisSide::Right?1:0);
        auto point=[&](double u,double v){return horizontal?QPointF(u,v):QPointF(v,u);};
        const double from=horizontal?a.rect.left():a.rect.bottom();
        const double to=horizontal?a.rect.left()+a.rect.width():a.rect.bottom()-a.rect.height();
        p.setPen(a.spine);p.drawLine(point(from,baseline),point(to,baseline));
        auto mark=[&](double pos,int in,int out){p.drawLine(point(pos,baseline+direction*out),point(pos,baseline-direction*in));};
        p.setPen(a.majorPen);for(const auto& tick:a.major)mark(tick.value,a.majorIn,a.majorOut);
        p.setPen(a.minorPen);for(double tick:a.minor)mark(tick,a.minorIn,a.minorOut);
        double margin=std::max({0,a.majorOut,a.minorOut});
        QFont tickFont=a.tickFont;
        if(tickFont.pointSizeF()>0)tickFont.setPointSizeF(tickFont.pointSizeF()+.05);
        p.setFont(tickFont);p.setPen(a.tickColor);QFontMetrics fm(tickFont);
        int labelExtent=0;
        for(const auto& tick:a.major) {
            if(tick.label.isEmpty())continue;
            QString base=tick.label,exponent;
            QFont exponentFont=a.tickFont;
            if(a.scientificPowers){
                const int e=base.indexOf(QLatin1Char('e'),0,Qt::CaseInsensitive);
                bool valid=false;
                if(e>0){
                    const int power=base.mid(e+1).toInt(&valid);
                    if(valid){
                        base=base.left(e);
                        base=a.abbreviatePowers&&base=="1"?QString("10"):base+QChar(a.multiplyCross?215:183)+"10";
                        exponent=QString::number(power);
                    }
                }
            }
            if(exponentFont.pointSize()>0)exponentFont.setPointSize(std::max(1,int(exponentFont.pointSize()*.75)));
            else if(exponentFont.pixelSize()>0)exponentFont.setPixelSize(std::max(1,int(exponentFont.pixelSize()*.75)));
            const auto baseBounds=fm.boundingRect(0,0,0,0,Qt::TextDontClip|Qt::AlignHCenter,base);
            const int expWidth=exponent.isEmpty()?0:QFontMetrics(exponentFont).boundingRect(0,0,0,0,Qt::TextDontClip,exponent).width()+2;
            const int width=baseBounds.width()+expWidth;
            const int height=baseBounds.height();
            const double anchor=origin+direction*(margin+a.tickPadding);
            QRectF r;
            if(horizontal)r={tick.value-width/2.,start?anchor-height:anchor,double(width),double(height)};
            else r={start?anchor-width:anchor,tick.value-height/2.,double(width),double(height)};
            if(horizontal?(r.left()<0||r.right()>viewport.width()):(r.top()<0||r.bottom()>viewport.height()))continue;
            if(exponent.isEmpty())p.drawText(r,Qt::TextDontClip|Qt::AlignHCenter,base);
            else {
                p.drawText(QRectF(r.topLeft(),QSizeF(baseBounds.size())),Qt::TextDontClip,base);
                p.setFont(exponentFont);
                p.drawText(QRectF(r.left()+baseBounds.width()+1,r.top(),expWidth,height),Qt::TextDontClip,exponent);
                p.setFont(tickFont);
            }
            labelExtent=std::max(labelExtent,horizontal?height:width);
        }
        if(labelExtent)margin+=a.tickPadding+labelExtent;
        if(!a.label.isEmpty()){
            margin+=a.labelPadding;
            p.setFont(a.labelFont);p.setPen(a.labelColor);
            const int height=QFontMetrics(a.labelFont).boundingRect(0,0,0,0,Qt::TextDontClip,a.label).height();
            if(horizontal){
                p.drawText(QRectF(a.rect.left(),start?origin-margin-height:origin+margin,a.rect.width(),height),Qt::AlignCenter,a.label);
            }else{
                p.save();
                p.translate(start?origin-margin-height:origin+margin+height,start?a.rect.bottom():a.rect.bottom()-a.rect.height());
                p.rotate(start?-90:90);
                const double labelWidth=std::max<double>(a.rect.height(),QFontMetrics(a.labelFont).horizontalAdvance(a.label)+2);
                p.drawText(QRectF((a.rect.height()-labelWidth)/2,0,labelWidth,height),Qt::AlignCenter|Qt::TextDontClip,a.label);
                p.restore();
            }
        }
    }
    p.restore();
}
void paintAxesAndOverlay(QPainter&p,const Scene&s,const Viewport&v,Range color,const AxisLayout* layout,std::size_t scratch,bool paintData){
    AxisLayout local;if(!layout){local=prepareAxes(s,v,p.font());layout=&local;}
    auto rect=v.logicalPlot();p.save();p.setPen(s.foreground);p.setClipRect(rect);
    if(s.grid){QColor grid=s.foreground;grid.setAlpha(55);p.setPen(grid);for(auto t:layout->x) {auto q=v.pixel(s.camera,{t.value,s.camera.y.range.lower});p.drawLine(QPointF(q.x(),rect.top()),QPointF(q.x(),rect.bottom()));}for(auto t:layout->y){auto q=v.pixel(s.camera,{s.camera.x.range.lower,t.value});p.drawLine(QPointF(rect.left(),q.y()),QPointF(rect.right(),q.y()));}}
    auto draw=[&](QPointF a,QPointF b,QColor c,Qt::PenStyle style=Qt::SolidLine,double width=1.){auto x=v.pixel(s.camera,a),y=v.pixel(s.camera,b);if(std::isfinite(x.x())&&std::isfinite(x.y())&&std::isfinite(y.x())&&std::isfinite(y.y())){p.setPen(QPen(c,width,style));p.drawLine(x,y);}};
    if(paintData){
    std::size_t rasterized=0;
    for(const auto& line:s.polylines){
        if(!line.point||!line.count)continue;
        if(!rasterized&&line.connected&&line.width>1&&line.style==Qt::SolidLine){
            rasterized=paintSolidPolylines(p,s.camera,v,scratch,&line,s.polylines.data()+s.polylines.size());
        }
        const auto [first,last]=visiblePolylinePoints(line,s.camera);
        if(rasterized)--rasterized;
        else if(line.connected){
            QPen pen(line.color,line.width,line.style);p.setPen(pen);
            QPolygonF points;points.reserve(2049);
            auto flush=[&](bool retain){if(points.size()>1)p.drawPolyline(points);auto end=points.isEmpty()?QPointF():points.back();points.clear();if(retain)points<<end;};
            auto push=[&](QPointF q){points<<q;if(points.size()==2049)flush(true);};
            visitConnectedPoints(line,s.camera,v,first,last,push,[&]{flush(false);});
            flush(false);
        }
        const bool densePoints=line.sorted&&last-first>std::size_t(std::max(1,v.physicalPlot.width()))*4;
        // Dense opaque points can be rasterized once into a bounded
        // physical-pixel tile. Avoid thousands of tiny QPainter path
        // tessellations. Sparse and vector targets retain exact strokes.
        const bool opaqueErrors=(line.errorColor.isValid()?line.errorColor:line.color).alpha()==255;
        const bool opaqueMarkers=(!line.markerColor.isValid()||line.markerColor.alpha()==255)&&line.color.alpha()==255;
        const bool directRaster=densePoints&&v.physicalPlot.width()>0&&v.physicalPlot.height()>0&&
            std::size_t(v.physicalPlot.width())*v.physicalPlot.height()*4<=scratch&&
            p.paintEngine()&&(p.paintEngine()->type()==QPaintEngine::Raster||p.paintEngine()->type()==QPaintEngine::OpenGL2)&&
            (!line.uncertainty||opaqueErrors)&&(!(line.markerRadius>0)||opaqueMarkers)&&(line.uncertainty||line.markerRadius>0);
        QImage density;
        if(directRaster){density=QImage(v.physicalPlot.size(),QImage::Format_ARGB32_Premultiplied);density.fill(Qt::transparent);}
        auto span=[&](int y,int lo,int hi,QRgb color){
            if(density.isNull()||y<0||y>=density.height())return;
            lo=std::max(0,lo);hi=std::min(density.width()-1,hi);
            if(lo>hi)return;auto* row=reinterpret_cast<QRgb*>(density.scanLine(y));std::fill(row+lo,row+hi+1,color);
        };
        if(line.uncertainty&&densePoints&&(line.errorColor.isValid()?line.errorColor:line.color).alpha()==255){
            // O(viewport height) scratch. In a dense sorted series merge the
            // *union* of opaque vertical error strokes in each physical
            // column, retaining all distinct whisker rows and gaps. No
            // averaging, sample exclusion, or changes to raw hit-testing.
            p.setPen(QPen(line.errorColor.isValid()?line.errorColor:line.color,1));
            const int height=v.physicalPlot.height(),top=v.physicalPlot.top();
            std::vector<int> delta(height+1,0);std::vector<unsigned char> whiskers(height,0);
            int column=0;bool have=false;
            QVector<QLineF> bars;bars.reserve(3072);
            auto push=[&](QLineF stroke){
                if(density.isNull()){bars.append(stroke);if(bars.size()>=3072){p.drawLines(bars);bars.clear();}return;}
                const auto color=(line.errorColor.isValid()?line.errorColor:line.color).rgba();
                const int x1=qRound(stroke.x1()*v.dpr)-v.physicalPlot.left(),x2=qRound(stroke.x2()*v.dpr)-v.physicalPlot.left();
                const int y1=qRound(stroke.y1()*v.dpr)-top,y2=qRound(stroke.y2()*v.dpr)-top;
                const int thickness=std::max(1,qRound(v.dpr)),before=(thickness-1)/2,after=thickness/2;
                if(y1==y2){for(int y=y1-before;y<=y1+after;++y)span(y,std::min(x1,x2),std::max(x1,x2),color);}
                else for(int y=std::max(0,std::min(y1,y2));y<=std::min(height-1,std::max(y1,y2));++y)span(y,x1-before,x1+after,color);
            };
            auto flush=[&]{
                if(!have)return;
                const double x=column/v.dpr;int active=0,start=0;
                for(int y=0;y<height;++y){
                    const bool was=active>0;active+=delta[y];
                    if(!was&&active>0)start=y;
                    if(was&&active<=0)push(QLineF(x,(top+start)/v.dpr,x,(top+y-1)/v.dpr));
                    if(whiskers[y])push(QLineF(x-line.whisker/2,(top+y)/v.dpr,x+line.whisker/2,(top+y)/v.dpr));
                }
                if(active>0)push(QLineF(x,(top+start)/v.dpr,x,(top+height-1)/v.dpr));
                std::fill(delta.begin(),delta.end(),0);std::fill(whiskers.begin(),whiskers.end(),0);
            };
            for(auto i=first;i<last;++i){
                auto q=line.point(i),err=line.uncertainty(i);
                if(!std::isfinite(q.x())||!std::isfinite(q.y())||!std::isfinite(err.x())||!std::isfinite(err.y())||err.x()<0||err.y()<0)continue;
                auto a=v.pixel(s.camera,{q.x(),q.y()+err.y()}),b=v.pixel(s.camera,{q.x(),q.y()-err.x()});
                if(!std::isfinite(a.x())||!std::isfinite(a.y())||!std::isfinite(b.y())||a.x()<rect.left()-line.whisker||a.x()>rect.right()+line.whisker)continue;
                const int x=qRound(a.x()*v.dpr);
                if(!have||x!=column){flush();column=x;have=true;}
                const auto ay=std::clamp(a.y()*v.dpr-top,-1.,double(height)),by=std::clamp(b.y()*v.dpr-top,-1.,double(height));
                int lo=qRound(ay),hi=qRound(by);
                if(lo>=0&&lo<height)whiskers[lo]=1;if(hi>=0&&hi<height)whiskers[hi]=1;
                lo=std::max(0,lo);hi=std::min(height-1,hi);
                if(lo<=hi){++delta[lo];--delta[hi+1];}
            }
            flush();if(!bars.isEmpty())p.drawLines(bars);
        }else if(line.uncertainty){
            p.setPen(QPen(line.errorColor.isValid()?line.errorColor:line.color,1));
            QVector<QLineF> bars;bars.reserve(3072);
            QPointF previousA,previousB;bool previous=false;
            for(std::size_t i=first;i<last;++i){auto q=line.point(i),err=line.uncertainty(i);if(!std::isfinite(q.x())||!std::isfinite(q.y())||!std::isfinite(err.x())||!std::isfinite(err.y())||err.x()<0||err.y()<0)continue;
                auto a=v.pixel(s.camera,{q.x(),q.y()-err.x()}),b=v.pixel(s.camera,{q.x(),q.y()+err.y()});if(!std::isfinite(a.x())||!std::isfinite(a.y())||!std::isfinite(b.y()))continue;
                if(previous&&a==previousA&&b==previousB)continue;previous=true;previousA=a;previousB=b;
                bars.append(QLineF(a,b));bars.append(QLineF(a-QPointF(line.whisker/2,0),a+QPointF(line.whisker/2,0)));bars.append(QLineF(b-QPointF(line.whisker/2,0),b+QPointF(line.whisker/2,0)));
                if(bars.size()>=3072){p.drawLines(bars);bars.clear();}
            }
            if(!bars.isEmpty())p.drawLines(bars);
        }
        if(line.markerRadius>0){
            p.setPen(QPen(line.markerColor.isValid()?line.markerColor:line.color,line.markerRadius*2,Qt::SolidLine,Qt::RoundCap));
            QPolygonF points;points.reserve(2048);QPointF previous;bool have=false;
            const bool bin=densePoints&&(!line.markerColor.isValid()||line.markerColor.alpha()==255)&&line.color.alpha()==255;
            const int pad=int(std::ceil(line.markerRadius*v.dpr))+1,origin=v.physicalPlot.top()-pad;
            std::vector<unsigned char> occupied(bin?v.physicalPlot.height()+2*pad+2:0,0);int lastColumn=0;bool columnSet=false;
            for(std::size_t i=first;i<last;++i){auto q=v.pixel(s.camera,line.point(i));if(!std::isfinite(q.x())||!std::isfinite(q.y())||!rect.adjusted(-line.markerRadius,-line.markerRadius,line.markerRadius,line.markerRadius).contains(q))continue;
                if(bin){
                    const int x=qRound(q.x()*v.dpr),y=qRound(q.y()*v.dpr)-origin;
                    if(!columnSet||x!=lastColumn){std::fill(occupied.begin(),occupied.end(),0);lastColumn=x;columnSet=true;}
                    if(y<0||y>=int(occupied.size())||occupied[y])continue;occupied[y]=1;
                    q=QPointF(x/v.dpr,(y+origin)/v.dpr);
                }else if(have&&q==previous)continue;
                previous=q;have=true;
                if(!density.isNull()){
                    const int x=qRound(q.x()*v.dpr)-v.physicalPlot.left(),y=qRound(q.y()*v.dpr)-v.physicalPlot.top();
                    const double radius=line.markerRadius*v.dpr;
                    const auto color=(line.markerColor.isValid()?line.markerColor:line.color).rgba();
                    for(int dy=-int(radius);dy<=int(radius);++dy){int extent=int(std::sqrt(std::max(0.,radius*radius-dy*dy)));span(y+dy,x-extent,x+extent,color);}
                }else{points<<q;if(points.size()==2048){p.drawPoints(points);points.clear();}}}
            if(!points.isEmpty())p.drawPoints(points);
        }
        if(!density.isNull())p.drawImage(rect,density);
    }

    for(auto l:s.segments)draw(l.a,l.b,l.color,l.style,l.width);
    for(auto b:s.errors){draw({b.center.x(),b.center.y()-b.minus},{b.center.x(),b.center.y()+b.plus},b.color);for(double y:{b.center.y()-b.minus,b.center.y()+b.plus}){auto q=v.pixel(s.camera,{b.center.x(),y});p.drawLine(q-QPointF(3,0),q+QPointF(3,0));}}
    for(auto a:s.markers){auto q=v.pixel(s.camera,a.center);p.setPen(a.color);p.setBrush(a.color);p.drawEllipse(q,a.radius,a.radius);p.setBrush(Qt::NoBrush);}
    for(auto a:s.rectangles){p.setPen(a.color);auto r=QRectF(v.pixel(s.camera,a.coords.topLeft()),v.pixel(s.camera,a.coords.bottomRight())).normalized();if(a.filled)p.fillRect(r,a.color);else p.drawRect(r);}}
    if(s.plotOverlay)s.plotOverlay(p,s.camera,v);
    if(s.interaction.selection || s.interaction.selectionWithoutChannel) {
        const auto& selection = s.interaction.selection;
        const QPointF point = selection ? QPointF(selection->mjd, selection->velocity) :
            *s.interaction.selectionWithoutChannel;
        const auto q = v.pixel(s.camera,point);
        const bool nativeMap = s.map && s.source && s.source->size();
        const bool masked = nativeMap && s.source->temporalCoverage().hasMaskedCoverage();
        const auto color = selection ? s.selectionPen : QPen(Qt::white);
        QRectF outline;
        if (selection && nativeMap && selection->epoch < s.source->size() &&
            selection->channel < s.source->record(selection->epoch).channels.size()) {
            const auto time = s.source->visibleTimeCell(selection->epoch);
            const VelocityGrid grid(s.source->record(selection->epoch).velocityKmPerSecond);
            const auto row = grid.row(selection->channel);
            outline = QRectF(v.pixel(s.camera,{time.lower,grid.edge(row)}),
                            v.pixel(s.camera,{time.upper,grid.edge(row+1)})).normalized();
        }
        p.save();
        p.setPen(color);
        if (!masked) {
            p.drawLine(QPointF(q.x(),rect.top()),QPointF(q.x(),rect.bottom()));
            p.drawLine(QPointF(rect.left(),q.y()),QPointF(rect.right(),q.y()));
            if (!outline.isNull()) p.drawRect(outline);
        } else {
            // Use one short horizontal stroke per run of covered pixel
            // centers. A complex full-height painter clip would turn this
            // small overlay into a raster-sized operation for PNG exports.
            const int width = v.physicalPlot.width();
            int start = -1;
            QRectF selectedRun;
            std::vector<QLineF> horizontal;
            for (int column = 0; column <= width; ++column) {
                const bool present = column < width && s.source->epochAt(v.physicalCenter(s.camera,column,0).x()) >= 0;
                if (present && start < 0) start = column;
                if (!present && start >= 0) {
                    const double left = (v.physicalPlot.left() + start) / v.dpr;
                    const double right = (v.physicalPlot.left() + column) / v.dpr;
                    horizontal.emplace_back(left,q.y(),right,q.y());
                    if ((left <= q.x() && q.x() < right) ||
                        (!outline.isNull() && outline.right() > left && outline.left() < right))
                        selectedRun = QRectF(left,rect.top(),right-left,rect.height());
                    start = -1;
                }
            }
            QPen flat(color);
            flat.setCapStyle(Qt::FlatCap);
            p.setPen(flat);
            if (!horizontal.empty()) p.drawLines(horizontal.data(),int(horizontal.size()));
            if (!selectedRun.isEmpty()) {
                p.setPen(color);
                p.setClipRect(selectedRun,Qt::IntersectClip);
                p.drawLine(QPointF(q.x(),rect.top()),QPointF(q.x(),rect.bottom()));
                if (!outline.isNull()) p.drawRect(outline);
            }
        }
        p.restore();
    }
    for(const auto& t:s.text){auto q=v.pixel(s.camera,t.center);if(!std::isfinite(q.x())||!std::isfinite(q.y()))continue;p.setPen(t.color);auto bounds=p.fontMetrics().boundingRect(QRect(0,0,300,200),t.alignment,t.text);p.drawText(QRectF(q,QSizeF(bounds.size())),t.alignment,t.text);}
    p.restore();
    if(s.legend.visible&&!s.legendEntries.empty()){
        p.save();p.setFont(s.legend.font);QFontMetrics fm(p.font());const int row=fm.height()+4;
        const int count=std::min<int>(s.legendEntries.size(),std::max(0,int((rect.height()-10-s.legend.padding.top()-s.legend.padding.bottom())/row)));
        if(count){int width=0;for(int i=0;i<count;++i)width=std::max(width,fm.horizontalAdvance(s.legendEntries[i].name));width=std::min(width+34+s.legend.padding.left()+s.legend.padding.right(),int(rect.width()-10));
            QRectF box(rect.right()-width-5,rect.top()+5,width,count*row+s.legend.padding.top()+s.legend.padding.bottom());p.setPen(s.legend.border);p.setBrush(s.legend.background);p.drawRect(box);
            for(int i=0;i<count;++i){double x=box.left()+s.legend.padding.left(),y=box.top()+s.legend.padding.top()+i*row;p.setPen(s.legendEntries[i].pen);p.drawLine(QPointF(x,y+row/2.),QPointF(x+24,y+row/2.));p.setPen(s.legend.foreground);p.drawText(QRectF(x+30,y,width-30,row),Qt::AlignVCenter,fm.elidedText(s.legendEntries[i].name,Qt::ElideRight,std::max(0,width-30-s.legend.padding.right())));}
        }p.restore();
    }
    if(!s.axes)return;
    if(layout->decorations){paintAxisDecorations(p,*layout->decorations,v.logical);return;}
    p.save();p.setPen(s.foreground);p.drawRect(rect);
    int labelWidth=layout->labelWidth;
    auto centeredLabel=[&](double x,double y,int width){return QRectF(std::clamp(x-width/2.,0.,std::max(0.,double(v.logical.width()-width))),y,width,19);};
    for(const auto&t:layout->x){auto q=v.pixel(s.camera,{t.value,s.camera.y.range.lower});p.drawLine(q,q+QPointF(0,5));p.drawText(centeredLabel(q.x(),q.y()+6,labelWidth),Qt::AlignHCenter,t.label);}
    for(const auto&t:layout->y){auto q=v.pixel(s.camera,{s.camera.x.range.lower,t.value});p.drawLine(q,q-QPointF(5,0));p.drawText(QRectF(0,q.y()-9,rect.left()-7,18),Qt::AlignRight,t.label);}
    p.drawText(QRectF(rect.left(),rect.bottom()+27,rect.width(),20),Qt::AlignCenter,s.xLabel);
    p.save();p.translate(12,rect.center().y());p.rotate(-90);p.drawText(QRectF(-rect.height()/2,-10,rect.height(),20),Qt::AlignCenter,s.yLabel);p.restore();
    if(s.upperTicks){
        for(const auto&t:layout->upper){auto q=v.pixel(s.camera,{t.value,s.camera.y.range.upper});q.setY(rect.top());p.drawLine(q,q-QPointF(0,5));p.drawText(centeredLabel(q.x(),q.y()-25,labelWidth),Qt::AlignHCenter,t.label);}
        p.drawText(QRectF(rect.left(),rect.top()-45,rect.width(),19),Qt::AlignCenter,s.upperLabel);
    }
    if(s.map&&s.embeddedColorbar&&s.horizontalColorbar){
        const auto&pal=paletteTable(s.palette);QRectF bar(rect.left(),42,rect.width(),14);
        for(int i=0;i<350;++i)p.fillRect(QRectF(bar.left()+i*bar.width()/350,bar.top(),bar.width()/350+1/v.dpr,bar.height()),QColor::fromRgb(pal[i]));
        p.drawRect(bar);
        Axis ca{color,s.logColor};
        auto colorTick=[&](double value,double x){p.drawLine(QPointF(x,bar.top()),QPointF(x,bar.top()-4));p.drawText(centeredLabel(x,bar.top()-23,100),Qt::AlignHCenter,QString::number(value,'g',6));};
        colorTick(color.lower,bar.left());colorTick(color.upper,bar.right());
        double previous=bar.left();
        for(const auto&t:ticks(ca,std::max(2,int(bar.width()/100)))){double x=bar.left()+ca.fraction(t.value)*bar.width();if(x-previous<100||bar.right()-x<100)continue;colorTick(t.value,x);previous=x;}
        p.drawText(QRectF(bar.left(),0,bar.width(),18),Qt::AlignCenter,s.colorLabel);
    }else if(s.map&&s.embeddedColorbar){const auto&pal=paletteTable(s.palette);QRectF bar(rect.right()+8,rect.top(),12,rect.height());for(int i=0;i<350;++i){p.fillRect(QRectF(bar.left(),bar.bottom()-(i+1)*bar.height()/350,bar.width(),bar.height()/350+1/v.dpr),QColor::fromRgb(pal[i]));}p.drawRect(bar);p.drawText(QPointF(bar.right()+3,bar.top()+10),QString::number(color.upper,'g',4));p.drawText(QPointF(bar.right()+3,bar.bottom()),QString::number(color.lower,'g',4));}
    p.restore();
}
void paintSoftware(QPainter&p,const Scene&s,const Viewport&v,Range color,std::size_t scratch,const AxisLayout* layout,double* geometryMs){
    p.fillRect(QRectF(QPointF(),QSizeF(v.logical)),s.background);
    if(s.spectrum){paintSpectrumSoftware(p,s,v,scratch,geometryMs);return;}
    if(s.map){auto image=softwareMap(s,v,color,scratch,geometryMs);if(!v.physicalPlot.isEmpty()&&image.isNull())throw std::bad_alloc();p.drawImage(v.logicalPlot(),image);}
    else if(s.source){
        p.save();
        p.setClipRect(v.logicalPlot());
        auto current=s.traces.cbegin();
        const auto end=s.traces.cend();
        bool tryRaster=true;
        while(current!=end){
            if(tryRaster&&current->width>1){
                const auto next=std::find_if(current,end,[](const Trace& trace){return trace.width<=1;});
                if(paintNativeStrokeBand(p,s,v,scratch,&*current,&*current+(next-current))){
                    current=next;
                    continue;
                }
                tryRaster=false;
            }
            const auto& trace=*current++;
            if(!trace.validFor(*s.source))continue;
            const auto& observation=s.source->record(trace.epoch);
            const bool thick=trace.width>1;
            QPen pen(trace.color,thick?trace.width:0,trace.style);
            const bool dashed=thick&&trace.style!=Qt::SolidLine;
            const double period=trace.style==Qt::DashLine?6.:9.;
            if(thick){
                pen.setCapStyle(dashed?Qt::FlatCap:Qt::RoundCap);
                pen.setJoinStyle(Qt::RoundJoin);
                if(dashed){
                    const double unit=1./trace.width;
                    pen.setDashPattern(trace.style==Qt::DashLine?QList<qreal>{4*unit,2*unit}:
                                                                 QList<qreal>{4*unit,2*unit,unit,2*unit});
                }
            }
            p.setRenderHint(QPainter::Antialiasing,thick);
            p.setPen(pen);
            std::size_t first=0,last=observation.channels.size();
            if(thick){
                VelocityGrid grid(observation.velocityKmPerSecond);
                const auto bounds=grid.overlap(s.camera.x.range.lower,s.camera.x.range.upper);
                if(bounds.first==bounds.second)continue;
                const auto a=grid.channel(bounds.first),b=grid.channel(bounds.second-1);
                first=std::min(a,b);
                last=std::min(last,std::max(a,b)+2);
                if(first)--first;
            }
            QPolygonF line;
            line.reserve(2049);
            double phase=0.,nextPhase=0.;
            auto draw=[&]{
                if(line.size()<2)return;
                if(dashed){pen.setDashOffset(phase/trace.width);p.setPen(pen);}
                p.drawPolyline(line);
            };
            for(std::size_t i=first;i<last;++i){
                const auto point=v.pixel(s.camera,{observation.velocityKmPerSecond[i],s.source->sample(trace.epoch,i,trace.pol,s.normalized)});
                if(!std::isfinite(point.x())||!std::isfinite(point.y())){
                    draw();
                    line.clear();
                    phase=nextPhase=0.;
                    continue;
                }
                if(dashed&&!line.empty()){
                    const auto delta=point-line.back();
                    const double distance=std::hypot(delta.x(),delta.y());
                    nextPhase=std::isfinite(distance)?std::fmod(nextPhase+distance,period):0.;
                }
                line<<point;
                if(line.size()==2049){
                    draw();
                    line.clear();
                    line<<point;
                    phase=nextPhase;
                }
            }
            draw();
        }
        p.restore();
    }
    paintAxesAndOverlay(p,s,v,color,layout,scratch);
}
} // namespace rt4plot
