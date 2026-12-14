#include "rendering_diagnostics.h"
#include "plot_backend_choice.h"
#include "interface/storage_settings.h"
#include <QtWidgets>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QFile>
#include <QDateTime>
#ifdef Q_OS_MACOS
#include <mach/mach.h>
#elif defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace {
using namespace rt4plot;
QString requestedName(BackendChoice b){
    switch(b){case BackendChoice::Auto:return "Automatic";case BackendChoice::OpenGL:return "GPU (OpenGL)";case BackendChoice::Software:return "CPU (Software)";}
    return {};
}
QString actualName(ActualBackend b){
    switch(b){case ActualBackend::Awaiting:return "Awaiting GPU";case ActualBackend::GPU:return "GPU";case ActualBackend::CPU:return "CPU";
    case ActualBackend::TemporarySoftware:return "Temporary CPU fallback (GL canvas)";case ActualBackend::CPUFallback:return "CPU fallback (persistent software canvas)";case ActualBackend::Unavailable:return "Unavailable";}
    return {};
}
QString aggregate(const DiagnosticsSnapshot& s){
    bool gpu=false,cpu=false,fallback=false,awaiting=false,unavailable=false;
    for(const auto& p:s.plots)if(p.visible){
        gpu|=p.actual==ActualBackend::GPU;cpu|=p.actual==ActualBackend::CPU;
        fallback|=p.actual==ActualBackend::TemporarySoftware||p.actual==ActualBackend::CPUFallback;
        awaiting|=p.actual==ActualBackend::Awaiting;unavailable|=p.actual==ActualBackend::Unavailable;
    }
    if(gpu&&(cpu||fallback||unavailable))return "Mixed";
    if(fallback)return "CPU fallback";
    if(unavailable)return cpu?"Mixed":"Unavailable";
    if(gpu)return "GPU";
    if(cpu)return "CPU";
    if(awaiting)return "Starting GPU";
    return "Idle";
}
QString mib(double n){return QString::number(n/MiB,'f',2)+" MiB";}
QString ms(double n){return n<0?QString("not measured"):QString::number(n,'f',3)+" ms";}
QJsonValue measured(double n){return n<0?QJsonValue():QJsonValue(n);}
QJsonValue count(quint64 n){return QJsonValue(qint64(n));}
QJsonValue ram(){
#ifdef Q_OS_LINUX
    QFile f("/proc/self/status");
    if(f.open(QIODevice::ReadOnly))for(;;){auto line=f.readLine();if(line.isEmpty())break;if(line.startsWith("VmRSS:")){
        bool ok=false;auto n=line.mid(6).simplified().split(' ').value(0).toLongLong(&ok);if(ok)return count(n*1024);
    }}
#elif defined(Q_OS_MACOS)
    mach_task_basic_info_data_t info{};mach_msg_type_number_t n=MACH_TASK_BASIC_INFO_COUNT;
    if(task_info(mach_task_self(),MACH_TASK_BASIC_INFO,reinterpret_cast<task_info_t>(&info),&n)==KERN_SUCCESS)return count(info.resident_size);
#elif defined(Q_OS_WIN)
    using Fn=BOOL (WINAPI*)(HANDLE,PPROCESS_MEMORY_COUNTERS,DWORD);
    auto fn=reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"K32GetProcessMemoryInfo"));
    PROCESS_MEMORY_COUNTERS info{};info.cb=sizeof(info);
    if(fn&&fn(GetCurrentProcess(),&info,sizeof(info)))return count(info.WorkingSetSize);
