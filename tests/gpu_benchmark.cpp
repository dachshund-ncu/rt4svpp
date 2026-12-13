#include "UI/plot/spectrum3d.h"
#include "gpu_synthetic.h"
// Standalone G.1 renderer verification and hardware benchmark. No production
// widgets, settings, or on-disk synthetic FITS files are needed.
#include "UI/plot/renderer.h"
#include "UI/plot/chart.h"
#include "data/velocity_grid.h"
#include <QApplication>
#include <QBuffer>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QScreen>
#include <QWindow>
#include <QShortcut>
#include <QSysInfo>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QTextStream>
#include <cmath>
#include <ctime>
#include <iostream>
#include <map>
#include <numeric>
#include <stdexcept>
#include <limits>
#include <algorithm>
#include <memory>
#ifdef Q_OS_LINUX
#include <sys/resource.h>
#elif defined(Q_OS_WIN)
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#elif defined(Q_OS_MACOS)
#include <mach/mach.h>
#include <sys/resource.h>
#endif

using namespace rt4plot;
namespace {
bool selfTesting=false;
constexpr double missing=std::numeric_limits<double>::quiet_NaN();
void require(bool ok,const char*message){if(!ok)throw std::runtime_error(message);}
double ms(const QElapsedTimer&t){return t.nsecsElapsed()/1e6;}
qint64 statusValue(const QString&file,const QByteArray&key){
    QFile f(file);if(!f.open(QIODevice::ReadOnly))return -1;
    for(const auto&l:f.readAll().split('\n'))if(l.startsWith(key+':'))return l.mid(key.size()+1).simplified().split(' ').front().toLongLong()*1024;
    return -1;
}
qint64 availableMemory(){
#ifdef Q_OS_LINUX
    auto avail=statusValue("/proc/meminfo","MemAvailable");
    QFile limit("/sys/fs/cgroup/memory.max"),used("/sys/fs/cgroup/memory.current");
    if(limit.open(QIODevice::ReadOnly)&&used.open(QIODevice::ReadOnly)){bool ok=false;auto n=limit.readAll().trimmed().toLongLong(&ok);if(ok)avail=std::min(avail,n-used.readAll().trimmed().toLongLong());}return avail;
#elif defined(Q_OS_WIN)
    MEMORYSTATUSEX m{};m.dwLength=sizeof m;return GlobalMemoryStatusEx(&m)?qint64(m.ullAvailPhys):-1;
#elif defined(Q_OS_MACOS)
    vm_statistics64_data_t info{};mach_msg_type_number_t count=HOST_VM_INFO64_COUNT;
    if(host_statistics64(mach_host_self(),HOST_VM_INFO64,reinterpret_cast<host_info64_t>(&info),&count)==KERN_SUCCESS)return qint64(info.free_count+info.inactive_count)*vm_kernel_page_size;
    return -1;
#else
    return -1;
#endif
}
qint64 rss(bool peak){
#ifdef Q_OS_LINUX
    return statusValue("/proc/self/status",peak?"VmHWM":"VmRSS");
#elif defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS m{};m.cb=sizeof m;if(GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof m))return peak?m.PeakWorkingSetSize:m.WorkingSetSize;return -1;
#elif defined(Q_OS_MACOS)
    if(peak){rusage u{};getrusage(RUSAGE_SELF,&u);return u.ru_maxrss;}
    mach_task_basic_info_data_t info{};mach_msg_type_number_t count=MACH_TASK_BASIC_INFO_COUNT;
    return task_info(mach_task_self(),MACH_TASK_BASIC_INFO,reinterpret_cast<task_info_t>(&info),&count)==KERN_SUCCESS?info.resident_size:-1;
#else
    return -1;
#endif
}
double processCpuMs(){
#ifdef Q_OS_WIN
    FILETIME creation{},exit{},kernel{},user{};if(GetProcessTimes(GetCurrentProcess(),&creation,&exit,&kernel,&user)){ULARGE_INTEGER k{},u{};k.LowPart=kernel.dwLowDateTime;k.HighPart=kernel.dwHighDateTime;u.LowPart=user.dwLowDateTime;u.HighPart=user.dwHighDateTime;return (k.QuadPart+u.QuadPart)/10000.;}
#elif defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
    rusage r{};if(getrusage(RUSAGE_SELF,&r)==0)return 1000.*(r.ru_utime.tv_sec+r.ru_stime.tv_sec)+(r.ru_utime.tv_usec+r.ru_stime.tv_usec)/1000.;
#endif
    return 1000.*std::clock()/CLOCKS_PER_SEC;
}
using gpu_test::synthetic;
QJsonObject counters(ResourceCounters c){return {{"cache_bytes",qint64(c.cacheBytes)},{"surface_bytes",qint64(c.surfaceBytes)},{"framebuffer_bytes",qint64(c.framebufferBytes)},{"geometry_bytes",qint64(c.geometryBytes)},{"overlay_bytes",qint64(c.overlayBytes)},{"software_raster_bytes",qint64(c.softwareRasterBytes)},{"staging_bytes",qint64(c.stagingBytes)},{"peak_staging_bytes",qint64(c.peakStagingBytes)},{"peak_owned_bytes",qint64(c.peakOwnedBytes)},{"sample_uploads",qint64(c.sampleUploads)},{"sample_bytes",qint64(c.sampleBytes)},{"axis_uploads",qint64(c.axisUploads)},{"axis_bytes",qint64(c.axisBytes)},{"other_bytes",qint64(c.otherBytes)},{"hits",qint64(c.hits)},{"misses",qint64(c.misses)},{"evictions",qint64(c.evictions)},{"retired",qint64(c.retired)},{"entries",qint64(c.entries)},{"groups",qint64(c.groups)},{"pinned",qint64(c.pinned)},{"stale_entries",qint64(c.staleEntries)}};}
QJsonObject caps(Capabilities c){return {{"vendor",c.vendor},{"renderer",c.renderer},{"version",c.version},{"glsl",c.glsl},{"major",c.major},{"minor",c.minor},{"max_texture",c.maxTexture},{"max_array_layers",c.maxArrayLayers},{"actual_swap_interval",c.swapInterval},{"supported",c.supported},{"timer_queries",c.timerQueries},{"reason",c.reason}};}
void settle(){QCoreApplication::sendPostedEvents();QCoreApplication::processEvents();}
FrameMetrics waitAction(RenderHost&h,const std::function<void()>&action,int timeoutMs=90000){
    auto previous=h.lastFrame().frame;FrameMetrics accumulated;QElapsedTimer clock;clock.start();
    QEventLoop loop;QTimer timeout;timeout.setSingleShot(true);QObject::connect(&timeout,&QTimer::timeout,&loop,&QEventLoop::quit);
    h.frameCompleted=[&](const FrameMetrics&m){if(m.frame==previous)return;accumulated.statsMs+=m.statsMs;accumulated.statistics.accumulate(m.statistics);accumulated.layoutMs+=m.layoutMs;accumulated.cpuMs+=m.cpuMs;accumulated.uploadMs+=m.uploadMs;if(m.usable&&accumulated.firstUsableMs<0)accumulated.firstUsableMs=ms(clock);if(m.complete)loop.quit();};
    action();if(h.lastFrame().frame==previous||!h.lastFrame().complete){timeout.start(selfTesting?std::min(timeoutMs,5000):timeoutMs);loop.exec();}
    h.frameCompleted={};
    if(h.lastFrame().frame==previous||!h.lastFrame().complete)throw std::runtime_error("Timed out waiting for complete renderer frame; last="+std::to_string(h.lastFrame().frame)+" previous="+std::to_string(previous)+" pending="+std::to_string(h.lastFrame().pending)+" reason="+h.lastFrame().reason.toStdString());
    auto result=h.lastFrame();result.statsMs=accumulated.statsMs;result.statistics=accumulated.statistics;result.layoutMs=accumulated.layoutMs;result.cpuMs=accumulated.cpuMs;result.uploadMs=accumulated.uploadMs;result.firstUsableMs=accumulated.firstUsableMs;result.changedMs=ms(clock);return result;
}
FrameMetrics waitFrame(RenderHost&h,bool request=true,int timeoutMs=90000){return waitAction(h,[&]{if(request)h.requestFrame();},timeoutMs);}
Scene sceneFor(const DatasetView&view,bool axes=true){
    Scene s;s.source=&view;s.camera={{view.timeRange(),false},{view.velocityRange(),false}};s.axes=axes;return s;
}
QJsonObject viewportJson(const Viewport&v){return {{"logical_width",v.logical.width()},{"logical_height",v.logical.height()},{"dpr",v.dpr},{"framebuffer_width",v.framebuffer().width()},{"framebuffer_height",v.framebuffer().height()},{"plot_x",v.physicalPlot.x()},{"plot_y",v.physicalPlot.y()},{"plot_width",v.physicalPlot.width()},{"plot_height",v.physicalPlot.height()}};}
void saveJson(const QString&path,const QJsonObject&o){
    auto bytes=QJsonDocument(o).toJson(QJsonDocument::Indented);if(path.isEmpty()){std::cout<<bytes.constData();return;}
    QSaveFile file(path);require(file.open(QIODevice::WriteOnly),"Cannot open JSON output");require(file.write(bytes)==bytes.size()&&file.commit(),"Cannot write JSON output");
}
double quantile(std::vector<double>v,double f){if(v.empty())return -1;std::sort(v.begin(),v.end());return v[std::min(v.size()-1,std::size_t(std::ceil(f*v.size())-1))];}
QJsonObject summary(const QJsonArray&frames,double wall,double cpu){
    std::vector<double> changed,stat,submission,gpu,swap,lookup,upload;
    int gpuFrames=0,missed=0;double deadline=0;
    qint64 statHits=0,statMisses=0,blockHits=0,blocksBuilt=0,blocksInvalidated=0,statInvalidated=0,scanned=0,retries=0,maxCache=0,maxScratch=0,maxWorkers=0;
    std::vector<double> lookupStat,invalidationStat;
    for(auto v:frames){auto o=v.toObject();changed.push_back(o["changed_ms"].toDouble());stat.push_back(o["stats_ms"].toDouble());submission.push_back(o["cpu_ms"].toDouble());upload.push_back(o["upload_ms"].toDouble());
        if(o["gpu_ms"].toDouble(-1)>=0)gpu.push_back(o["gpu_ms"].toDouble());
        if(o["swap_ms"].toDouble(-1)>=0)swap.push_back(o["swap_ms"].toDouble());
        if(o["lookup_ms"].toDouble(-1)>=0)lookup.push_back(o["lookup_ms"].toDouble());
        if(o["gpu"].toBool())++gpuFrames;
        statHits+=o["stats_hits"].toInteger();statMisses+=o["stats_misses"].toInteger();
        blockHits+=o["stats_block_hits"].toInteger();blocksBuilt+=o["stats_blocks_built"].toInteger();
        blocksInvalidated+=o["stats_blocks_invalidated"].toInteger();statInvalidated+=o["stats_invalidated"].toInteger();
        scanned+=o["stats_scanned_cells"].toInteger();retries+=o["stats_retries"].toInteger();
        maxCache=std::max(maxCache,o["stats_cache_bytes"].toInteger());maxScratch=std::max(maxScratch,o["stats_scratch_bytes"].toInteger());maxWorkers=std::max(maxWorkers,o["stats_workers"].toInteger());
        lookupStat.push_back(o["stats_lookup_ms"].toDouble());invalidationStat.push_back(o["stats_invalidation_ms"].toDouble());
        deadline=o["display_period_ms"].toDouble();if(deadline>0&&o["changed_ms"].toDouble()>deadline)++missed;}
    return {{"frames",frames.size()},{"gpu_frames",gpuFrames},{"wall_ms",wall},{"process_cpu_ms",cpu},{"cpu_percent_one_core",wall?100*cpu/wall:0},{"complete_frame_throughput_per_s",wall?1000*frames.size()/wall:0},
       {"changed_p50_ms",quantile(changed,.5)},{"changed_p95_ms",quantile(changed,.95)},{"changed_p99_ms",quantile(changed,.99)},{"stats_p50_ms",quantile(stat,.5)},{"stats_p95_ms",quantile(stat,.95)},{"stats_p99_ms",quantile(stat,.99)},
       {"stats_hits",statHits},{"stats_misses",statMisses},{"stats_block_hits",blockHits},{"stats_blocks_built",blocksBuilt},{"stats_blocks_invalidated",blocksInvalidated},{"stats_invalidated",statInvalidated},{"stats_scanned_cells",scanned},{"stats_retries",retries},{"stats_max_cache_bytes",maxCache},{"stats_max_scratch_bytes",maxScratch},{"stats_max_workers",maxWorkers},{"stats_lookup_p50_ms",quantile(lookupStat,.5)},{"stats_invalidation_p50_ms",quantile(invalidationStat,.5)},{"cpu_p50_ms",quantile(submission,.5)},{"upload_p50_ms",quantile(upload,.5)},
       {"gpu_query_count",int(gpu.size())},{"gpu_data_pass_p50_ms",quantile(gpu,.5)},{"gpu_data_pass_p95_ms",quantile(gpu,.95)},{"swap_return_p50_ms",quantile(swap,.5)},{"lookup_p50_ms",quantile(lookup,.5)},
       {"cpu_changed_over_refresh_period",missed},{"presentation_deadlines_missed",QJsonValue::Null},{"physical_presentation_fps",QJsonValue::Null}};
}
QJsonObject frameJson(FrameMetrics m,ResourceCounters before,ResourceCounters after,QString scenario,double lookup,double refresh){
    return {{"id",qint64(m.frame)},{"scenario",scenario},{"gpu",m.gpu},{"usable",m.usable},{"first_usable_ms",m.firstUsableMs},{"reason",m.reason},{"stats_ms",m.statsMs},{"stats_hits",qint64(m.statistics.hits)},{"stats_misses",qint64(m.statistics.misses)},{"stats_invalidated",qint64(m.statistics.invalidated)},{"stats_block_hits",qint64(m.statistics.blockHits)},{"stats_blocks_built",qint64(m.statistics.blocksBuilt)},{"stats_blocks_invalidated",qint64(m.statistics.blocksInvalidated)},{"stats_scanned_cells",qint64(m.statistics.scannedCells)},{"stats_retries",qint64(m.statistics.retries)},{"stats_workers",qint64(m.statistics.workers)},{"stats_cache_bytes",qint64(m.statistics.cacheBytes)},{"stats_scratch_bytes",qint64(m.statistics.scratchBytes)},{"stats_lookup_ms",m.statistics.lookupMs},{"stats_invalidation_ms",m.statistics.invalidationMs},{"layout_ms",m.layoutMs},{"upload_ms",m.uploadMs},{"cpu_ms",m.cpuMs},{"gpu_ms",m.gpuMs},{"changed_ms",m.changedMs},{"swap_ms",m.swapMs},{"lookup_ms",lookup},{"display_period_ms",refresh>0?1000/refresh:0},
        {"sample_uploads",qint64(after.sampleUploads-before.sampleUploads)},{"sample_bytes",qint64(after.sampleBytes-before.sampleBytes)},{"axis_bytes",qint64(after.axisBytes-before.axisBytes)},{"other_bytes",qint64(after.otherBytes-before.otherBytes)},{"hits",qint64(after.hits-before.hits)},{"misses",qint64(after.misses-before.misses)},{"evictions",qint64(after.evictions-before.evictions)},{"cache_bytes",qint64(after.cacheBytes)},{"surface_bytes",qint64(after.surfaceBytes)},{"framebuffer_bytes",qint64(after.framebufferBytes)},{"geometry_bytes",qint64(after.geometryBytes)},{"overlay_bytes",qint64(after.overlayBytes)},{"software_raster_bytes",qint64(after.softwareRasterBytes)},{"rss_bytes",rss(false)},{"peak_rss_bytes",rss(true)}};
}
void saveCsv(const QString&path,const QJsonArray&frames){
    if(path.isEmpty())return;
    QSaveFile f(path);require(f.open(QIODevice::WriteOnly),"Cannot open CSV");
    const QStringList columns={"id","scenario","gpu","usable","first_usable_ms","reason","stats_ms","stats_hits","stats_misses","stats_invalidated","stats_block_hits","stats_blocks_built","stats_blocks_invalidated","stats_scanned_cells","stats_retries","stats_workers","stats_cache_bytes","stats_scratch_bytes","stats_lookup_ms","stats_invalidation_ms","layout_ms","upload_ms","cpu_ms","gpu_ms","changed_ms","swap_ms","lookup_ms","sample_uploads","sample_bytes","axis_bytes","other_bytes","hits","misses","evictions","cache_bytes","surface_bytes","framebuffer_bytes","geometry_bytes","overlay_bytes","software_raster_bytes","rss_bytes","peak_rss_bytes"};
    QTextStream out(&f);out<<columns.join(',')<<'\n';for(auto v:frames){auto o=v.toObject();QStringList row;for(auto key:columns){auto value=o[key];QString x=value.isString()?value.toString():value.isBool()?QString::number(value.toBool()):QString::number(value.toDouble(),'g',16);x.replace("\"","");row<<("\""+x+"\"");}out<<row.join(',')<<'\n';}out.flush();require(f.commit(),"Cannot write CSV");
}
QJsonObject strokeBenchmark(const QCommandLineParser& args, BackendChoice backend)
{
    const int observations = args.value("observations").toInt();
    const int channels = args.value("channels").toInt();
    const int repetitions = args.value("frames").toInt();
    require(observations > 0 && channels >= 128 && repetitions > 0, "Invalid stroke workload");
    const auto estimate = qint64(observations) * channels * 24;
    require(availableMemory() < 0 || availableMemory() > estimate + qint64(768 * MiB), "Insufficient measured memory for stroke workload");
    auto data = synthetic(observations, channels, args.isSet("heterogeneous"), 726141, 1, true);
    DatasetView view;
    view.publish(data);
    std::vector<std::size_t> epochs;
    for (std::size_t i = 0; i < data.size() && epochs.size() < 48; ++i) {
        const auto epoch = (i + data.size() / 2) % data.size();
        if (view.channelAt(epoch, 1.) >= 0) epochs.push_back(epoch);
    }
    require(epochs.size() >= 2, "Stroke workload needs two covered epochs");
    QJsonArray cases;
    const QStringList routes = args.value("stroke-workload").split(',');
    const auto style = args.value("stroke-style");
    require(style=="mixed"||style=="solid"||style=="dash"||style=="dash-dot","Unknown stroke style");
    const auto fixedStyle = style=="solid" ? Qt::SolidLine : style=="dash" ? Qt::DashLine : Qt::DashDotLine;
    const std::array styles{Qt::SolidLine,Qt::DashLine,Qt::DashDotLine};
    const int pngRepetitions = args.value("stroke-png-repeats").toInt();
    require(pngRepetitions>0,"Invalid PNG repetition count");
    for (const auto& route : routes) {
        const bool generic=route=="generic"||route=="generic-thin";
        const bool thin=route=="thin"||route=="generic-thin";
        require(generic||thin||route=="native","Unknown stroke route");
        for (const int count : {2, int(epochs.size())}) {
            ResourceManager resources;
            resources.setDetailedProfiling(true);
            Chart chart(nullptr, &resources, nullptr, backend);
            chart.setWindowTitle("RT4SV++ stroke benchmark");
            chart.resize(1050, 620);
            const Range homeX(-38., 38.);
            chart.xAxis->setRange(homeX);
            chart.yAxis->setRange(-.4, 8.5);
            auto setPolarization = [&](Polarization pol) {
                for (int i = 0; i < count; ++i) {
                    auto* series = chart.graph(i);
                    const auto epoch = epochs[i];
                    if (generic) {
                        const auto& row = view.record(epoch);
                        series->setStableSource(row.channels.size(), [&,epoch,pol](std::size_t channel) {
                            return Point{view.record(epoch).velocityKmPerSecond[channel], view.sample(epoch,channel,pol,false)};
                        }, row.velocityKmPerSecond.front() < row.velocityKmPerSecond.back());
                    } else series->setNative(view, epoch, pol);
                }
            };
            const std::array<QColor,4> colors{QColor("#73BDF3"), QColor("#FAC070"), QColor("#67D69C"), QColor("#F45B97")};
            for (int i = 0; i < count; ++i) {
                auto* series = chart.addGraph();
                series->setPen(QPen(colors[i % colors.size()], thin ? 1. : (i == 0 ? 2.5 : 1.5),
                                     style=="mixed"?styles[i%styles.size()]:fixedStyle));
                series->setLineStyle(Series::Connected);
            }
            setPolarization(StokesI);
            chart.graph(0)->setSelection(SelectedPoint{16});
            QJsonArray frames;
            auto* host = chart.host();
            std::map<Id,double> gpuTimes;
            auto collectGpuTime = [&] {
                const auto timing = host->diagnostics().gpuTiming;
                if (timing.ms >= 0) gpuTimes[timing.frame] = timing.ms;
            };
            auto measure = [&](const QString& name, const std::function<void()>& action) {
                const auto before = resources.counters();
                const auto frame = waitAction(*host, action);
                require(frame.usable, "Stroke frame unusable");
                if (args.isSet("require-gpu") && !frame.gpu)
                    throw std::runtime_error(("Stroke draw fell back: " + frame.reason).toStdString());
                require(chart.scene().traces.size() == (generic ? 0u : std::size_t(count)),
                        "Unexpected native stroke route");
                auto row = frameJson(frame, before, resources.counters(), name, -1, 0);
                row["pss_bytes"] = statusValue("/proc/self/smaps_rollup", "Pss");
                frames.append(row);
                collectGpuTime();
            };
            measure("activation", [&] { chart.show(); chart.replot(); });
            for (int i = 0; i < repetitions; ++i) {
                measure("warm", [&] { host->requestFrame(); });
                measure("zoom", [&] { chart.xAxis->setRange(-16. + i*.01, 16. - i*.01); chart.replot(); });
                measure("pan", [&] { chart.xAxis->moveRange(i%2 ? -.4 : .4); chart.replot(); });
                measure("polarization", [&] { setPolarization(i%2 ? StokesI : StokesV); chart.replot(); });
                chart.xAxis->setRange(homeX);
                measure("return", [&] { chart.replot(); });
            }
            if (backend != BackendChoice::Software) {
                for (int i = 0; i < 3; ++i) {
                    waitFrame(*host);
                    collectGpuTime();
                }
                for (int i = 0; i < frames.size(); ++i) {
                    auto row = frames[i].toObject();
                    const auto timing = gpuTimes.find(Id(row["id"].toInteger()));
                    if (timing != gpuTimes.end()) {
                        row["gpu_ms"] = timing->second;
                        frames[i] = row;
                    }
                }
            }
            const auto directory = args.value("capture");
            const auto capture = directory.isEmpty() ? QString{} : directory + "-" + route + "-" + QString::number(count);
            if (!capture.isEmpty()) require(host->capture().save(capture + "-screen.png"), "Stroke screen capture failed");
            QJsonArray pngFrames;
            double firstRender2x = -1.;
            if(!args.isSet("stroke-no-png")){
                for(double scale:{1.,2.})for(int i=0;i<pngRepetitions;++i){
                    QElapsedTimer png;
                    png.start();
                    const auto image=chart.renderImage(chart.size(),scale);
                    const auto renderMs=ms(png);
                    QByteArray encoded;
                    QBuffer buffer(&encoded);
                    buffer.open(QIODevice::WriteOnly);
                    png.restart();
                    require(image.save(&buffer,"PNG"),"Stroke PNG encoding failed");
                    pngFrames.append(QJsonObject{{"dpr",scale},{"render_ms",renderMs},{"encode_ms",ms(png)},
                        {"width",image.width()},{"height",image.height()},{"encoded_bytes",qint64(encoded.size())}});
                    if(i==0){
                        if(scale==2.)firstRender2x=renderMs;
                        if(!capture.isEmpty()){
                            const auto suffix=scale==2.?QStringLiteral("-export.png"):QStringLiteral("-export-1x.png");
                            require(image.save(capture+suffix),"Stroke PNG capture failed");
                        }
                    }
                }
            }
            cases.append(QJsonObject{{"route", route}, {"overlay_count", count}, {"frames", frames},
                {"png_render_ms",firstRender2x}, {"png_frames",pngFrames}, {"viewport", viewportJson(host->viewport())},
                {"capabilities", caps(host->capabilities())}, {"resources", counters(resources.counters())}});
        }
    }
    return {{"status", "completed"}, {"observations", observations}, {"channels", channels},{"style",style},
            {"heterogeneous", args.isSet("heterogeneous")}, {"platform", QApplication::platformName()}, {"cases", cases}};
}
QString digest(const spectral_container&data){
    QCryptographicHash hash(QCryptographicHash::Sha256);
    // Exact native double/float bit patterns and axes. Derived Stokes are
    // hashed in bounded double chunks in the same order as stored doubles.
    const auto append = [&](const auto* samples, std::size_t count) {
        hash.addData(QByteArray::fromRawData(reinterpret_cast<const char*>(samples),
                                            qsizetype(count * sizeof(*samples))));
    };
    std::array<double, 512> scratch;
    for (const auto& o : data.observations()) {
        append(&o.mjd, 1);
        append(o.rms.data(), o.rms.size());
        append(o.normalization.data(), o.normalization.size());
        append(o.velocityKmPerSecond.values().data(), o.velocityKmPerSecond.size());
        for (const auto& row : o.flux) {
            row.visit([&](const auto& samples) {
                using Values = std::decay_t<decltype(samples)>;
                if constexpr (std::is_same_v<Values, std::vector<float>> ||
                              std::is_same_v<Values, std::vector<double>>) {
                    append(samples.data(), samples.size());
                } else {
                    for (std::size_t first = 0; first < samples.size(); first += scratch.size()) {
                        const auto count = std::min(scratch.size(), samples.size() - first);
                        for (std::size_t i = 0; i < count; ++i)
                            scratch[i] = samples[first + i];
                        append(scratch.data(), count);
                    }
                }
            });
        }
    }
    return QString::fromLatin1(hash.result().toHex());
}
QJsonObject verify(bool requireGpu,BackendChoice backend,const QString&output){
    selfTesting=true;QJsonObject result;int cases=0;std::cerr<<"analytical geometry and map parity"<<std::endl;
    // Independent hand-computed native geometry, including exact midpoint tie.
    std::vector<Observation> observations;
    for(int i=0;i<6;++i){Observation o;o.mjd=60000+(i==1?0:i*.5);o.jd=o.mjd+2400000.5;std::vector<double> grid={-3,-1,.5,2,5};if(i==2)std::reverse(grid.begin(),grid.end());if(i==3)for(auto&x:grid)x+=40;
        o.velocityKmPerSecond=SharedAxis(grid);o.channels=SharedAxis({1,2,3,4,5});o.rms={.1,.2,.3,.4};
        std::vector<double> values={i==0?-2.:i==4?0.:2.,2.,i==2?missing:7.,1.,-1.};
        for(auto&r:o.flux)r=SampleRow(values);
        if(i%2==0){
            o.flux[Lhc]=SampleRow(std::vector<float>(values.begin(),values.end()));
            spectral_analysis::deriveStokes(o);
        }
        observations.push_back(std::move(o));}
    spectral_container d(std::move(observations));DatasetView view;view.publish(d);
    require(view.epochAt(60000)==0,"Duplicate time representative");require(view.channelAt(0,-2)==1,"Velocity midpoint tie");require(view.channelAt(2,-2)==3,"Descending midpoint tie");require(view.channelAt(3,0)<0,"Uncovered grid");++cases;
    auto camera=Camera{{{60000,60000.0000001},false},{{-1e-8,1e-8},false}};auto vp=Viewport::layout({3440,1440},2,false);
    auto p=vp.pixel(camera,{60000.00000005,0});auto back=vp.coordinate(camera,p);require(back.x()==60000.00000005&&std::abs(back.y())<1e-23,"Deep double inverse transform");
    Axis log{{1e-10,1e10},true};require(std::abs(log.fraction(log.coord(.23))-.23)<1e-12,"Log transform");++cases;
    auto stats=exactStatistics(view,view.timeRange(),view.velocityRange(),StokesI,false);
    require(stats.finite==24&&stats.percentile==7&&std::abs(stats.floor-.2)<1e-15,"Exact independent color statistics");++cases;
    auto scene=sceneFor(view,false);scene.exactColor=false;scene.fixedColor={-3,8};
    QImage reference=softwareMap(scene,Viewport::layout({200,150},1,false),scene.fixedColor);
    require(!reference.isNull(),"Software raster");for(int y=0;y<150;++y)for(int x=0;x<200;++x){auto c=Viewport::layout({200,150},1,false).physicalCenter(scene.camera,x,y);auto h=hit(view,c.x(),c.y(),scene.pol,false);int idx=h?colorIndex(h->value,scene.fixedColor,false):-1;require(reference.pixel(x,y)==(idx<0?0:paletteTable(scene.palette)[idx]),"Exact software pixel classification");}++cases;
    ResourceManager manager;
    require(!requireGpu||backend!=BackendChoice::Software,"Conflicting GPU and software self-test options");
    if(requireGpu)backend=BackendChoice::OpenGL;
    auto compare=[&](RenderHost&host){
        const auto m=waitFrame(host);if(requireGpu)require(m.gpu,"Expected GPU frame");if(backend==BackendChoice::Software)require(!m.gpu,"Expected software frame");
        auto actual=host.capture().convertToFormat(QImage::Format_ARGB32);
        const auto v=host.viewport();auto expected=softwareMap(scene,v,scene.fixedColor);
        require(actual.size()==expected.size(),"Framebuffer size mismatch");
        int mismatches=0;const auto&lut=paletteTable(scene.palette);
        for(int y=0;y<actual.height();++y)for(int x=0;x<actual.width();++x){
            auto xy=v.physicalCenter(scene.camera,x,y);auto sample=hit(view,xy.x(),xy.y(),scene.pol,scene.normalized);
            int idx=sample?colorIndex(sample->value,scene.fixedColor,scene.logColor):-1;auto pixel=actual.pixel(x,y);
            if(idx<0){if(pixel!=scene.background.rgb())++mismatches;}
            else{bool ok=false;for(int j=std::max(0,idx-1);j<=std::min(349,idx+1);++j)if(pixel==lut[j])ok=true;if(!ok)++mismatches;}
        }
        if(mismatches){if(!output.isEmpty()){actual.save(output+".actual.png");expected.save(output+".software.png");}throw std::runtime_error("GPU/software map parity mismatches: "+std::to_string(mismatches));}
        ++cases;return m.gpu;
    };
    bool gpu=false;
    {RenderHost host(scene,manager,backend);host.resize(320,220);host.show();gpu=compare(host);result["capabilities"]=caps(host.capabilities());
      auto start=manager.counters();for(int i=0;i<6;++i){scene.palette=Palette(i);++scene.styleRevision;compare(host);}
      scene.logColor=true;scene.fixedColor={.1,8};compare(host);require(manager.counters().sampleBytes==start.sampleBytes,"Palette/log warm upload");
      auto fullCamera=scene.camera;scene.camera.x.zoom(.7,.5);scene.camera.y.zoom(.8,.5);compare(host);scene.camera.x.pan(.1);compare(host);
      require(manager.counters().sampleBytes==start.sampleBytes,"Resident camera upload");scene.camera=fullCamera;compare(host);
      d.setNormalizationCoeffs(1,1);view.displayChanged();scene.normalized=true;scene.fixedColor={.1,8};compare(host);
      require(manager.counters().sampleBytes==start.sampleBytes,"Normalization raw upload");
      d.setNormalizationCoeffs(3,3);view.displayChanged();compare(host);require(manager.counters().sampleBytes==start.sampleBytes,"Nonfinite coefficient raw upload");
      scene.normalized=false;scene.logColor=false;scene.fixedColor={-3,8};
      view.rowsChanged(0,1u<<StokesI);auto old=manager.counters();compare(host);if(gpu)require(manager.counters().sampleUploads==old.sampleUploads+1,"Selective row invalidation");
      auto gen=view.generation();view.publish(d);require(view.generation()!=gen,"Generation tied to pointer");compare(host);if(gpu)require(manager.counters().retired>0,"Old generation not retired");
      scene.interaction.selectNative(view,1,1,StokesI,false);scene.interaction.refresh(view,StokesI,false);require(scene.interaction.selection->epoch==1,"Duplicate selection lost");
      auto selected=scene.interaction.selection;host.forceAllocationFailure=true;auto m=waitFrame(host);require(!m.gpu&&scene.interaction.selection->epoch==selected->epoch,"Forced allocation recovery");
      host.forceAllocationFailure=false;scene.interaction.reset();
      if(gpu){host.recreate(BackendChoice::OpenGL);compare(host);}
      host.forceSoftware();require(!waitFrame(host).gpu,"Independent software fallback");++cases;
    }
    require(manager.counters().cacheBytes==0&&manager.counters().surfaceBytes==0&&manager.counters().entries==0,"Final resource ownership");++cases;
    std::cerr<<"masked temporal coverage on CPU and GPU"<<std::endl;
    for (auto storage : {ExactStorage::Lazy, ExactStorage::Full}) {
        std::vector<Observation> rows;
        for (double t : {60000.,60001.,60002.,60042.,60043.}) {
            Observation row;
            row.mjd = t;
            row.channels = {1,2,3,4,5};
            row.velocityKmPerSecond = t == 60042. ? SharedAxis{2,1,0,-1,-2} : SharedAxis{-2,-1,0,1,2};
            row.flux[Lhc] = SampleRow(std::vector<float>(5,2.F));
            row.flux[Rhc] = SampleRow(std::vector<float>(5,4.F));
            row.stokesStorage = storage;
            spectral_analysis::deriveStokes(row);
            rows.push_back(std::move(row));
        }
        spectral_container fixture(std::move(rows));
        view.setTemporalCoverage(GapDisplayMode::Disabled, 0.);
        view.publish(fixture);
        scene=sceneFor(view,false);
        scene.exactColor=false;
        scene.fixedColor={.5,6.};
        scene.camera.y.range={-2.,2.};
        RenderHost host(scene,manager,backend);
        host.resize(316,164);host.show();
        for (unsigned p=0; p<polarizationCount; ++p) {
            scene.pol=Polarization(p);
            if(gpu) require(waitFrame(host).gpu,"Preloaded exact map uses GL");
            else waitFrame(host);
        }
        const auto unmasked=host.capture();
        const auto before=manager.counters();
        const auto generation=view.generation();
        const auto display=view.displayRevision();
        StatisticsCache viewportStats;
        StatisticsMetrics measurements;
        require(viewportStats.calculate(view,{60008,60036},{-2,2},StokesI,false,measurements).finite==10,
                "Historical exact viewport population");
        view.setTemporalCoverage(GapDisplayMode::Markers,10.);
        waitFrame(host);
        require(unmasked==host.capture(),"Marker mode shares historical raster geometry");
        view.setTemporalCoverage(GapDisplayMode::Masked,10.);
        require(view.epochAt(60007.)==2 && view.epochAt(60037.)==3 &&
                !hit(view,60022.,0.,StokesI,false),"Masked MJD hit and closed covered endpoints");
        require(viewportStats.calculate(view,{60008,60036},{-2,2},StokesI,false,measurements).finite==0 &&
                viewportStats.calculate(view,{60006,60008},{-2,2},StokesI,false,measurements).finite==5,
                "Coverage revision separates exact viewport populations");
        const auto originalCamera=scene.camera;
        for (unsigned p=0; p<polarizationCount; ++p) {
            scene.pol=Polarization(p);
            scene.logColor=p%2;
            scene.normalized=p>=2;
            scene.palette=p%2 ? Palette::Thermal : Palette::Grayscale;
            scene.background=p%2 ? QColor(249,249,249) : QColor(35,35,37);
            const auto frame=waitFrame(host);
            if(gpu) require(frame.gpu,"Covered runs stay on GL");
            const auto screen=host.capture().convertToFormat(QImage::Format_ARGB32);
            const auto vp=host.viewport();
            const auto raster=softwareMap(scene,vp,scene.fixedColor);
            const auto checkColor=[&](QRgb pixel, int idx) {
                const auto& palette=paletteTable(scene.palette);
                return pixel==palette[idx] || (idx>0 && pixel==palette[idx-1]) ||
                    (idx<349 && pixel==palette[idx+1]);
            };
            const double amplitudes[]={3.,1.,2.,4.};
            const int index=colorIndex(amplitudes[p],scene.fixedColor,scene.logColor);
            for(int x=0;x<raster.width();++x) {
                const double t=vp.physicalCenter(scene.camera,x,0).x();
                const bool missingTime=t>60007. && t<60037.;
                for(int y=0;y<raster.height();++y) {
                    if (missingTime) {
                        require(raster.pixel(x,y)==0 && screen.pixel(x,y)==scene.background.rgb(),
                                "Analytical gap pixel is transparent on CPU and neutral on canvas");
                    } else {
                        require(raster.pixel(x,y)==paletteTable(scene.palette)[index] && checkColor(screen.pixel(x,y),index),
                                "Analytical covered pixel preserves its spectral value");
                    }
                }
            }
        }
        scene.interaction.selectNative(view,2,2,StokesI,false);
        waitFrame(host);
        const auto selectedFrame=host.capture().convertToFormat(QImage::Format_ARGB32);
        const auto viewport=host.viewport();
        for (int x=0;x<selectedFrame.width();++x) {
            const double mjd=viewport.physicalCenter(scene.camera,x,0).x();
            if (!(mjd>60007. && mjd<60037.)) continue;
            for (int y=0;y<selectedFrame.height();++y)
                require(selectedFrame.pixel(x,y)==scene.background.rgb(),"Crosshair and cell outline spare gap pixels");
        }
        scene.camera.x.range={60008,60036};
        if(gpu) require(waitFrame(host).gpu,"Gap-only viewport still uses GL");
        else waitFrame(host);
        const auto empty=host.capture().convertToFormat(QImage::Format_ARGB32);
        for(int y=0;y<empty.height();++y) for(int x=0;x<empty.width();++x)
            require(empty.pixel(x,y)==scene.background.rgb(),"Selection ink stays out of an uncovered viewport");
        scene.camera=originalCamera;
        scene.interaction.reset();
        view.setTemporalCoverage(GapDisplayMode::Masked,8.);
        waitFrame(host);
        view.setTemporalCoverage(GapDisplayMode::Disabled,10.);
        waitFrame(host);
        const auto after=manager.counters();
        require(before.sampleBytes==after.sampleBytes && before.axisBytes==after.axisBytes &&
                generation==view.generation() && display==view.displayRevision(),"Coverage changes keep resident payload and scientific revisions");
        view.clear();host.collectObsolete();
        require(view.temporalCoverage().capacityBytes()==0,"Temporal geometry is released on close");
        ++cases;
    }
    std::cerr<<"shared group, cache pressure, replacement and reparent"<<std::endl;
    // Wide irregular grid, real multi-surface share group and cache pressure.
    auto big=synthetic(84,2048,false,123);view.publish(big);scene=sceneFor(view,false);scene.exactColor=false;scene.fixedColor={-.5,7};
    Budgets limited{2*MiB,16*MiB,64*MiB,8*MiB};ResourceManager pressure(limited);
    {
        QWidget window;QHBoxLayout layout(&window);Scene other=scene;RenderHost a(scene,pressure,backend,&window),b(other,pressure,backend,&window);
        layout.addWidget(&a);layout.addWidget(&b);window.resize(640,240);window.show();waitFrame(a);waitFrame(b);
        auto c=pressure.counters();waitFrame(a);waitFrame(b);if(gpu){require(c.groups==1,"Sibling GL share group");require(pressure.counters().sampleBytes==c.sampleBytes,"Shared map payload reused");}
        result["shared_groups"]=qint64(c.groups);result["shared_hits"]=qint64(c.hits);
        for(unsigned i=0;i<4;++i){scene.pol=Polarization(i);other.pol=scene.pol;waitFrame(a);waitFrame(b);}
        if(gpu)require(pressure.counters().evictions>0,"Cache pressure did not evict");
        for(int i=0;i<5;++i){view.clear();a.collectObsolete();b.collectObsolete();big=synthetic(84,2048,false,124+i);view.publish(big);waitFrame(a);waitFrame(b);auto r=pressure.counters();require(r.cacheBytes<=limited.cache&&r.peakOwnedBytes<=limited.overall&&r.pinned==0&&r.staleEntries==0,"Budget or pin leak");}
        a.hide();settle();a.show();waitFrame(a);window.resize(680,260);waitFrame(b);
        // Reparent across top-level windows; native Qt may recreate context.
        QWidget moved;QVBoxLayout movedLayout(&moved);layout.removeWidget(&b);b.setParent(&moved);movedLayout.addWidget(&b);moved.resize(300,220);moved.show();waitFrame(b);
        movedLayout.removeWidget(&b);b.setParent(&window);layout.addWidget(&b);b.show();waitFrame(b);
        result["pressure"]=counters(pressure.counters());
    }
    require(pressure.counters().cacheBytes==0&&pressure.counters().surfaceBytes==0,"Shared resource final release");++cases;
    std::cerr<<"20 creation/destruction cycles"<<std::endl;
    for(int i=0;i<20;++i){RenderHost host(scene,manager,backend);host.resize(220,140);host.show();auto m=waitFrame(host);if(gpu)require(m.gpu,"GL lifecycle recreation");}
    require(manager.counters().cacheBytes==0&&manager.counters().surfaceBytes==0&&manager.counters().groups==0,"20 cycle leak");++cases;
    std::cerr<<"forced shader failure"<<std::endl;
    if(gpu){RenderHost host(scene,manager,backend);host.forceShaderFailure=true;host.resize(220,140);host.show();waitFrame(host);settle();require(!waitFrame(host).gpu,"Shader failure did not fall back");++cases;}
    std::cerr<<"ragged native chunks and line GPU"<<std::endl;
    // True > texture-limit width, spectral line and extreme-value software.
    auto hetero=synthetic(10,2048,true,555);view.publish(hetero);scene=sceneFor(view,false);scene.exactColor=false;scene.fixedColor={0,6};
    {RenderHost h(scene,manager,backend);h.resize(380,240);h.show();auto m=waitFrame(h);if(gpu)require(m.gpu,"Ragged >16384-channel map GPU");scene.map=false;scene.camera={{view.velocityRange(),false},{{-1,8},false}};for(std::size_t i=0;i<view.size();++i)scene.traces.push_back({i,StokesI,Qt::red});m=waitFrame(h);if(gpu)require(m.gpu,"GPU line chunks");require(!h.capture().isNull(),"Line image");++cases;}
    std::cerr<<"real edit, extreme precision and line parity"<<std::endl;
    // Real selective mutation on a complete native row, then failed staged
    // load leaves the published generation and unrelated sample keys intact.
    {
        auto seed=synthetic(4,2048,false,444);
        auto records=seed.observations();
        for(auto& record:records)spectral_analysis::deriveStokes(record);
        spectral_container editable(std::move(records));view.publish(editable);
        auto untouched=view.sampleKey(1,StokesI,0),old=view.sampleKey(0,StokesI,0);
        auto value=view.record(0).flux[StokesI][500];
        editable.rotate(1,1,true,true,false,false,false);view.rowsChanged(0,1u<<StokesI);
        require(!(old==view.sampleKey(0,StokesI,0))&&untouched==view.sampleKey(1,StokesI,0),"Affected row revision");
        require(value!=view.record(0).flux[StokesI][500] &&
                !view.record(0).flux[StokesI].isDerived() &&
                view.record(0).flux[StokesV].isDerived(),"Real edit did not produce only one Stokes override");
        auto generation=view.generation();try{spectral_container staged;staged.load({"g1-intentionally-nonexistent-observation.fits"});throw std::logic_error("Unexpected load success");}catch(const std::runtime_error&){}
        require(view.generation()==generation&&view.size()==4,"Failed staging changed published generation");view.clear();++cases;
    }
    {
        std::vector<Observation> records;
        for(int i=0;i<3;++i){Observation o;o.mjd=1e9+i*.00001;o.jd=o.mjd+2400000.5;std::vector<double> x={1e9,1e9+.00001,1e9+.00002,1e9+.00004,1e9+.00006};
            o.velocityKmPerSecond=SharedAxis(x);o.channels=SharedAxis({1,2,3,4,5});o.rms.fill(.5);for(auto&r:o.flux)r=SampleRow({0,1e200,missing,-1e200,0});records.push_back(std::move(o));}
        spectral_container extreme(std::move(records));view.publish(extreme);scene=sceneFor(view,false);scene.exactColor=false;scene.fixedColor={-1e200,1e200};
        require(view.epochAt(extreme.observation(1).mjd)==1&&view.channelAt(1,extreme.observation(1).velocityKmPerSecond[1])==1,"High-offset native lookup");
        RenderHost h(scene,manager,backend);h.resize(300,220);h.show();auto m=waitFrame(h);require(!m.gpu,"Extreme samples need precise software fallback");
        auto actual=h.capture().convertToFormat(QImage::Format_ARGB32);auto expected=softwareMap(scene,h.viewport(),scene.fixedColor);
        for(int y=0;y<actual.height();++y)for(int x=0;x<actual.width();++x){auto c=expected.pixel(x,y);require(actual.pixel(x,y)==(qAlpha(c)?c:scene.background.rgb()),"Extreme fallback pixel mismatch");}
        view.clear();h.collectObsolete();require(manager.counters().staleEntries==0,"Explicit obsolete collection");++cases;
    }
    {
        Observation o;o.mjd=60000;o.jd=2460000.5;o.velocityKmPerSecond=SharedAxis({0,1,2,3,4,5,6});o.channels=SharedAxis({1,2,3,4,5,6,7});
        for(auto&r:o.flux)r=SampleRow({0,1,10,missing,1,8,0});
        spectral_container lineData(std::vector<Observation>{o});view.publish(lineData);scene=sceneFor(view,false);scene.map=false;scene.camera={{{0,6},false},{{-1,11},false}};scene.traces={{0,StokesI,Qt::red}};
        RenderHost h(scene,manager,backend);h.resize(360,240);h.show();auto m=waitFrame(h);if(gpu)require(m.gpu,"Expected line GPU");
        auto actual=h.capture().convertToFormat(QImage::Format_ARGB32);auto vp=h.viewport();
        QImage expected(actual.size(),QImage::Format_ARGB32);expected.setDevicePixelRatio(vp.dpr);{QPainter p(&expected);paintSoftware(p,scene,vp,{0,1});}
        auto ink=[](QRgb c){return qRed(c)>230&&qGreen(c)<50&&qBlue(c)<50;};
        auto close=[&](const QImage&img,int x,int y){for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(img.rect().contains(x+dx,y+dy)&&ink(img.pixel(x+dx,y+dy)))return true;return false;};
        int count=0,bad=0;for(int y=0;y<actual.height();++y)for(int x=0;x<actual.width();++x){if(ink(actual.pixel(x,y))){++count;if(!close(expected,x,y))++bad;}if(ink(expected.pixel(x,y))&&!close(actual,x,y))++bad;}
        require(count>100&&bad==0,"Line geometry/NaN gap parity");
        view.clear();h.collectObsolete();view.publish(lineData);auto countersBefore=manager.counters();waitFrame(h);
        require(manager.counters().sampleBytes==countersBefore.sampleBytes,"Stale trace uploaded after generation replacement");view.clear();h.collectObsolete();++cases;
    }
    {
        std::cerr<<"bounded 3D surface and waterfall rendering"<<std::endl;
        spectrum3d::Source source;
        const std::array<double,5> days{60000,60001,60002,60042,60043};
        const TemporalCoverage coverage(days.size(),[&](std::size_t i){return days[i];},GapDisplayMode::Masked,10.);
        const spectrum3d::Domain domain{{{-3.,3.},{days.front(),days.back()},{}}};
        for (std::size_t i=0;i<days.size();++i)
            source.push_back({i,days[i],SharedAxis{-3.,-1.,0.,1.,3.},SampleRow{-3.,.5,2.,-.75,3.},i && coverage.canConnect(i-1,i)});
        rt4plot::Spectrum3DView display;
        display.amplitudeLabel="Amplitude (Jy)";
        Scene scene3d;scene3d.map=scene3d.axes=scene3d.exactColor=false;scene3d.spectrum=&display;
        scene3d.palette=Palette::Thermal;
        display.mesh=std::make_shared<const spectrum3d::Mesh>(spectrum3d::build(source,domain,spectrum3d::Mode::Surface,{}));
        RenderHost host(scene3d,manager,backend);
        host.resize(420,290);host.show();
        auto first=waitFrame(host);
        if(gpu) require(first.gpu,"3D surface uses the supported GL context");
        require(manager.counters().geometryBytes>0 || !gpu,"3D GPU geometry accounted");
        const auto initial=host.capture();
        require(!initial.isNull(),"3D surface capture");
        const auto before=manager.counters();
        display.camera.azimuth+=55.;display.camera.exaggeration=1.5;
        display.camera.projection=SpectrumCamera::Projection::Perspective;
        display.wireframe=true;
        waitFrame(host);
        const auto after=manager.counters();
        require(before.sampleBytes==after.sampleBytes && before.axisBytes==after.axisBytes && before.otherBytes==after.otherBytes,
                "3D camera and visual transforms leave all buffers resident");
        require(initial!=host.capture(),"3D perspective and orbit change the rendered frame");
        display.mesh=std::make_shared<const spectrum3d::Mesh>(spectrum3d::build(source,domain,spectrum3d::Mode::Waterfall,{}));
        waitFrame(host);
        require(host.capture()!=initial,"Waterfall draws independent lines");
        spectrum3d::Plan overview;
        overview.quality=spectrum3d::Quality::Coverage;
        display.mesh=std::make_shared<const spectrum3d::Mesh>(spectrum3d::build(source,domain,spectrum3d::Mode::Surface,overview));
        require(display.mesh->pairs==3 && !display.mesh->support.empty(),"Overview shows the eligible native strips");
        auto reduced=waitFrame(host);
        if(gpu) require(reduced.gpu,"Overview uses the supported GL context");
        require(!host.capture().isNull(),"Overview native capture");

        auto solitary=std::make_shared<spectrum3d::Mesh>();
        solitary->bounds={spectrum3d::Extent{1.,2.},spectrum3d::Extent{60000.,60001.},spectrum3d::Extent{-1.,1.}};
        solitary->vertices.push_back({0.f,0.f,0.f});
        solitary->native.push_back({9,17});
        solitary->points.push_back(0);
        display.mesh=solitary;
        const auto verifyPoint=[&]{
            display.curves=false;
            waitFrame(host);
            const auto background=host.capture();
            display.curves=true;
            waitFrame(host);
            require(background!=host.capture(),"A solitary finite channel draws on the canvas");
            const auto size=host.canvas()->size();
            const auto picked=rt4plot::pickSpectrum(display,size,QPointF(size.width()/2.,size.height()/2.));
            require(picked && picked->observation==9 && picked->channel==17,"A solitary channel has native picking");
        };
        verifyPoint();
        host.forceSoftware();
        require(!waitFrame(host).gpu && !host.capture().isNull(),"3D independent software fallback");
        verifyPoint();
        display.mesh.reset();host.collectObsolete();
        ++cases;
    }
    result["cases"]=cases;result["gpu_verified"]=gpu;result["final_counters"]=counters(manager.counters());result["status"]="passed";return result;
}

QJsonObject benchmark(QCommandLineParser&args,BackendChoice backend){
    auto integer=[&](const char*key){bool ok=false;int n=args.value(key).toInt(&ok);require(ok&&n>0,"Invalid positive integer");return n;};
    const int n=integer("observations"),width=integer("channels"),pols=integer("polarizations"),frames=integer("frames"),reps=integer("repetitions");
    require(pols==1||pols==2||pols==4,"Polarizations must be 1, 2 or 4");
    auto size=args.value("viewport").split('x');require(size.size()==2,"Viewport WIDTHxHEIGHT");int physicalWidth=size[0].toInt(),physicalHeight=size[1].toInt();require(physicalWidth>64&&physicalHeight>64&&physicalWidth<=16384&&physicalHeight<=16384,"Viewport invalid");
    Budgets budget{std::size_t(integer("cache-mib"))*MiB,std::size_t(integer("staging-mib"))*MiB,std::size_t(integer("overall-mib"))*MiB,std::size_t(integer("slice-mib"))*MiB,args.value("slice-ms").toDouble()};
    budget.validate();
    const bool mixed=args.isSet("heterogeneous");const auto files=args.values("fits");const quint64 seed=args.value("seed").toULongLong();
    QJsonObject result{{"schema_version",1},{"status","started"},{"seed",QString::number(seed)},{"requested_observations",n},{"requested_channels",width},{"heterogeneous",mixed},{"polarizations",pols},{"requested_backend",args.value("backend")},{"qpa",QApplication::platformName()},{"qt",qVersion()},{"os",QSysInfo::prettyProductName()},{"cpu_arch",QSysInfo::currentCpuArchitecture()},{"threads",QThread::idealThreadCount()},{"requested_physical_width",physicalWidth},{"requested_physical_height",physicalHeight},{"requested_dpr",args.value("dpr").toDouble()},{"vsync_requested",args.value("vsync")},{"cache_budget_bytes",qint64(budget.cache)},{"staging_budget_bytes",qint64(budget.staging)},{"overall_budget_bytes",qint64(budget.overall)},{"slice_bytes",qint64(budget.slice)},{"slice_cpu_ms_cap",budget.sliceMs}};
#ifdef __VERSION__
    result["compiler"]=QString::fromLatin1(__VERSION__);
#endif
    auto avail=availableMemory();result["available_memory_before_bytes"]=avail;
    require(qint64(mixed?22000:width)<=std::numeric_limits<qint64>::max()/(qint64(n)*24),"Synthetic size overflow");
    const qint64 estimated=qint64(n)*(mixed?22000:width)*24;
    result["estimated_authoritative_sample_bytes"]=estimated;
    // The Qt FBO is created by the platform before paintGL accounting; reject
    // obviously impossible requested targets before allocating dataset/window.
    const qint64 requestedSurfaceBytes=qint64(physicalWidth)*physicalHeight*8;
    if(requestedSurfaceBytes>qint64(budget.overall-budget.staging)){
        result["status"]="unavailable";result["reason"]="Requested physical framebuffer exceeds overall renderer budget";return result;
    }
    if(files.empty()&&((avail>0&&estimated*1.5+1024.*MiB>avail)||(avail<0&&estimated>qint64(1024*MiB)))){
        result["status"]="unavailable";result["reason"]="Insufficient measured memory headroom for synthetic dataset";return result;
    }
    QElapsedTimer prep;prep.start();spectral_container data;
    if(files.empty())data=synthetic(n,width,mixed,seed);
    else{std::vector<std::string> input;for(auto f:files)input.push_back(f.toUtf8().constData());data.load(input);result["fits_load_ms"]=data.lastLoadMetrics().totalMs;result["fits_inputs"]=QJsonArray::fromStringList(files);}
    result["dataset_preparation_ms"]=ms(prep);result["observations"]=int(data.size());result["dataset_rss_bytes"]=rss(false);
    QJsonObject widths;std::map<int,int> counts;std::size_t bytes=0;for(auto&o:data.observations()){++counts[o.channels.size()];for(auto&r:o.flux)bytes+=r.storageBytes();}for(auto[k,v]:counts)widths[QString::number(k)]=v;
    result["native_widths"]=widths;result["authoritative_sample_bytes"]=qint64(bytes);result["dataset_sha256"]=digest(data);result["dataset_digest_version"]=2;result["synthetic_rms_policy"]=files.empty()?"fixed diagnostic RMS for deterministic renderer fixture; scientific loader RMS unchanged":"native loader RMS";
    DatasetView view;prep.restart();view.publish(data);result["geometry_preparation_ms"]=ms(prep);
    Scene scene=sceneFor(view,!args.isSet("no-axes"));scene.exactColor=!args.isSet("render-only");scene.fixedColor={.05,8};result["exact_statistics"]=scene.exactColor;
    ResourceManager manager(budget);manager.setDetailedProfiling(true);
    QJsonArray records;std::unordered_map<Id,double> gpuTimings,swaps;std::map<QString,std::pair<double,double>> scenarioTimes;
    auto collect=[&](RenderHost&h){for(auto t:h.takeGpuTimings())gpuTimings[t.frame]=t.ms;};
    QElapsedTimer wall;double totalWall=0,totalCpu=0;
    QScreen* screen=QApplication::primaryScreen();
    auto area=[](QScreen*s){return s->size().width()*double(s->size().height())*std::pow(s->devicePixelRatio(),2);};
    for(auto* candidate:QApplication::screens())if(area(candidate)>area(screen))screen=candidate;
    if(!args.value("screen").isEmpty()){auto screens=QApplication::screens();auto found=std::find_if(screens.begin(),screens.end(),[&](QScreen*s){return s->name()==args.value("screen");});require(found!=screens.end(),"Requested screen absent");screen=*found;}
    double screenDpr=screen->devicePixelRatio(),refresh=screen->refreshRate();
    result["preferred_screen"]=screen->name();
    {
        RenderHost host(scene,manager,backend);host.setWindowFlag(Qt::FramelessWindowHint);
        QSize target(qRound(physicalWidth/screenDpr),qRound(physicalHeight/screenDpr));host.winId();if(host.windowHandle())host.windowHandle()->setScreen(screen);host.resize(target);host.move(screen->geometry().topLeft());
        host.swapped=[&]{swaps[host.lastFrame().frame]=host.latestSwapMs();};
        QElapsedTimer first;first.start();auto before=manager.counters();auto initial=waitAction(host,[&]{host.show();host.requestFrame();});
        // The compositor chooses the actual output; a different DPR can be
        // applied after exposure. Correct the requested physical target once.
        auto actualDpr=host.viewport().dpr;
        if(host.viewport().framebuffer()!=QSize(physicalWidth,physicalHeight)){
            target={qRound(physicalWidth/actualDpr),qRound(physicalHeight/actualDpr)};
            if(target!=host.size()){auto corrected=waitAction(host,[&]{host.resize(target);host.requestFrame();});corrected.statsMs+=initial.statsMs;corrected.statistics.accumulate(initial.statistics);corrected.cpuMs+=initial.cpuMs;corrected.uploadMs+=initial.uploadMs;corrected.layoutMs+=initial.layoutMs;corrected.firstUsableMs=initial.firstUsableMs;initial=corrected;}
        }
        if(host.windowHandle()&&host.windowHandle()->screen())screen=host.windowHandle()->screen();
        refresh=screen->refreshRate();result["screen_name"]=screen->name();result["screen_dpr"]=screen->devicePixelRatio();result["display_refresh_hz"]=refresh;
        result["requested_resolution_achieved"]=host.viewport().framebuffer()==QSize(physicalWidth,physicalHeight);
        result["first_complete_frame_ms"]=ms(first);result["first_usable_frame_ms"]=initial.firstUsableMs;result["first_gpu_ready_ms"]=initial.gpu?ms(first):-1;result["initial_context_shader_ms"]=host.initializationMs();result["initial_upload_bytes"]=qint64(manager.counters().sampleBytes-before.sampleBytes);result["first_frame"]=frameJson(initial,before,manager.counters(),"initial",-1,refresh);result["capabilities"]=caps(host.capabilities());result["viewport"]=viewportJson(host.viewport());
        if(!initial.usable||(args.isSet("require-gpu")&&!initial.gpu)){result["status"]="unavailable";result["reason"]=initial.reason;return result;}
        auto full=scene.camera;auto scenarios=args.value("scenario").split(',');if(scenarios.contains("all"))scenarios={"map","zoom","pan","deep","crosshair","palette","log","polarization","resize","multi","replacement","pressure","fallback","lines"};
        bool interactive=args.isSet("demo");
        if(interactive){QApplication::setQuitOnLastWindowClosed(true);host.setWindowTitle("G.1 native renderer — P palette · L log · 1–4 pol · S spectrum/map · F software · R reset");
            host.setWindowFlag(Qt::FramelessWindowHint,false);host.show();
            auto shortcut=[&](const QString&key,std::function<void()> f){auto* s=new QShortcut(QKeySequence(key),&host);QObject::connect(s,&QShortcut::activated,&host,[&,f]{f();host.requestFrame();});};
            shortcut("P",[&]{scene.palette=Palette((int(scene.palette)+1)%6);});shortcut("L",[&]{scene.logColor=!scene.logColor;});
            for(int p=0;p<4;++p)shortcut(QString::number(p+1),[&,p]{scene.pol=Polarization(p);});
            shortcut("F",[&]{host.forceSoftware();});shortcut("R",[&]{scene.camera=scene.map?full:Camera{{view.velocityRange(),false},{{-1,10},false}};});
            shortcut("S",[&]{scene.map=!scene.map;scene.interaction.reset();if(scene.map){scene.camera=full;scene.xLabel="MJD";scene.yLabel="Velocity (km/s)";}else{
                scene.camera={{view.velocityRange(),false},{{-1,10},false}};scene.traces={{0,scene.pol,Qt::cyan}};
                scene.xLabel="Velocity (km/s)";scene.yLabel=QString("Amplitude (%1)").arg(QString::fromStdString(data.polarizationUnit(scene.pol).empty()?"undeclared":data.polarizationUnit(scene.pol)));}});
            QApplication::exec();result["status"]="demo closed";return result;}
        for(auto scenario:scenarios){
            scene.camera=full;scene.map=scenario!="lines";scene.normalized=false;scene.logColor=false;scene.interaction.reset();scene.pol=StokesI;scene.exactColor=!args.isSet("render-only");scene.traces.clear();scene.xLabel="MJD";scene.yLabel="Velocity (km/s)";
            if(!scene.map){scene.xLabel="Velocity (km/s)";scene.yLabel=QString("Amplitude (%1)").arg(QString::fromStdString(data.polarizationUnit(StokesI).empty()?"undeclared":data.polarizationUnit(StokesI)));scene.camera={{view.velocityRange(),false},{{-1,10},false}};const int traces=std::min(integer("traces"),int(view.size()));Range y{0,1};for(int i=0;i<traces;++i){scene.traces.push_back({std::size_t(i),StokesI,QColor::fromHsv(i*31%360,185,250)});if(!files.empty())data.observation(i).flux[StokesI].visit([&](const auto&row){for(std::size_t i=0;i<row.size();++i){const double value=row[i];if(std::isfinite(value)){y.lower=std::min(y.lower,value);y.upper=std::max(y.upper,value);}}});}if(!files.empty()&&y.valid())scene.camera.y.range=y;}
            if(scenario=="pressure"){scene.camera.x.zoom(.4,.5);scene.camera.y.zoom(.6,.5);}
            if(scenario=="fallback")host.forceSoftware("benchmark forced software");else if(scenario=="lines"&&host.capabilities().reason=="benchmark forced software")host.recreate(backend);
            auto warm=waitFrame(host);collect(host);
            if(scene.map&&pols>1&&scenario!="polarization-cold"){for(int pi=0;pi<pols;++pi){scene.pol=Polarization(pi);waitFrame(host);collect(host);}}
            std::unique_ptr<Scene> secondScene;std::unique_ptr<RenderHost> second;
            if(scenario=="multi"){secondScene=std::make_unique<Scene>(scene);second=std::make_unique<RenderHost>(*secondScene,manager,backend);second->resize(target/2);second->show();waitFrame(*second);}
            result["last_warmup_gpu"]=warm.gpu;wall.restart();const auto cpu=processCpuMs();int duration=args.value("duration").toInt();int index=0;
            int limit=frames*reps;if(scenario=="replacement")limit=5;
            do{
                double lookup=-1;auto c0=manager.counters();QElapsedTimer action;action.start();
                if(scenario=="zoom"){scene.camera=full;scene.camera.x.zoom(.95-((index%20)*.025),.5);scene.camera.y.zoom(.97-((index%20)*.025),.5);++scene.cameraRevision;}
                else if(scenario=="pan"){scene.camera=full;scene.camera.x.zoom(.6,.5);scene.camera.y.zoom(.7,.5);scene.camera.x.pan(.22*std::sin(index*.17));scene.camera.y.pan(.18*std::cos(index*.19));++scene.cameraRevision;}
                else if(scenario=="overlap"){scene.camera=full;scene.camera.x.zoom(.7,.5);scene.camera.y.zoom(.85,.5);scene.camera.x.pan(.12*std::sin(index*.031));scene.camera.y.pan(.08*std::cos(index*.037));++scene.cameraRevision;}
                else if(scenario=="deep"){scene.camera=full;double factor=std::pow(.1,1+index%6);scene.camera.x.zoom(factor,.51);scene.camera.y.zoom(factor,.47);++scene.cameraRevision;}
                else if(scenario=="crosshair"){QElapsedTimer lookupTimer;lookupTimer.start();auto&v=host.viewport();auto point=v.physicalCenter(scene.camera,(index*17)%std::max(1,v.physicalPlot.width()),(index*37)%std::max(1,v.physicalPlot.height()));scene.interaction.select(view,point,scene.pol,scene.normalized);lookup=ms(lookupTimer);++scene.overlayRevision;}
                else if(scenario=="palette"){scene.palette=Palette((index+1)%6);++scene.styleRevision;}
                else if(scenario=="log"){scene.logColor=index%2==0;++scene.styleRevision;}
                else if(scenario=="polarization"||scenario=="polarization-cold"){scene.pol=Polarization((index+1)%pols);++scene.styleRevision;}
                else if(scenario=="pressure"){scene.camera=full;scene.camera.x.zoom(.4,(index%5)*.2);scene.camera.y.zoom(.6,.5);scene.pol=Polarization(index%pols);++scene.cameraRevision;}
                else if(scenario=="resize"){host.resize(target-QSize(index%2?0:160,index%2?0:90));++scene.cameraRevision;}
                else if(scenario=="replacement"){
                    // Actual owner replacement, not a pointer-only generation bump.
                    if(files.empty()&&availableMemory()>0&&estimated*1.5+1024.*MiB>availableMemory())throw std::runtime_error("Insufficient memory for staged replacement");
                    view.clear();host.collectObsolete();if(files.empty())data=synthetic(n,width,mixed,seed+index+1);else{std::vector<std::string> input;for(auto f:files)input.push_back(f.toStdString());data.load(input);}
                    view.publish(data);scene.camera={{view.timeRange(),false},{view.velocityRange(),false}};
                }else if(scenario=="lines"){scene.camera.x.range=view.velocityRange();scene.camera.x.zoom(.99-(index%10)*.04,.5);++scene.cameraRevision;}
                else if(scenario!="map"&&scenario!="multi"&&scenario!="fallback")throw std::invalid_argument("Unknown scenario");
                auto m=waitFrame(host);if(!m.usable){result["status"]="unavailable";result["reason"]=m.reason;return result;}m.changedMs=ms(action);auto c1=manager.counters();collect(host);records.append(frameJson(m,c0,c1,scenario,lookup,refresh));
                if(second){secondScene->palette=Palette((index+2)%6);auto c=manager.counters();auto m2=waitFrame(*second);collect(*second);records.append(frameJson(m2,c,manager.counters(),scenario,-1,refresh));}
                ++index;
                if(index%100==0)std::cerr<<scenario.toStdString()<<" frames "<<index<<'\n';
                if(duration>0&&index%1000==0&&!args.value("output").isEmpty()){
                    QJsonObject checkpoint{{"status","partial"},{"scenario",scenario},{"completed_frames",index},{"elapsed_ms",ms(wall)},{"resources",counters(manager.counters())},{"rss_bytes",rss(false)},{"peak_rss_bytes",rss(true)}};
                    saveJson(args.value("output")+".partial.json",checkpoint);
                }
            }while(index<limit||(duration>0&&wall.elapsed()<qint64(duration)*1000));
            double wallMs=ms(wall),cpuMs=processCpuMs()-cpu;totalWall+=wallMs;totalCpu+=cpuMs;scenarioTimes[scenario]={wallMs,cpuMs};
            if(scenario=="resize"){host.resize(target);waitFrame(host);}
        }
        // Poll pending asynchronous query results on normal extra frames; no
        // glFinish, blocking readback or forced GPU completion for timings.
        for(int i=0;i<3;++i){waitFrame(host);collect(host);}
        if(!args.value("capture").isEmpty())require(host.capture().save(args.value("capture")),"Explicit image capture failed");
        result["resources_before_destroy"]=counters(manager.counters());result["retained_rss_bytes"]=rss(false);
        result["final_capabilities"]=caps(host.capabilities());result["swap_signals"]=qint64(host.swapCount());
    }
    result["resources_after_destroy"]=counters(manager.counters());result["destroyed_rss_bytes"]=rss(false);result["peak_rss_bytes"]=rss(true);
    require(manager.counters().cacheBytes==0&&manager.counters().surfaceBytes==0&&manager.counters().entries==0,"Renderer resources survived last owner");
    for(int i=0;i<records.size();++i){auto o=records[i].toObject();Id id=Id(o["id"].toInteger());if(gpuTimings.count(id))o["gpu_ms"]=gpuTimings[id];if(swaps.count(id))o["swap_ms"]=swaps[id];records[i]=o;}
    result["frames"]=records;result["summary"]=summary(records,totalWall,totalCpu);
    QJsonObject byScenario;std::map<QString,QJsonArray> grouped;for(auto v:records)grouped[v.toObject()["scenario"].toString()].append(v);
    for(auto&[key,a]:grouped){auto [w,c]=scenarioTimes[key];byScenario[key]=summary(a,w,c);}
    result["scenarios"]=byScenario;result["status"]="completed";
    saveCsv(args.value("csv"),records);return result;
}
}
int main(int argc,char**argv){
    // Environment configuration is local to this process only.
    bool vsync=true,share=false;for(int i=1;i<argc;++i){QString a=QString::fromLocal8Bit(argv[i]);if(a=="--vsync"&&i+1<argc)vsync=QString(argv[i+1])!="off";if(a=="--share-contexts")share=true;if(a=="--dpr"&&i+1<argc)qputenv("QT_SCALE_FACTOR",argv[i+1]);}
    configureGraphics(vsync,share);QApplication app(argc,argv);QApplication::setQuitOnLastWindowClosed(false);
    QCommandLineParser args;args.setApplicationDescription("RT4SV++ G.1 isolated scientific renderer benchmark");args.addHelpOption();
    auto option=[&](QString name,QString value,QString desc,QString def){args.addOption(QCommandLineOption(name,desc,value,def));};
    option("observations","N","Synthetic observation count","128");option("channels","N","Channels per homogeneous observation","2048");
    option("polarizations","N","1, 2 or 4 cached payloads","1");option("backend","name","auto, gl or software","auto");
    option("cache-mib","N","Logical spectral/axis cache budget","256");option("overall-mib","N","Overall renderer budget","384");option("staging-mib","N","CPU staging budget","16");option("slice-mib","N","Upload slice budget","8");option("slice-ms","N","Optional CPU submit slice cap (0 disables)","0");
    option("viewport","WxH","Requested physical framebuffer size","1920x1080");option("screen","name","Preferred native screen name (default largest physical screen)","");option("dpr","N","Qt scale factor; actual DPR recorded","1");
    option("scenario","names","Comma-separated map,zoom,pan,overlap,deep,crosshair,palette,log,polarization,polarization-cold,resize,multi,replacement,pressure,fallback,lines,all","map");
    option("frames","N","Changed frames per scenario","30");option("repetitions","N","Repeat scenario sequence","1");option("duration","seconds","Minimum sustained scenario duration","0");
    option("seed","N","Deterministic data seed","20261209");option("traces","N","Number of simultaneous native spectra","128");option("vsync","mode","on or off","on");
    option("fits","path","Actual FITS observation/list path (repeatable)","");option("output","path","JSON output path (stdout default)","");option("csv","path","Per-frame CSV output","");option("capture","path","Explicit post-timing PNG capture (verification only)","");args.addOption(QCommandLineOption("heterogeneous","Native ragged grids (1024,2048,8192,16384,22000)"));
    for(auto name:{"render-only","no-axes","share-contexts","require-gpu","self-test","demo"})args.addOption(QCommandLineOption(name,name));
    option("stroke-workload","routes","Paired spectrum overlays using thin, native, generic-thin or generic routes (comma-separated)","");
    option("stroke-style","name","Stroke workload pen style: mixed, solid, dash or dash-dot","mixed");
    option("stroke-png-repeats","N","Record N image rendering and encoding times per export scale","1");
    args.addOption(QCommandLineOption("stroke-no-png","Skip high-DPI PNG rendering in the stroke workload"));
    args.process(app);
    try{
        QString b=args.value("backend");require(b=="auto"||b=="gl"||b=="software","Unknown backend choice");
        BackendChoice backend=b=="gl"?BackendChoice::OpenGL:b=="software"?BackendChoice::Software:BackendChoice::Auto;
        QJsonObject result=args.isSet("self-test")?verify(args.isSet("require-gpu"),backend,args.value("output")):
            args.isSet("stroke-workload")?strokeBenchmark(args,backend):benchmark(args,backend);
        saveJson(args.value("output"),result);return result["status"]=="unavailable"?3:0;
    }catch(const std::exception&e){QJsonObject failure{{"schema_version",1},{"status","failed"},{"reason",QString::fromUtf8(e.what())}};saveJson(args.value("output"),failure);std::cerr<<e.what()<<'\n';return 1;}
}
