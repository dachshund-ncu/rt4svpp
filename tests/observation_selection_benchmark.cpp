#include "body.h"
#include "gpu_synthetic.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QSettings>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThread>
#include <array>
#include <cmath>
#include <iostream>

namespace {
double milliseconds(const QElapsedTimer& clock) { return clock.nsecsElapsed()/1e6; }

qint64 residentKiB()
{
    QFile file("/proc/self/status");
    if(file.open(QIODevice::ReadOnly))for(const auto& line:file.readAll().split('\n'))
        if(line.startsWith("VmRSS:"))return line.simplified().split(' ').value(1).toLongLong();
    return -1;
}

void waitForFrames(const QList<rt4plot::RenderHost*>& hosts,const QList<rt4plot::Id>& previous,bool gpu)
{
    QElapsedTimer deadline;deadline.start();
    while(deadline.elapsed()<30000){
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
        bool ready=true;
        for(int i=0;i<hosts.size();++i){
            const auto* host=hosts[i];
            const auto& frame=host->lastFrame();
            ready&=frame.frame!=previous[i] && frame.usable && frame.complete && !host->hasPendingFrame() &&
                (!gpu || frame.gpu ||
                 (i>0 && hosts[0]->diagnostics().name=="Dynamic Spectrum" &&
                  frame.reason=="Selected spectrum uses native CPU samples"));
        }
        if(ready)return;
        QThread::usleep(250);
    }
    throw std::runtime_error("Interactive frame did not complete on the requested backend");
}

QList<rt4plot::Id> serials(const QList<rt4plot::RenderHost*>& hosts)
{
    QList<rt4plot::Id> result;
    for(const auto* host:hosts)result.append(host->lastFrame().frame);
    return result;
}

void click(rt4plot::Chart& plot,QPointF position)
{
    auto* canvas=plot.host()->canvas();
    QMouseEvent press(QEvent::MouseButtonPress,position,canvas->mapToGlobal(position),
        Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease,position,canvas->mapToGlobal(position),
        Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QCoreApplication::sendEvent(canvas,&press);
    QCoreApplication::sendEvent(canvas,&release);
}
}

int main(int argc,char** argv)
{
    if(argc!=5)return 2;
    rt4plot::configureGraphics(false);
    QTemporaryDir settings;
    qputenv("XDG_CONFIG_HOME",settings.path().toUtf8());
    QApplication app(argc,argv);
    for(auto format:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(format,QSettings::UserScope,settings.path());
        QSettings::setPath(format,QSettings::SystemScope,settings.filePath("system"));
    }
    const bool gpu=qEnvironmentVariable("RT4SVPP_MAP_BACKEND")!="software";
    QSettings isolated("NCU","RT4SV++");
    isolated.setValue("Updates/automatic",false);
    isolated.setValue("Rendering/backend",gpu?"gpu":"cpu");
    isolated.sync();
    const int count=std::stoi(argv[1]),channels=std::stoi(argv[2]),repeats=std::stoi(argv[3]);
    QJsonObject result{{"observations",count},{"channels",channels},{"requested_gpu",gpu}};
    try{
        body window;
        window.resize(1440,930);
        window.show();
        auto* map=window.dynspecWidget;
        auto& table=*map->dataTable;
        auto* rms=window.rms_sec_w;
        auto records=gpu_test::synthetic(count,channels,false,726141,1,true).observations();
        for(int i=0;i<count;++i)records[std::size_t(i)].systemTemperature=30.+7.*std::sin(i*.093)+.01*(i%71);
        table=spectral_container(std::move(records));
        auto& resources=map->heatMapPlot->resources();
        resources.setDetailedProfiling(true);
        const QList<rt4plot::RenderHost*> mapHosts{map->renderHost(),map->spectrumPlot->host(),map->lcsPlot->host()};
        const QList<rt4plot::RenderHost*> rmsHosts{rms->RmsVsTime->host(),rms->tsysVsTime->host(),rms->intVsTime->host()};
        auto old=serials(mapHosts);
        window.display_dynamic_spectrum();
        waitForFrames(mapHosts,old,gpu);
        old=serials(rmsHosts);
        window.open_rms_section_slot();
        waitForFrames(rmsHosts,old,gpu);
        QElapsedTimer integration;integration.start();
        while(rms->integrationBusy() && integration.elapsed()<30000){
            QCoreApplication::processEvents();
            QThread::msleep(1);
        }
        if(!rms->displayedIntegration())throw std::runtime_error("Diagnostic integration did not settle");
        QCoreApplication::processEvents();

        const auto measure=[&](const QList<rt4plot::RenderHost*>& hosts,auto select,bool pick,int expected){
            const auto previous=serials(hosts);
            const auto cache=resources.counters();
            const auto work=table.integrationMetrics();
            const auto model=table.dataRevision();
            QElapsedTimer time;
            QList<std::function<void(const rt4plot::FrameMetrics&)>> completed;
            QList<double> readyTimes(hosts.size(),-1.);
            for(int i=0;i<hosts.size();++i){
                completed.append(hosts[i]->frameCompleted);
                hosts[i]->frameCompleted=[&,i](const rt4plot::FrameMetrics& frame){
                    if(frame.usable && frame.complete && frame.frame!=previous[i] && readyTimes[i]<0.)
                        readyTimes[i]=milliseconds(time);
                    if(completed[i])completed[i](frame);
                };
            }
            const auto restore=qScopeGuard([&]{
                for(int i=0;i<hosts.size();++i)hosts[i]->frameCompleted=std::move(completed[i]);
            });
            time.start();
            select();
            const auto dispatch=milliseconds(time);
            waitForFrames(hosts,previous,gpu);
            const auto settled=milliseconds(time);
            const auto ready=*std::max_element(readyTimes.begin(),readyTimes.end());
            const auto after=resources.counters();
            unsigned rasters=0;
            for(const auto* host:hosts)rasters+=host->lastFrame().mapRasterBuilds;
            QJsonObject sample{{"dispatch_ms",dispatch},{"frame_ms",ready},{"settled_ms",settled},{"map_rasters",int(rasters)},
                {"worker_dispatches",qint64(table.integrationMetrics().started-work.started)},
                {"scientific_revision_changed",model!=table.dataRevision()},
                {"sample_uploads",qint64(after.sampleUploads-cache.sampleUploads)},
                {"axis_uploads",qint64(after.axisUploads-cache.axisUploads)},
                {"other_upload_bytes",qint64(after.otherBytes-cache.otherBytes)},
                {"cache_evictions",qint64(after.evictions-cache.evictions)}};
#ifdef RT4SVPP_E8_SELECTION
            if(pick){
                const auto timing=rms->selectionTiming();
                sample["hit_ms"]=timing.hitMs;
                sample["shared_ms"]=timing.propagationMs;
                sample["highlight_ms"]=timing.highlightMs;
                if(map->xIndex!=std::size_t(expected))throw std::runtime_error("Pick did not select benchmark observation");
            }
#else
            if(pick){
                sample["hit_ms"]=rms->tsysVsTime->property("e8BaselineHitMs").toDouble();
                sample["highlight_ms"]=rms->property("e8BaselineHighlightMs").toDouble();
                if(rms->tsysVsTime->selectedGraphs().isEmpty() ||
                   rms->tsysVsTime->selectedGraphs().front()->selection().index!=expected)
                    throw std::runtime_error("Baseline did not pick benchmark observation");
            }
#endif
            return sample;
        };

        // Warm both views with the same observation sequence before taking samples.
        auto& plot=*rms->tsysVsTime;
        const double velocity=map->requestedVelocity();
        const auto channel=int(map->yIndex);
        QJsonArray diagnostic,dynamic;
        for(int i=0;i<repeats+4;++i){
            const int epoch=(i*1117+count/4)%count;
            const auto& record=table.observation(epoch);
            const auto pixel=QPointF(plot.xAxis->coordToPixel(record.mjd),plot.yAxis->coordToPixel(record.systemTemperature));
            const auto sample=measure(rmsHosts,[&]{click(plot,pixel);},true,epoch);
            if(i>=4)diagnostic.append(sample);
        }
        result["diagnostic_rss_kib"]=residentKiB();
        result["diagnostic_accounted_bytes"]=qint64(resources.counters().surfaceBytes+resources.counters().cacheBytes);
        old=serials(mapHosts);
        window.display_dynamic_spectrum();
        waitForFrames(mapHosts,old,gpu);
        if(map->requestedVelocity()!=velocity || map->requestedVelocity()!=table.observation(0).velocityKmPerSecond[channel])
            throw std::runtime_error("Benchmark changed the velocity reference");
        for(int i=0;i<repeats+4;++i){
            const int epoch=(i*1097+count/3)%count;
            const auto sample=measure(mapHosts,[&]{map->setMapPressed(epoch,channel);},false,epoch);
            if(i>=4)dynamic.append(sample);
        }
        result["dynamic_rss_kib"]=residentKiB();
        result["dynamic_accounted_bytes"]=qint64(resources.counters().surfaceBytes+resources.counters().cacheBytes);
        result["software_raster_bytes"]=qint64(resources.counters().softwareRasterBytes);
        result["diagnostic"]=diagnostic;
        result["dynamic"]=dynamic;
    }catch(const std::exception& e){result["error"]=QString::fromUtf8(e.what());}
    QFile output(QString::fromLocal8Bit(argv[4]));
    if(!output.open(QIODevice::WriteOnly))return 1;
    output.write(QJsonDocument(result).toJson());
    return result.contains("error")?1:0;
}