#endif
    return {};
}
QJsonObject capabilities(const Capabilities& c){
    return {{"vendor",c.vendor},{"renderer",c.renderer},{"version",c.version},{"glsl",c.glsl},{"major",c.major},{"minor",c.minor},
        {"max_texture_size",c.maxTexture},{"max_array_layers",c.maxArrayLayers},{"swap_interval",c.swapInterval},{"supported",c.supported},{"timer_queries",c.timerQueries},{"reason",c.reason}};
}
QJsonObject report(const DiagnosticsSnapshot& s,BackendChoice requested){
    const auto& r=s.resources;const auto& b=s.budgets;
    QJsonArray plots,history,detailedHistory;QJsonObject reasons;
    int pending=0,retries=0,redraw=0,hiddenRedraw=0;
    for(const auto&p:s.plots){
        if(p.visible){pending+=p.uploadPending;retries+=p.retryPending;redraw+=p.redrawPending;}else hiddenRedraw+=p.redrawPending;
        const auto& f=p.frame;
        plots.append(QJsonObject{{"id",count(p.id)},{"name",p.name},{"visible",p.visible},{"requested",requestedName(p.requested)},{"actual",actualName(p.actual)},{"reason",p.reason},
            {"capabilities",capabilities(p.capabilities)},{"redraw_pending",p.redrawPending},{"upload_pending",p.uploadPending},{"retry_pending",p.retryPending},{"frames",count(p.frames)},{"fallback_frames",count(p.fallbackFrames)},{"unavailable_frames",count(p.unavailableFrames)},
            {"redraw_requests",count(p.redrawRequests)},{"coalesced_requests",count(p.coalescedRequests)},{"last_frame",count(f.frame)},{"usable",f.frame!=0&&f.usable},{"ready",f.frame!=0&&f.complete&&f.usable},
            {"chart_preparation_ms",p.frames&&s.detailedProfiling?measured(f.preparationMs):QJsonValue()},{"statistics_ms",p.frames?measured(f.statsMs):QJsonValue()},{"layout_ms",p.frames?measured(f.layoutMs):QJsonValue()},{"geometry_ms",p.frames?measured(f.geometryMs):QJsonValue()},
            {"upload_cpu_ms",p.frames?measured(f.uploadMs):QJsonValue()},{"render_submission_cpu_ms",p.frames?measured(f.cpuMs):QJsonValue()},{"request_to_ready_ms",measured(p.readyLatencyMs)},{"paired_request_frame",count(p.readyFrame)},{"latest_request_to_ready_ms",measured(p.latestReadyLatencyMs)},{"scheduling_delay_ms",measured(p.schedulingMs)},{"render_work_ms",measured(p.renderWorkMs)},
            {"gpu_data_pass_ms",measured(p.gpuTiming.ms)},{"gpu_query_frame",count(p.gpuTiming.frame)}});
    }
    for(const auto& [reason,n]:s.fallbackReasons)reasons[reason]=count(n);
    for(double n:s.workspaceLatencyMs)history.append(n);
    for(const auto& t:s.workspaceTimings)detailedHistory.append(QJsonObject{{"elapsed_ms",t.readyMs},{"ready_ms",t.cancelled||t.failed?QJsonValue():measured(t.readyMs)},{"cancelled",t.cancelled},{"failed",t.failed},{"cancellation_reason",t.cancellationReason},{"render_work_ms",t.renderWorkMs},{"scheduling_ms",t.schedulingMs},{"chart_preparation_ms",t.preparationMs},{"requests",count(t.requests)},{"coalesced",count(t.coalesced)}});
    return {{"schema_version",2},{"captured_utc",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},{"requested",requestedName(requested)},{"actual_visible",aggregate(s)},
        {"detailed_profiling",s.detailedProfiling},{"last_probed_gpu",capabilities(s.lastGpu)},{"process_resident_bytes",ram()},
        {"actual_vram_bytes",QJsonValue()},{"presented_fps",QJsonValue()},
        {"accounting_note","Accounted renderer resources/reservations, not driver VRAM. GPU data primitives are native GL; labels, selection decoration and legends remain QPainter."},
        {"latency_note","Visible request to paired completion of all participating plots; incomplete/cancelled batches counted separately. First and latest coalesced request latency are separate. Scheduling is cumulative wait to paint/retry (can overlap across plots); render work is cumulative paint CPU time including statistics and layout. Chart preparation is separate and may overlap scheduling; science before requests is not measured. GPU query measures GL data pass elapsed time, collected on subsequent paints, not physical presentation."},
        {"budgets",QJsonObject{{"cache_bytes",count(b.cache)},{"staging_bytes",count(b.staging)},{"overall_bytes",count(b.overall)},{"upload_slice_bytes",count(b.slice)}}},
        {"resources",QJsonObject{{"cache_bytes",count(r.cacheBytes)},{"surface_bytes",count(r.surfaceBytes)},{"framebuffer_reservation_bytes",count(r.framebufferBytes)},
            {"geometry_bytes",count(r.geometryBytes)},{"overlay_bytes",count(r.overlayBytes)},{"software_raster_bytes",count(r.softwareRasterBytes)},{"staging_bytes",count(r.stagingBytes)},
            {"peak_staging_bytes",count(r.peakStagingBytes)},{"peak_accounted_bytes",count(r.peakOwnedBytes)},{"cache_entries",count(r.entries)},{"share_groups",count(r.groups)},{"pinned_entries",count(r.pinned)},{"stale_entries",count(r.staleEntries)},
            {"hits",count(r.hits)},{"misses",count(r.misses)},{"evictions",count(r.evictions)},{"retired",count(r.retired)},{"sample_uploads",count(r.sampleUploads)},{"sample_uploaded_bytes",count(r.sampleBytes)},
            {"axis_uploads",count(r.axisUploads)},{"axis_uploaded_bytes",count(r.axisBytes)},{"other_uploaded_bytes",count(r.otherBytes)},{"total_uploaded_bytes",count(r.sampleBytes+r.axisBytes+r.otherBytes)}}},
        {"fallback_events",count(s.fallbackEvents)},{"fallback_frames",count(s.fallbackFrames)},{"unavailable_frames",count(s.unavailableFrames)},{"fallback_reasons",reasons},
        {"redraw_requests",count(s.redrawRequests)},{"coalesced_requests",count(s.coalescedRequests)},{"pending_visible_upload_plots",pending},{"pending_visible_retry_plots",retries},{"pending_visible_redraw_plots",redraw},{"deferred_hidden_redraw_plots",hiddenRedraw},
        {"workspace_latency_ms",QJsonObject{{"p50",measured(s.p50)},{"p95",measured(s.p95)},{"p99",measured(s.p99)},{"recent",history},{"details",detailedHistory},{"cancelled_requests",count(s.cancelledRequests)},{"cancelled_batches",count(s.cancelledBatches)},{"failed_batches",count(s.failedBatches)}}},{"plots",plots}};
}
}
namespace {
using Mode = StoragePreference;
constexpr std::array<Mode, 3> storagePreferences{Mode::Automatic, Mode::ExactLazy, Mode::ExactFull};

QString effectiveStorageLabel(const std::optional<StorageDecision>& decision)
{
    if (!decision) return QObject::tr("No file-backed dataset");
    return decision->effective == ExactStorage::Full ? QObject::tr("Exact Full") : QObject::tr("Exact Lazy");
}

bool reloadNeeded(Mode preference, const std::optional<StorageDecision>& decision)
{
    if (!decision) return false;
    switch (preference) {
    case Mode::Automatic: return decision->requested != Mode::Automatic;
    case Mode::ExactLazy: return decision->effective != ExactStorage::Lazy;
    case Mode::ExactFull: return decision->effective != ExactStorage::Full;
    }
    return false;
}

QString storagePreferenceLabel(Mode preference)
{
    switch (preference) {
    case Mode::Automatic: return QObject::tr("Automatic");
    case Mode::ExactLazy: return QObject::tr("Memory efficient");
    case Mode::ExactFull: return QObject::tr("Maximum performance");
    }
    return {};
}

QJsonValue bytes(std::optional<std::uint64_t> amount)
{
    return amount ? QJsonValue(static_cast<double>(*amount)) : QJsonValue(QJsonValue::Null);
}
}

