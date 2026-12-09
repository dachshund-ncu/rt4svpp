#ifndef RT4SV_PLOT_RENDERER_H
#define RT4SV_PLOT_RENDERER_H
#include "plot.h"
#include <QWidget>
#include <QPointer>
#include <functional>
#include <memory>
#include <map>

namespace rt4plot {
constexpr std::size_t MiB=1024*1024;
struct Budgets {
    std::size_t cache=256*MiB,staging=16*MiB,overall=384*MiB,slice=8*MiB;
    double sliceMs=0; // optional measured CPU-submit time cap, 0 = byte cap only
    void validate() const;
};
struct ResourceCounters {
    std::size_t cacheBytes=0,surfaceBytes=0,framebufferBytes=0,geometryBytes=0,overlayBytes=0,softwareRasterBytes=0,stagingBytes=0,peakStagingBytes=0,peakOwnedBytes=0;
    std::uint64_t sampleUploads=0,sampleBytes=0,axisUploads=0,axisBytes=0,otherBytes=0,hits=0,misses=0,evictions=0,retired=0;
    std::size_t entries=0,groups=0,pinned=0,staleEntries=0;
};
struct Capabilities {
    QString vendor,renderer,version,glsl,reason;
    int major=0,minor=0,maxTexture=0,maxArrayLayers=0,swapInterval=-1;
    bool supported=false,timerQueries=false;
};
enum class BackendChoice { Auto, Software, OpenGL };
struct GpuTiming {Id frame;double ms;};
enum class ActualBackend { Awaiting, GPU, CPU, TemporarySoftware, CPUFallback, Unavailable };
struct PlotDiagnostics {
    Id id=0;
    QString name,reason;
    bool visible=false,redrawPending=false,uploadPending=false,retryPending=false;
    BackendChoice requested=BackendChoice::Auto;
    ActualBackend actual=ActualBackend::Awaiting;
    Capabilities capabilities;
    FrameMetrics frame;
    GpuTiming gpuTiming{0,-1};
    double readyLatencyMs=-1;
    double latestReadyLatencyMs=-1,schedulingMs=-1,renderWorkMs=-1;
    Id readyFrame=0;
    std::uint64_t frames=0,fallbackFrames=0,unavailableFrames=0,redrawRequests=0,coalescedRequests=0;
};
// Monotonic activity counters, independent of detailed profiling/reset.
// The first visible registered rendering host is the primary surface.
struct FrameActivity {
    Id surface=0,generation=0;
    QString name;
    bool swapEvents=false;
    std::uint64_t count=0;
};
struct WorkspaceTiming {
    double readyMs=0,renderWorkMs=0,schedulingMs=0,preparationMs=0;
    std::uint64_t requests=0,coalesced=0;
    bool cancelled=false,failed=false;
    QString cancellationReason;
};
struct DiagnosticsSnapshot {
    Budgets budgets;
    ResourceCounters resources;
    Capabilities lastGpu;
    bool detailedProfiling=false;
    std::vector<PlotDiagnostics> plots;
    std::map<QString,std::uint64_t> fallbackReasons;
    std::uint64_t fallbackEvents=0,fallbackFrames=0,unavailableFrames=0,redrawRequests=0,coalescedRequests=0;
    std::uint64_t cancelledRequests=0,cancelledBatches=0,failedBatches=0;
    std::vector<WorkspaceTiming> workspaceTimings;
    std::vector<double> workspaceLatencyMs; // bounded, chronological readiness batches
    double p50=-1,p95=-1,p99=-1;
};
class RenderHost;
class GLCanvas;

// One instance per application; distinct native share groups are accounted
// globally. GL handles are deliberately hidden from this public interface.
class ResourceManager {
public:
    explicit ResourceManager(Budgets budgets={});
    ~ResourceManager();
    ResourceManager(const ResourceManager&)=delete;
    ResourceManager& operator=(const ResourceManager&)=delete;
    const Budgets& budgets()const;
    ResourceCounters counters()const;
    // GUI thread: sets a shared preference for existing and future hosts.
    // Reapplying the same mode explicitly retries failed backends.
    void setBackendChoice(BackendChoice);
    void trimInactiveSurfaces(const QWidget* incoming); // GUI thread, outside paint
    void setDetailedProfiling(bool);
    bool detailedProfiling() const;
    std::vector<PlotDiagnostics> plotDiagnostics() const;
    FrameActivity primaryFrameActivity() const;
    DiagnosticsSnapshot diagnostics() const;
    void resetStatistics(); // counters/history only; live ownership remains unchanged
    void setBudgets(Budgets); // call with no active surfaces
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class GLCanvas;
    friend class RenderHost;
    friend class SoftwareCanvas;
};

// One observable mapping shared by independent plot and scale widgets.
// The consumer chooses when to restore automatic statistics.
class ColorMapping final : public QObject {
    Q_OBJECT
public:
    explicit ColorMapping(QObject* parent=nullptr):QObject(parent){}
    Range range() const { return range_; }
    Palette palette() const { return palette_; }
    bool logarithmic() const { return logarithmic_; }
    bool setRange(Range);
    void setPalette(Palette);
    void setLogarithmic(bool);
signals:
    void changed();
private:
    Range range_{0,1};
    Palette palette_=Palette::Jet;
    bool logarithmic_=false;
};
struct ColorScaleLayout {
    QRect bar;
    std::vector<AxisDecoration> axes;
    std::optional<QRect> gradientRect;
};
// Horizontal color scale: normal QWidget, no GL context or application panel
// ownership. A layout provider is optional for a consumer's tick/layout policy.
class ColorScaleWidget final : public QWidget {
public:
    explicit ColorScaleWidget(ColorMapping&,QWidget* parent=nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    void setLayoutHints(QSize minimum,QSize preferred);
    void setLayoutProvider(std::function<ColorScaleLayout(QSize,double)>);
    QString label()const{return label_;}
    void setLabel(QString);
    void setHorizontalMargins(std::function<QMargins()> margins){margins_=std::move(margins);update();}
    void setBorder(QPen pen){border_=std::move(pen);update();}
    void setColors(QColor background,QColor foreground);
    QRect barRect() const;
    bool setRange(Range range) { return mapping_ && mapping_->setRange(range); }
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
private:
    ColorScaleLayout layoutForSize() const;
    QPointer<ColorMapping> mapping_;
    std::function<ColorScaleLayout(QSize,double)> provider_;
    QString label_;
    std::function<QMargins()> margins_;QPen border_{Qt::black,0};
    QSize minimumHint_{50,50},preferredHint_{200,60};
    QColor background_{22,22,25},foreground_{230,230,230};
    std::optional<Axis> drag_;
    double dragX_=0,dragWidth_=1;
};

// QWidget host, not a replacement for any production view. Owns canvas
// lifetime; Scene must outlive the host. Scene is only mutated on GUI thread.
class RenderHost final:public QWidget {
public:
    RenderHost(Scene&,ResourceManager&,BackendChoice=BackendChoice::Auto,QWidget* parent=nullptr);
    ~RenderHost() override;
    QSize minimumSizeHint() const override;
    QSize sizeHint() const override;
    void setLayoutHints(QSize minimum,QSize preferred);
    void requestFrame();
    void beginPreparation();
    void endPreparation();
    void setViewportLayout(std::function<Viewport(QSize,double)>);
    void setAxisDecorations(std::function<std::vector<AxisDecoration>(const Viewport&)>);
    void bindColorMapping(ColorMapping*);
    void requestAutomaticColorRange();
    void forceSoftware(QString reason="forced software");
    void recreate(BackendChoice choice);
    void setDiagnosticName(QString);
    PlotDiagnostics diagnostics() const;
    bool hasPendingFrame() const;
    void releaseHiddenSurface(); // release inactive target, shared data cache remains managed
    void collectObsolete(); // GUI thread, after publication/edit even if hidden
    const FrameMetrics& lastFrame()const;
    ResourceCounters resourceCounters()const;
    const Capabilities& capabilities()const;
    const Viewport& viewport()const;
    double initializationMs()const;
    double latestSwapMs()const;
    std::uint64_t swapCount()const;
    std::vector<GpuTiming> takeGpuTimings();
    // Explicit capture/readback, for verification/export only.
    QImage capture();
    QWidget* canvas()const;
    std::function<void(const FrameMetrics&)> frameCompleted;
    std::function<void()> swapped;
    // Consumers can supply their own gesture policy; the canvas can be
    // recreated without invalidating the consumer's event routing.
    std::function<bool(QWidget*,QEvent*)> inputHandler;
    bool forceShaderFailure=false;
    bool forceAllocationFailure=false;
protected:
    bool eventFilter(QObject*,QEvent*) override;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class GLCanvas;
    friend class SoftwareCanvas;
    friend class ResourceManager;
};
void configureGraphics(bool vsync=true,bool shareContexts=false);
}
#endif
