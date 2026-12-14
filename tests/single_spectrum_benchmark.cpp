#include "body.h"
#include "gpu_synthetic.h"

#include <QAbstractItemView>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMap>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>

namespace {
class WorkspaceBenchmarkApp : public QApplication {
public:
    using QApplication::QApplication;
    bool profilePaint = false;
    QMap<QString,double> paintTimes;
    bool notify(QObject* target,QEvent* event) override
    {
        if(!profilePaint||event->type()!=QEvent::Paint)return QApplication::notify(target,event);
        const auto key=target->objectName().isEmpty()?QString::fromLatin1(target->metaObject()->className()):
            target->objectName();
        QElapsedTimer clock;
        clock.start();
        const bool handled=QApplication::notify(target,event);
        paintTimes[key]+=clock.nsecsElapsed()/1e6;
        return handled;
    }
};

void settle()
{
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
}

qint64 procValue(const char* path, const QByteArray& key)
{
    QFile file(QString::fromLatin1(path));
    if(file.open(QIODevice::ReadOnly))
        for(const auto& line:file.readAll().split('\n'))
            if(line.startsWith(key+':'))return line.simplified().split(' ').value(1).toLongLong();
    return -1;
}

void waitFrame(rt4plot::RenderHost* host, rt4plot::Id old, bool gpu)
{
    QElapsedTimer clock;
    clock.start();
    do {
        settle();
        const auto frame=host->lastFrame();
        if(frame.frame!=old&&frame.usable&&frame.complete&&!host->hasPendingFrame()){
            if(gpu&&!frame.gpu)throw std::runtime_error("Expected a native GPU frame");
            return;
        }
        QThread::msleep(1);
    } while(clock.elapsed()<45000);
    throw std::runtime_error("No complete Single Spectrum frame");
}
}