RenderingControls::RenderingControls(QMainWindow& w,QMenu& menu,rt4plot::ResourceManager& m,
                                     const spectral_container& dataset)
    :QObject(&w),window_(w),manager_(m),dataset_(dataset){
    QSettings settings("NCU","RT4SV++");
    const auto saved=settings.value("Rendering/backend",applicationPlotBackend()==BackendChoice::Software?"cpu":"auto").toString();
    requested_=saved=="gpu"?BackendChoice::OpenGL:saved=="cpu"?BackendChoice::Software:BackendChoice::Auto;
    manager_.setBackendChoice(requested_);
    manager_.setDetailedProfiling(settings.value("Rendering/detailedProfiling",false).toBool());
    auto* bar=w.statusBar();
    selector_=new QComboBox(bar);selector_->setObjectName("renderingBackendSelector");selector_->setAccessibleName(tr("Requested rendering backend"));
    selector_->addItems({"Auto","GPU","CPU"});selector_->setToolTip(tr("Requested backend: Automatic, GPU (OpenGL), or CPU (Software)"));
    selector_->setCurrentIndex(requested_==BackendChoice::OpenGL?1:requested_==BackendChoice::Software?2:0);
    status_=new QToolButton(bar);status_->setObjectName("renderingStatus");status_->setAccessibleName(tr("Actual rendering backend"));
    auto* button=new QToolButton(bar);button->setObjectName("renderingDiagnosticsButton");button->setText(tr("Diagnostics"));button->setToolTip(tr("Open Rendering Diagnostics"));
    for(auto* b:{status_,button}){b->setProperty("renderStatusControl",true);b->setAutoRaise(true);connect(b,&QToolButton::clicked,this,[this]{open();});}
    fps_=new QLabel(tr("Idle"),bar);fps_->setObjectName("renderingFps");
    fps_->setAlignment(Qt::AlignCenter);fps_->setMinimumWidth(fps_->fontMetrics().horizontalAdvance("9999 FPS")+8);
    fps_->setAccessibleName(tr("Rendering frame activity"));
    bar->addPermanentWidget(selector_);bar->addPermanentWidget(status_);bar->addPermanentWidget(fps_);bar->addPermanentWidget(button);
    fpsTimer_=new QTimer(this);fpsTimer_->setInterval(250);
    connect(fpsTimer_,&QTimer::timeout,this,[this]{refreshFps();});
    fpsClock_.start();setFpsEnabled(settings.value("Rendering/showFps",true).toBool());
    connect(selector_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int i){applyMode(i);});
    menu.addAction(tr("Rendering settings…"),this,[this]{open();});
    auto* storageAction = menu.addAction(tr("Spectral storage mode…"), this, [this] { openStorageSettings(); });
    storageAction->setObjectName("spectralStorageSettings");
    auto* timer=new QTimer(this);timer->setTimerType(Qt::PreciseTimer);timer->setInterval(1000);connect(timer,&QTimer::timeout,this,[this]{refresh();});timer->start();
    refresh();
}
RenderingControls::~RenderingControls(){delete dialog_;}
void RenderingControls::applyMode(int index){
    requested_=index==1?BackendChoice::OpenGL:index==2?BackendChoice::Software:BackendChoice::Auto;
    QSettings("NCU","RT4SV++").setValue("Rendering/backend",index==1?"gpu":index==2?"cpu":"auto");
    manager_.setBackendChoice(requested_);refreshFps();refresh();
}
void RenderingControls::setFpsEnabled(bool enabled){
    fpsSamples_.clear();fpsSurface_={};fps_->setVisible(enabled);
    if(enabled){refreshFps();fpsTimer_->start();}
    else fpsTimer_->stop();
}
void RenderingControls::refreshFps(){
    if(fps_->isHidden())return;
    const auto current=manager_.primaryFrameActivity();
    const auto now=fpsClock_.elapsed();
    if(current.surface!=fpsSurface_.surface||current.generation!=fpsSurface_.generation||
        current.swapEvents!=fpsSurface_.swapEvents||current.count<fpsSurface_.count)fpsSamples_.clear();
    fpsSurface_=current;
    fpsSamples_.emplace_back(now,current.count);
    // Roughly one-second window, sampled at 4 Hz. No artificial redraws.
    while(fpsSamples_.size()>1&&now-fpsSamples_[1].first>=1000)fpsSamples_.pop_front();
    const auto& oldest=fpsSamples_.front();
    const auto duration=now-oldest.first;
    const auto frames=current.count-oldest.second;
    fps_->setText(current.surface&&duration>0&&frames?tr("%1 FPS").arg(qRound(1000.*frames/duration)):tr("Idle"));
    fps_->setToolTip(tr("Primary surface: %1\n%2 over a rolling ~1-second window. Not physical display presentation FPS. No redraws requested by this counter.")
        .arg(current.surface?current.name:tr("none"),current.swapEvents?tr("Qt frameSwapped events following new primary-canvas paints"):tr("Completed independent software paint events")));
}
void RenderingControls::openStorageSettings()
{
    QDialog panel(&window_);
    panel.setObjectName("spectralStorageDialog");
    panel.setWindowTitle(tr("Spectral storage mode"));
    panel.setMinimumWidth(405);
    auto* layout = new QVBoxLayout(&panel);
    auto* label = new QLabel(tr("Spectral storage mode"), &panel);
    auto* mode = new QComboBox(&panel);
    mode->setObjectName("spectralStoragePreference");
    label->setBuddy(mode);
    auto* detail = new QLabel(&panel);
    detail->setWordWrap(true);
    auto* effective = new QLabel(&panel);
    effective->setObjectName("effectiveSpectralStorage");
    effective->setWordWrap(true);
    const auto configured = configuredSpectralStorage();
    for (auto preference : storagePreferences) mode->addItem(storagePreferenceLabel(preference));
    mode->setCurrentIndex(int(std::find(storagePreferences.begin(), storagePreferences.end(), configured) -
                              storagePreferences.begin()));
    const auto update = [&] {
        const auto preference = storagePreferences.at(mode->currentIndex());
        switch (preference) {
        case Mode::Automatic:
            detail->setText(tr("Choose an exact representation for each load using available memory and the estimated dataset size."));
            break;
        case Mode::ExactLazy:
            detail->setText(tr("Derive exact Float64 Stokes I and V on demand. This saves memory and can make cold views slower."));
            break;
        case Mode::ExactFull:
            detail->setText(tr("Store exact Float64 Stokes I and V for faster direct access. This uses more memory."));
            break;
        }
        auto active = tr("Active dataset: %1").arg(effectiveStorageLabel(dataset_.storageDecision()));
        if (reloadNeeded(preference, dataset_.storageDecision()))
            active += "\n" + tr("Reload required to apply this preference.");
        effective->setText(active);
    };
    connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), &panel, update);
    update();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &panel);
    connect(buttons, &QDialogButtonBox::accepted, &panel, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &panel, &QDialog::reject);
    layout->addWidget(label);
    layout->addWidget(mode);
    layout->addWidget(detail);
    layout->addWidget(effective);
    layout->addWidget(buttons);
    if (panel.exec() == QDialog::Accepted) {
        setConfiguredSpectralStorage(storagePreferences.at(mode->currentIndex()));
        refresh();
    }
}

