#ifndef RT4SV_PLOT_H
#define RT4SV_PLOT_H

#include "data/spectral_container.h"
#include "data/temporal_coverage.h"
#include <QColor>
#include <QImage>
#include <QPainter>
#include <QRect>
#include <QString>
#include <QThread>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace rt4plot {
using Id = std::uint64_t;
Id nextIdentity();
struct Range {
    double lower=0, upper=1;
    Range()=default;Range(double a,double b):lower(a),upper(b){}
    double span() const { return upper-lower; }
    double size() const { return span(); }
    bool contains(double v)const{return v>=lower&&v<=upper;}
    double center() const { return lower+span()/2; }
    static constexpr double minRange=1e-280,maxRange=1e250;
    static bool validRange(Range r){return r.valid()&&r.lower>-maxRange&&r.upper<maxRange&&r.span()>minRange&&r.span()<maxRange;}
    static bool validRange(double a,double b){return validRange({a,b});}
    void expand(Range r){lower=std::min(lower,r.lower);upper=std::max(upper,r.upper);}
    bool valid() const;
    bool operator==(Range r) const { return lower==r.lower && upper==r.upper; }
    bool operator!=(Range r) const { return !(*this==r); }
};
struct Axis {
    Range range;
    bool logarithmic=false;
    double fraction(double value) const;
    double coord(double fraction) const;
    bool valid() const;
    void zoom(double factor,double centerFraction);
    void pan(double fraction);
};
struct Camera { Axis x,y; };
struct Viewport {
    QSize logical;
    double dpr=1;
    QRect physicalPlot;
    // Native QWidget integer axis rectangle: y origin is its inclusive
    // bottom pixel. Headless mathematical viewports use edge coordinates.
    // Preserve the established exact physical-cell hit transform.
    std::optional<QRectF> logicalWidgetRect;
    QSize framebuffer() const;
    static Viewport layout(QSize logical,double dpr,bool axes=true);
    QRectF logicalPlot() const;
    QPointF pixel(const Camera&,QPointF coordinate) const;
    QPointF coordinate(const Camera&,QPointF logicalPixel) const;
    QPointF physicalCenter(const Camera&,int x,int y) const;
};
struct Tick { double value; QString label; };
std::vector<Tick> ticks(Axis axis,int count=6);
std::vector<Tick> decimalYearTicks(Range mjd,int count=6);

enum class Palette { Jet, Grayscale, Thermal, Polar, Hot, Cold };
using PaletteTable = std::array<QRgb,350>;
const PaletteTable& paletteTable(Palette);
int colorIndex(double value,Range range,bool logarithmic);
struct RevisionBook {
    Id owner=0,generation=0,display=0,payload=0;
    std::vector<std::array<Id,polarizationCount>> rows;
};
enum class ResourceKind { Sample, Axis };
struct ResourceKey {
    Id owner=0,generation=0,revision=0;
    std::size_t index=0,chunk=0;
    unsigned pol=0;
    ResourceKind kind=ResourceKind::Sample;
    bool operator==(const ResourceKey& k) const;
};
struct KeyHash { std::size_t operator()(const ResourceKey&) const; };

// GUI-thread borrowed adapter. The caller publishes only *successful* dataset
// replacements and calls clear before destroying/moving the borrowed owner.
// No renderer retains a sample pointer between frames.
class DatasetView {
public:
    DatasetView();
    ~DatasetView();
    DatasetView(const DatasetView&)=delete;
    DatasetView& operator=(const DatasetView&)=delete;
    void publish(const spectral_container& data);
    void clear();
    void rowsChanged(std::size_t epoch,unsigned polarizationMask);
    void displayChanged(); // RMS/normalization, not raw samples
    const spectral_container* data() const { return data_; }
    const Observation& record(std::size_t epoch) const;
    std::size_t size() const { return data_?data_->size():0; }
    Id generation() const { return book_->generation; }
    Id displayRevision() const { return book_->display; }
    std::shared_ptr<const RevisionBook> revisions() const { return book_; }
    ResourceKey sampleKey(std::size_t epoch,Polarization pol,std::size_t chunk) const;
    ResourceKey axisKey(std::size_t epoch,std::size_t chunk) const;
    std::size_t axisId(std::size_t epoch) const { return axes_.at(epoch); }
    Range timeRange() const;
    Range velocityRange() const { return velocity_; }
    Range timeCell(std::size_t epoch) const;
    Range visibleTimeCell(std::size_t epoch) const;
    bool setTemporalCoverage(GapDisplayMode, double threshold);
    const TemporalCoverage& temporalCoverage() const { return time_; }
    Id coverageRevision() const { return coverageRevision_; }
    int epochAt(double mjd) const;
    int channelAt(std::size_t epoch,double velocity) const;
    const std::vector<double>& timeEdges() const { return time_.edges(); }
    const std::vector<std::size_t>& representatives() const { return time_.representatives(); }
    double sample(std::size_t epoch,std::size_t channel,Polarization pol,bool normalized) const;
    void checkThread() const;
private:
    const spectral_container* data_=nullptr;
    QThread* thread_;
    std::shared_ptr<RevisionBook> book_;
    TemporalCoverage time_;
    Id coverageRevision_=0;
    std::vector<std::size_t> axes_;
    Range velocity_;
};
bool current(const ResourceKey&,const RevisionBook&);
template<class T> struct ResultView {
    Id revision=nextIdentity();
    std::shared_ptr<const T> value;
};

