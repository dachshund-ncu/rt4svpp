#include "body.h"
#include "gpu_synthetic.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QSettings>
#include <QThread>
#include <QFile>
#include <iostream>
namespace {
double ms(const QElapsedTimer& t){return t.nsecsElapsed()/1e6;}
void settle(){QCoreApplication::sendPostedEvents();QCoreApplication::processEvents();QCoreApplication::sendPostedEvents();QCoreApplication::processEvents();}
qint64 rss(const QByteArray& key){QFile f("/proc/self/status");if(!f.open(QIODevice::ReadOnly))return -1;for(auto x:f.readAll().split('\n'))if(x.startsWith(key+':'))return x.simplified().split(' ').value(1).toLongLong();return -1;}
}
int main(int argc,char**argv){
    if(argc!=6)return 2;
    rt4plot::configureGraphics(false);
    QTemporaryDir settings;qputenv("XDG_CONFIG_HOME",settings.path().toUtf8());
    QApplication app(argc,argv);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for(auto f:{QSettings::IniFormat,QSettings::NativeFormat}){QSettings::setPath(f,QSettings::UserScope,settings.path());QSettings::setPath(f,QSettings::SystemScope,settings.filePath("system"));}
    QSettings isolated("NCU","RT4SV++");isolated.setValue("Updates/automatic",false);isolated.setValue("Rendering/backend",qEnvironmentVariable("RT4SVPP_MAP_BACKEND")=="software"?"cpu":"gpu");isolated.sync();
    const int n=std::stoi(argv[1]),group=std::stoi(argv[2]),repeats=std::stoi(argv[3]),width=std::stoi(argv[4]);
    body w;w.resize(1600,1368);w.show();settle();
    auto* view=w.dynspecWidget;auto* rms=w.rms_sec_w;
    auto& manager=view->heatMapPlot->resources();manager.setDetailedProfiling(true);
    *view->dataTable=gpu_test::synthetic(n,width,qEnvironmentVariableIsSet("RT4SVPP_HETEROGENEOUS"),726141,group,true);
    w.display_dynamic_spectrum();settle();
    std::array<rt4plot::Chart*,3> charts{rms->RmsVsTime,rms->tsysVsTime,rms->intVsTime};
    QJsonArray records;
    auto measure=[&](QString action,auto operation){
        auto before=manager.counters();std::array<rt4plot::Id,3> old{};
        for(int i=0;i<3;++i)old[i]=charts[i]->host()->lastFrame().frame;
        QElapsedTimer t;t.start();operation();const double dispatch=ms(t);
        bool ready=false;
        do{settle();ready=true;for(int i=0;i<3;++i){auto*h=charts[i]->host();auto f=h->lastFrame();ready&=f.complete&&f.usable&&f.frame!=old[i]&&!h->hasPendingFrame();}
            ready&=!rms->property("integrationBusy").toBool();
            if(!ready)QThread::msleep(1);
        }while(!ready&&t.elapsed()<60000);
        if(!ready)throw std::runtime_error("dashboard ready timeout");
        auto after=manager.counters();QJsonArray frames;
        for(auto*c:charts){auto*h=c->host();auto f=h->lastFrame();auto d=h->diagnostics();frames.append(QJsonObject{{"gpu",f.gpu},{"cpu_ms",f.cpuMs},{"geometry_ms",f.geometryMs},{"upload_ms",f.uploadMs},{"chart_prepare_ms",f.preparationMs},{"scheduling_ms",d.schedulingMs}});}
        records.append(QJsonObject{{"action",action},{"ready_ms",ms(t)},{"dispatch_ms",dispatch},{"integration_ms",rms->property("integrationComputeMs").toDouble()},{"integration_count",rms->property("integrationComputations").toLongLong()},{"scientific_prepare_ms",rms->property("dashboardPreparationMs").toDouble()},{"publication_ms",rms->property("dashboardPublicationMs").toDouble()},{"integration_flux_ms",rms->property("integrationFluxMs").toDouble()},{"integration_noise_ms",rms->property("integrationNoiseMs").toDouble()},{"integration_grid_ms",rms->property("integrationGridMs").toDouble()},{"frames",frames},{"sample_upload_bytes",qint64(after.sampleBytes-before.sampleBytes)},{"geometry_upload_bytes",qint64(after.otherBytes-before.otherBytes)},{"owned_bytes",qint64(after.cacheBytes+after.surfaceBytes+after.stagingBytes)},{"rss_kib",rss("VmRSS")}});
    };
    QJsonObject result{{"heterogeneous",qEnvironmentVariableIsSet("RT4SVPP_HETEROGENEOUS")},{"observations",n},{"duplicate_group",group},{"channels",width},{"repeats",repeats},{"requested",isolated.value("Rendering/backend").toString()}};
    try{
        measure("first",[&]{w.open_rms_section_slot();});
        if(!qEnvironmentVariableIsSet("RT4SVPP_COLD_PARAMS"))for(int i=0;i<repeats;++i){w.display_dynamic_spectrum();settle();measure("warm",[&]{w.open_rms_section_slot();});}
        for(int i=0;i<repeats;++i){w.display_dynamic_spectrum();settle();rms->integrationMode->setCurrentIndex(1);rms->integrationLower->setText("-40");rms->integrationUpper->setText(QString::number(40.-(qEnvironmentVariableIsSet("RT4SVPP_COLD_PARAMS")?i:i%2)*.1,'g',17));measure("changed",[&]{w.open_rms_section_slot();});}
        result["gpu"]=charts[0]->host()->lastFrame().gpu;
        result["peak_owned_bytes"]=qint64(manager.counters().peakOwnedBytes);result["peak_rss_kib"]=rss("VmHWM");result["retained_rss_kib"]=rss("VmRSS");
    }catch(const std::exception&e){result["error"]=e.what();}
    result["frames"]=records;QFile out(argv[5]);if(!out.open(QIODevice::WriteOnly))return 1;out.write(QJsonDocument(result).toJson());return result.contains("error")?1:0;
}