QJsonObject RenderingControls::storageReport() const
{
    const auto preference = configuredSpectralStorage();
    const auto payload = dataset_.storagePayload();
    const auto& decision = dataset_.storageDecision();
    QJsonObject out{
        {"configured", QString::fromLatin1(storageId(preference).data())},
        {"effective", decision ? QJsonValue(QString::fromLatin1(storageId(decision->effective).data())) : QJsonValue(QJsonValue::Null)},
        {"reloadRequired", reloadNeeded(preference, decision)},
        {"sampleBytes", bytes(payload.samples())}, {"circularBytes", bytes(payload.circular)},
        {"materializedStokesBytes", bytes(payload.fullStokes)}, {"avrBytes", bytes(payload.independent)},
        {"overrideBytes", bytes(payload.overrides)}, {"snapshotBytes", bytes(payload.snapshots)},
        {"axisBytes", bytes(payload.axes)}, {"metadataEstimateBytes", bytes(payload.metadata)},
        {"derivedCacheBytes", 0}, {"statisticsScratchPerWorkerBytes", 4096},
        {"uploadScratchBytes", 2048}, {"pooledNoiseScratchBytes", 8192}
    };
    if (decision) {
        const auto& memory = decision->memory;
        out.insert("selectionPreference", QString::fromLatin1(storageId(decision->requested).data()));
        out.insert("reason", QString::fromUtf8(decision->reason));
        out.insert("memory", QJsonObject{
            {"totalBytes", bytes(memory.total)}, {"availableBytes", bytes(memory.available)},
            {"physicalLimitBytes", bytes(memory.physicalLimit)}, {"limitHeadroomBytes", bytes(memory.limitHeadroom)},
            {"addressSpaceHeadroomBytes", bytes(memory.addressSpaceHeadroom)}, {"limitUncertain", memory.limitUncertain}
        });
        out.insert("estimate", QJsonObject{
            {"complete", decision->estimate.complete}, {"warnFull", decision->warnFull},
            {"datasetBytes", bytes(decision->estimate.dataset(decision->effective))},
            {"replacementPeakBytes", bytes(decision->replacementPeak(decision->effective))},
            {"fullReplacementPeakBytes", bytes(decision->replacementPeak(ExactStorage::Full))},
            {"activeBytes", bytes(decision->active)}, {"temporaryBytes", bytes(decision->estimate.temporary)},
            {"reserveBytes", bytes(decision->reserve)}, {"availableBudgetBytes", bytes(decision->availableBudget)}
        });
    }
    return out;
}

