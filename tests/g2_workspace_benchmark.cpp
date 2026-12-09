// Actual body + production Dynamic Spectrum, using the existing G.1 fixture.
// No frame-rate claim: measure request through complete workspace event draining.
#include "body.h"
#include "tests/gpu_synthetic.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>
#include <ctime>

namespace {
double ms(const QElapsedTimer& timer) { return timer.nsecsElapsed()/1e6; }
qint64 rss(const QByteArray& name)
{
    QFile file("/proc/self/status");
    if (!file.open(QIODevice::ReadOnly)) return -1;
    for (auto line:file.readAll().split('\n'))
        if (line.startsWith(name+':')) return line.simplified().split(' ').value(1).toLongLong();
    return -1;
}
void settle() {
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
}
}

int main(int argc,char** argv)
{
    if(argc!=7) {
        std::cerr<<"Usage: g2-workspace-benchmark homogeneous|heterogeneous|fits count width samples output.json clientWidth\n";
        return 2;
    }
    rt4plot::configureGraphics(false);
    QApplication app(argc,argv);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QSettings("NCU","RT4SV++").setValue("Updates/automatic",false);
    QLocale::setDefault(QLocale(QLocale::English,QLocale::UnitedStates));
    const QString type=argv[1];
    const int count=std::stoi(argv[2]),width=std::stoi(argv[3]),samples=std::stoi(argv[4]);
    QJsonObject result;
    QJsonArray frames;
    QElapsedTimer timer;
    const auto cpuStart=std::clock();
    QElapsedTimer total;total.start();
    body window;
    window.resize(std::stoi(argv[6]),1440);
    window.show();
    settle();
    auto* view=window.dynspecWidget;
    auto* host=view->renderHost();
    result["requested_backend"]=qEnvironmentVariable("RT4SVPP_MAP_BACKEND","auto");
    result["kind"]=type;result["epochs"]=count;result["channels"]=width;
    timer.start();
    if(type=="fits") {
        QStringList paths=QDir("sample_data").entryList({"*.fits"},QDir::Files,QDir::Name);
        std::vector<std::string> inputs;
        for(int i=0;i<std::min(count,int(paths.size()));++i)
            inputs.push_back(QDir("sample_data").absoluteFilePath(paths[i]).toStdString());
        view->dataTable->load(inputs);
    }else *view->dataTable=gpu_test::synthetic(count,width,type=="heterogeneous",726141);
    result["load_ms"]=ms(timer);
    result["loaded_epochs"]=qint64(view->dataTable->size());
    qint64 nativeCells=0;
    for(const auto& o:view->dataTable->observations())nativeCells+=o.channels.size();
    result["native_cells"]=nativeCells;
    result["loaded_rss_kib"]=rss("VmRSS");
    auto awaitFrame=[&](rt4plot::Id previous) {
        QElapsedTimer timeout;timeout.start();
        do {
            settle();
            if(!host||(host->lastFrame().frame!=previous&&host->lastFrame().complete&&host->lastFrame().usable))return;
            QThread::msleep(1);
        } while(timeout.elapsed()<30000);
        throw std::runtime_error("Complete frame timeout");
    };
    double firstUsable=-1;
    timer.start();
    QJsonArray initialFrames;
    if(host)host->frameCompleted=[&](const rt4plot::FrameMetrics& f){
        if(f.usable&&firstUsable<0)firstUsable=ms(timer);
        initialFrames.append(QJsonObject{{"elapsed_ms",ms(timer)},{"frame",qint64(f.frame)},
            {"stats_ms",f.statsMs},{"layout_ms",f.layoutMs},{"cpu_ms",f.cpuMs},{"upload_ms",f.uploadMs},
            {"gpu",f.gpu},{"complete",f.complete},{"usable",f.usable},{"reason",f.reason},
            {"sample_bytes",qint64(host->resourceCounters().sampleBytes)}});
    };
    window.display_dynamic_spectrum();
    awaitFrame(0);
    result["first_usable_ms"]=host?firstUsable:ms(timer);
    result["first_complete_ms"]=ms(timer);
    result["initial_frames"]=initialFrames;
    if(host) {
        host->frameCompleted={};
        result["gl_renderer"]=host->capabilities().renderer;
        result["gl_version"]=host->capabilities().version;
        result["gpu"]=host->lastFrame().gpu;
        result["initialization_ms"]=host->initializationMs();
        result["framebuffer_width"]=host->viewport().framebuffer().width();
        result["framebuffer_height"]=host->viewport().framebuffer().height();
        result["map_width"]=host->viewport().physicalPlot.width();
        result["map_height"]=host->viewport().physicalPlot.height();
    }
    result["window_width"]=window.width();result["window_height"]=window.height();
    result["dpr"]=window.devicePixelRatioF();
    auto measure=[&](const char* name,auto action) {
        const auto previous=host?host->lastFrame().frame:0;
        const auto before=host?host->resourceCounters():rt4plot::ResourceCounters{};
        timer.start();action();awaitFrame(previous);
        QJsonObject row{{"action",name},{"workspace_ms",ms(timer)}};
        if(host) {
            const auto f=host->lastFrame();const auto after=host->resourceCounters();
            row["frame"]=qint64(f.frame);row["stats_ms"]=f.statsMs;row["layout_ms"]=f.layoutMs;
            row["upload_ms"]=f.uploadMs;row["cpu_ms"]=f.cpuMs;row["gpu"]=f.gpu;
            row["swap_ms"]=f.swapMs;row["reason"]=f.reason;
            row["sample_bytes"]=qint64(after.sampleBytes-before.sampleBytes);
            row["cache_bytes"]=qint64(after.cacheBytes);row["surface_bytes"]=qint64(after.surfaceBytes);
            QJsonArray times;for(auto t:host->takeGpuTimings())times.append(QJsonObject{{"frame",qint64(t.frame)},{"ms",t.ms}});
            row["gpu_timings"]=times;
        }
        frames.append(row);
    };
    auto canvas=[&]()->QWidget*{return host?host->canvas():view->heatMapPlot;};
    auto plotRect=[&](){return host?host->viewport().logicalPlot().toRect():view->heatMapPlot->axisRect()->rect();};
    auto wheel=[&](int delta) {
        auto* w=canvas();auto pt=plotRect().center();
        QWheelEvent event(pt,w->mapToGlobal(pt),{},QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(w,&event);
    };
    auto pan=[&](int dx) {
        auto* w=canvas();auto pt=plotRect().center();
        QMouseEvent press(QEvent::MouseButtonPress,pt,w->mapToGlobal(pt),Qt::MiddleButton,Qt::MiddleButton,Qt::NoModifier);
        QApplication::sendEvent(w,&press);
        auto end=pt+QPoint(dx,dx/2);
        QMouseEvent move(QEvent::MouseMove,end,w->mapToGlobal(end),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);
        QApplication::sendEvent(w,&move);
        QMouseEvent release(QEvent::MouseButtonRelease,end,w->mapToGlobal(end),Qt::MiddleButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(w,&release);
    };
    try {
        for(int i=0;i<samples;++i)measure("palette",[&]{view->setColorGradient(i%2?QCPColorGradient::gpJet:QCPColorGradient::gpThermal);});
        for(int i=0;i<samples;++i)measure("log",[&]{view->setLogScale->setChecked(i%2==0);view->setLogScale_slot();});
        if(host)for(int i=0;i<samples;++i)measure("map",[&]{host->requestFrame();});
        for(int i=0;i<samples;++i)measure("zoom",[&]{wheel(i%2?120:-120);});
        if(samples>0){wheel(240);settle();}
        for(int i=0;i<samples;++i)measure("pan",[&]{pan(i%2?15:-15);});
        for(int i=0;i<samples;++i)measure("selection",[&]{const auto epoch=std::size_t(i)%view->dataTable->size();view->setMapPressed(epoch,view->dataTable->observation(epoch).channels.size()/2);});
        for(int i=0;i<samples;++i)measure("polarization",[&]{if(i%2)view->choosePolI();else view->choosePolV();});
    } catch(const std::exception& e){result["error"]=e.what();}
    result["frames"]=frames;
    result["elapsed_ms"]=ms(total);
    result["process_cpu_ms"]=1000.*(std::clock()-cpuStart)/CLOCKS_PER_SEC;
    result["peak_rss_kib"]=rss("VmHWM");result["rss_kib"]=rss("VmRSS");
    if(host) {
        const auto counters=host->resourceCounters();
        result["peak_owned_bytes"]=qint64(counters.peakOwnedBytes);
        result["peak_staging_bytes"]=qint64(counters.peakStagingBytes);
        result["total_sample_bytes"]=qint64(counters.sampleBytes);
        host->capture().save(QString(argv[5])+".map.png");
        window.grab().save(QString(argv[5])+".png");
        view->clearDataset();
        result["after_clear_cache_bytes"]=qint64(host->resourceCounters().cacheBytes);
        result["after_clear_entries"]=qint64(host->resourceCounters().entries);
    }
    QFile output(argv[5]);if(!output.open(QIODevice::WriteOnly))return 1;
    output.write(QJsonDocument(result).toJson());
    return result.contains("error")?1:0;
}
