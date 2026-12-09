#include "plot.h"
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
QRectF Viewport::logicalPlot()const{if(legacyQcpRect)return *legacyQcpRect;return {physicalPlot.x()/dpr,physicalPlot.y()/dpr,physicalPlot.width()/dpr,physicalPlot.height()/dpr};}
QPointF Viewport::pixel(const Camera& c,QPointF p)const {auto r=logicalPlot();return {r.left()+r.width()*c.x.fraction(p.x()),r.bottom()-(legacyQcpRect?1:0)-r.height()*c.y.fraction(p.y())};}
QPointF Viewport::coordinate(const Camera& c,QPointF p)const {auto r=logicalPlot();return {c.x.coord((p.x()-r.left())/r.width()),c.y.coord((r.bottom()-(legacyQcpRect?1:0)-p.y())/r.height())};}
QPointF Viewport::physicalCenter(const Camera& c,int x,int y)const {if(legacyQcpRect){auto r=*legacyQcpRect;return coordinate(c,{r.left()+(x+.5)*r.width()/physicalPlot.width(),r.top()+(y+.5)*r.height()/physicalPlot.height()});}return {c.x.coord((x+.5)/physicalPlot.width()),c.y.coord(1-(y+.5)/physicalPlot.height())};}
std::vector<Tick> ticks(Axis axis,int count) {
    std::vector<Tick> result;if(!axis.valid())return result;
    count=std::clamp(count,2,20);
    if(axis.logarithmic){
        int lo=int(std::ceil(std::log10(axis.range.lower))),hi=int(std::floor(std::log10(axis.range.upper)));
        int step=std::max(1,(hi-lo+count-1)/count);
        for(int i=lo;i<=hi;i+=step){double x=std::pow(10.,i);if(std::isfinite(x))result.push_back({x,QString::number(x,'g',6)});}
    } else {
        double n=axis.range.span()/count,dec=std::pow(10.,std::floor(std::log10(n)));
        if(dec>0&&std::isfinite(dec)){double q=n/dec, step=dec*(q<=1?1:q<=2?2:q<=5?5:10);
            double start=std::ceil(axis.range.lower/step)*step;
            for(int i=0;i<count+2;++i){double x=start+i*step;if(x>axis.range.upper)break;if(x>=axis.range.lower&&(result.empty()||x>result.back().value))result.push_back({x,QString::number(x,'g',15)});}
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
int colorIndex(double v,Range r,bool log){
    if(!std::isfinite(v))return -1;
    if(log)v=std::clamp(v,r.lower,r.upper);
    const double index=log?std::log(v/r.lower)*(349./std::log(r.upper/r.lower)):(v-r.lower)*(349./r.span());
    return !(index>0)?0:index>=349?349:int(index);
}
bool ResourceKey::operator==(const ResourceKey&k)const{return owner==k.owner&&generation==k.generation&&revision==k.revision&&index==k.index&&chunk==k.chunk&&pol==k.pol&&kind==k.kind;}
std::size_t KeyHash::operator()(const ResourceKey&k)const{
    std::size_t h=0;for(auto x:{k.owner,k.generation,k.revision,Id(k.index),Id(k.chunk),Id(k.pol),Id(k.kind)})h^=std::hash<Id>{}(x)+0x9e3779b9+(h<<6)+(h>>2);return h;
}
DatasetView::DatasetView():thread_(QThread::currentThread()),book_(std::make_shared<RevisionBook>()){book_->owner=nextIdentity();clear();}
DatasetView::~DatasetView(){clear();}
void DatasetView::checkThread()const{if(thread_!=QThread::currentThread())throw std::logic_error("Plot data accessed outside owner thread");}
void DatasetView::clear(){checkThread();data_=nullptr;book_->generation=nextIdentity();book_->display=nextIdentity();book_->payload=nextIdentity();book_->rows.clear();timeEdges_.clear();representatives_.clear();cells_.clear();axes_.clear();velocity_={};}
void DatasetView::publish(const spectral_container& d){
    checkThread();
    std::vector<double> times,edges;std::vector<std::size_t> representatives,cells,axes;
    std::vector<std::array<Id,polarizationCount>> rows(d.size());
    std::unordered_map<const double*,std::size_t> ids;Range extent;
    for(std::size_t i=0;i<d.size();++i){const auto&o=d.observation(i);if(times.empty()||o.mjd!=times.back()){times.push_back(o.mjd);representatives.push_back(i);}cells.push_back(times.size()-1);
        auto[it,_]=ids.emplace(o.velocityKmPerSecond.values().data(),ids.size());axes.push_back(it->second);
        VelocityGrid g(o.velocityKmPerSecond);if(!i)extent={g.edge(0),g.edge(g.size())};else{extent.lower=std::min(extent.lower,g.edge(0));extent.upper=std::max(extent.upper,g.edge(g.size()));}
    }
    if(!times.empty()){edges.resize(times.size()+1);edges.front()=times.front()-(times.size()==1?.5:(times[1]-times[0])/2);
        for(std::size_t i=1;i<times.size();++i)edges[i]=times[i-1]+(times[i]-times[i-1])/2;
        edges.back()=times.back()+(times.size()==1?.5:(times.back()-times[times.size()-2])/2);}
    data_=&d;book_->generation=nextIdentity();book_->display=nextIdentity();book_->payload=nextIdentity();book_->rows=std::move(rows);
    representatives_=std::move(representatives);cells_=std::move(cells);axes_=std::move(axes);timeEdges_=std::move(edges);velocity_=extent;
}
void DatasetView::rowsChanged(std::size_t epoch,unsigned mask){checkThread();for(unsigned p=0;p<4;++p)if(mask&(1u<<p))book_->rows.at(epoch)[p]=nextIdentity();book_->payload=nextIdentity();displayChanged();}
void DatasetView::displayChanged(){checkThread();book_->display=nextIdentity();}
const Observation& DatasetView::record(std::size_t i)const{checkThread();if(!data_)throw std::logic_error("Unpublished dataset");return data_->observation(i);}
ResourceKey DatasetView::sampleKey(std::size_t i,Polarization p,std::size_t c)const{return {book_->owner,book_->generation,book_->rows.at(i).at(p),i,c,p,ResourceKind::Sample};}
ResourceKey DatasetView::axisKey(std::size_t i,std::size_t c)const{return {book_->owner,book_->generation,0,axes_.at(i),c,0,ResourceKind::Axis};}
bool current(const ResourceKey&k,const RevisionBook&b){return k.owner==b.owner&&k.generation==b.generation&&(k.kind==ResourceKind::Axis||(k.index<b.rows.size()&&k.pol<4&&k.revision==b.rows[k.index][k.pol]));}
Range DatasetView::timeRange()const{return timeEdges_.empty()?Range{}:Range{timeEdges_.front(),timeEdges_.back()};}
Range DatasetView::timeCell(std::size_t e)const{auto i=cells_.at(e);return {timeEdges_[i],timeEdges_[i+1]};}
int DatasetView::epochAt(double t)const{if(timeEdges_.empty()||!(t>=timeEdges_.front()&&t<=timeEdges_.back()))return -1;return int(representatives_[std::min(representatives_.size()-1,std::size_t(std::upper_bound(timeEdges_.begin(),timeEdges_.end(),t)-timeEdges_.begin()-1))]);}
int DatasetView::channelAt(std::size_t e,double v)const{return VelocityGrid(record(e).velocityKmPerSecond).nearest(v);}
double DatasetView::sample(std::size_t e,std::size_t ch,Polarization p,bool n)const{
    const auto&o=record(e);double v=o.flux[p][ch],d=n?o.normalization[p]:1.;if(!std::isfinite(d)||d==0)return nan;v/=d;return std::isfinite(v)?v:nan;
}
std::optional<NativeHit> hit(const DatasetView&d,double t,double v,Polarization p,bool n){int e=d.epochAt(t);if(e<0)return {};int ch=d.channelAt(e,v);if(ch<0)return {};const auto&o=d.record(e);return NativeHit{std::size_t(e),std::size_t(ch),o.mjd,o.velocityKmPerSecond[ch],d.sample(e,ch,p,n),d.generation(),d.revisions()->owner};}
void Interaction::select(const DatasetView&d,QPointF p,Polarization pol,bool n){selection=hit(d,p.x(),p.y(),pol,n);}
void Interaction::move(const DatasetView&d,QPointF p,Polarization pol,bool n){hover=hit(d,p.x(),p.y(),pol,n);}
void Interaction::selectNative(const DatasetView&d,std::size_t e,std::size_t c,Polarization p,bool n){if(e>=d.size()){selection.reset();return;}const auto&o=d.record(e);if(c>=o.channels.size()){selection.reset();return;}selection=NativeHit{e,c,o.mjd,o.velocityKmPerSecond[c],d.sample(e,c,p,n),d.generation(),d.revisions()->owner};}
void Interaction::refresh(const DatasetView&d,Polarization p,bool n){for(auto* h:{&selection,&hover}){if(!*h)continue;auto&v=**h;if(v.generation!=d.generation()||v.owner!=d.revisions()->owner||v.epoch>=d.size()||v.channel>=d.record(v.epoch).channels.size()){h->reset();continue;}v.value=d.sample(v.epoch,v.channel,p,n);}}
Range ColorStats::range(bool log)const{
    if(!finite)return log?Range{.1,1}:Range{0,1};
    double lo=floor,hi=percentile;
    if(log&&lo==0)lo=hi>0?std::max(hi*1e-3,1e-280):.1;
    if(hi<=lo)hi=lo+std::max(lo*.1,1e-12);
    Range r{lo,hi};return r.valid()&&(!log||lo>0)&&r.lower> -1e250&&r.upper<1e250&&r.span()>1e-280&&r.span()<1e250&&!(r.lower>0&&std::isinf(r.upper/r.lower))&&!(r.upper<0&&std::isinf(r.lower/r.upper))?r:(log?Range{.1,1}:Range{0,1});
}
QImage softwareMap(const Scene&s,const Viewport&v,Range color,std::size_t scratch){
    auto size=v.physicalPlot.size();QImage image(size,QImage::Format_ARGB32_Premultiplied);if(image.isNull())return image;image.fill(Qt::transparent);
    if(!s.source||!s.source->size())return image;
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
    for(int y=0;y<size.height();++y){auto*row=reinterpret_cast<QRgb*>(image.scanLine(y));
        const Observation* previous=nullptr;QRgb colorValue=0;
        for(int x=0;x<size.width();++x){const auto&col=columns[x];if(col.observation!=previous){previous=col.observation;colorValue=0;if(previous){int ch=col.mapping?(*col.mapping)[y]:VelocityGrid(previous->velocityKmPerSecond).nearest(velocities[y]);if(ch>=0){double value=previous->flux[s.pol][ch]/col.divisor;int idx=colorIndex(value,color,s.logColor);if(idx>=0)colorValue=lut[idx];}}}row[x]=colorValue;}
    }return image;
}
AxisLayout prepareAxes(const Scene&s,const Viewport&v,const QFont&font){
    AxisLayout a;if(!s.axes&&!s.grid)return a;auto r=v.logicalPlot();QFontMetrics metrics(font);
    a.x=ticks(s.camera.x);int longest=60;for(auto t:a.x)longest=std::max(longest,metrics.horizontalAdvance(t.label)+12);
    a.labelWidth=longest;a.x=ticks(s.camera.x,std::max(2,int(r.width()/longest)));a.y=ticks(s.camera.y,std::max(2,int(r.height()/std::max(36,metrics.height()*3))));return a;
}
void paintAxesAndOverlay(QPainter&p,const Scene&s,const Viewport&v,Range color,const AxisLayout* layout){
    AxisLayout local;if(!layout){local=prepareAxes(s,v,p.font());layout=&local;}
    auto rect=v.logicalPlot();p.save();p.setPen(s.foreground);p.setClipRect(rect);
    if(s.grid){QColor grid=s.foreground;grid.setAlpha(55);p.setPen(grid);for(auto t:layout->x) {auto q=v.pixel(s.camera,{t.value,s.camera.y.range.lower});p.drawLine(QPointF(q.x(),rect.top()),QPointF(q.x(),rect.bottom()));}for(auto t:layout->y){auto q=v.pixel(s.camera,{s.camera.x.range.lower,t.value});p.drawLine(QPointF(rect.left(),q.y()),QPointF(rect.right(),q.y()));}}
    for(const auto& line:s.polylines){if(!line.point)continue;p.setPen(QPen(line.color,0));QPolygonF points;points.reserve(2049);for(std::size_t i=0;i<line.count;++i){auto q=v.pixel(s.camera,line.point(i));if(!std::isfinite(q.x())||!std::isfinite(q.y())){if(points.size()>1)p.drawPolyline(points);points.clear();continue;}points<<q;if(points.size()==2049){p.drawPolyline(points);auto last=points.back();points.clear();points<<last;}}if(points.size()>1)p.drawPolyline(points);}
    auto draw=[&](QPointF a,QPointF b,QColor c){auto x=v.pixel(s.camera,a),y=v.pixel(s.camera,b);if(std::isfinite(x.x())&&std::isfinite(x.y())&&std::isfinite(y.x())&&std::isfinite(y.y())){p.setPen(c);p.drawLine(x,y);}};
    for(auto l:s.segments)draw(l.a,l.b,l.color);
    for(auto b:s.errors){draw({b.center.x(),b.center.y()-b.minus},{b.center.x(),b.center.y()+b.plus},b.color);for(double y:{b.center.y()-b.minus,b.center.y()+b.plus}){auto q=v.pixel(s.camera,{b.center.x(),y});p.drawLine(q-QPointF(3,0),q+QPointF(3,0));}}
    for(auto a:s.markers){auto q=v.pixel(s.camera,a.center);p.setPen(a.color);p.setBrush(a.color);p.drawEllipse(q,a.radius,a.radius);p.setBrush(Qt::NoBrush);}
    for(auto a:s.rectangles){p.setPen(a.color);p.drawRect(QRectF(v.pixel(s.camera,a.coords.topLeft()),v.pixel(s.camera,a.coords.bottomRight())).normalized());}
    if(s.interaction.selection){auto h=*s.interaction.selection;auto q=v.pixel(s.camera,{h.mjd,h.velocity});p.setPen(QColor(255,255,255,200));p.drawLine(QPointF(q.x(),rect.top()),QPointF(q.x(),rect.bottom()));p.drawLine(QPointF(rect.left(),q.y()),QPointF(rect.right(),q.y()));
        if(s.map&&s.source&&h.epoch<s.source->size()&&h.channel<s.source->record(h.epoch).channels.size()){auto tr=s.source->timeCell(h.epoch);VelocityGrid g(s.source->record(h.epoch).velocityKmPerSecond);auto row=g.row(h.channel);p.drawRect(QRectF(v.pixel(s.camera,{tr.lower,g.edge(row)}),v.pixel(s.camera,{tr.upper,g.edge(row+1)})).normalized());}}
    p.restore();if(!s.axes)return;
    p.save();p.setPen(s.foreground);p.drawRect(rect);
    int labelWidth=layout->labelWidth;for(const auto&t:layout->x){auto q=v.pixel(s.camera,{t.value,s.camera.y.range.lower});p.drawLine(q,q+QPointF(0,5));p.drawText(QRectF(q.x()-labelWidth/2,q.y()+6,labelWidth,19),Qt::AlignHCenter,t.label);}
    for(const auto&t:layout->y){auto q=v.pixel(s.camera,{s.camera.x.range.lower,t.value});p.drawLine(q,q-QPointF(5,0));p.drawText(QRectF(0,q.y()-9,rect.left()-7,18),Qt::AlignRight,t.label);}
    p.drawText(QRectF(rect.left(),rect.bottom()+27,rect.width(),20),Qt::AlignCenter,s.xLabel);
    p.save();p.translate(12,rect.center().y());p.rotate(-90);p.drawText(QRectF(-rect.height()/2,-10,rect.height(),20),Qt::AlignCenter,s.yLabel);p.restore();
    if(s.map){const auto&pal=paletteTable(s.palette);QRectF bar(rect.right()+8,rect.top(),12,rect.height());for(int i=0;i<350;++i){p.fillRect(QRectF(bar.left(),bar.bottom()-(i+1)*bar.height()/350,bar.width(),bar.height()/350+1/v.dpr),QColor::fromRgb(pal[i]));}p.drawRect(bar);p.drawText(QPointF(bar.right()+3,bar.top()+10),QString::number(color.upper,'g',4));p.drawText(QPointF(bar.right()+3,bar.bottom()),QString::number(color.lower,'g',4));}
    p.restore();
}
void paintSoftware(QPainter&p,const Scene&s,const Viewport&v,Range color,std::size_t scratch,const AxisLayout* layout){
    p.fillRect(QRectF(QPointF(),QSizeF(v.logical)),s.background);
    if(s.map){auto image=softwareMap(s,v,color,scratch);if(!v.physicalPlot.isEmpty()&&image.isNull())throw std::bad_alloc();p.drawImage(v.logicalPlot(),image);}
    else if(s.source){p.save();p.setClipRect(v.logicalPlot());for(const auto&t:s.traces){if(!t.validFor(*s.source))continue;auto&o=s.source->record(t.epoch);p.setPen(QPen(t.color,0));QPolygonF line;line.reserve(2049);
      for(std::size_t i=0;i<o.channels.size();++i){auto q=v.pixel(s.camera,{o.velocityKmPerSecond[i],s.source->sample(t.epoch,i,t.pol,s.normalized)});if(!std::isfinite(q.x())||!std::isfinite(q.y())){if(line.size()>1)p.drawPolyline(line);line.clear();continue;}line<<q;if(line.size()==2049){p.drawPolyline(line);auto last=line.back();line.clear();line<<last;}}
      if(line.size()>1)p.drawPolyline(line);}
      p.restore();}
    paintAxesAndOverlay(p,s,v,color,layout);
}
} // namespace rt4plot