QString RenderingControls::storageSummary() const
{
    const auto preference = configuredSpectralStorage();
    const auto& decision = dataset_.storageDecision();
    const auto payload = dataset_.storagePayload();
    QStringList lines;
    lines << tr("Configured preference: %1").arg(storagePreferenceLabel(preference))
          << tr("Active dataset: %1").arg(effectiveStorageLabel(decision));
    if (reloadNeeded(preference, decision)) lines << tr("Reload required to apply this preference.");
    if (decision) {
        const auto show = [&](std::optional<std::uint64_t> value) {
            return value ? mib(*value) : tr("unavailable");
        };
        lines << QString::fromUtf8(decision->reason)
              << tr("Physical memory at selection: %1 total, %2 available").arg(show(decision->memory.total), show(decision->memory.available))
              << tr("Effective physical memory limit: %1").arg(show(decision->memory.physicalLimit))
              << tr("Estimated dataset: %1. Staged replacement peak: %2.")
                     .arg(show(decision->estimate.dataset(decision->effective)), show(decision->replacementPeak(decision->effective)));
        if (!decision->estimate.complete) lines << tr("Estimate covers inputs with readable layout information.");
    }
    lines << QString()
          << tr("Authoritative sample capacity: %1").arg(mib(payload.samples()))
          << tr("Circular: %1. Stored Stokes: %2. Independent AVR: %3.")
                 .arg(mib(payload.circular), mib(payload.fullStokes), mib(payload.independent))
          << tr("Overrides: %1. Retained circular snapshots: %2. Axes: %3.")
                 .arg(mib(payload.overrides), mib(payload.snapshots), mib(payload.axes))
          << tr("Derived sample cache: 0 bytes. Stack scratch: 4 KiB per statistics worker, 2 KiB per upload, and 8 KiB per pooled-noise traversal.");
    return lines.join('\n');
}

