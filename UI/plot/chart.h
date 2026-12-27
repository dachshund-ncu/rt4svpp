#ifndef RT4PLOT_CHART_H
#define RT4PLOT_CHART_H

#include "renderer.h"
#include <QFlags>
#include <QSharedPointer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QFontMetrics>
#include <QRubberBand>
#include <QList>
#include <limits>
#include <cmath>
#include <algorithm>

namespace rt4plot {
class Chart;

// GUI-thread indexed provider. It owns only its accessor and, for tiny
// explicit annotations, optional point storage. Borrowed science is never
// converted into persistent rendering vectors.
struct Point {
    double key=0,value=0;
    const Point* operator->() const{return this;}
};
class SeriesData {
public:
    using Accessor=std::function<Point(std::size_t)>;
    int size()const{return int(count_);}
    bool empty()const{return count_==0;}
    Point at(std::size_t i)const{return i<count_&&access_?access_(i):Point{NAN,NAN};}
    void set(std::size_t count,Accessor access,bool sorted=true,bool persistent=false){count_=count;access_=std::move(access);sorted_=sorted;persistent_=persistent;revision_=nextIdentity();}
    void clear(){set(0,{});}
    bool sorted()const{return sorted_;}
    Id revision()const{return revision_;}
    bool persistent()const{return persistent_;}
    class Iterator {
    public:
        Iterator(const SeriesData* d,std::size_t i):d_(d),i_(i){}
        Point operator*()const{return d_->at(i_);}
        const Point* operator->()const{point_=d_->at(i_);return &point_;}
        Iterator& operator++(){++i_;return *this;}
        bool operator!=(const Iterator& o)const{return i_!=o.i_;}
        bool operator==(const Iterator& o)const{return i_==o.i_;}
        std::ptrdiff_t operator-(const Iterator& o)const{return std::ptrdiff_t(i_)-std::ptrdiff_t(o.i_);}
    private:
        const SeriesData* d_;std::size_t i_;mutable Point point_;
    };
    Iterator constBegin()const{return {this,0};}
    Iterator constEnd()const{return {this,count_};}
    Iterator begin()const{return constBegin();}
    Iterator end()const{return constEnd();}
    Iterator findBegin(double key,bool expanded=false)const;
    Iterator findEnd(double key,bool expanded=false)const;
private:
    std::size_t bound(double,bool)const;
    std::size_t count_=0;Accessor access_;bool sorted_=true,persistent_=false;Id revision_=0;
};
struct ErrorPoint { double errorMinus=0,errorPlus=0; };
class ErrorData {
public:
    int size()const{return int(count_);}
    ErrorPoint at(std::size_t i)const{return i<count_&&access_?access_(i):ErrorPoint{NAN,NAN};}
    void set(std::size_t count,std::function<ErrorPoint(std::size_t)> access,bool persistent=false){count_=count;access_=std::move(access);persistent_=persistent;revision_=nextIdentity();}
    Id revision()const{return revision_;}
    bool persistent()const{return persistent_;}
    void clear(){set(0,{});}
private:
    std::size_t count_=0;std::function<ErrorPoint(std::size_t)> access_;bool persistent_=false;Id revision_=0;
};
struct MarkerStyle {
    enum Shape{None,Disc};
    MarkerStyle()=default;
    MarkerStyle(Shape s,double size):shape_(s),size_(size){}
    MarkerStyle(Shape s,QColor c,double size):shape_(s),size_(size),color(c){}
    Shape shape()const{return shape_;}
    void setShape(Shape s){shape_=s;}
    void setSize(double s){size_=s;}
    double size()const{return size_;}
    Shape shape_=None;double size_=0;QColor color;
};
struct SelectedPoint {
    int index=-1;
    bool empty()const{return index<0;}
    void clear(){index=-1;}
};
class Series:public QObject {
    Q_OBJECT
public:
    enum LineStyle{Disconnected,Connected};
    explicit Series(QObject* parent=nullptr):QObject(parent){}
    int dataCount()const{return data_.size();}
    SeriesData* data(){return &data_;}
    const SeriesData* data()const{return &data_;}
    void setSource(std::size_t count,SeriesData::Accessor access,bool sorted=true){native_.reset();data_.set(count,std::move(access),sorted);}
    // Stable providers must republish through this setter after any value or
    // coordinate mutation. Ordinary setSource remains valid for live accessors.
    void setStableSource(std::size_t count,SeriesData::Accessor access,bool sorted=true){native_.reset();data_.set(count,std::move(access),sorted,true);}
    void setData(QVector<double> keys,QVector<double> values,bool sorted=false); // explicit small results/annotations
    void setNative(const DatasetView&,std::size_t epoch,Polarization,bool normalized=false,bool residentOnly=false);
    void setPen(QPen p){pen_=std::move(p);}
    QPen pen()const{return pen_;}
    void setName(QString name){name_=std::move(name);}
    QString name()const{return name_;}
    void setVisible(bool visible){visible_=visible;}
    bool visible()const{return visible_;}
    void setLineStyle(LineStyle style){line_=style;}
    LineStyle lineStyle()const{return line_;}
    void setScatterStyle(MarkerStyle style){markers_=std::move(style);}
    MarkerStyle scatterStyle()const{return markers_;}
    void setSelectable(bool selected){selectable_=selected;}
    bool selectable()const{return selectable_;}
    SelectedPoint& selection(){return selection_;}
    const SelectedPoint& selection()const{return selection_;}
    void setSelection(SelectedPoint selection){selection_=selection;}
    // Optional provenance for measurements, independent of the displayed order.
    std::function<std::optional<ObservationIdentity>(std::size_t)> observationAt;
    QPen selectionPen{Qt::magenta};double selectionRadius=4;
    struct Native {const DatasetView* view;Trace trace;bool normalized;};
    const std::optional<Native>& native()const{return native_;}
private:
    SeriesData data_;QPen pen_{Qt::blue};QString name_;bool visible_=true,selectable_=false;
    LineStyle line_=Connected;MarkerStyle markers_;SelectedPoint selection_;std::optional<Native> native_;
};
class ErrorSeries:public QObject {
    Q_OBJECT
public:
    explicit ErrorSeries(Chart*);
    void setDataPlottable(Series* s){series=s;}
    ErrorData* data(){return &data_;}
    const ErrorData* data()const{return &data_;}
    void setSource(std::size_t count,std::function<ErrorPoint(std::size_t)> access){data_.set(count,std::move(access));}
    // Same revision contract as Series::setStableSource.
    void setStableSource(std::size_t count,std::function<ErrorPoint(std::size_t)> access){data_.set(count,std::move(access),true);}
    void setData(QVector<double> errors);
    void setWhiskerWidth(double width){whisker=width;}
    void setVisible(bool visible){shown=visible;}
    bool visible()const{return shown;}
    void setPen(QPen p){pen=std::move(p);}
    Series* series=nullptr;QPen pen{Qt::gray};double whisker=3;bool shown=true;
private:
    ErrorData data_;
};

struct GridStyle {QPen pen{QColor(200,200,200),0,Qt::DotLine};bool shown=true;void setPen(QPen p){pen=p;}void setVisible(bool v){shown=v;}bool visible()const{return shown;}};
class TickPolicy {
public:
    virtual ~TickPolicy()=default;
    virtual bool usesAxisNumberFormat()const{return true;}
    virtual std::vector<Tick> generate(Range r,bool logarithmic,int count)const{return ticks({r,logarithmic},count);}
    void setTickCount(int count){count_=count;}
    int tickCount()const{return count_;}
private:int count_=6;
};
class LogTickPolicy:public TickPolicy{};
class ChartAxis:public QObject {
    Q_OBJECT
public:
    enum Side{Left,Right,Top,Bottom};
    enum ScaleType{Linear,Logarithmic};
    ChartAxis(Chart*,Side);
    Range range()const{return range_;}
    ScaleType scaleType()const{return log_?Logarithmic:Linear;}
    void setScaleType(ScaleType);
    double pixelToCoord(double)const;
    double coordToPixel(double)const;
    void moveRange(double);
    void scaleRange(double,double center);
    void scaleRange(double factor){scaleRange(factor,range_.center());}
    void setLabel(QString label){label_=std::move(label);}
    QString label()const{return label_;}
    void setVisible(bool v){visible_=v;}
    bool visible()const{return visible_;}
    void setTickLabels(bool v){labels_=v;}
    bool tickLabels()const{return labels_;}
    void setSubTicks(bool v){minor_=v;}
    void setTicker(QSharedPointer<TickPolicy> p){ticker_=std::move(p);}
    auto ticker()const{return ticker_;}
    void setTickLengths(int majorIn,int minorIn,int majorOut=0,int minorOut=0){majorIn_=majorIn;minorIn_=minorIn;majorOut_=majorOut;minorOut_=minorOut;}
    void setNumberFormat(QString f){format_=f;}
    void setNumberPrecision(int precision){precision_=precision;}
    int numberPrecision()const{return precision_;}
    void setBasePen(QPen p){spine_=p;}
    void setTickPen(QPen p){tick_=p;}
    void setSubTickPen(QPen p){subtick_=p;}
    void setLabelColor(QColor c){labelColor_=c;}
    void setTickLabelColor(QColor c){tickColor_=c;}
    GridStyle* grid(){return &grid_;}
    AxisDecoration decoration(QRect plot,QSize size)const;
    std::vector<Tick> tickValues(QSize size)const;
    QList<double> tickVector()const;
    QStringList tickVectorLabels()const;
public slots:
    void setRange(const rt4plot::Range&);
    void setRange(double lower,double upper){setRange(Range{std::min(lower,upper),std::max(lower,upper)});}
signals:
    void rangeChanged(const rt4plot::Range&);
private:
    friend class Chart;
    Chart* chart_;Side side_;Range range_{0,1};bool log_=false,visible_=true,labels_=true,minor_=true;
    int majorIn_=5,minorIn_=2,majorOut_=0,minorOut_=0;
    QString label_,format_="g";int precision_=6;QSharedPointer<TickPolicy> ticker_=QSharedPointer<TickPolicy>::create();
    QPen spine_{Qt::black,0},tick_{Qt::black,0},subtick_{Qt::black,0};QColor labelColor_=Qt::black,tickColor_=Qt::black;GridStyle grid_;
};
class ChartArea {
public:
    explicit ChartArea(Chart* c):chart_(c){}
    QRect rect()const{return rect_;}
    int left()const{return rect_.left();}int right()const{return rect_.right();}
    QMargins margins()const{return margins_;}
    void setMinimumMargins(QMargins margins){minimum_=margins;}
    ChartAxis* axis(ChartAxis::Side)const;
    void setRangeZoom(Qt::Orientations o){zoom_=o;}
    void setRangeDrag(Qt::Orientations o){drag_=o;}
    double rangeZoomFactor(Qt::Orientation)const{return .85;}
    Qt::Orientations rangeZoom()const{return zoom_;}
    Qt::Orientations rangeDrag()const{return drag_;}
private:
    friend class Chart;
    Chart* chart_;QRect rect_;QMargins margins_,minimum_{45,10,15,34};
    Qt::Orientations zoom_=Qt::Horizontal|Qt::Vertical,drag_=Qt::Horizontal|Qt::Vertical;
};
class ChartLegend {
public:
    void setVisible(bool visible){style.visible=visible;}
    bool visible()const{return style.visible;}
    void setTextColor(QColor c){style.foreground=c;}
    void setBorderPen(QPen p){style.border=p;}
    void setBrush(QColor c){style.background=c;}
    void setFont(QFont f){style.font=f;}
    void setMargins(QMargins m){style.padding=m;}
    LegendStyle style;
};
class AnnotationPoint {
public:
    void setCoords(double x,double y){coords={x,y};}
    double key()const{return coords.x();}
    double value()const{return coords.y();}
    QPointF coords;
};
class Annotation:public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual void append(Scene&)const=0;
    void setVisible(bool visible){shown=visible;}
    bool visible()const{return shown;}
    void setPen(QPen p){pen=std::move(p);}
    bool shown=true;QPen pen{Qt::white};
};
class LineAnnotation:public Annotation {
    Q_OBJECT
public:
    explicit LineAnnotation(Chart*);
    void append(Scene&)const override;
    AnnotationPoint p1,p2;AnnotationPoint *start=&p1,*end=&p2,*point1=&p1,*point2=&p2;
    bool infinite=false;
};
class StraightLineAnnotation:public LineAnnotation {
    Q_OBJECT
public:explicit StraightLineAnnotation(Chart* c):LineAnnotation(c){infinite=true;}
};
class TextAnnotationItem:public Annotation {
    Q_OBJECT
public:
    explicit TextAnnotationItem(Chart*);
    void setText(QString t){text=std::move(t);}
    void setColor(QColor c){pen.setColor(c);}
    void setPositionAlignment(Qt::Alignment a){alignment=a;}
    void append(Scene&)const override;
    AnnotationPoint p;AnnotationPoint* position=&p;QString text;Qt::Alignment alignment=Qt::AlignTop|Qt::AlignLeft;
};
class Chart:public QWidget {
    Q_OBJECT
public:
    enum InteractionFlag {Zoom=1,Drag=2,Select=4};Q_DECLARE_FLAGS(Interactions,InteractionFlag)
    enum SelectionRectMode{NoBox,BoxZoom};
    enum RefreshPriority{Immediate,Queued};
    explicit Chart(QWidget* parent=nullptr,ResourceManager* resources=nullptr,Scene* scene=nullptr,BackendChoice backend=BackendChoice::Auto);
    ~Chart()override;
    ChartAxis *xAxis,*yAxis,*xAxis2,*yAxis2;
    ChartLegend* legend;
    ChartArea* axisRect(){return &area_;}
    const ChartArea* axisRect()const{return &area_;}
    const Scene& scene()const{return scene_;}
    RenderHost* host()const{return host_;}
    ResourceManager& resources()const{return *resources_;}
    Series* addGraph();
    Series* graph(int i)const{return graphs_.value(i);}
    int graphCount()const{return graphs_.size();}
    void removeGraph(int);
    void removeGraph(Series*);
    void clearGraphs();
    QList<Series*> selectedGraphs()const;
    QList<Series*> graphs()const{return graphs_;}
    void addErrorSeries(ErrorSeries*);
    void removePlottable(ErrorSeries*);
    int plottableCount()const{return graphs_.size()+errors_.size();}
    QObject* plottable(int i)const{return i<graphs_.size()?static_cast<QObject*>(graphs_.value(i)):static_cast<QObject*>(errors_.value(i-graphs_.size()));}
    void addAnnotation(Annotation*);
    QObject* item(int index)const{return annotations_.value(index);}
    void setBackground(QColor color);
    void rescaleAxes();
    void setInteractions(Interactions i){interactions_=i;}
    Interactions interactions()const{return interactions_;}
    void setSelectionRectMode(SelectionRectMode m){selectionMode_=m;}
    // A custom picker owns point selection for this chart.
    // Resolve the hit now, but commit shared navigation only after a single click.
    void confirmSingleClick(std::function<void()> action);
    void finishClick();
    void setPointSelectionHandler(std::function<void(QPointF)> handler){pointSelectionHandler_=std::move(handler);}
    void replot(RefreshPriority=Queued);
    void collectObsolete();
    void setRetainHiddenSurface(bool retain){retainHiddenSurface_=retain;}
    QRect viewport()const{return rect();}
    double bufferDevicePixelRatio()const{return devicePixelRatioF();}
    QImage capture();
    QImage renderImage(QSize,double dpr=1);
    void renderToPainter(QPainter&,QSize,double dpr=1);
    bool exportRaster(const QString&,QSize,double dpr=1);
    bool exportPdf(const QString&,QSize,int dpi=96);
    static void shareHorizontalMargins(const QList<Chart*>&);
signals:
    void beforeReplot();
    void afterReplot();
    void selectionChangedByUser();
    void plotClicked(QPointF coordinate);
    void mouseMoveSignal(QMouseEvent*);
protected:
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*)override;
    void mouseMoveEvent(QMouseEvent*)override;
    void mouseReleaseEvent(QMouseEvent*)override;
    void wheelEvent(QWheelEvent*)override;
    void keyPressEvent(QKeyEvent*)override;
    void resizeEvent(QResizeEvent*)override;
    void showEvent(QShowEvent*)override;
    void hideEvent(QHideEvent*)override;
private:
    friend class ChartAxis;friend class ChartArea;
    QMargins naturalMargins(QSize) const;
    Viewport layout(QSize,double,bool synchronize=true);
    std::shared_ptr<QList<QPointer<Chart>>> marginGroup_;
    void rebuildScene();
    void selectAt(QPointF);
    QTimer* clickTimer_;
    std::function<void()> pendingClick_;
    bool clickCandidate_ = false;
    std::function<void(QPointF)> pointSelectionHandler_;
    Scene ownedScene_;Scene& scene_;ResourceManager* resources_;RenderHost* host_;ChartArea area_{this};ChartLegend legend_;
    QList<Series*> graphs_;QList<ErrorSeries*> errors_;QList<Annotation*> annotations_;
    Interactions interactions_=Zoom;SelectionRectMode selectionMode_=NoBox;
    Qt::Orientations dragAxes_;QPointF start_,last_;bool panning_=false,selecting_=false;
    QRubberBand* rubber_;QColor background_{37,37,37};bool dirty_=true,retainHiddenSurface_=false;
};
Q_DECLARE_OPERATORS_FOR_FLAGS(Chart::Interactions)
}
#endif
