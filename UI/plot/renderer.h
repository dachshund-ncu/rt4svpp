#ifndef RT4SV_PLOT_RENDERER_H
#define RT4SV_PLOT_RENDERER_H
#include "plot.h"
#include <QWidget>
#include <functional>
#include <memory>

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
    void setBudgets(Budgets); // call with no active surfaces
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class GLCanvas;
    friend class SoftwareCanvas;
};

// QWidget host, not a replacement for any production view. Owns canvas
// lifetime; Scene must outlive the host. Scene is only mutated on GUI thread.
class RenderHost final:public QWidget {
public:
    RenderHost(Scene&,ResourceManager&,BackendChoice=BackendChoice::Auto,QWidget* parent=nullptr);
    ~RenderHost() override;
    void requestFrame();
    void setViewportLayout(std::function<Viewport(QSize,double)>);
    void forceSoftware(QString reason="forced software");
    void recreate(BackendChoice choice);
    void collectObsolete(); // GUI thread, after publication/edit even if hidden
    const FrameMetrics& lastFrame()const;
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
    bool forceShaderFailure=false;
    bool forceAllocationFailure=false;
protected:
    bool eventFilter(QObject*,QEvent*) override;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class GLCanvas;
    friend class SoftwareCanvas;
};
void configureGraphics(bool vsync=true,bool shareContexts=false);
}
#endif