struct ObservationIdentity {
    Id generation;
    std::size_t epoch;
    bool validFor(const DatasetView& view) const {return generation==view.generation() && epoch<view.size();}
    bool operator==(const ObservationIdentity& other) const {return generation==other.generation && epoch==other.epoch;}
    bool operator!=(const ObservationIdentity& other) const {return !(*this==other);}
};

struct NativeHit { std::size_t epoch=0,channel=0; double mjd=0,velocity=0,value=0; Id generation=0,owner=0; };
std::optional<NativeHit> hit(const DatasetView&,double mjd,double velocity,Polarization,bool normalized);
struct Interaction {
    std::optional<NativeHit> selection,hover;
    std::optional<QPointF> selectionWithoutChannel;
    void select(const DatasetView&,QPointF coordinate,Polarization,bool);
    void move(const DatasetView&,QPointF coordinate,Polarization,bool);
    void selectNative(const DatasetView&,std::size_t epoch,std::size_t channel,Polarization,bool);
    void refresh(const DatasetView&,Polarization,bool);
    void reset() {selection.reset();hover.reset();selectionWithoutChannel.reset();}
};
struct ColorStats {
    double floor=0,percentile=0;
    std::size_t finite=0;
    Range range(bool logarithmic) const;
};
ColorStats exactStatistics(const DatasetView&,Range times,Range velocities,Polarization,bool normalized);