QJsonObject RenderingControls::diagnosticReport() const
{
    auto out = report(manager_.diagnostics(), requested_);
    out.insert("spectralStorage", storageReport());
    return out;
}
void RenderingControls::open(){
    if(!dialog_){
        dialog_=new QDialog(&window_);dialog_->setObjectName("renderingDiagnosticsDialog");dialog_->setWindowTitle(tr("Rendering Diagnostics"));dialog_->resize(780,650);
        auto* layout=new QVBoxLayout(dialog_);auto* row=new QHBoxLayout;
        auto* label=new QLabel(tr("Requested backend:"),dialog_);row->addWidget(label);
        auto* mode=new QComboBox(dialog_);mode->addItems({tr("Automatic"),tr("GPU (OpenGL)"),tr("CPU (Software)")});mode->setCurrentIndex(selector_->currentIndex());row->addWidget(mode);
        connect(mode,qOverload<int>(&QComboBox::currentIndexChanged),selector_,&QComboBox::setCurrentIndex);
        connect(selector_,qOverload<int>(&QComboBox::currentIndexChanged),mode,&QComboBox::setCurrentIndex);
        auto* retry=new QPushButton(tr("Retry backend"),dialog_);connect(retry,&QPushButton::clicked,this,[this]{manager_.setBackendChoice(requested_);refreshFps();refresh();});row->addWidget(retry);row->addStretch();layout->addLayout(row);
        profiling_=new QCheckBox(tr("Detailed profiling (GPU queries and workspace latency history)"),dialog_);profiling_->setObjectName("renderingProfiling");profiling_->setChecked(manager_.detailedProfiling());layout->addWidget(profiling_);
        connect(profiling_,&QCheckBox::toggled,this,[this](bool enabled){manager_.setDetailedProfiling(enabled);QSettings("NCU","RT4SV++").setValue("Rendering/detailedProfiling",enabled);refresh();});
        auto* fpsPreference=new QCheckBox(tr("Show FPS counter"),dialog_);
        fpsPreference->setObjectName("renderingShowFps");fpsPreference->setChecked(!fps_->isHidden());layout->addWidget(fpsPreference);
        connect(fpsPreference,&QCheckBox::toggled,this,[this](bool enabled){QSettings("NCU","RT4SV++").setValue("Rendering/showFps",enabled);setFpsEnabled(enabled);});
        auto* note=new QLabel(tr("Resources are renderer-accounted reservations, not actual VRAM. Readiness and GPU submission are not presented FPS. Data primitives use native GL; text, legends and selection decorations remain QPainter. Persistent fallback uses an independent software widget."),dialog_);note->setWordWrap(true);note->setProperty("textRole","secondary");layout->addWidget(note);
        auto* tabs=new QTabWidget(dialog_);layout->addWidget(tabs,1);
        auto add=[&](const QString& name){auto* edit=new QPlainTextEdit(tabs);edit->setReadOnly(true);tabs->addTab(edit,name);return edit;};
        summary_=add(tr("Overview"));plots_=add(tr("Plots"));history_=add(tr("Latency history"));
        storage_ = add(tr("Spectral storage"));
        storage_->setObjectName("spectralStorageDiagnostics");
        connect(tabs, &QTabWidget::currentChanged, this, [this] { refresh(); });
        auto* actions=new QHBoxLayout;auto* reset=new QPushButton(tr("Reset statistics"),dialog_);reset->setObjectName("resetRenderingStatistics");actions->addWidget(reset);
        connect(reset,&QPushButton::clicked,this,[this]{manager_.resetStatistics();refresh();});
        auto* exp=new QPushButton(tr("Export diagnostics to JSON…"),dialog_);exp->setObjectName("exportRenderingDiagnostics");actions->addWidget(exp);connect(exp,&QPushButton::clicked,this,[this]{exportReport();});
        actions->addStretch();auto* close=new QPushButton(tr("Close"),dialog_);actions->addWidget(close);connect(close,&QPushButton::clicked,dialog_,&QDialog::hide);layout->addLayout(actions);
    }
    dialog_->show();dialog_->raise();dialog_->activateWindow();refresh();
}
void RenderingControls::refresh(){
    const bool panelVisible=dialog_&&dialog_->isVisible();
    DiagnosticsSnapshot s;
    if(panelVisible)s=manager_.diagnostics();else s.plots=manager_.plotDiagnostics();
    const auto actual=aggregate(s);
    status_->setText(tr("Actual: %1").arg(actual));status_->setAccessibleName(tr("Actual rendering backend: %1").arg(actual));status_->setToolTip(tr("Requested: %1\nActual visible plots: %2\nClick for details (hidden plots excluded)").arg(requestedName(requested_),actual));
    QStringList activeReasons;
    for(const auto& p:s.plots)if(p.visible&&(p.actual==ActualBackend::CPUFallback||p.actual==ActualBackend::TemporarySoftware||p.actual==ActualBackend::Unavailable))
        activeReasons<<QString("%1: %2 — %3").arg(p.name,actualName(p.actual),p.reason);
    if(!activeReasons.isEmpty())status_->setToolTip(status_->toolTip()+"\n"+activeReasons.join('\n'));
    if(!panelVisible)return;
    const auto& r=s.resources;const auto& b=s.budgets;const auto& c=s.lastGpu;const auto rss=ram();
    QStringList lines;lines<<tr("Requested: %1    Actual: %2").arg(requestedName(requested_),actual)
        <<tr("Last probed GPU: %1 • %2").arg(c.vendor.isEmpty()?tr("not probed"):c.vendor,c.renderer)
        <<tr("OpenGL: %1    GLSL: %2").arg(c.version,c.glsl)
        <<tr("GL supported: %1; timer queries: %2; texture limit: %3; array layers: %4; swap interval: %5").arg(c.version.isEmpty()?tr("not probed"):c.supported?tr("yes"):tr("no")).arg(c.version.isEmpty()?tr("not probed"):c.timerQueries?tr("yes"):tr("no")).arg(c.maxTexture).arg(c.maxArrayLayers).arg(c.swapInterval)
        <<tr("Last probe reason: %1").arg(c.reason.isEmpty()?tr("—"):c.reason)
        <<tr("Process resident RAM: %1").arg(rss.isNull()?tr("unavailable"):mib(rss.toDouble()))<<""
        <<tr("Accounted cache: %1 / %2; entries: %3; share groups: %4").arg(mib(r.cacheBytes),mib(b.cache)).arg(r.entries).arg(r.groups)
        <<tr("Accounted total: %1 / %2; peak: %3").arg(mib(r.cacheBytes+r.surfaceBytes+r.stagingBytes),mib(b.overall),mib(r.peakOwnedBytes))
        <<tr("Surface: %1; framebuffer reservations: %2").arg(mib(r.surfaceBytes),mib(r.framebufferBytes))
        <<tr("Geometry: %1; overlays: %2; software raster: %3").arg(mib(r.geometryBytes),mib(r.overlayBytes),mib(r.softwareRasterBytes))
        <<tr("Staging: %1 / %2; peak: %3; upload slice: %4").arg(mib(r.stagingBytes),mib(b.staging),mib(r.peakStagingBytes),mib(b.slice))
        <<tr("Cache hits: %1; misses: %2; evictions: %3; retired: %4").arg(r.hits).arg(r.misses).arg(r.evictions).arg(r.retired)
        <<tr("Uploaded samples: %1 (%2); axes: %3 (%4); other: %5").arg(r.sampleUploads).arg(mib(r.sampleBytes)).arg(r.axisUploads).arg(mib(r.axisBytes),mib(r.otherBytes))<<""
        <<tr("Fallback transitions: %1; fallback frames: %2; unavailable frames: %3").arg(s.fallbackEvents).arg(s.fallbackFrames).arg(s.unavailableFrames);
    for(const auto& [reason,n]:s.fallbackReasons)lines<<QString("  %1 × %2").arg(n).arg(reason);
    int pending=0,retries=0,redraw=0,hidden=0;QStringList perPlot;
    for(const auto& p:s.plots){
        if(p.visible){pending+=p.uploadPending;retries+=p.retryPending;redraw+=p.redrawPending;}else hidden+=p.redrawPending;
        const auto& f=p.frame;
        perPlot<<QString("%1 [%2] — %3").arg(p.name.isEmpty()?tr("Plot"):p.name).arg(p.id).arg(p.visible?tr("visible"):tr("hidden"))
            <<tr("  Requested: %1 • Actual: %2 %3").arg(requestedName(p.requested),actualName(p.actual),p.reason)
            <<tr("  Frames: %1; fallback: %2; unavailable: %3; redraw requests: %4 (coalesced %5)").arg(p.frames).arg(p.fallbackFrames).arg(p.unavailableFrames).arg(p.redrawRequests).arg(p.coalescedRequests)
            <<tr("  Redraw pending: %1; upload pending: %2; retry pending: %3").arg(p.redrawPending).arg(p.uploadPending).arg(p.retryPending);
        if(p.frames)perPlot<<tr("  Chart preparation: %1").arg(s.detailedProfiling?ms(f.preparationMs):tr("profiling disabled"))<<tr("  CPU stats: %1; layout: %2; geometry: %3; upload: %4").arg(ms(f.statsMs),ms(f.layoutMs),ms(f.geometryMs),ms(f.uploadMs))
            <<tr("  CPU render/submission: %1 (includes geometry/upload); last paired first/latest request → ready: %2 / %3").arg(ms(f.cpuMs),ms(p.readyLatencyMs),ms(p.latestReadyLatencyMs))
            <<tr("  Paired scheduling/retry wait: %1; render work: %2 (frame %3)").arg(ms(p.schedulingMs),ms(p.renderWorkMs)).arg(p.readyFrame);
        perPlot<<tr("  GPU data pass: %1 (query frame %2)").arg(ms(p.gpuTiming.ms)).arg(p.gpuTiming.frame)<<"";
    }
    lines<<tr("Pending visible plots — uploads: %1; retries: %2; redraws: %3; hidden deferred: %4").arg(pending).arg(retries).arg(redraw).arg(hidden)
         <<tr("Redraw requests: %1; coalesced: %2").arg(s.redrawRequests).arg(s.coalescedRequests)<<""
         <<tr("Cancelled requests/batches: %1 / %2; failed batches: %3").arg(s.cancelledRequests).arg(s.cancelledBatches).arg(s.failedBatches)
         <<tr("Workspace readiness latency (%1 recent batches)").arg(s.workspaceLatencyMs.size())
         <<tr("p50: %1    p95: %2    p99: %3").arg(ms(s.p50),ms(s.p95),ms(s.p99));
    auto update=[](QPlainTextEdit* edit,const QString& text){if(edit->toPlainText()!=text){int pos=edit->verticalScrollBar()->value();edit->setPlainText(text);edit->verticalScrollBar()->setValue(pos);}};
    update(summary_,lines.join('\n'));update(plots_,perPlot.join('\n'));
    if (storage_->isVisible()) update(storage_, storageSummary());
    QStringList hist;hist<<tr("Visible request → paired completion. Scheduling wait and paint CPU work are sums across plots (not additive to wall time). Chart preparation is separate; scientific computation before requests is excluded.")
        <<tr("Recent batches (including cancelled/failed), oldest first (up to 256).")<<"";
    if(!s.detailedProfiling)hist<<tr("Detailed profiling is disabled; history is not collecting.");
    for(std::size_t i=0;i<s.workspaceTimings.size();++i){const auto& t=s.workspaceTimings[i];hist<<QString("%1 %2 %3 | work %4 | wait %5 | chart prep %6 | requests %7 (%8 coalesced)").arg(i+1).arg(t.cancelled?tr("cancelled (%1)").arg(t.cancellationReason):t.failed?tr("failed"):tr("ready"),ms(t.readyMs),ms(t.renderWorkMs),ms(t.schedulingMs),ms(t.preparationMs)).arg(t.requests).arg(t.coalesced);}
    update(history_,hist.join('\n'));
}
void RenderingControls::exportReport(){
    const auto initial=QDir(QDir::homePath()).filePath("rendering-diagnostics.json");
    QFileDialog chooser(dialog_,tr("Export Rendering Diagnostics"),initial,tr("JSON files (*.json)"));
    chooser.setAcceptMode(QFileDialog::AcceptSave);chooser.setFileMode(QFileDialog::AnyFile);
    chooser.setDefaultSuffix("json");chooser.selectFile(initial);
    if(chooser.exec()!=QDialog::Accepted||chooser.selectedFiles().isEmpty())return;
    const auto path=chooser.selectedFiles().front();
    QSaveFile file(path);const auto data=QJsonDocument(diagnosticReport()).toJson(QJsonDocument::Indented);
    if(!file.open(QIODevice::WriteOnly)||file.write(data)!=data.size()||!file.commit())QMessageBox::warning(dialog_,tr("Export error"),file.errorString());
}
