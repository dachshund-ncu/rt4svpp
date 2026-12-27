#include "chart.h"
#include <QApplication>
#include <QResizeEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <QTimer>
#include <utility>
#include <QImageWriter>
#include <QPainter>
#include <QPdfWriter>
#include <QPageSize>
#include <QScopeGuard>

namespace rt4plot {
std::size_t SeriesData::bound(double key,bool upper)const {
    std::size_t a=0,b=count_;while(a<b){auto m=a+(b-a)/2;auto x=at(m).key;if(x<key||(upper&&x==key))a=m+1;else b=m;}return a;
}
SeriesData::Iterator SeriesData::findBegin(double key,bool expanded)const{auto i=sorted_?bound(key,false):0;if(expanded&&i)--i;return {this,i};}
SeriesData::Iterator SeriesData::findEnd(double key,bool expanded)const{auto i=sorted_?bound(key,true):count_;if(expanded&&i<count_)++i;return {this,i};}

void Series::setData(QVector<double> keys,QVector<double> values,bool sorted)
{
    auto points=std::make_shared<std::vector<Point>>();
    const auto n=std::min(keys.size(),values.size());points->reserve(n);
    for(qsizetype i=0;i<n;++i)points->push_back({keys[i],values[i]});
    if(!sorted)std::stable_sort(points->begin(),points->end(),[](auto a,auto b){return a.key<b.key;});
    setStableSource(points->size(),[points](std::size_t i){return points->at(i);});
}
void Series::setNative(const DatasetView& view,std::size_t epoch,Polarization pol,bool normalized,bool residentOnly)
{
    if(epoch>=view.size()){data_.clear();native_.reset();return;}
    const auto g=view.generation(),owner=view.revisions()->owner;
    const auto n=view.record(epoch).channels.size();
    bool ascending=view.record(epoch).velocityKmPerSecond.front()<view.record(epoch).velocityKmPerSecond.back();
    native_=Native{&view,{epoch,pol,Qt::blue,g,owner},normalized};
    native_->trace.residentOnly=residentOnly;
    data_.set(n,[&view,epoch,pol,normalized,g,n,ascending](std::size_t i){
        if(g!=view.generation()||epoch>=view.size()||i>=n)return Point{NAN,NAN};
        auto channel=ascending?i:n-1-i;
        return Point{view.record(epoch).velocityKmPerSecond[channel],view.sample(epoch,channel,pol,normalized)};
    });
}
ErrorSeries::ErrorSeries(Chart* chart):QObject(chart){chart->addErrorSeries(this);}
void ErrorSeries::setData(QVector<double> errors){auto p=std::make_shared<QVector<double>>(std::move(errors));setStableSource(p->size(),[p](std::size_t i){return ErrorPoint{(*p)[i],(*p)[i]};});}

ChartAxis::ChartAxis(Chart* chart,Side side):QObject(chart),chart_(chart),side_(side){}
void ChartAxis::setRange(const Range& range){if(!Range::validRange(range)||(log_&&range.lower<=0)||range_==range)return;range_=range;chart_->dirty_=true;emit rangeChanged(range_);}
void ChartAxis::setScaleType(ScaleType type){log_=type==Logarithmic;if(log_&&range_.lower<=0)setRange({range_.upper>0?range_.upper*.001:.1,range_.upper>0?range_.upper:1});chart_->dirty_=true;}
double ChartAxis::pixelToCoord(double p)const{auto r=chart_->axisRect()->rect();const bool h=side_==Top||side_==Bottom;double f=h?(p-r.left())/std::max(1,r.width()):(r.bottom()-p)/std::max(1,r.height());return Axis{range_,log_}.coord(f);}
double ChartAxis::coordToPixel(double c)const{auto r=chart_->axisRect()->rect();auto f=Axis{range_,log_}.fraction(c);return side_==Top||side_==Bottom?r.left()+r.width()*f:r.bottom()-r.height()*f;}
void ChartAxis::moveRange(double delta){setRange(range_.lower+delta,range_.upper+delta);}
void ChartAxis::scaleRange(double factor,double center){Axis axis{range_,log_};axis.zoom(factor,axis.fraction(center));setRange(axis.range);}
std::vector<Tick> ChartAxis::tickValues(QSize size)const{
    const auto units=side_==Left||side_==Right?size.height():size.width();
    const int count=std::clamp(std::min(ticker_->tickCount(),std::max(2,units/(side_==Left||side_==Right?20:35))),2,20);
    auto result=ticker_->generate(range_,log_,count);
    if(ticker_->usesAxisNumberFormat()){
        int digits=precision_;
        if(!format_.startsWith('f')&&range_.span()>0){
            const double magnitude=std::max(std::abs(range_.lower),std::abs(range_.upper));
            if(magnitude>range_.span())digits=std::clamp(std::max(digits,int(std::ceil(std::log10(magnitude)-std::log10(range_.span())))+2),1,17);
        }
        const char format=format_.startsWith('f')?'f':format_.startsWith('e')?'e':'g';
        for(auto& t:result)t.label=QString::number(t.value,format,digits);
    }
    return result;
}
QList<double> ChartAxis::tickVector()const{QList<double> out;for(auto t:tickValues(chart_->size()))out.append(t.value);return out;}
QStringList ChartAxis::tickVectorLabels()const{QStringList out;for(auto t:tickValues(chart_->size()))out.append(t.label);return out;}
AxisDecoration ChartAxis::decoration(QRect plot,QSize size)const{
    AxisDecoration a;a.side=side_==Left?AxisSide::Left:side_==Right?AxisSide::Right:side_==Top?AxisSide::Top:AxisSide::Bottom;
    a.rect=plot;a.spine=spine_;a.majorPen=tick_;a.minorPen=subtick_;a.tickFont=a.labelFont=chart_->font();a.label=label_;
    a.majorIn=majorIn_;a.minorIn=minorIn_;a.majorOut=majorOut_;a.minorOut=minorOut_;
    a.tickColor=tickColor_;a.labelColor=labelColor_;a.scientificPowers=true;a.abbreviatePowers=log_;
    a.tickPadding=side_==Left?5:3;a.labelPadding=side_==Left?10:side_==Top?6:3;
    const auto values=tickValues(size);
    const bool horizontal=side_==Top||side_==Bottom;
    auto pos=[&](double d){auto f=Axis{range_,log_}.fraction(d);return horizontal?plot.left()+plot.width()*f:plot.bottom()-plot.height()*f;};
    for(auto t:values)a.major.push_back({pos(t.value),labels_?t.label:QString{}});
    if(minor_){
        if(log_){
            const int lo=int(std::floor(std::log10(range_.lower))),hi=int(std::floor(std::log10(range_.upper)));
            if(hi-lo<21)for(int exp=lo;exp<=hi;++exp)for(int i=2;i<10;++i){double d=i*std::pow(10.,exp);if(d>range_.lower&&d<range_.upper)a.minor.push_back(pos(d));}
        }else if(values.size()>1){
            double step=values[1].value-values[0].value;
            if(step>0)for(double x=values.front().value-step;x<range_.upper;x+=step){
                for(int i=1;i<5;++i){double d=x+i*step/5;if(d>range_.lower&&d<range_.upper)a.minor.push_back(pos(d));}
                if(x+step==x)break;
            }
        }
    }
    return a;
}
ChartAxis* ChartArea::axis(ChartAxis::Side s)const{return s==ChartAxis::Left?chart_->yAxis:s==ChartAxis::Right?chart_->yAxis2:s==ChartAxis::Top?chart_->xAxis2:chart_->xAxis;}
LineAnnotation::LineAnnotation(Chart* c):Annotation(c){c->addAnnotation(this);}
void LineAnnotation::append(Scene& s)const{
    if(!shown)return;
    QPointF a=p1.coords,b=p2.coords;
    if(infinite){if(a.x()==b.x()){a.setY(s.camera.y.range.lower);b.setY(s.camera.y.range.upper);}else if(a.y()==b.y()){a.setX(s.camera.x.range.lower);b.setX(s.camera.x.range.upper);}}
    // Axis-spanning annotations deliberately use finite viewport endpoints.
    if(a.x()==b.x()){a.setY(std::clamp(a.y(),s.camera.y.range.lower,s.camera.y.range.upper));b.setY(std::clamp(b.y(),s.camera.y.range.lower,s.camera.y.range.upper));}
    else if(a.y()==b.y()){a.setX(std::clamp(a.x(),s.camera.x.range.lower,s.camera.x.range.upper));b.setX(std::clamp(b.x(),s.camera.x.range.lower,s.camera.x.range.upper));}
    s.segments.push_back({a,b,pen.color(),pen.style(),std::max(1.,pen.widthF())});
}
TextAnnotationItem::TextAnnotationItem(Chart* c):Annotation(c){c->addAnnotation(this);}
void TextAnnotationItem::append(Scene& s)const{if(shown)s.text.push_back({p.coords,text,pen.color(),alignment});}
namespace { ResourceManager& defaultManager(){static ResourceManager m;return m;} }
Chart::Chart(QWidget* parent,ResourceManager* resources,Scene* scene,BackendChoice backend):QWidget(parent),scene_(scene?*scene:ownedScene_),resources_(resources?resources:&defaultManager())
{
    if(!scene){scene_.map=false;scene_.exactColor=false;}scene_.embeddedColorbar=false;scene_.background=background_;
    xAxis=new ChartAxis(this,ChartAxis::Bottom);yAxis=new ChartAxis(this,ChartAxis::Left);xAxis2=new ChartAxis(this,ChartAxis::Top);yAxis2=new ChartAxis(this,ChartAxis::Right);
    xAxis2->setVisible(false);yAxis2->setVisible(false);xAxis2->grid()->setVisible(false);yAxis2->grid()->setVisible(false);legend=&legend_;legend->style.font=font();
    host_=new RenderHost(scene_,*resources_,backend,this);
    auto* l=new QVBoxLayout(this);l->setContentsMargins(0,0,0,0);l->addWidget(host_);
    host_->setViewportLayout([this](QSize s,double dpr){return layout(s,dpr);});
    host_->setAxisDecorations([this](const Viewport& v){std::vector<AxisDecoration> out;for(auto* axis:{xAxis,yAxis,xAxis2,yAxis2})if(axis->visible())out.push_back(axis->decoration(v.logicalPlot().toRect(),v.logical));return out;});
    host_->frameCompleted=[this](const FrameMetrics&){emit afterReplot();};
    host_->inputHandler=[this](QWidget*,QEvent* e){
        switch(e->type()){
        case QEvent::MouseButtonPress:case QEvent::MouseButtonDblClick:case QEvent::MouseButtonRelease:case QEvent::MouseMove:case QEvent::Wheel:case QEvent::KeyPress:case QEvent::ToolTip:case QEvent::ContextMenu:
            QCoreApplication::sendEvent(this,e);return true;
        case QEvent::Hide:case QEvent::UngrabMouse:panning_=selecting_=false;if(rubber_)rubber_->hide();
            if(e->type()==QEvent::UngrabMouse)QCoreApplication::sendEvent(this,e); // cancel consumer gesture too
            break;
        default:break;
        }return false;
    };
    clickTimer_=new QTimer(this);
    clickTimer_->setSingleShot(true);
    clickTimer_->setTimerType(Qt::PreciseTimer);
    connect(clickTimer_, &QTimer::timeout, this, &Chart::finishClick);
    rubber_=new QRubberBand(QRubberBand::Rectangle,this);
    setFocusPolicy(Qt::StrongFocus);setMouseTracking(true);setCursor(Qt::CrossCursor);
    setMinimumSize(60,60);
    connect(xAxis,&ChartAxis::rangeChanged,xAxis2,qOverload<const Range&>(&ChartAxis::setRange));
    connect(yAxis,&ChartAxis::rangeChanged,yAxis2,qOverload<const Range&>(&ChartAxis::setRange));
}
Chart::~Chart(){delete host_;host_=nullptr;}
Series* Chart::addGraph(){auto* s=new Series(this);graphs_.append(s);return s;}
void Chart::removeGraph(int i){if(i<0||i>=graphs_.size())return;auto* g=graphs_.takeAt(i);for(auto* e:errors_)if(e->series==g)e->series=nullptr;delete g;dirty_=true;}
void Chart::removeGraph(Series* s){removeGraph(graphs_.indexOf(s));}
void Chart::clearGraphs(){while(!graphs_.isEmpty())removeGraph(graphs_.size()-1);replot();}
QList<Series*> Chart::selectedGraphs()const{QList<Series*> result;for(auto* g:graphs_)if(!g->selection().empty())result.append(g);return result;}
void Chart::addErrorSeries(ErrorSeries* e){errors_.append(e);}
void Chart::removePlottable(ErrorSeries* e){errors_.removeAll(e);delete e;}
void Chart::addAnnotation(Annotation* a){annotations_.append(a);}
void Chart::setBackground(QColor color){background_=color.alpha()?color:QColor("#252525");dirty_=true;}
void Chart::rescaleAxes(){
    double lo=INFINITY,hi=-INFINITY,bot=INFINITY,top=-INFINITY;
    for(auto* g:graphs_)if(g->visible())for(int i=0;i<g->data()->size();++i){auto q=g->data()->at(i);if(!std::isfinite(q.key)||!std::isfinite(q.value))continue;lo=std::min(lo,q.key);hi=std::max(hi,q.key);bot=std::min(bot,q.value);top=std::max(top,q.value);}
    auto fit=[](ChartAxis* a,double lo,double hi,bool coordinate){if(!std::isfinite(lo)||!std::isfinite(hi))return;if(lo==hi){double d=coordinate?.5:std::max(.5,std::abs(lo)*.05);lo-=d;hi+=d;}a->setRange(lo,hi);};
    fit(xAxis,lo,hi,true);fit(yAxis,bot,top,false);
}
QMargins Chart::naturalMargins(QSize size) const{
    QFontMetrics fm(font());auto margin=area_.minimum_;
    auto height=[&](ChartAxis* axis){return axis->visible()?(axis->tickLabels()?fm.height()+5:0)+(!axis->label().isEmpty()?fm.height()+6:0)+6:0;};
    int width=0;for(auto t:yAxis->tickValues(size))width=std::max(width,fm.horizontalAdvance(t.label));
    margin.setLeft(std::max(margin.left(),width+10+(!yAxis->label().isEmpty()?fm.height()+10:0)));
    margin.setBottom(std::max(margin.bottom(),height(xAxis)));margin.setTop(std::max(margin.top(),height(xAxis2)));
    return margin;
}
void Chart::shareHorizontalMargins(const QList<Chart*>& charts){
    auto group=std::make_shared<QList<QPointer<Chart>>>();
    for(auto* chart:charts)group->append(chart);
    for(auto* chart:charts)chart->marginGroup_=group;
}
Viewport Chart::layout(QSize size,double dpr,bool synchronize){
    auto margin=naturalMargins(size);
    if(marginGroup_)for(auto chart:*marginGroup_)if(chart&&chart!=this){
        auto other=chart->naturalMargins(chart->size());margin.setLeft(std::max(margin.left(),other.left()));margin.setRight(std::max(margin.right(),other.right()));
    }
    const auto previous=area_.margins_;area_.margins_=margin;
    if(synchronize&&marginGroup_&&(previous.left()!=margin.left()||previous.right()!=margin.right()))
        for(auto chart:*marginGroup_)if(chart&&chart!=this&&chart->isVisible())chart->host()->requestFrame();
    auto r=QRect(QPoint(),size).marginsRemoved(margin);if(r.width()<1||r.height()<1)r=QRect(std::min(size.width(),margin.left()),std::min(size.height(),margin.top()),0,0);area_.rect_=r;
    return {size,dpr,QRect(qRound(r.x()*dpr),qRound(r.y()*dpr),qRound(r.width()*dpr),qRound(r.height()*dpr)),QRectF(r)};
}
void Chart::rebuildScene(){
    scene_.camera={Axis{xAxis->range(),xAxis->scaleType()==ChartAxis::Logarithmic},Axis{yAxis->range(),yAxis->scaleType()==ChartAxis::Logarithmic}};
    scene_.foreground=xAxis->tickColor_;scene_.background=background_;
    if(scene_.map){dirty_=false;return;}
    scene_.source=nullptr;scene_.traces.clear();scene_.polylines.clear();scene_.segments.clear();scene_.markers.clear();scene_.text.clear();scene_.legendEntries.clear();scene_.legend=legend->style;
    for(auto* g:graphs_)if(g->visible()&&!g->data()->empty()){
        auto* data=g->data();auto native=g->native();bool gpuLine=false;
        if(native&&native->trace.validFor(*native->view)&&g->lineStyle()==Series::Connected&&(g->pen().style()==Qt::SolidLine||g->pen().style()==Qt::DashLine||g->pen().style()==Qt::DashDotLine)&&(!scene_.source||(scene_.source==native->view&&scene_.normalized==native->normalized))){
            scene_.source=native->view;scene_.normalized=native->normalized;auto t=native->trace;t.color=g->pen().color();t.style=g->pen().style();t.width=std::max(1.,g->pen().widthF());scene_.traces.push_back(t);gpuLine=true;
        }
        Polyline p;p.count=data->size();p.revision=data->revision();p.persistent=data->persistent();p.point=[data=*data](std::size_t i){auto pt=data.at(i);return QPointF(pt.key,pt.value);};
        p.sorted=data->sorted();p.connected=!gpuLine&&g->lineStyle()==Series::Connected;p.color=g->pen().color();p.width=std::max(1.,g->pen().widthF());p.style=g->pen().style();
        if(g->scatterStyle().shape()!=MarkerStyle::None){p.markerRadius=g->scatterStyle().size()/2;p.markerColor=g->scatterStyle().color;}
        for(auto* e:errors_)if(e->series==g&&e->visible()&&e->data()->size()){auto* errors=e->data();p.uncertainty=[errors=*errors](std::size_t i){auto e=errors.at(i);return QPointF(e.errorMinus,e.errorPlus);};p.uncertaintyRevision=errors->revision();p.persistent=p.persistent&&errors->persistent();p.errorColor=e->pen.color();p.whisker=e->whisker;break;}
        if(p.connected||p.markerRadius>0||p.uncertainty)scene_.polylines.push_back(std::move(p));
        if((!g->observationAt || g->lineStyle()==Series::Connected || g->scatterStyle().shape()!=MarkerStyle::None) && !g->selection().empty()&&g->selection().index<data->size()){auto q=data->at(g->selection().index);if(std::isfinite(q.key)&&std::isfinite(q.value))scene_.markers.push_back({{q.key,q.value},g->selectionPen.color(),g->selectionRadius});}
        if(!g->name().isEmpty())scene_.legendEntries.push_back({g->name(),g->pen()});
    }
    for(auto* a:annotations_)a->append(scene_);
    // Numeric grid lines use the same tick positions as the axis.
    for(auto* a:{xAxis,yAxis})if(a->grid()->shown)for(auto t:a->tickValues(size())){
        auto xr=xAxis->range(),yr=yAxis->range();auto pen=a->grid()->pen;
        if(a==xAxis)scene_.segments.push_back({{t.value,yr.lower},{t.value,yr.upper},pen.color(),pen.style(),1});
        else scene_.segments.push_back({{xr.lower,t.value},{xr.upper,t.value},pen.color(),pen.style(),1});
    }
    dirty_=false;
}
void Chart::replot(RefreshPriority priority){
    // The map's application callback maintains its exact camera/color
    // state. Other hidden charts need only mark a deferred publication.
    if(!isVisible()&&!scene_.map){dirty_=true;host_->requestFrame();return;}
    host_->beginPreparation();emit beforeReplot();rebuildScene();layout(size(),devicePixelRatioF());host_->endPreparation();host_->requestFrame();if(priority==Immediate&&isVisible())host_->canvas()->update();
}
void Chart::showEvent(QShowEvent* e){
    QWidget::showEvent(e);
    if(dirty_||scene_.map)replot();else host_->requestFrame();
}
void Chart::hideEvent(QHideEvent* e){
    finishClick();
    QWidget::hideEvent(e);
    // Primary workspace views retain resident resources subject to the
    // manager's activation pressure trim. Independent analysis tabs retain
    // their established delayed release policy.
    if(!scene_.map&&!retainHiddenSurface_)QTimer::singleShot(500,this,[this]{if(!isVisible()&&host_&&!retainHiddenSurface_)host_->releaseHiddenSurface();});
}
void Chart::collectObsolete(){
    // Release old provider captures on dataset/curve removal even if the
    // chart is hidden; no sample scan or native geometry preparation.
    if(!scene_.map)rebuildScene();
    host_->collectObsolete();dirty_=true;
}
QImage Chart::capture(){replot();if(dirty_&&!scene_.map)rebuildScene();return host_->capture();}
void Chart::resizeEvent(QResizeEvent* e){QWidget::resizeEvent(e);replot();}
void Chart::wheelEvent(QWheelEvent* e){
    if(!interactions_.testFlag(Zoom)){e->ignore();return;}auto r=area_.rect();auto pos=e->position();double factor=std::pow(.85,e->angleDelta().y()/120.);
    if(area_.rangeZoom().testFlag(Qt::Horizontal)&&pos.x()>=r.left()&&pos.x()<=r.right())xAxis->scaleRange(factor,xAxis->pixelToCoord(pos.x()));
    if(area_.rangeZoom().testFlag(Qt::Vertical)&&pos.y()>=r.top()&&pos.y()<=r.bottom())yAxis->scaleRange(factor,yAxis->pixelToCoord(pos.y()));
    replot();e->accept();
}
void Chart::confirmSingleClick(std::function<void()> action)
{
    pendingClick_ = std::move(action);
    clickTimer_->start(QApplication::doubleClickInterval());
}

void Chart::finishClick()
{
    clickTimer_->stop();
    if (auto action = std::exchange(pendingClick_, {})) action();
}

void Chart::mouseDoubleClickEvent(QMouseEvent*)
{
    pendingClick_ = {};
    clickTimer_->stop();
    clickCandidate_ = selecting_ = panning_ = false;
    rubber_->hide();
}

void Chart::mousePressEvent(QMouseEvent* e){
    finishClick();
    clickCandidate_ = e->button()==Qt::LeftButton && e->modifiers()==Qt::NoModifier;
    const auto rect=area_.rect();const auto pos=e->position();
    const bool inside=rect.contains(pos.toPoint());
    const bool horizontal=pos.x()>=rect.left()&&pos.x()<=rect.right();
    const bool vertical=pos.y()>=rect.top()&&pos.y()<=rect.bottom();
    if(!inside&&!horizontal&&!vertical)return;
    start_=last_=pos;dragAxes_={};
    if(horizontal&&area_.rangeDrag().testFlag(Qt::Horizontal))dragAxes_|=Qt::Horizontal;
    if(vertical&&area_.rangeDrag().testFlag(Qt::Vertical))dragAxes_|=Qt::Vertical;
    panning_=bool(dragAxes_)&&(e->button()==Qt::MiddleButton||
        (e->button()==Qt::LeftButton&&interactions_.testFlag(Drag)&&(!inside||selectionMode_==NoBox)));
    selecting_=inside&&e->button()==Qt::LeftButton&&!panning_;
    if(panning_)setCursor(Qt::ClosedHandCursor);
}
void Chart::mouseMoveEvent(QMouseEvent* e){
    auto p=e->position();
    if ((p-start_).manhattanLength()>=8) clickCandidate_=false;
    // A small left-button wobble is still a click. Do not pan the axes under it.
    if(panning_ && clickCandidate_ && interactions_.testFlag(Select)) return;
    if(panning_){
        auto move=[&](ChartAxis* a,double old,double now){auto before=a->pixelToCoord(old),after=a->pixelToCoord(now);auto r=a->range();if(a->scaleType()==ChartAxis::Logarithmic)a->setRange(r.lower*before/after,r.upper*before/after);else a->moveRange(before-after);};
        if(dragAxes_.testFlag(Qt::Horizontal))move(xAxis,last_.x(),p.x());
        if(dragAxes_.testFlag(Qt::Vertical))move(yAxis,last_.y(),p.y());
        last_=p;replot();
    }else if(selecting_&&selectionMode_==BoxZoom&&(p-start_).manhattanLength()>=8){rubber_->setGeometry(QRect(start_.toPoint(),p.toPoint()).normalized().intersected(area_.rect()));rubber_->show();}
    emit mouseMoveSignal(e);
}
void Chart::mouseReleaseEvent(QMouseEvent* e){
    const bool click=clickCandidate_ && e->button()==Qt::LeftButton &&
        area_.rect().contains(e->position().toPoint()) && (e->position()-start_).manhattanLength()<8 &&
        interactions_.testFlag(Select);
    if(panning_){
        panning_=false;
        setCursor(Qt::CrossCursor);
        if(click && area_.rect().contains(start_.toPoint()))selectAt(e->position());
        return;
    }
    if(!selecting_)return;
    selecting_=false;
    if(rubber_->isVisible()){auto r=rubber_->geometry();rubber_->hide();if(r.width()>=10&&r.height()>=10){xAxis->setRange(xAxis->pixelToCoord(r.left()),xAxis->pixelToCoord(r.right()));yAxis->setRange(yAxis->pixelToCoord(r.top()),yAxis->pixelToCoord(r.bottom()));replot();}}
    else if(click)selectAt(e->position());
}
void Chart::keyPressEvent(QKeyEvent* e){if(e->key()==Qt::Key_Escape){panning_=selecting_=false;rubber_->hide();setCursor(Qt::CrossCursor);}else QWidget::keyPressEvent(e);}
void Chart::selectAt(QPointF pixel){
    if(pointSelectionHandler_){pointSelectionHandler_(pixel);return;}
    Series* best=nullptr;int index=-1;double min=64;
    for(auto* g:graphs_){g->selection().clear();if(!g->visible()||!g->selectable())continue;auto* data=g->data();
        auto a=data->findBegin(xAxis->pixelToCoord(pixel.x()-8),true),b=data->findEnd(xAxis->pixelToCoord(pixel.x()+8),true);
        for(auto it=a;it!=b;++it){auto q=*it;double dx=xAxis->coordToPixel(q.key)-pixel.x(),dy=yAxis->coordToPixel(q.value)-pixel.y();double dist=dx*dx+dy*dy;if(dist<min){min=dist;best=g;index=int(it-data->constBegin());}}
    }
    if(best)best->setSelection({index});
    emit selectionChangedByUser();
    emit plotClicked({xAxis->pixelToCoord(pixel.x()),yAxis->pixelToCoord(pixel.y())});
    replot();
}
void Chart::renderToPainter(QPainter& painter,QSize size,double dpr){
    if(size.isEmpty()||dpr<=0)return;
    if(dirty_&&!scene_.map)rebuildScene();
    const auto oldRect=area_.rect_;const auto oldMargins=area_.margins_;
    const auto restore=qScopeGuard([&]{area_.rect_=oldRect;area_.margins_=oldMargins;});
    const auto v=layout(size,dpr,false);
    AxisLayout axes;axes.decorations.emplace();
    for(auto* a:{xAxis,yAxis,xAxis2,yAxis2})if(a->visible())axes.decorations->push_back(a->decoration(v.logicalPlot().toRect(),size));
    Scene snapshot=scene_;
    // Source callbacks and the authoritative model stay borrowed. Vector
    // targets also render line strokes, markers, axes and text directly.
    snapshot.camera={Axis{xAxis->range(),xAxis->scaleType()==ChartAxis::Logarithmic},Axis{yAxis->range(),yAxis->scaleType()==ChartAxis::Logarithmic}};
    paintSoftware(painter,snapshot,v,host_->lastFrame().colorRange,8*MiB,&axes);
}
QImage Chart::renderImage(QSize size,double dpr){
    if(size.isEmpty()||dpr<=0)return {};
    QImage image(QSize(qRound(size.width()*dpr),qRound(size.height()*dpr)),QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);image.setDotsPerMeterX(qRound(96*dpr/0.0254));image.setDotsPerMeterY(image.dotsPerMeterX());
    QPainter p(&image);renderToPainter(p,size,dpr);return image;
}
bool Chart::exportRaster(const QString& path,QSize size,double dpr){return renderImage(size,dpr).save(path);}
bool Chart::exportPdf(const QString& path,QSize size,int dpi){
    if(size.isEmpty()||dpi<=0)return false;
    QPdfWriter pdf(path);pdf.setResolution(dpi);pdf.setPageSize(QPageSize(QSizeF(size.width()*72./dpi,size.height()*72./dpi),QPageSize::Point));
    pdf.setPageMargins(QMarginsF());QPainter p(&pdf);if(!p.isActive())return false;
    renderToPainter(p,size);return p.end();
}
}