int main(int argc,char** argv)
{
    if(argc!=7)return 2;
    const int count=std::stoi(argv[1]),channels=std::stoi(argv[2]),traces=std::stoi(argv[3]),repeats=std::stoi(argv[4]);
    if(count < 1 || traces < 1 || repeats < 1 || count/2+traces+8 > count)return 2;
    const bool mixed=std::string(argv[5])=="mixed";
    const bool gpu=qEnvironmentVariable("RT4SVPP_MAP_BACKEND")!="software";
    QTemporaryDir settings;
    qputenv("XDG_CONFIG_HOME",settings.path().toUtf8());
    rt4plot::configureGraphics(false);
    WorkspaceBenchmarkApp app(argc,argv);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for(auto format:{QSettings::IniFormat,QSettings::NativeFormat}){
        QSettings::setPath(format,QSettings::UserScope,settings.path());
        QSettings::setPath(format,QSettings::SystemScope,settings.filePath("system"));
    }
    QSettings config("NCU","RT4SV++");
    config.setValue("Updates/automatic",false);
    config.setValue("Rendering/backend",gpu?"gpu":"cpu");
    config.sync();
    QJsonObject report{{"observations",count},{"channels",channels},{"traces",traces},
                       {"mixed",mixed},{"gpu",gpu},{"repeats",repeats}};
    QJsonArray rows;
    try {
        body window;
        window.resize(1440,900);
        window.show();
        settle();
        auto* view=window.ssWidget;
        auto* plot=view->SingleSpectrumWidget;
        plot->setFixedSize(960,620);
        auto* traceList=view->findChild<QAbstractItemView*>("singleSpectrumTraces");
        auto* reference=view->findChild<QLineEdit*>("singleSpectrumReference");
        auto* compare=view->findChild<QAbstractItemView*>("singleSpectrumComparison");
        auto* tabs=view->findChild<QTabWidget*>("singleSpectrumTabs");
        auto* removeButton=view->findChild<QPushButton*>("singleSpectrumRemoveSelected");
        if(!traceList||!reference||!compare||!tabs||!removeButton)
            throw std::runtime_error("Missing Single Spectrum controls");
        auto* traceModel=traceList->model();
        auto checkRows=[&](int expected){
            if(traceModel->rowCount()!=expected||plot->graphCount()!=expected)
                throw std::runtime_error("Trace list and plot differ from the collected count");
        };
        auto* host=plot->host();
        auto& resources=plot->resources();
        auto& dataset=*window.dynspecWidget->dataTable;
        dataset=gpu_test::synthetic(count,channels,mixed,726141,2,true);
        window.display_dynamic_spectrum();
        settle();
        auto measure=[&](const char* action,auto operation,bool newFrame=true){
            const auto prior=host->lastFrame().frame;
            const auto before=resources.counters();
            app.paintTimes.clear();
            app.profilePaint=qEnvironmentVariableIsSet("RT4SVPP_SPECTRUM_PAINT_PROFILE");
            QElapsedTimer clock;
            clock.start();
            operation();
            const auto dispatch=clock.nsecsElapsed()/1e6;
            if(newFrame)waitFrame(host,prior,gpu);
            else settle();
            const auto ready=clock.nsecsElapsed()/1e6;
            app.profilePaint=false;
            const auto frame=host->lastFrame();
            const auto after=resources.counters();
            QJsonObject entry{{"action",action},{"dispatch_ms",dispatch},{"ready_ms",ready},
                {"frame",qint64(frame.frame)},{"paint_ms",frame.cpuMs},{"gpu",frame.gpu},
                {"trace_rows",traceModel->rowCount()},{"comparison_rows",compare->model()->rowCount()},
                {"rss_kib",procValue("/proc/self/status","VmRSS")},{"pss_kib",procValue("/proc/self/smaps_rollup","Pss")},
                {"peak_rss_kib",procValue("/proc/self/status","VmHWM")},{"sample_bytes",qint64(after.sampleBytes-before.sampleBytes)},
                {"axis_bytes",qint64(after.axisBytes-before.axisBytes)},{"cache_bytes",qint64(after.cacheBytes)},
                {"surface_bytes",qint64(after.surfaceBytes)},{"peak_owned_bytes",qint64(after.peakOwnedBytes)},
                {"chart_prepare_ms",frame.preparationMs},{"geometry_ms",frame.geometryMs}};
            if(!app.paintTimes.isEmpty()){
                QJsonObject events;
                for(auto it=app.paintTimes.cbegin();it!=app.paintTimes.cend();++it)events[it.key()]=it.value();
                entry["paint_events_ms"]=events;
            }
            rows.append(entry);
        };
        auto add=[&](int i){emit window.dynspecWidget->addSpectrumRequested(count/2+i,Polarization(i%4));};
        checkRows(0);
        measure("stage_traces",[&]{for(int i=0;i<traces;++i)add(i);},false);
        checkRows(traces);
        measure("first_activation",[&]{window.display_single_spectrum();});
        checkRows(traces);
        report["first_activation_trace_rows"]=traceModel->rowCount();
        for(int i=0;i<repeats;++i){
            window.kill_single_spectrum();
            settle();
            measure("reactivation",[&]{window.display_single_spectrum();});
            checkRows(traces);
            measure("zoom",[&]{plot->xAxis->setRange(-38.+i*.01,38.-i*.01);plot->yAxis->setRange(-.4,8.5);plot->replot();});
            measure("pan",[&]{plot->xAxis->moveRange(i%2?.25:-.25);plot->replot();});
            measure("add_one",[&]{add(traces);});
            checkRows(traces+1);
            measure("remove_one",[&]{view->pop();});
            checkRows(traces);
        }
        for(int pass=0;pass<std::min(5,repeats);++pass){
            const auto prior=host->lastFrame().frame;
            for(int i=0;i<8;++i)add(traces+i);
            waitFrame(host,prior,gpu);
            checkRows(traces+8);
            auto* selection=traceList->selectionModel();
            selection->select(QItemSelection(traceModel->index(traces,0),traceModel->index(traces+7,2)),
                              QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
            measure("remove_eight",[&]{removeButton->click();});
            checkRows(traces);
        }
        tabs->setCurrentWidget(compare->parentWidget());
        settle();
        for(int i=0;i<repeats;++i)measure("compare",[&]{
            reference->setText(QString::number(1.+i*.1));
            QMetaObject::invokeMethod(reference,"editingFinished");
        });
        tabs->setCurrentWidget(traceList->parentWidget());
        settle();
        for(int i=0;i<repeats;++i){
            const auto index=traceModel->index(0,0);
            measure("visibility",[&]{traceModel->setData(index,i%2?Qt::Checked:Qt::Unchecked,Qt::CheckStateRole);});
            checkRows(traces);
            measure("selection",[&]{
                traceList->selectionModel()->setCurrentIndex(traceModel->index(i%traces,0),
                    QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
            },false);
        }
        report["viewport"]=QStringLiteral("%1x%2").arg(plot->width()).arg(plot->height());
        const auto rect=plot->host()->viewport().physicalPlot;
        report["plot_pixels"]=QStringLiteral("%1x%2").arg(rect.width()).arg(rect.height());
    } catch(const std::exception& e){report["error"]=e.what();std::cerr<<e.what()<<'\n';}
    report["actions"]=rows;
    QFile file(QString::fromLocal8Bit(argv[6]));
    if(!file.open(QIODevice::WriteOnly))return 1;
    file.write(QJsonDocument(report).toJson());
    return report.contains("error")?1:0;
}