// Separate model references, view state and renderer-independent primitives.
struct Segment { QPointF a,b; QColor color; Qt::PenStyle style=Qt::SolidLine; double width=1; };
struct Marker { QPointF center; QColor color; double radius=3; };
struct ErrorBar { QPointF center; double minus=0,plus=0; QColor color; };
struct Rectangle { QRectF coords; QColor color; bool filled=false; };
struct Trace {
    std::size_t epoch; Polarization pol; QColor color;
    Id generation=0,owner=0; // bound by host on first use
    Qt::PenStyle style=Qt::SolidLine;
    double width=1; // logical pixels above one, with the original hairline fast path at one
    bool residentOnly=false; // draw from native CPU samples on a cold selection
    bool validFor(const DatasetView& d)const{return epoch<d.size()&&(!generation||(generation==d.generation()&&owner==d.revisions()->owner));}
};
// Immutable analysis snapshots can be adapted without owning a plotted copy.
// The accessor captures the shared scientific snapshot, not a rendering array.
struct Polyline {
    Id revision=0; std::size_t count=0; std::function<QPointF(std::size_t)> point; QColor color;
    bool connected=true,sorted=false;
    Qt::PenStyle style=Qt::SolidLine;double width=1,markerRadius=0;
    QColor markerColor, errorColor;
    std::function<QPointF(std::size_t)> uncertainty;
    double whisker=3;
    Id uncertaintyRevision=0;bool persistent=false; // provider promises revisions cover all mutations
};
struct TextAnnotation { QPointF center;QString text;QColor color;Qt::Alignment alignment=Qt::AlignLeft|Qt::AlignTop; };
struct LegendEntry {QString name;QPen pen;};
struct LegendStyle {bool visible=false;QFont font;QColor foreground=Qt::white,background{34,34,34,230};QPen border{QColor("#505050")};QMargins padding{8,4,8,4};};
struct Spectrum3DView;
struct Scene {
    const DatasetView* source=nullptr;
    Camera camera;
    bool map=true,normalized=false,logColor=false,axes=true,exactColor=true,grid=false;
    Polarization pol=StokesI;
    Palette palette=Palette::Jet;
    Range fixedColor{0,10};
    QColor background{22,22,25},foreground{230,230,230};
    std::vector<Trace> traces;
    std::vector<Polyline> polylines;
    std::vector<Segment> segments;
    std::vector<Marker> markers;
    std::vector<ErrorBar> errors;
    std::vector<Rectangle> rectangles;
    std::vector<TextAnnotation> text;
    std::function<void(QPainter&,const Camera&,const Viewport&)> plotOverlay;
    std::vector<LegendEntry> legendEntries;
    LegendStyle legend;
    Interaction interaction;
    QString xLabel="MJD",yLabel="Velocity (km/s)";
    // Optional consumer-supplied secondary axis and horizontal color scale.
    std::function<std::vector<Tick>(Range,int)> upperTicks;
    QString upperLabel,colorLabel;
    bool horizontalColorbar=false;
    bool embeddedColorbar=true;
    QPen selectionPen{QColor(255,255,255,200)};
    Id dataRevision=0,cameraRevision=0,styleRevision=0,overlayRevision=0;
    const Spectrum3DView* spectrum=nullptr;
};
struct StatisticsMetrics {
    std::size_t hits=0,misses=0,invalidated=0,blockHits=0,blocksBuilt=0,
        blocksInvalidated=0,scannedCells=0,retries=0,workers=0,
        cacheBytes=0,scratchBytes=0;
    double lookupMs=0,invalidationMs=0;
    void accumulate(const StatisticsMetrics&);
};
struct FrameMetrics {
    Id frame=0;
    Range colorRange;
    double preparationMs=0,statsMs=0,layoutMs=0,geometryMs=0,uploadMs=0,cpuMs=0,gpuMs=-1,changedMs=0,swapMs=-1;
    bool gpu=false,complete=false,pending=false,usable=true;
    double firstUsableMs=-1;
    QString reason;
    StatisticsMetrics statistics;
    std::size_t mapRasterBuilds=0;
};
// Backend-independent decorations in logical widget pixels. Consumers may
// supply a layout/ticker policy without coupling the renderer to that policy.
enum class AxisSide { Left, Right, Top, Bottom };
struct AxisDecoration {
    AxisSide side=AxisSide::Bottom;
    QRect rect;
    QPen spine{Qt::black},majorPen{Qt::black},minorPen{Qt::black};
    QFont tickFont,labelFont;
    QColor tickColor{Qt::black},labelColor{Qt::black};
    QString label;
    bool scientificPowers=false,abbreviatePowers=false,multiplyCross=false;
    std::vector<Tick> major; // value is the logical pixel position along the axis
    std::vector<double> minor;
    int majorIn=5,majorOut=0,minorIn=2,minorOut=0,tickPadding=3,labelPadding=3,offset=0;
};
void paintAxisDecorations(QPainter&,const std::vector<AxisDecoration>&,QSize viewport);
struct AxisLayout {
    std::vector<Tick> x,y,upper;
    int labelWidth=100;
    std::optional<std::vector<AxisDecoration>> decorations;
};
AxisLayout prepareAxes(const Scene&,const Viewport&,const QFont&);
// Synchronous exact statistics, with bounded per-view summaries. Workers
// borrow native rows only for the duration of a blocking GUI-thread call.
class StatisticsCache {
public:
    StatisticsCache();
    ~StatisticsCache();
    StatisticsCache(const StatisticsCache&)=delete;
    StatisticsCache& operator=(const StatisticsCache&)=delete;
    ColorStats calculate(const DatasetView&,Range,Range,Polarization,bool,StatisticsMetrics&);
    Range get(const Scene&,FrameMetrics&);
    void collectObsolete(const DatasetView*); // release old generations even if hidden
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
void paintAxesAndOverlay(QPainter&,const Scene&,const Viewport&,Range colorRange,const AxisLayout* layout=nullptr,std::size_t scratch=8*1024*1024,bool paintData=true);
QImage softwareMap(const Scene&,const Viewport&,Range colorRange,std::size_t scratch=8*1024*1024,double* geometryMs=nullptr);
void paintSoftware(QPainter&,const Scene&,const Viewport&,Range colorRange,std::size_t scratch=8*1024*1024,const AxisLayout* layout=nullptr,double* geometryMs=nullptr);
} // namespace rt4plot
#endif
