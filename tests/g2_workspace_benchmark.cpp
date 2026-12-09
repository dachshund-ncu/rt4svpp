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
        std::cerr<<"Usage: g2-workspace-benchmark homogeneous|heterogeneous|distinct|repeated|fits|lines|analysis count width samples output.json clientWidth\n";
        return 2;
    }
    rt4plot::configureGraphics(false);
    QTemporaryDir settings;
    qputenv("XDG_CONFIG_HOME",settings.path().toUtf8());
    QApplication app(argc,argv);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for(auto format:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(format,QSettings::UserScope,settings.path());
        QSettings::setPath(format,QSettings::SystemScope,settings.filePath("system"));
    }
    QSettings isolated("NCU","RT4SV++");
    isolated.setValue("Updates/automatic",false);
    isolated.setValue("Rendering/backend",qEnvironmentVariable("RT4SVPP_MAP_BACKEND")=="software"?"cpu":"gpu");
    isolated.sync();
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
    auto* host=view->renderHost();view->heatMapPlot->resources().setDetailedProfiling(true);
    result["requested_backend"]=qEnvironmentVariable("RT4SVPP_MAP_BACKEND","auto");
    result["kind"]=type;result["epochs"]=count;result["channels"]=width;
    if(type=="analysis"){
        spectral_container dummy;
        light_curve_widget collection(&dummy);collection.resize(std::stoi(argv[6]),1440);collection.show();
        spectral_container::VelocityAverage snapshot{};
        snapshot.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;
        snapshot.intensityUnit="K";snapshot.centralVelocity=snapshot.lowerVelocity=snapshot.upperVelocity=1.2;
        const int observations=std::max(8,width);
        double start=55000,finish=start;
        for(int i=0;i<observations;++i){
            spectral_container::VelocityAverageEpoch e{};e.mjd=start+i*1.7+.2*std::sin(i*.2);finish=e.mjd;
            e.observationNumber=i+1;e.flux.fill(3.+2*std::sin((e.mjd-start)*.2));e.rms.fill(.1+.01*(i%9));e.native={1,1,1,1.2,1.2,1.2};snapshot.epochs.push_back(e);
        }
        collection.addCurve(std::move(snapshot),StokesI,false);
        auto* tab=collection.openAnalysis();
        tab->periodMax->setText("1000");tab->samplesPerPeak->setText("1");
        const double period=1/(.001+(count-1.25)/(finish-start));
        tab->periodMin->setText(QString::number(period,'g',17));
        result["requested_trials"]=count;result["sample_count"]=observations;
        if(!tab->computeButton->isEnabled()){result["error"]=tab->status->text();result["grid_info"]=tab->gridInfo->text();}
        else{
            timer.start();tab->compute();
            while(tab->busy()&&timer.elapsed()<180000){settle();QThread::msleep(1);}
            settle();result["compute_publish_ms"]=ms(timer);
            if(tab->currentResult()){
                result["actual_trials"]=qint64(tab->result()->trials.size());result["scan_ms"]=tab->result()->scanMs;result["peak_ms"]=tab->result()->peakMs;result["fap_ms"]=tab->result()->fapMs;result["plot_preparation_ms"]=tab->property("plotPreparationMs").toDouble();
                auto* p=tab->periodogram;
                for(int i=0;i<samples;++i){
                    timer.start();for(auto* c:{p,tab->spectralWindow,tab->phasePlot})c->replot();settle();
                    frames.append(QJsonObject{{"action","three_redraw"},{"workspace_ms",ms(timer)},{"period_cpu_ms",p->host()->lastFrame().cpuMs},
                        {"window_cpu_ms",tab->spectralWindow->host()->lastFrame().cpuMs},{"phase_cpu_ms",tab->phasePlot->host()->lastFrame().cpuMs}});
                    timer.restart();tab->phaseOffset->setValue(i%2?25:-25);settle();frames.append(QJsonObject{{"action","phase_shift"},{"workspace_ms",ms(timer)}});
                }
                p->exportRaster(QString(argv[5])+".png",QSize(1800,900),1.5);
                p->exportPdf(QString(argv[5])+".pdf",QSize(1800,900));
            }else result["error"]=tab->status->text();
        }
        result["frames"]=frames;result["rss_kib"]=rss("VmRSS");result["peak_rss_kib"]=rss("VmHWM");
        QFile out(argv[5]);if(!out.open(QIODevice::WriteOnly))return 1;out.write(QJsonDocument(result).toJson());return result.contains("error")?1:0;
    }
    timer.start();
    if(type=="fits") {
        QStringList paths=QDir("sample_data").entryList({"*.fits"},QDir::Files,QDir::Name);
        std::vector<std::string> inputs;
        for(int i=0;i<std::min(count,int(paths.size()));++i)
            inputs.push_back(QDir("sample_data").absoluteFilePath(paths[i]).toStdString());
        view->dataTable->load(inputs);
    }else *view->dataTable=gpu_test::synthetic(count,width,type=="heterogeneous",726141,type=="distinct"?1:type=="repeated"?16:0);
    result["load_ms"]=ms(timer);
    result["loaded_epochs"]=qint64(view->dataTable->size());
    qint64 nativeCells=0;
    for(const auto& o:view->dataTable->observations())nativeCells+=o.channels.size();
    result["native_cells"]=nativeCells;
    std::size_t unique=0;double previousMjd=-INFINITY;for(auto& o:view->dataTable->observations()){if(o.mjd!=previousMjd)++unique;previousMjd=o.mjd;}result["distinct_mjd"]=qint64(unique);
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
    auto mapCompletion=host->frameCompleted;
    if(host)host->frameCompleted=[&](const rt4plot::FrameMetrics& f){
        if(mapCompletion)mapCompletion(f);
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
        host->frameCompleted=mapCompletion;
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
    if(type=="lines"){
        auto* single=window.ssWidget;single->reset();auto* chart=single->SingleSpectrumWidget;
        timer.start();for(int i=0;i<count;++i)single->addSpectrumToPlot(i,StokesI);
        result["add_traces_ms"]=ms(timer);
        auto* lines=chart->host();
        timer.restart();window.display_single_spectrum();single->setDefaultRangeSlot();
        auto await=[&](rt4plot::Id previous){
            QElapsedTimer limit;limit.start();
            do{settle();if(lines->lastFrame().frame!=previous&&lines->lastFrame().complete)return;QThread::msleep(1);}while(limit.elapsed()<30000);
            throw std::runtime_error("Line frame timed out");
        };
        await(0);result["line_first_ms"]=ms(timer);
        result["visible_traces"]=chart->graphCount();
        for(auto name:{"redraw","zoom"})for(int i=0;i<samples;++i){
            auto prev=lines->lastFrame().frame;auto before=lines->resourceCounters();timer.restart();
            if(QString(name)=="zoom"){chart->xAxis->scaleRange(i%2?1/.85:.85);chart->yAxis->scaleRange(i%2?1/.85:.85);}
            chart->replot();await(prev);
            const auto f=lines->lastFrame();auto after=lines->resourceCounters();
            frames.append(QJsonObject{{"action",name},{"workspace_ms",ms(timer)},{"cpu_ms",f.cpuMs},{"layout_ms",f.layoutMs},{"upload_ms",f.uploadMs},
                {"gpu",f.gpu},{"reason",f.reason},{"geometry_ms",f.geometryMs},{"sample_bytes",qint64(after.sampleBytes-before.sampleBytes)},{"cache_bytes",qint64(after.cacheBytes)}});
        }
        lines->capture().save(QString(argv[5])+".png");
        result["frames"]=frames;result["rss_kib"]=rss("VmRSS");result["peak_rss_kib"]=rss("VmHWM");
        QFile out(argv[5]);if(!out.open(QIODevice::WriteOnly))return 1;out.write(QJsonDocument(result).toJson());return 0;
    }
    std::vector<rt4plot::FrameMetrics> mapFrames,spectrumFrames,lightFrames;
    auto* spectrumHost=view->spectrumPlot->host();auto* lightHost=view->lcsPlot->host();
    auto spCompletion=spectrumHost->frameCompleted,lcCompletion=lightHost->frameCompleted;
    host->frameCompleted=[&](const rt4plot::FrameMetrics& f){if(mapCompletion)mapCompletion(f);mapFrames.push_back(f);};
    spectrumHost->frameCompleted=[&](const rt4plot::FrameMetrics& f){if(spCompletion)spCompletion(f);spectrumFrames.push_back(f);};
    lightHost->frameCompleted=[&](const rt4plot::FrameMetrics& f){if(lcCompletion)lcCompletion(f);lightFrames.push_back(f);};
    auto measure=[&](const char* name,auto action) {
        const auto previous=host->lastFrame().frame;
        const auto before=host->resourceCounters();
        view->resetPreviewPreparationTiming();
        mapFrames.clear();spectrumFrames.clear();lightFrames.clear();
        timer.start();action();awaitFrame(previous);settle();
        const double elapsed=ms(timer);
        const auto after=host->resourceCounters();
        auto sum=[](const auto& frames,auto member){double result=0;for(const auto& f:frames)result+=f.*member;return result;};
        using M=rt4plot::FrameMetrics;
        QJsonObject row{{"action",name},{"workspace_ms",elapsed},{"frame",qint64(host->lastFrame().frame)},
            {"stats_ms",sum(mapFrames,&M::statsMs)},{"layout_ms",sum(mapFrames,&M::layoutMs)},{"geometry_ms",sum(mapFrames,&M::geometryMs)},
            {"upload_ms",sum(mapFrames,&M::uploadMs)},{"cpu_ms",sum(mapFrames,&M::cpuMs)},{"gpu",host->lastFrame().gpu},
            {"spectrum_cpu_ms",sum(spectrumFrames,&M::cpuMs)},{"lightcurve_cpu_ms",sum(lightFrames,&M::cpuMs)},{"lightcurve_geometry_ms",sum(lightFrames,&M::geometryMs)},{"lightcurve_upload_ms",sum(lightFrames,&M::uploadMs)},{"lightcurve_gpu",lightHost->lastFrame().gpu},
            {"preview_prepare_ms",view->previewPreparationMs()},{"swap_ms",host->lastFrame().swapMs},
            {"sample_bytes",qint64(after.sampleBytes-before.sampleBytes)},{"evictions",qint64(after.evictions-before.evictions)},
            {"cache_hits",qint64(after.hits-before.hits)},{"cache_misses",qint64(after.misses-before.misses)},
            {"cache_bytes",qint64(after.cacheBytes)},{"surface_bytes",qint64(after.surfaceBytes)},{"framebuffer_bytes",qint64(after.framebufferBytes)},
            {"geometry_bytes",qint64(after.geometryBytes)},{"overlay_bytes",qint64(after.overlayBytes)},{"software_raster_bytes",qint64(after.softwareRasterBytes)},
            {"map_frames",int(mapFrames.size())},{"reason",host->lastFrame().reason}};
        QJsonArray detail;int fallback=0,pending=0;quint64 scanned=0;
        for(const auto& f:mapFrames){if(!f.gpu)++fallback;if(f.pending)++pending;scanned+=f.statistics.scannedCells;
            detail.append(QJsonObject{{"id",qint64(f.frame)},{"gpu",f.gpu},{"pending",f.pending},{"usable",f.usable},{"reason",f.reason},
                {"stats_ms",f.statsMs},{"geometry_ms",f.geometryMs},{"upload_ms",f.uploadMs},{"cpu_ms",f.cpuMs}});}
        row["map_frame_details"]=detail;row["fallback_frames"]=fallback;row["pending_frames"]=pending;row["scanned_cells"]=qint64(scanned);
        QJsonArray times;for(auto t:host->takeGpuTimings())times.append(QJsonObject{{"frame",qint64(t.frame)},{"ms",t.ms}});
        row["gpu_timings"]=times;
        QJsonArray lightTimes;for(auto t:lightHost->takeGpuTimings())lightTimes.append(QJsonObject{{"frame",qint64(t.frame)},{"ms",t.ms}});
        row["lightcurve_gpu_timings"]=lightTimes;
        auto d=lightHost->diagnostics();row["lightcurve_ready_ms"]=d.readyLatencyMs;row["lightcurve_schedule_ms"]=d.schedulingMs;row["lightcurve_render_work_ms"]=d.renderWorkMs;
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
        for(int i=0;i<samples;++i)measure("palette",[&]{view->setColorGradient(i%2?rt4plot::Palette::Jet:rt4plot::Palette::Thermal);});
        for(int i=0;i<samples;++i)measure("log",[&]{view->setLogScale->setChecked(i%2==0);view->setLogScale_slot();});
        if(host)for(int i=0;i<samples;++i)measure("map",[&]{host->requestFrame();});
        const auto automatic=view->colorMapping().range();
        const rt4plot::Axis colorAxis{automatic,view->colorMapping().logarithmic()};
        const rt4plot::Range manual{colorAxis.coord(.1),colorAxis.coord(.9)};
        for(int i=0;i<samples;++i)measure("threshold",[&]{view->nativeColorScale()->setRange(i%2?automatic:manual);});
        view->nativeColorScale()->setRange(automatic);settle();
        for(int i=0;i<samples;++i)measure("zoom",[&]{wheel(i%2?120:-120);});
        if(samples>0){wheel(240);settle();}
        for(int i=0;i<samples;++i)measure("pan",[&]{pan(i%2?15:-15);});
        for(int i=0;i<samples;++i)measure("selection",[&]{const auto epoch=std::size_t(i)%view->dataTable->size();view->setMapPressed(epoch,view->dataTable->observation(epoch).channels.size()/2);});
        for(int i=0;i<samples;++i)measure("polarization",[&]{if(i%2)view->choosePolI();else view->choosePolV();});
    } catch(const std::exception& e){result["error"]=e.what();}
    host->frameCompleted=mapCompletion;spectrumHost->frameCompleted=spCompletion;lightHost->frameCompleted=lcCompletion;
    result["frames"]=frames;
    const auto diagnostics=view->heatMapPlot->resources().diagnostics();
    QJsonArray history;for(const auto& t:diagnostics.workspaceTimings)history.append(QJsonObject{{"elapsed_ms",t.readyMs},{"cancelled",t.cancelled},{"failed",t.failed},{"cancellation_reason",t.cancellationReason},{"render_work_ms",t.renderWorkMs},{"scheduling_ms",t.schedulingMs},{"chart_preparation_ms",t.preparationMs},{"requests",qint64(t.requests)},{"coalesced",qint64(t.coalesced)}});
    result["workspace_history"]=history;result["workspace_cancelled_batches"]=qint64(diagnostics.cancelledBatches);result["workspace_failed_batches"]=qint64(diagnostics.failedBatches);
    result["elapsed_ms"]=ms(total);
    result["process_cpu_ms"]=1000.*(std::clock()-cpuStart)/CLOCKS_PER_SEC;
    result["peak_rss_kib"]=rss("VmHWM");result["rss_kib"]=rss("VmRSS");
    if(host) {
        const auto counters=host->resourceCounters();
        result["peak_owned_bytes"]=qint64(counters.peakOwnedBytes);
        result["peak_staging_bytes"]=qint64(counters.peakStagingBytes);
        result["total_sample_bytes"]=qint64(counters.sampleBytes);
        host->capture().save(QString(argv[5])+".map.png");
        QJsonArray finalQueries;for(auto t:host->takeGpuTimings())finalQueries.append(QJsonObject{{"frame",qint64(t.frame)},{"ms",t.ms}});result["final_gpu_timings"]=finalQueries;
        window.grab().save(QString(argv[5])+".png");
        if(qEnvironmentVariableIsSet("RT4SVPP_MEASURE_DIAGNOSTICS")){
            auto* rms=window.rms_sec_w;
            std::array<rt4plot::Chart*,3> charts{rms->RmsVsTime,rms->tsysVsTime,rms->intVsTime};
            timer.restart();window.open_rms_section_slot();settle();result["diagnostic_prepare_and_first_ready_ms"]=ms(timer);
            QJsonArray diagnosticFrames;
            for(auto name:{"redraw","zoom"})for(int i=0;i<samples;++i){
                std::array<rt4plot::Id,3> previous{};
                for(int j=0;j<3;++j)previous[j]=charts[j]->host()->lastFrame().frame;
                timer.restart();
                if(QString(name)=="zoom")charts[0]->xAxis->scaleRange(i%2?1/.85:.85);
                for(auto* c:charts)c->replot();
                QElapsedTimer timeout;timeout.start();
                bool complete=false;
                do{settle();complete=true;for(int j=0;j<3;++j){auto f=charts[j]->host()->lastFrame();complete&=f.complete&&f.usable&&f.frame!=previous[j];}if(!complete)QThread::msleep(1);}while(!complete&&timeout.elapsed()<30000);
                if(!complete)throw std::runtime_error("Diagnostic frame timeout");
                QJsonObject row{{"action",name},{"workspace_ms",ms(timer)}};
                QJsonArray data;
                for(auto* c:charts){auto* h=c->host();auto f=h->lastFrame();QJsonArray queries;for(auto t:h->takeGpuTimings())queries.append(QJsonObject{{"frame",qint64(t.frame)},{"ms",t.ms}});
                    data.append(QJsonObject{{"gpu",f.gpu},{"cpu_ms",f.cpuMs},{"geometry_ms",f.geometryMs},{"upload_ms",f.uploadMs},{"gpu_timings",queries},{"reason",f.reason}});}
                row["plots"]=data;diagnosticFrames.append(row);
            }
            result["diagnostic_frames"]=diagnosticFrames;
            window.grab().save(QString(argv[5])+".diagnostics.png");
            rms->clearData();window.display_dynamic_spectrum();settle();
        }
        view->clearDataset();
        result["after_clear_cache_bytes"]=qint64(host->resourceCounters().cacheBytes);
        result["after_clear_entries"]=qint64(host->resourceCounters().entries);
    }
    QFile output(argv[5]);if(!output.open(QIODevice::WriteOnly))return 1;
    output.write(QJsonDocument(result).toJson());
    return result.contains("error")?1:0;
}
