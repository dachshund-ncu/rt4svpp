#include "profile_probe.h"
#include "body.h"
#include "UI/mjd_display.h"
#include "UI/spectrum_3d_widget.h"
#include "UI/sidelobe_analysis_widget.h"
#include <QTableWidget>
#include <QSpinBox>
#include <QElapsedTimer>
#include <QStandardPaths>
#include "interface/session.h"
#include "UI/export_destination.h"
#include "UI/decimal_year_axis.h"
#include "UI/update_notifications.h"
#include <QStatusBar>
#include <QSizeGrip>
#include <QClipboard>
#include <QDesktopServices>
#include <QInputDialog>
#include <fitsio.h>
#include <QFileDialog>
#include <QComboBox>
#include <QProgressBar>
#include <thread>
#include <map>
#include <QToolTip>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QMenu>
#include <QProcess>
#include <QSettings>
#include <QScopeGuard>
#include <QEventLoop>
#include <QOpenGLWidget>
#include "gpu_synthetic.h"
#include "g1_statistics_reference.h"
#include "data/velocity_grid.h"
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTabBar>
#include <QTableView>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTextEdit>
#include <QTextDocument>
#include <QTranslator>
#include <QToolButton>
#include <QTreeWidget>

namespace {
const QString earlyFixture = "cepa_55006716_AVR.fits";
const QString nextFixture = "cepa_55008703_AVR.fits";
const QString lateFixture = "cepa_55009473_AVR.fits";
using InputType = Session::InputType;

// Optional local benchmark. Time the actual release dispatch through the last
// complete plot paint, then through Qt's swap signal on OpenGL canvases.
void measurePreviewRelease(heat_map_widget& view, rt4plot::Chart* source, QPoint pixel)
{
    using Chart=rt4plot::Chart;
    QEventLoop loop;
    QElapsedTimer clock;
    int painted=0, swapped=0, glCount=0;
    double paintMs=0, swapMs=0;
    auto* canvas=source->host()->canvas();
    QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,pixel);
    for (auto* chart:{view.heatMapPlot,view.spectrumPlot,view.lcsPlot}) {
        auto* gl=qobject_cast<QOpenGLWidget*>(chart->host()->canvas());
        if (gl) ++glCount;
        QObject::connect(chart,&Chart::afterReplot,&loop,[&,chart,gl,done=false]() mutable {
            const auto& frame=chart->host()->lastFrame();
            if (done || !frame.usable || !frame.complete) return;
            done=true;
            paintMs=clock.nsecsElapsed()/1e6;
            ++painted;
            if (gl) {
                QObject::connect(gl,&QOpenGLWidget::frameSwapped,&loop,[&] {
                    swapMs=clock.nsecsElapsed()/1e6;
                    if (++swapped==glCount && painted==3) loop.quit();
                },Qt::SingleShotConnection);
            }
            if (painted==3 && swapped==glCount) loop.quit();
        });
    }
    QSignalSpy changes(&view,&heat_map_widget::nativeSelectionChanged);
    QMouseEvent release(QEvent::MouseButtonRelease,pixel,canvas->mapToGlobal(pixel),
                        Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    clock.start();
    QCoreApplication::sendEvent(canvas,&release);
    const double dispatchMs=clock.nsecsElapsed()/1e6;
    QCOMPARE(changes.size(),1);
    QTimer::singleShot(5000,&loop,&QEventLoop::quit);
    if (painted<3 || swapped<glCount) loop.exec();
    QCOMPARE(painted,3);
    QCOMPARE(swapped,glCount);
    qInfo()<<"release-ms"<<(source==view.spectrumPlot?"spectrum":"curve")
           <<dispatchMs<<paintMs<<swapMs<<glCount;
}

bool put(const QString& path, const QByteArray& contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(contents) == contents.size();
}

QByteArray contents(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

Session definition(const QString& workingDirectory, InputType type,
                   std::vector<std::string> inputs)
{
    Session session;
    session.workingDirectory = workingDirectory;
    session.inputType = type;
    session.options.inputFiles = std::move(inputs);
    return session;
}

void acceptFullTime()
{
    auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
    QVERIFY(dialog && dialog->objectName()=="curveTimeDialog");
    QCOMPARE(dialog->findChild<QComboBox*>("curveTimeMode")->currentText(),QString("Full time range"));
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
}

// Some data products ask for the time slice before opening their destination.
void onExportDialog(QWidget* parent, std::function<void()> action)
{
    QTimer::singleShot(0,parent,[parent,action] {
        auto* dialog=QApplication::activeModalWidget();
        if (dialog && dialog->objectName()=="curveTimeDialog") {
            acceptFullTime();
            QTimer::singleShot(0,parent,action);
        } else action();
    });
}

class AcknowledgeMessages {
public:
    explicit AcknowledgeMessages(QMessageBox::StandardButton answer = QMessageBox::Yes)
    {
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this, answer] {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            if (dialog->objectName() == "sessionLoadError") {
                lastError = dialog->text();
                dialog->button(QMessageBox::Ok)->click();
            } else if (dialog->windowTitle() == "Unsaved spectrum edits" || dialog->windowTitle() == "Save edited spectra" ||
                       dialog->windowTitle() == "Undo all rotations") {
                ++confirmations;
                question = dialog->text();
                if (!capturePath.isEmpty())
                    dialog->grab().save(capturePath);
                dialog->button(answer)->click();
            }
        });
        timer_.start(5);
    }

    QString lastError, question, capturePath;
    int confirmations = 0;

private:
    QTimer timer_;
};
} // namespace

// Test-only probes over the authoritative native view. The statistics oracle
// is the frozen independent G.1 scan, not the production statistics cache.
struct MapProbe {
    heat_map_widget& view;
    const rt4plot::DatasetView& native()const{return view.nativeView();}
    auto fullTimeRange()const{return native().timeRange();}
    auto fullVelocityRange()const{return native().velocityRange();}
    auto timeEdges()const{return native().timeEdges();}
    std::vector<double> timeCenters()const{std::vector<double> r;for(auto i:native().representatives())r.push_back(native().record(i).mjd);return r;}
    std::vector<double> velocityCenters()const{const auto& a=native().record(0).velocityKmPerSecond;return {a.begin(),a.end()};}
    std::vector<double> velocityEdges()const{VelocityGrid g(native().record(0).velocityKmPerSecond);std::vector<double> r;for(std::size_t i=0;i<=g.size();++i)r.push_back(g.edge(i));return r;}
    bool homogeneous()const{return view.homogeneous();}
    int epochAt(double x)const{return native().epochAt(x);}
    int channelAt(std::size_t i,double y)const{return native().channelAt(i,y);}
    int channelAt(double y)const{return channelAt(0,y);}
    double sample(std::size_t i,std::size_t c)const{return native().sample(i,c,view.selectedPolarization(),view.normalizationB);}
    rt4plot::Range nativeCellRange(std::size_t i,std::size_t c)const{VelocityGrid g(native().record(i).velocityKmPerSecond);auto r=g.row(c);return {g.edge(r),g.edge(r+1)};}
    auto temporalCellRange(std::size_t i)const{return native().timeCell(i);}
    rt4plot::Range visibleColorRange(rt4plot::Range t,rt4plot::Range v,bool log)const{return rt4plot::test::g1Statistics(native(),t,v,view.selectedPolarization(),view.normalizationB).range(log);}
    auto dataRange()const{return view.colorMapping().range();}
    struct Colors{rt4plot::Palette palette;QRgb color(double x,rt4plot::Range r,bool log=false)const{if(!std::isfinite(x))return 0;return rt4plot::paletteTable(palette)[rt4plot::colorIndex(x,r,log)];}};
    Colors gradient()const{return {view.colorMapping().palette()};}
    QImage viewportRaster()const{view.renderHost()->capture();return rt4plot::softwareMap(view.heatMapPlot->scene(),view.renderHost()->viewport(),dataRange());}
};
class CatalogueUrlReceiver : public QObject {
    Q_OBJECT
signals:
    void opened(const QUrl& url);
};

class SessionTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        if (!qEnvironmentVariableIsSet("RT4SVPP_MAP_BACKEND"))
            qputenv("RT4SVPP_MAP_BACKEND","software");
        settings_ = std::make_unique<QTemporaryDir>();
        QVERIFY(settings_->isValid());
        const auto configPath=qEnvironmentVariable("RT4SVPP_E7_RESTART_SETTINGS",settings_->path());
        qputenv("XDG_CONFIG_HOME", configPath.toUtf8());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, configPath);
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings_->path() + "/system");
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        fixtures_ = qEnvironmentVariable("RT4SVPP_TEST_FIXTURES", "sample_data");
        QVERIFY2(QFileInfo::exists(QDir(fixtures_).filePath(earlyFixture)), qPrintable(fixtures_));
    }

    void init()
    {
        if(qEnvironmentVariableIsSet("RT4SVPP_E7_RESTART_SETTINGS"))return;
        QSettings settings("NCU", "RT4SV++");
        settings.clear();
        settings.setValue("Updates/automatic", false);
    }

    void sidelobeAnalysisWorkspace()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto oldDataHome=qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME",root.filePath("local-data").toUtf8());
        const auto restore=qScopeGuard([&]{
            if(oldDataHome.isNull())qunsetenv("XDG_DATA_HOME");
            else qputenv("XDG_DATA_HOME",oldDataHome);
        });
        const auto one=root.filePath("epoch-a.fits"),two=root.filePath("epoch-b.fits");
        copyFixture(earlyFixture,one);
        copyFixture(nextFixture,two);
        const auto original=contents(one);
        QSettings("NCU","RT4SV++").setValue("SidelobeAnalysis/catalogue",
            QVariantMap{{"snapshot",root.filePath("snapshot.json")}});
        const auto csv=root.filePath("catalogue.csv");
        const auto header=QByteArray("detected,source_name,object_id,transition_id,ra,dec,frame,peak,units,is_interf,beam,telescope_ref,ref,date_txt,vpeak\n");
        const auto rows=QByteArray(
            "1,Test near,near,ch3oh-6668,344.075,62.0303,J2000,1,Jy,0,35,RT,R,2006-01-02,-9\n"
            "1,Test bright,bright,ch3oh-6668,344.25,62.03,J2000,2250,Jy,0,35,RT,R,2010-03-04,-6\n"
            "0,Test bright,bright,ch3oh-6668,344.25,62.03,J2000,0.3,Jy,0,35,RT,NR,2020-12-03,\n"
            "1,Test methanol 12,met12,ch3oh-12178,344.075,62.0303,J2000,2,Jy,0,31,RT,R,2018-02-02,-6\n"
            "1,Test water,water,h2o-22235,349.042,59.925,J2000,9,Jy,0,25,RT,R,2019-03-03,-11\n");
        QVERIFY(put(csv,header+rows));
        CliOptions options;
        options.inputFiles={one.toStdString(),two.toStdString()};
        body window(nullptr,options);
        window.resize(1440,930);
        window.show();
        auto* action=window.advancedM->findChild<QAction*>("openSidelobeAnalysis");
        QVERIFY(action);
        QTRY_VERIFY(action->isEnabled());
        QElapsedTimer ready;
        ready.start();
        action->trigger();
        auto* view=window.findChild<SidelobeAnalysisWidget*>();
        auto* profile=view->findChild<rt4plot::Chart*>("sidelobeProfile");
        auto* sky=view->findChild<rt4plot::Chart*>("sidelobeSky");
        auto* frame=view->findChild<QComboBox*>("sidelobeFrame");
        auto* frequency=view->findChild<QLineEdit*>("sidelobeFrequency");
        auto* candidates=view->findChild<QTableWidget*>("sidelobeCandidates");
        auto* history=view->findChild<QTableWidget*>("sidelobeMeasurements");
        auto* tabs=view->findChild<QTabWidget*>("sidelobeTabs");
        auto* epoch=view->findChild<QSpinBox*>("sidelobeEpoch");
        auto* status=view->findChild<QLabel*>("sidelobeStatus");
        auto* manifest=view->findChild<QLabel*>("sidelobeCatalogue");
        QVERIFY(profile && sky && frame && frequency && candidates && history && tabs && epoch && status && manifest);
        QTRY_VERIFY(profile->graphCount()>1 && profile->host()->lastFrame().complete);
        qInfo() << "E.7 workspace first beam ready ms" << ready.nsecsElapsed()/1.e6;
        QCOMPARE(candidates->rowCount(),0);
        QCOMPARE(frame->currentData().toInt(),int(sidelobe::Frame::CatalogueJ2000));
        QVERIFY(view->findChild<QLabel*>("sidelobeFrameProvenance")->text().contains("Assumed"));
        QVERIFY(!view->findChild<QLabel*>("sidelobeFrameHint")->isVisible());
        QVERIFY(sky->graphCount()>1);
        const auto* ring=sky->graph(0)->data();
        QVERIFY(!ring->sorted() && ring->size()==121);
        const auto start=ring->at(0),next=ring->at(1),last=ring->at(120);
        QVERIFY(std::hypot(start.key-last.key,start.value-last.value)<1.e-10);
        QVERIFY(std::hypot(start.key-next.key,start.value-next.value)<.2);
        const double declared=frequency->text().toDouble();
        QVERIFY(std::abs(declared-6668.584801679781)<1.e-9);
        if(qEnvironmentVariableIsSet("RT4SVPP_E7_REQUIRE_GPU")){
            QTRY_VERIFY(profile->host()->lastFrame().gpu && sky->host()->lastFrame().gpu);
            qInfo() << "E.7 backend" << profile->host()->capabilities().version << profile->host()->capabilities().renderer;
        }else if(qEnvironmentVariable("RT4SVPP_MAP_BACKEND")=="software")QVERIFY(!profile->host()->lastFrame().gpu);

        frame->setCurrentIndex(1);
        QTRY_VERIFY(candidates->isEnabled());
        view->importFiles({csv},"2026-12-13","synthetic E.7 fixture");
        QTRY_VERIFY(candidates->isEnabled() && candidates->rowCount()==2);
        const auto activeManifest=manifest->text();
        const auto candidatePosition=QPoint(qRound(sky->xAxis->coordToPixel(4.9246)),
            qRound(sky->yAxis->coordToPixel(-.01)));
        QTest::mouseClick(sky,Qt::LeftButton,Qt::NoModifier,candidatePosition);
        QTRY_VERIFY(candidates->currentRow()>=0 && candidates->item(candidates->currentRow(),0)->text()=="Test bright");
        tabs->setCurrentIndex(1);
        QCOMPARE(history->rowCount(),2);
        history->selectRow(0);
        view->findChild<QPushButton*>("sidelobeUseReference")->click();
        QTRY_VERIFY(candidates->isEnabled() && candidates->item(0,7)->data(Qt::DisplayRole).toDouble()>1.);
        view->loadLocalSpectrum(two);
        tabs->setCurrentIndex(2);
        auto* local=view->findChild<rt4plot::Chart*>("sidelobeCandidateSpectrum");
        QTRY_VERIFY(local->graphCount()==1 && local->graph(0)->dataCount()>100);
        const auto capture=qEnvironmentVariable("RT4SVPP_E7_OUTPUT");
        QTRY_VERIFY(local->host()->lastFrame().complete);
        if(qEnvironmentVariableIsSet("RT4SVPP_E7_REQUIRE_GPU"))QTRY_VERIFY(local->host()->lastFrame().gpu);
        else if(qEnvironmentVariable("RT4SVPP_MAP_BACKEND")=="software")QVERIFY(!local->host()->lastFrame().gpu);
        if(!capture.isEmpty()){
            QVERIFY(QDir().mkpath(capture));
            QVERIFY(window.grab().save(QDir(capture).filePath("native-spectra.png")));
        }
        local->xAxis->setRange(-4.,-1.);
        const auto* target=view->findChild<rt4plot::Chart*>("sidelobeTargetSpectrum");
        QVERIFY(target->xAxis->range()!=local->xAxis->range());
        tabs->setCurrentIndex(0);
        auto* scenario=view->findChild<QPushButton*>("sidelobeBeamScenario");
        QVERIFY(scenario);
        const auto configure=[&](bool onOff){
            QTimer::singleShot(0,view,[onOff]{
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                dialog->findChild<QLineEdit*>("sidelobeOffset")->setText("1");
                dialog->findChild<QCheckBox*>("sidelobeBoundEnabled")->setChecked(true);
                dialog->findChild<QLineEdit*>("sidelobeBound")->setText("2");
                dialog->findChild<QComboBox*>("sidelobeObservingMode")->setCurrentIndex(onOff?1:2);
                if(onOff){
                    dialog->findChild<QLineEdit*>("sidelobeOffRa")->setText("344.25");
                    dialog->findChild<QLineEdit*>("sidelobeOffDec")->setText("62.03");
                    dialog->findChild<QComboBox*>("sidelobeOffFrame")->setCurrentIndex(1);
                }else dialog->findChild<QLineEdit*>("sidelobePhaseSeparation")->setText("1.2");
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            scenario->click();
        };
        configure(false);
        QTRY_VERIFY(candidates->isEnabled() && status->text().contains("throw 1.2 MHz"));
        configure(true);
        QTRY_VERIFY(candidates->isEnabled() && status->text().contains("ON minus OFF"));
        QVERIFY(candidates->item(0,17)->data(Qt::DisplayRole).toDouble()<0.);
        const auto invalid=root.filePath("invalid.csv");
        QVERIFY(put(invalid,"this,is,not,a,catalogue\n"));
        view->importFiles({invalid});
        auto* catalogueMessage=view->findChild<QLabel*>("sidelobeCatalogueMessage");
        QTRY_VERIFY(catalogueMessage->isVisible() && catalogueMessage->text().contains("supported catalogue CSV schema"));
        QCOMPARE(manifest->text(),activeManifest);
        frequency->setText(QString::number(declared,'g',15));
        QTRY_VERIFY(candidates->isEnabled() && status->text().contains("theoretical"));
        const auto output=capture.isEmpty()?root.path():capture;
        const QStringList exports{QDir(output).filePath("candidates.csv"),QDir(output).filePath("diagnostic.json"),
            QDir(output).filePath("beam.png"),QDir(output).filePath("sky.png")};
        QVERIFY(view->writeDiagnostic(exports));
        QCOMPARE(contents(one),original);
        const auto report=QJsonDocument::fromJson(contents(exports[1])).object();
        QCOMPARE(report["candidates"].toArray().size(),2);
        const auto coordinate=report["target"].toObject();
        QCOMPARE(coordinate["coordinate_frame_source"].toString(),QString("assumed"));
        QCOMPARE(coordinate["assumed_coordinate_frame"].toString(),QString("Catalogue J2000"));
        QVERIFY(coordinate["selected_coordinate_frame"].isNull());
        QVERIFY(report["local_comparison"].toObject()["candidate_minus_target_days"].toDouble()>0.);
        QVERIFY(!QImage(exports[2]).isNull() && !QImage(exports[3]).isNull());
        if(!capture.isEmpty()){
            QVERIFY(window.grab().save(QDir(capture).filePath("workspace-dark.png")));
            window.set_dark_mode(false);
            QCoreApplication::processEvents();
            QVERIFY(candidates->palette().color(QPalette::Base).lightness()>200);
            QVERIFY(window.grab().save(QDir(capture).filePath("workspace-light.png")));
            tabs->setCurrentIndex(1);
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(QDir(capture).filePath("measurements-light.png")));
            tabs->setCurrentIndex(0);
        }

        ready.restart();
        for(int i=0;i<8;++i){
            epoch->setValue(i%2+1);
            frame->setCurrentIndex(1);
            frequency->setText(QString::number(6668.5+i/100.));
            QTest::qWait(12);
        }
        QTRY_VERIFY(candidates->isEnabled() && candidates->rowCount()==2);
        qInfo() << "E.7 eight target/frequency changes ready ms" << ready.nsecsElapsed()/1.e6;
        const auto testOther=[&](const QString& path,const QString& transition){
            if(path.isEmpty())return;
            auto* welcome=window.findChild<WelcomeWidget*>("welcomeScreen");
            emit welcome->sessionRequested(definition(QFileInfo(path).absolutePath(),InputType::Files,{path.toStdString()}));
            action->trigger();
            QTRY_COMPARE(view->findChild<QComboBox*>("sidelobeTransition")->currentData().toString(),transition);
            frame->setCurrentIndex(1);
            QTRY_VERIFY(candidates->isEnabled() && candidates->rowCount()>=1);
            if(!capture.isEmpty())QVERIFY(window.grab().save(QDir(capture).filePath(transition+".png")));
        };
        testOther(qEnvironmentVariable("RT4SVPP_E7_12_FIXTURE"),"ch3oh-12178");
        testOther(qEnvironmentVariable("RT4SVPP_E7_22_FIXTURE"),"h2o-22235");
        const auto real=qEnvironmentVariable("RT4SVPP_E7_REAL_CSV_DIR");
        if(!real.isEmpty()){
            QStringList inputs;
            for(const auto* name:{"met2.csv","h2o.csv","met2-objects.csv","h2o-objects.csv"})inputs<<QDir(real).filePath(name);
            view->importFiles(inputs,"2026-12-13");
            QTRY_VERIFY(candidates->isEnabled() && manifest->text()!=activeManifest);
            qInfo().noquote() << "E.7" << manifest->toolTip();
            if(!capture.isEmpty())QVERIFY(window.grab().save(QDir(capture).filePath("real-catalogue.png")));
        }
        frequency->setText("22238");
        window.filesM->findChild<QAction*>("closeCurrentSession")->trigger();
        QTRY_VERIFY(!view->isVisible() && candidates->rowCount()==0);
        QVERIFY(!action->isEnabled());
        QCOMPARE(contents(one),original);
        auto* welcome=window.findChild<WelcomeWidget*>("welcomeScreen");
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{one.toStdString()}));
        QTRY_VERIFY(action->isEnabled());
        action->trigger();
        frame->setCurrentIndex(1);
        QTRY_VERIFY(candidates->isEnabled() && manifest->text().contains("measurements"));
    }

    void sidelobeCoordinateConventions()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto first=root.filePath("undeclared.fits"),second=root.filePath("declared.fits");
        copyFixture(earlyFixture,first);
        copyFixture(nextFixture,second);
        fitsfile* file=nullptr;
        int fitsStatus=0;
        const auto filename=QFile::encodeName(second);
        fits_open_diskfile(&file,filename.constData(),READWRITE,&fitsStatus);
        fits_movabs_hdu(file,1,nullptr,&fitsStatus);
        char declared[]="ICRS";
        fits_update_key(file,TSTRING,"RADESYS",declared,nullptr,&fitsStatus);
        int closeStatus=0;
        if(file)fits_close_file(file,&closeStatus);
        QCOMPARE(fitsStatus,0);
        QCOMPARE(closeStatus,0);

        const auto csv=root.filePath("nearby.csv");
        const QByteArray header="detected,source_name,transition_id,ra,dec,frame,units\n";
        QVERIFY(put(csv,header+"1,nearby,ch3oh-6668,344.075,62.0303,J2000,Jy\n"));
        QSettings("NCU","RT4SV++").setValue("SidelobeAnalysis/catalogue",
            QVariantMap{{"snapshot",root.filePath("snapshot.json")}});
        CliOptions options;
        options.inputFiles={first.toStdString(),second.toStdString()};
        body window(nullptr,options);
        window.show();
        auto* action=window.advancedM->findChild<QAction*>("openSidelobeAnalysis");
        QVERIFY(action);
        QTRY_VERIFY(action->isEnabled());
        action->trigger();
        auto* view=window.findChild<SidelobeAnalysisWidget*>();
        QVERIFY(view);
        auto* frame=view->findChild<QComboBox*>("sidelobeFrame");
        auto* epoch=view->findChild<QSpinBox*>("sidelobeEpoch");
        auto* hint=view->findChild<QLabel*>("sidelobeFrameHint");
        auto* provenance=view->findChild<QLabel*>("sidelobeFrameProvenance");
        auto* candidates=view->findChild<QTableWidget*>("sidelobeCandidates");
        QVERIFY(frame && epoch && hint && provenance && candidates);
        const auto choice=[&](sidelobe::Frame f){return frame->findData(int(f));};
        QCOMPARE(frame->currentIndex(),choice(sidelobe::Frame::CatalogueJ2000));
        QVERIFY(provenance->text().contains("Assumed coordinate convention"));
        view->importFiles({csv});
        QTRY_COMPARE(candidates->rowCount(),1);
        QVERIFY(!hint->isVisible());

        epoch->setValue(2);
        QCOMPARE(frame->currentIndex(),choice(sidelobe::Frame::Icrs));
        QVERIFY(provenance->text().contains("RADESYS = ICRS"));
        QTRY_VERIFY(hint->isVisible() && candidates->rowCount()==0);
        QCOMPARE(hint->text(),QString("Select a compatible coordinate frame to display nearby maser sources."));
        frame->setCurrentIndex(choice(sidelobe::Frame::Unknown));
        QVERIFY(hint->isVisible());
        frame->setCurrentIndex(choice(sidelobe::Frame::CatalogueJ2000));
        QTRY_COMPARE(candidates->rowCount(),1);
        QVERIFY(!hint->isVisible());
        const auto json=root.filePath("report.json");
        QVERIFY(view->writeDiagnostic({root.filePath("report.csv"),json,root.filePath("beam.png"),root.filePath("sky.png")}));
        const auto target=QJsonDocument::fromJson(contents(json)).object()["target"].toObject();
        QCOMPARE(target["declared_coordinate_frame"].toString(),QString("ICRS"));
        QCOMPARE(target["coordinate_frame_source"].toString(),QString("user-selected"));
        QCOMPARE(target["selected_coordinate_frame"].toString(),QString("Catalogue J2000"));
        QVERIFY(target["assumed_coordinate_frame"].isNull());
        const auto declaration=target["coordinate_frame_declarations"].toArray().at(0).toObject();
        QCOMPARE(declaration["fits_hdu"].toInt(),1);
        QVERIFY(contents(root.filePath("report.csv")).contains(R"CSV("user-selected","ICRS","","Catalogue J2000")CSV"));

        // A catalogue with an explicitly declared ICRS row also works with the original FITS declaration.
        QVERIFY(put(csv,header+"1,nearby,ch3oh-6668,344.075,62.0303,ICRS,Jy\n"));
        auto* catalogue=view->findChild<QLabel*>("sidelobeCatalogue");
        const auto previous=catalogue->text();
        view->importFiles({csv});
        QTRY_VERIFY(catalogue->text()!=previous && candidates->isEnabled() && !hint->isVisible());
        epoch->setValue(1);
        epoch->setValue(2);
        QCOMPARE(frame->currentIndex(),choice(sidelobe::Frame::Icrs));
        QTRY_COMPARE(candidates->rowCount(),1);
        QVERIFY(!hint->isVisible());
    }

    void sidelobeCataloguePersistence()
    {
        const auto activate=[](body& window){
            window.show();
            auto* action=window.advancedM->findChild<QAction*>("openSidelobeAnalysis");
            QVERIFY(action);
            QTRY_VERIFY(action->isEnabled());
            action->trigger();
        };
        QSettings settings("NCU","RT4SV++");
        const QString settingsKey="SidelobeAnalysis/catalogue";
        if(qEnvironmentVariableIsSet("RT4SVPP_E7_RESTART_SETTINGS")){
            const auto saved=settings.value(settingsKey).toMap();
            const auto paths=saved["files"].toStringList();
            const auto nextCatalogue=qEnvironmentVariable("RT4SVPP_E7_NEXT_CATALOGUE");
            QCOMPARE(paths.size(),nextCatalogue.isEmpty()?2:1);
            for(const auto& path:paths)QVERIFY(!QFile::exists(path));
            CliOptions options;
            options.inputFiles={qEnvironmentVariable("RT4SVPP_E7_RESTART_FITS").toStdString()};
            body window(nullptr,options);
            activate(window);
            auto* view=window.findChild<SidelobeAnalysisWidget*>();
            QVERIFY(view);
            auto* manifest=view->findChild<QLabel*>("sidelobeCatalogue");
            auto* candidates=view->findChild<QTableWidget*>("sidelobeCandidates");
            QTRY_VERIFY(candidates->rowCount()==1 && candidates->isEnabled());
            QVERIFY(manifest->text().contains(saved["sha256"].toString().left(16)));
            QVERIFY(manifest->toolTip().contains("Opened offline"));
            QVERIFY(manifest->toolTip().contains("met-release 2026-12-13"));
            if(!nextCatalogue.isEmpty()){
                view->importFiles({nextCatalogue},"2026-12-14","water-release");
                QTRY_VERIFY(manifest->text().contains("2 files") && candidates->isEnabled());
            }
            const auto reopened=sidelobe::Catalogue::open(saved["snapshot"].toString());
            QCOMPARE(reopened->sources().size(),std::size_t(2));
            QCOMPARE(reopened->sources()[0].retrievedDate,QString("2026-12-13"));
            QCOMPARE(reopened->sources()[1].version,QString("water-release"));
            QCOMPARE(reopened->nearby("h2o-22235",{344.075,62.0303,sidelobe::Frame::CatalogueJ2000},.01).size(),std::size_t(1));
            return;
        }

        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto fits=root.filePath("observation.fits");
        const auto methanol=root.filePath("methanol.csv"),water=root.filePath("water.csv");
        const auto snapshot=root.filePath("validated.json");
        const QUrl downloadUrl("https://maserdb.net/download.pl");
        const auto verifyDownloadHelp=[&](QDialog* dialog,const QColor& linkColor){
            auto* link=dialog->findChild<QLabel*>("sidelobeCatalogueDownload");
            QVERIFY(link && link->isVisible());
            QVERIFY(link->text().contains(downloadUrl.toString()));
            QCOMPARE(link->palette().color(QPalette::Link),linkColor);
            auto* hint=dialog->findChild<QLabel*>("sidelobeCatalogueDownloadHint");
            QVERIFY(hint && hint->isVisible());
            QCOMPARE(hint->text(),QString("Download the CH₃OH (II class) and H₂O observation CSV files. "
                                          "Grouped-object CSV files are optional."));
        };
        copyFixture(earlyFixture,fits);
        const QByteArray header="detected,source_name,transition_id,ra,dec,frame,units\n";
        const QByteArray methanolBytes=header+"1,Methanol,ch3oh-6668,344.075,62.0303,J2000,Jy\n";
        const QByteArray waterBytes=header+"1,Water,h2o-22235,344.075,62.0303,J2000,Jy\n";
        QVERIFY(put(methanol,methanolBytes));
        QVERIFY(put(water,waterBytes));
        settings.setValue(settingsKey,QVariantMap{{"snapshot",snapshot}});
        settings.sync();

        CliOptions options;
        options.inputFiles={fits.toStdString()};
        {
            body window(nullptr,options);
            activate(window);
            auto* view=window.findChild<SidelobeAnalysisWidget*>();
            auto* reload=view->findChild<QPushButton*>("sidelobeReloadCatalogue");
            auto* manage=view->findChild<QPushButton*>("sidelobeManageCatalogues");
            auto* candidates=view->findChild<QTableWidget*>("sidelobeCandidates");
            QVERIFY(reload && manage && candidates);
            QTRY_VERIFY(candidates->isEnabled());
            QTimer::singleShot(0,view,[&]{
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                const auto close=qScopeGuard([&]{dialog->reject();});
                verifyDownloadHelp(dialog,QColor("#8CC9FF"));
            });
            manage->click();
            view->importFiles({methanol},"2026-12-13","met-release");
            QTRY_VERIFY(candidates->rowCount()==1 && candidates->isEnabled());
            const auto config=settings.value(settingsKey).toMap();
            QCOMPARE(config["files"].toStringList(),QStringList{methanol});
            QCOMPARE(config["snapshot"].toString(),snapshot);
            QCOMPARE(config["sha256"].toString().size(),64);
            const auto accepted=contents(snapshot);
            QVERIFY(QFile::rename(methanol,methanol+".moved"));
            reload->click();
            QTRY_VERIFY(reload->isEnabled() && candidates->isEnabled());
            QCOMPARE(contents(snapshot),accepted);
            QCOMPARE(candidates->rowCount(),1);
        }

        const auto restart=[&](const QString& nextCatalogue){
            QProcess child;
            auto environment=QProcessEnvironment::systemEnvironment();
            environment.insert("XDG_CONFIG_HOME",settings_->path());
            environment.insert("RT4SVPP_E7_RESTART_SETTINGS",settings_->path());
            environment.insert("RT4SVPP_E7_RESTART_FITS",fits);
            environment.insert("RT4SVPP_E7_NEXT_CATALOGUE",nextCatalogue);
            child.setProcessEnvironment(environment);
            child.start(QCoreApplication::applicationFilePath(),{"sidelobeCataloguePersistence"});
            QVERIFY(child.waitForStarted());
            QVERIFY(child.waitForFinished(20000));
            const auto output=child.readAllStandardOutput()+child.readAllStandardError();
            QVERIFY2(child.exitStatus()==QProcess::NormalExit && child.exitCode()==0,output.constData());
        };
        restart(water);
        QVERIFY(QFile::rename(water,water+".moved"));
        restart({});

        settings.sync();
        body window(nullptr,options);
        activate(window);
        auto* view=window.findChild<SidelobeAnalysisWidget*>();
        auto* manage=view->findChild<QPushButton*>("sidelobeManageCatalogues");
        auto* candidates=view->findChild<QTableWidget*>("sidelobeCandidates");
        auto* status=view->findChild<QLabel*>("sidelobeCatalogueMessage");
        QVERIFY(manage && candidates && status);
        QTRY_VERIFY(candidates->rowCount()==1 && candidates->isEnabled());
        const auto original=contents(snapshot);
        const auto duplicate=root.filePath("renamed.csv");
        const auto invalid=root.filePath("invalid.csv");
        const auto replacement=root.filePath("replacement.csv");
        const auto bibliography=root.filePath("bibliography.csv");
        QVERIFY(put(duplicate,waterBytes));
        QVERIFY(put(invalid,"not,a,catalogue\n"));
        QVERIFY(put(replacement,header+"1,Replacement,ch3oh-6668,344.076,62.0303,J2000,Jy\n"));
        QVERIFY(put(bibliography,"ref,bibcode,title\nR,TestBibcode,Test bibliography\n"));
        view->importFiles({duplicate});
        QTRY_VERIFY(status->text().contains("Already imported"));
        QCOMPARE(contents(snapshot),original);
        view->importFiles({replacement,invalid});
        QTRY_VERIFY(status->isVisible() && status->text().contains("supported catalogue CSV schema"));
        QCOMPARE(contents(snapshot),original);

        window.set_dark_mode(false);
        QTimer::singleShot(0,view,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const auto close=qScopeGuard([&]{dialog->reject();});
            QCOMPARE(dialog->objectName(),QString("sidelobeCatalogueManager"));
            verifyDownloadHelp(dialog,QColor("#8E3D61"));
            auto* link=dialog->findChild<QLabel*>("sidelobeCatalogueDownload");
            QVERIFY(link);
            {
                CatalogueUrlReceiver receiver;
                QSignalSpy opened(&receiver,&CatalogueUrlReceiver::opened);
                QDesktopServices::setUrlHandler("https",&receiver,"opened");
                const auto reset=qScopeGuard([]{QDesktopServices::unsetUrlHandler("https");});
                QTest::mouseClick(link,Qt::LeftButton);
                QCOMPARE(opened.size(),1);
                QCOMPARE(opened.front().front().toUrl(),downloadUrl);
            }
            if(QGuiApplication::platformName()=="offscreen"){
                QTimer::singleShot(0,dialog,[&]{
                    auto* fallback=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                    QVERIFY(fallback);
                    auto closeFallback=qScopeGuard([&]{fallback->reject();});
                    QCOMPARE(fallback->objectName(),QString("sidelobeCatalogueDownloadFallback"));
                    QVERIFY(fallback->text().contains(downloadUrl.toString()));
                    for(auto* button:fallback->buttons()){
                        if(fallback->buttonRole(button)==QMessageBox::AcceptRole){
                            closeFallback.dismiss();
                            button->click();
                            return;
                        }
                    }
                    QFAIL("Copy URL button is missing");
                });
                QTest::mouseClick(link,Qt::LeftButton);
                QCOMPARE(QApplication::clipboard()->text(),downloadUrl.toString());
            }
            auto* files=dialog->findChild<QTableWidget*>("sidelobeCatalogueFiles");
            auto* details=dialog->findChild<QPlainTextEdit*>("sidelobeCatalogueDetails");
            auto* add=dialog->findChild<QPushButton*>("sidelobeCatalogueAdd");
            auto* remove=dialog->findChild<QPushButton*>("sidelobeCatalogueRemove");
            auto* replace=dialog->findChild<QPushButton*>("sidelobeCatalogueReplace");
            auto* importStatus=dialog->findChild<QLabel*>("sidelobeCatalogueImportStatus");
            QVERIFY(files && details && add && remove && replace && importStatus);
            QCOMPARE(files->rowCount(),2);
            QCOMPARE(files->item(0,0)->text(),QString("methanol.csv"));
            QCOMPARE(files->item(0,1)->text(),QString("Supplementary observations"));
            QCOMPARE(files->item(1,2)->text(),QString("h2o-22235"));
            QCOMPARE(files->item(1,3)->data(Qt::DisplayRole).toInt(),1);
            QCOMPARE(files->item(1,4)->text(),QString("2026-12-14"));
            QVERIFY(importStatus->text().contains("supported catalogue CSV schema"));
            files->setCurrentCell(1,0);
            QVERIFY(details->toPlainText().contains(water) && details->toPlainText().contains("water-release"));
            const auto choose=[&](QPushButton* action,const QStringList& paths,const QString& version){
                QTimer::singleShot(0,dialog,[&]{
                    auto* picker=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                    QVERIFY(picker);
                    if(paths.size()==1){
                        QCOMPARE(picker->fileMode(),QFileDialog::ExistingFile);
                        picker->selectFile(paths.front());
                    }else{
                        QCOMPARE(picker->fileMode(),QFileDialog::ExistingFiles);
                        auto* name=picker->findChild<QLineEdit*>("fileNameEdit");
                        QVERIFY(name);
                        name->setText(QString("\"%1\"").arg(paths.join("\" \"")));
                    }
                    QTimer::singleShot(0,dialog,[&]{
                        auto* provenance=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                        QVERIFY(provenance);
                        const auto edits=provenance->findChildren<QLineEdit*>();
                        QCOMPARE(edits.size(),2);
                        edits[0]->setText("2026-12-15");
                        edits[1]->setText(version);
                        provenance->accept();
                    });
                    QVERIFY(QMetaObject::invokeMethod(picker,"accept"));
                });
                action->click();
            };
            choose(add,{bibliography,duplicate},"bibliography-release");
            QTRY_COMPARE(files->rowCount(),3);
            QCOMPARE(files->item(2,1)->text(),QString("Bibliography"));
            QVERIFY(importStatus->text().contains("Already imported: renamed.csv"));
            files->setCurrentCell(0,0);
            choose(replace,{replacement},"replacement-release");
            QTRY_COMPARE(files->item(0,0)->text(),QString("replacement.csv"));
            QTRY_VERIFY(candidates->isEnabled() && candidates->item(0,0)->text()=="Replacement");
            QCOMPARE(files->item(1,0)->text(),QString("water.csv"));
            files->setCurrentCell(1,0);
            remove->click();
            QTRY_COMPARE(files->rowCount(),2);
            QVERIFY(importStatus->text().contains("Catalogue updated"));
        });
        manage->click();

        const auto persisted=sidelobe::Catalogue::open(snapshot);
        QCOMPARE(persisted->sources().size(),std::size_t(2));
        QCOMPARE(persisted->sources().front().version,QString("replacement-release"));
        QCOMPARE(persisted->sources().front().originalPath,replacement);
        QVERIFY(persisted->nearby("h2o-22235",{344.075,62.0303,sidelobe::Frame::CatalogueJ2000},.01).empty());
        const auto accepted=contents(snapshot);
        QVERIFY(QFile::rename(snapshot,snapshot+".moved"));
        auto* reload=view->findChild<QPushButton*>("sidelobeReloadCatalogue");
        QTRY_VERIFY(reload->isEnabled());
        reload->click();
        QTRY_VERIFY(!status->isVisible() && status->text().contains("Restored"));
        QCOMPARE(contents(snapshot),accepted);
    }

    void renderingLatencyPairing()
    {
        using namespace rt4plot;
        ResourceManager manager;manager.setDetailedProfiling(true);
        Scene a,b;a.map=b.map=false;a.axes=b.axes=false;
        RenderHost first(a,manager,BackendChoice::Software),second(b,manager,BackendChoice::Software);
        first.resize(320,320);second.resize(320,320);first.show();second.show();
        QTRY_VERIFY(first.lastFrame().complete&&second.lastFrame().complete);
        QTest::qWait(30);manager.resetStatistics();

        // Idle, then two coalesced requests without allowing a paint between.
        QTest::qWait(150);QVERIFY(manager.diagnostics().workspaceLatencyMs.empty());
        first.requestFrame();QTest::qSleep(80);
        QElapsedTimer latest;latest.start();first.requestFrame();second.requestFrame();
        QTRY_COMPARE(manager.diagnostics().workspaceTimings.size(),std::size_t(1));
        auto t=manager.diagnostics().workspaceTimings.front();auto p=first.diagnostics();
        QVERIFY(t.readyMs>=80);QCOMPARE(t.requests,std::uint64_t(3));QCOMPARE(t.coalesced,std::uint64_t(1));
        QVERIFY(p.readyLatencyMs>=80);QVERIFY(p.latestReadyLatencyMs>=0&&p.latestReadyLatencyMs<=latest.elapsed()+20);
        QVERIFY(p.readyLatencyMs-p.latestReadyLatencyMs>=70);
        QVERIFY(p.schedulingMs>=70&&p.renderWorkMs>=0);
        QVERIFY(t.readyMs<=latest.elapsed()+110);
        const auto count=manager.diagnostics().workspaceTimings.size();
        QTest::qWait(150);QCOMPARE(manager.diagnostics().workspaceTimings.size(),count);
        // A spontaneous capture/expose is not paired with an ancient request.
        first.capture();QCOMPARE(manager.diagnostics().workspaceTimings.size(),count);

        // A pending hidden participant is cancelled, not carried across idle.
        manager.resetStatistics();second.requestFrame();first.requestFrame();second.hide();
        QTRY_VERIFY(!first.hasPendingFrame());
        auto cancelled=manager.diagnostics();
        QCOMPARE(cancelled.cancelledRequests,std::uint64_t(1));QCOMPARE(cancelled.cancelledBatches,std::uint64_t(1));
        QVERIFY(cancelled.workspaceLatencyMs.empty());QCOMPARE(cancelled.workspaceTimings.size(),std::size_t(1));QVERIFY(cancelled.workspaceTimings.front().cancelled);QVERIFY(cancelled.workspaceTimings.front().cancellationReason.contains("hidden"));
        second.requestFrame();QTest::qSleep(160);
        QElapsedTimer reveal;reveal.start();second.show();
        QTRY_VERIFY(!second.hasPendingFrame());QTRY_VERIFY(!manager.diagnostics().workspaceLatencyMs.empty());
        QVERIFY(second.diagnostics().readyLatencyMs>=0);
        QVERIFY(second.diagnostics().readyLatencyMs<=reveal.elapsed()+20);
        for(const auto& sample:manager.diagnostics().workspaceLatencyMs)QVERIFY(sample<=reveal.elapsed()+20);

        // Explicit backend recreation terminates an old ticket, even if the
        // requested mode is reapplied or a fallback canvas replaces it.
        QTest::qWait(30);manager.resetStatistics();first.requestFrame();QTest::qSleep(120);
        reveal.restart();first.recreate(BackendChoice::Software);
        QTRY_VERIFY(!first.hasPendingFrame());
        QVERIFY(manager.diagnostics().cancelledRequests>=1);
        QVERIFY(first.diagnostics().readyLatencyMs>=0&&first.diagnostics().readyLatencyMs<=reveal.elapsed()+20);
    }

    void nativeDataPrimitives()
    {
        using namespace rt4plot;
        ResourceManager manager;manager.setDetailedProfiling(true);
        Scene scene;scene.map=false;scene.axes=false;scene.background=Qt::black;
        scene.camera={{Range{60000,60000.00000001},false},{Range{0,10},false}};
        const double span=scene.camera.x.range.span();
        auto x=[&](double f){return 60000+span*f;};
        std::vector<QPointF> points{{x(.1),8},{x(.3),8},{x(.4),NAN},{x(.6),8},{x(.9),8}};
        std::size_t accessed=0;
        Polyline line;line.revision=nextIdentity();line.count=points.size();line.point=[&](std::size_t i){++accessed;return points[i];};line.color=Qt::red;line.width=2;line.sorted=true;line.persistent=true;
        scene.polylines.push_back(line);
        Polyline dots;dots.revision=nextIdentity();dots.count=1;dots.connected=false;dots.point=[&](std::size_t){return QPointF(x(.5),4);};
        dots.color=Qt::green;dots.markerRadius=4;dots.uncertainty=[](std::size_t){return QPointF(1,2);};dots.errorColor=Qt::yellow;dots.whisker=14;dots.persistent=true;dots.uncertaintyRevision=nextIdentity();scene.polylines.push_back(dots);
        scene.rectangles.push_back({QRectF(QPointF(x(.1),1),QPointF(x(.25),2)),Qt::blue,true});
        scene.markers.push_back({{x(.7),5},Qt::cyan,4});
        const auto native=QApplication::platformName()!="offscreen"&&QApplication::platformName()!="minimal";
        {
            RenderHost host(scene,manager,native?BackendChoice::OpenGL:BackendChoice::Software);host.resize(500,300);host.show();host.requestFrame();
            QTRY_VERIFY(host.lastFrame().complete&&host.lastFrame().usable);
            QCOMPARE(host.lastFrame().gpu,native);
            auto hasColor=[&](QImage image,QPointF p,QColor ink){
                auto pixel=host.viewport().pixel(scene.camera,p)*host.viewport().dpr;
                for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx){
                    const auto q=pixel.toPoint()+QPoint(dx,dy);if(image.rect().contains(q)&&image.pixelColor(q)==ink)return true;
                }return false;
            };
            auto verify=[&](QImage im){
                QVERIFY(hasColor(im,{x(.2),8},Qt::red));QVERIFY(!hasColor(im,{x(.5),8},Qt::red));
                QVERIFY(hasColor(im,{x(.5),4},Qt::green));QVERIFY(hasColor(im,{x(.5),5},Qt::yellow));
                QVERIFY(hasColor(im,{x(.5),6},Qt::yellow));QVERIFY(hasColor(im,{x(.15),1.5},Qt::blue));
            };
            verify(host.capture());
            QVERIFY(hasColor(host.capture(),{x(.7),5},Qt::cyan));
            scene.markers[0].center.setX(x(.8));host.requestFrame();
            auto movedMarker=host.capture();QVERIFY(hasColor(movedMarker,{x(.8),5},Qt::cyan));QVERIFY(!hasColor(movedMarker,{x(.7),5},Qt::cyan));
            if(native){
                const auto previous=accessed;
                for(int i=0;i<6&&host.diagnostics().gpuTiming.ms<0;++i){host.requestFrame();QTest::qWait(30);}
                QVERIFY(host.diagnostics().gpuTiming.ms>=0);QCOMPARE(accessed,previous);
                QVERIFY(manager.counters().geometryBytes>0);
                // A provider mutation with a new revision invalidates cached
                // projected geometry; non-persistent providers are reread.
                points[0].setY(7);points[1].setY(7);scene.polylines[0].revision=nextIdentity();
                host.requestFrame();auto im=host.capture();QVERIFY(hasColor(im,{x(.2),7},Qt::red));QVERIFY(accessed>previous);
                scene.polylines[0].persistent=false;points[0].setY(6.5);points[1].setY(6.5);
                host.requestFrame();im=host.capture();QVERIFY(hasColor(im,{x(.2),6.5},Qt::red));
                points[0].setY(8);points[1].setY(8);host.recreate(BackendChoice::Software);
                QTRY_VERIFY(host.lastFrame().complete);verify(host.capture());QCOMPARE(manager.counters().groups,std::size_t(0));
            }
        }
        QCOMPARE(manager.counters().surfaceBytes,std::size_t(0));
        QCOMPARE(manager.counters().geometryBytes,std::size_t(0));
    }

    void renderingBackendDiagnostics()
    {
        using namespace rt4plot;
        QTemporaryDir root;QVERIFY(root.isValid());
        copyFixture(earlyFixture,root.filePath("early.fits"));
        copyFixture(nextFixture,root.filePath("next.fits"));
        QSettings("NCU","RT4SV++").setValue("Rendering/backend","cpu");
        {
            body window;window.resize(1360,850);window.show();
            auto* selector=window.findChild<QComboBox*>("renderingBackendSelector");QVERIFY(selector);
            auto* status=window.findChild<QToolButton*>("renderingStatus");QVERIFY(status);
            QCOMPARE(selector->currentIndex(),2);
            emit window.findChild<WelcomeWidget*>()->sessionRequested(definition(root.path(),InputType::Files,{"early.fits","next.fits"}));
            auto* view=window.dynspecWidget;auto* host=view->renderHost();auto& manager=view->heatMapPlot->resources();
            QTRY_VERIFY(host->lastFrame().complete&&host->lastFrame().usable);
            view->setMapPressed(1,1000);view->choosePolLHC();
            const auto generation=view->nativeView().generation();
            const auto sample=view->nativeView().sample(1,1000,view->selectedPolarization(),view->normalizationB),velocity=view->requestedVelocity();
            auto* plot=view->heatMapPlot;
            const auto frameBefore=host->lastFrame().frame;
            const auto axis=plot->yAxis->range();
            plot->yAxis->setRange(axis.lower+axis.span()*.1,axis.upper-axis.span()*.1);plot->replot();
            QTRY_VERIFY(host->lastFrame().frame!=frameBefore&&host->lastFrame().complete);
            QTRY_COMPARE(host->lastFrame().colorRange,view->colorMapping().range());
            view->colorMapping().setRange({.5,4.5});
            const auto x=plot->xAxis->range(),y=plot->yAxis->range(),color=view->colorMapping().range();
            const auto selection=plot->scene().interaction.selection;QVERIFY(selection);
            auto checkState=[&]{
                QCOMPARE(view->nativeView().generation(),generation);QCOMPARE(view->nativeView().sample(1,1000,view->selectedPolarization(),view->normalizationB),sample);
                QCOMPARE(view->requestedVelocity(),velocity);QCOMPARE(view->selectedPolarization(),Lhc);
                QVERIFY(plot->scene().interaction.selection);QCOMPARE(plot->scene().interaction.selection->epoch,selection->epoch);QCOMPARE(plot->scene().interaction.selection->channel,selection->channel);
                QCOMPARE(plot->xAxis->range(),x);QCOMPARE(plot->yAxis->range(),y);QCOMPARE(view->colorMapping().range(),color);
            };
            QVERIFY(!manager.detailedProfiling());
            selector->setCurrentIndex(1);QTRY_VERIFY(host->lastFrame().complete&&host->lastFrame().usable);
            QCOMPARE(host->diagnostics().requested,BackendChoice::OpenGL);
            const bool native=QApplication::platformName()!="offscreen"&&QApplication::platformName()!="minimal";
            if(native){
                QTRY_COMPARE_WITH_TIMEOUT(host->diagnostics().actual,ActualBackend::GPU,10000);
                QVERIFY(!manager.diagnostics().lastGpu.vendor.isEmpty());
                QVERIFY(manager.counters().cacheBytes>0);
                manager.setDetailedProfiling(true);
                for(int i=0;i<8&&host->diagnostics().gpuTiming.ms<0;++i){host->requestFrame();QTest::qWait(40);}
                QVERIFY(host->diagnostics().gpuTiming.ms>=0);
                const auto retained=manager.counters().cacheBytes;
                manager.resetStatistics();QCOMPARE(manager.counters().cacheBytes,retained);
                QVERIFY(host->diagnostics().gpuTiming.ms<0);
                manager.setDetailedProfiling(false);
                manager.resetStatistics();
                host->forceAllocationFailure=true;host->requestFrame();
                QTRY_COMPARE(host->diagnostics().actual,ActualBackend::TemporarySoftware);
                QVERIFY(host->diagnostics().reason.contains("Forced GPU allocation failure"));
                QTRY_COMPARE(status->text(),QString("Actual: Mixed"));
                QVERIFY(status->toolTip().contains("Temporary CPU fallback"));
                host->forceAllocationFailure=false;host->requestFrame();
                QTRY_COMPARE(host->diagnostics().actual,ActualBackend::GPU);
            }else{
                QCOMPARE(host->diagnostics().actual,ActualBackend::CPUFallback);
                QVERIFY(host->diagnostics().reason.contains("QPA"));
                QTRY_COMPARE(status->text(),QString("Actual: CPU fallback"));
            }
            checkState();
            const QString permanentReason=native?"Shader compilation/link failed":"test persistent fallback";
            if(native){host->forceShaderFailure=true;host->recreate(BackendChoice::OpenGL);}
            else host->forceSoftware(permanentReason);
            QTRY_COMPARE(host->diagnostics().actual,ActualBackend::CPUFallback);
            host->forceShaderFailure=false;
            QCOMPARE(host->diagnostics().requested,BackendChoice::OpenGL);
            QCOMPARE(host->diagnostics().reason,permanentReason);
            QVERIFY(manager.diagnostics().fallbackReasons.count(permanentReason));
            if(native){
                manager.setBackendChoice(BackendChoice::OpenGL); // explicit retry without changing preference
                QTRY_COMPARE(host->diagnostics().actual,ActualBackend::GPU);
                checkState();
            }
            selector->setCurrentIndex(2);
            QTRY_COMPARE(host->diagnostics().actual,ActualBackend::CPU);
            QTRY_VERIFY(host->lastFrame().complete);
            QTRY_COMPARE(status->text(),QString("Actual: CPU"));
            checkState();
            QCOMPARE(manager.counters().cacheBytes,std::size_t(0));
            QCOMPARE(manager.counters().groups,std::size_t(0));
            QVERIFY(manager.diagnostics().workspaceLatencyMs.empty());
            status->click();
            auto* dialog=window.findChild<QDialog*>("renderingDiagnosticsDialog");QVERIFY(dialog&&dialog->isVisible());
            auto* profiling=dialog->findChild<QCheckBox*>("renderingProfiling");QVERIFY(profiling);profiling->setChecked(true);
            host->requestFrame();QTRY_VERIFY(!manager.diagnostics().workspaceLatencyMs.empty());
            const auto measured=manager.diagnostics();QVERIFY(measured.p50>=0&&measured.p95>=measured.p50&&measured.p99>=measured.p95);
            auto* reset=dialog->findChild<QPushButton*>("resetRenderingStatistics");QVERIFY(reset);
            const auto owned=manager.counters().surfaceBytes;reset->click();
            QCOMPARE(manager.counters().surfaceBytes,owned);QCOMPARE(manager.diagnostics().redrawRequests,std::uint64_t(0));
            QVERIFY(manager.diagnostics().workspaceLatencyMs.empty());
            auto* exp=dialog->findChild<QPushButton*>("exportRenderingDiagnostics");QVERIFY(exp);
            const QString jsonPath=root.filePath("diagnostics.json");
            const bool nativeDialogsDisabled=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
            const auto restoreDialogs=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,nativeDialogsDisabled);});
            bool dialogSeen=false;
            QTimer::singleShot(0,&window,[&]{if(auto* f=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())){dialogSeen=true;f->setDirectory(root.path());f->selectFile("diagnostics.json");QMetaObject::invokeMethod(f,"accept");}});exp->click();
            QVERIFY(dialogSeen);QVERIFY2(QFileInfo::exists(jsonPath),qPrintable(jsonPath));
            const auto json=QJsonDocument::fromJson(contents(jsonPath)).object();
            QCOMPARE(json.value("requested").toString(),QString("CPU (Software)"));
            QCOMPARE(json.value("actual_visible").toString(),QString("CPU"));
            QVERIFY(json.value("actual_vram_bytes").isNull()&&json.value("presented_fps").isNull());
            QVERIFY(json.value("plots").toArray().size()>=9);
            const auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
            if(!screenshots.isEmpty()){
                QDir().mkpath(screenshots);
                QVERIFY(put(QDir(screenshots).filePath("rendering-diagnostics.json"),contents(jsonPath)));
                auto* tabs=dialog->findChild<QTabWidget*>();QVERIFY(tabs);
                for(bool dark:{true,false}){window.set_dark_mode(dark);QTest::qWait(1100);tabs->setCurrentIndex(0);
                    QVERIFY(window.grab().save(QDir(screenshots).filePath(dark?"rendering-status-dark.png":"rendering-status-light.png")));
                    QVERIFY(dialog->grab().save(QDir(screenshots).filePath(dark?"rendering-diagnostics-dark.png":"rendering-diagnostics-light.png")));
                    tabs->setCurrentIndex(1);QCoreApplication::processEvents();
                    QVERIFY(dialog->grab().save(QDir(screenshots).filePath(dark?"rendering-plots-dark.png":"rendering-plots-light.png")));
                    tabs->setCurrentIndex(2);QCoreApplication::processEvents();
                    QVERIFY(dialog->grab().save(QDir(screenshots).filePath(dark?"rendering-history-dark.png":"rendering-history-light.png")));}
            }
            dialog->hide();
            // Preserve an overlaid native spectrum and its manually chosen camera.
            auto* single=window.ssWidget->SingleSpectrumWidget;
            window.ssWidget->addSpectrumToPlot(0,Lhc);window.ssWidget->addSpectrumToPlot(1,StokesI);
            window.display_single_spectrum();QTRY_VERIFY(single->host()->lastFrame().complete);
            const auto trace=single->graph(0);const auto point=trace->data()->at(1000);
            const auto sx=single->xAxis->range();single->xAxis->setRange(sx.lower+sx.span()*.1,sx.upper);
            const auto manual=single->xAxis->range();single->replot();
            selector->setCurrentIndex(1);QTRY_VERIFY(single->host()->lastFrame().complete);
            selector->setCurrentIndex(2);QTRY_VERIFY(single->host()->lastFrame().complete);
            QCOMPARE(single->graphCount(),2);QCOMPARE(single->graph(0),trace);
            QCOMPARE(trace->data()->at(1000).key,point.key);QCOMPARE(trace->data()->at(1000).value,point.value);
            QCOMPARE(single->xAxis->range(),manual);
            window.display_dynamic_spectrum();checkState();
            // Existing hidden plots and future analysis tabs share the requested mode.
            window.lightCurveWidget->addCurve(view->selectedLightCurve(),Lhc);
            auto* tab=window.lightCurveWidget->openAnalysis();QVERIFY(tab);
            QCOMPARE(tab->periodogram->host()->diagnostics().requested,BackendChoice::Software);
            const auto snapshot=tab->source();const auto registered=manager.diagnostics().plots.size();
            selector->setCurrentIndex(0);
            for(const auto& p:manager.diagnostics().plots)QCOMPARE(p.requested,BackendChoice::Auto);
            selector->setCurrentIndex(2);checkState();
            QCOMPARE(tab->source().get(),snapshot.get());
            emit window.lightCurveWidget->tabs->tabCloseRequested(1);
            QCOMPARE(manager.diagnostics().plots.size()+3,registered);
            QCOMPARE(QSettings("NCU","RT4SV++").value("Rendering/backend").toString(),QString("cpu"));
        }
        body restored;QCOMPARE(restored.findChild<QComboBox*>("renderingBackendSelector")->currentIndex(),2);
        QVERIFY(restored.dynspecWidget->heatMapPlot->resources().detailedProfiling());
    }

    void nativeDynamicSpectrum()
    {
        const auto previous=qgetenv("RT4SVPP_MAP_BACKEND");
        qputenv("RT4SVPP_MAP_BACKEND",qgetenv("RT4SVPP_G2_NATIVE_BACKEND").isEmpty()?QByteArray("software"):qgetenv("RT4SVPP_G2_NATIVE_BACKEND"));
        const auto restore=qScopeGuard([&]{if(previous.isNull())qunsetenv("RT4SVPP_MAP_BACKEND");else qputenv("RT4SVPP_MAP_BACKEND",previous);});
        auto data=gpu_test::synthetic(18,2048,true,726141);
        heat_map_widget view(&data);
        view.resize(1440,900);
        view.firstPlotOnDynamicSpectrum();
        view.show();
        auto* host=view.renderHost();
        QVERIFY(host);
        QTRY_VERIFY(host->lastFrame().complete);
        QVERIFY(host->lastFrame().usable);
        if(qgetenv("RT4SVPP_G2_NATIVE_BACKEND").isEmpty()) QVERIFY(!host->lastFrame().gpu);
        QVERIFY(view.heatMapPlot->isVisible());
        QVERIFY(view.nativeColorScale()->isVisible());
        QVERIFY(view.spectrumPlot->isVisible());
        QVERIFY(view.lcsPlot->isVisible());
        const auto generation=view.nativeView().generation();
        const auto range=view.nativeView().timeRange();
        QVERIFY(view.nativeView().representatives().size()<data.size());
        // Independent frozen exact-statistics scan is the oracle.
        for(auto pol:{StokesI,StokesV,Lhc,Rhc}) {
            switch(pol) {
            case StokesI:view.choosePolI();break;
            case StokesV:view.choosePolV();break;
            case Lhc:view.choosePolLHC();break;
            case Rhc:view.choosePolRHC();break;
            }
            for(bool log:{false,true}) {
                view.setLogScale->setChecked(log);
                view.setLogScale_slot();
                for(auto preset:{rt4plot::Palette::Jet,rt4plot::Palette::Grayscale,rt4plot::Palette::Thermal,
                                 rt4plot::Palette::Polar,rt4plot::Palette::Hot,rt4plot::Palette::Cold}) {
                    const auto frame=host->lastFrame().frame;
                    view.setColorGradient(preset);
                    QTRY_VERIFY(host->lastFrame().frame!=frame && host->lastFrame().complete);
                    const auto ref=MapProbe{view}.visibleColorRange(view.heatMapPlot->xAxis->range(),view.heatMapPlot->yAxis->range(),log);
                    QCOMPARE(host->lastFrame().colorRange.lower,ref.lower);
                    QCOMPARE(host->lastFrame().colorRange.upper,ref.upper);
                    if(view.devicePixelRatioF()==1.0) {
                        const auto viewport=host->viewport();
                        const auto tx=view.heatMapPlot->xAxis->range(),vy=view.heatMapPlot->yAxis->range();
                        const rt4plot::Camera camera{{{tx.lower,tx.upper}},{{vy.lower,vy.upper}}};
                        auto image=host->capture();
                        // Interior points, away from the initial selection
                        // crosshair at the first epoch/channel.
                        int checked=0;
                        const auto selection=viewport.pixel(camera,{data.observation(0).mjd,data.observation(0).velocityKmPerSecond[0]});
                        for(int yy=17;yy<viewport.physicalPlot.height()-17;yy+=53)
                            for(int xx=viewport.physicalPlot.width()/4;xx<viewport.physicalPlot.width()-17;xx+=73) {
                                if(std::abs(viewport.physicalPlot.y()+yy-selection.y())<2)continue;
                                auto q=viewport.physicalCenter(camera,xx,yy);
                                int e=MapProbe{view}.epochAt(q.x());
                                if(e<=0)continue;
                                int ch=MapProbe{view}.channelAt(e,q.y());
                                if(ch<0)continue;
                                double amplitude=MapProbe{view}.sample(e,ch);
                                if(!std::isfinite(amplitude))continue;
                                const auto expected=MapProbe{view}.gradient().color(amplitude,ref,log);
                                const auto actual=image.pixel(viewport.physicalPlot.x()+xx,viewport.physicalPlot.y()+yy);
                                if(!host->lastFrame().gpu) QCOMPARE(actual,expected);
                                else {
                                    // Existing G.1 GPU contract permits at
                                    // most an adjacent palette bin for float
                                    // encoding. Native cell assignment stays
                                    // exact and uses the CPU double transform.
                                    auto lut=rt4plot::paletteTable(static_cast<rt4plot::Palette>(
                                      preset==rt4plot::Palette::Jet?0:preset==rt4plot::Palette::Grayscale?1:
                                      preset==rt4plot::Palette::Thermal?2:preset==rt4plot::Palette::Polar?3:
                                      preset==rt4plot::Palette::Hot?4:5));
                                    const int idx=rt4plot::colorIndex(amplitude,{ref.lower,ref.upper},log);
                                    QVERIFY(actual==lut[idx]||actual==lut[std::max(0,idx-1)]||actual==lut[std::min(349,idx+1)]);
                                }
                                ++checked;
                            }
                        QVERIFY(checked>0);
                    }

                }
            }
        }
        view.choosePolI();
        // Click the actual new canvas using the exact compatibility transform.
        const auto& target=data.observation(4);
        const auto xr=view.nativeView().timeRange(),yr=view.nativeView().velocityRange();
        const rt4plot::Camera camera{{xr},{yr}};
        const auto point=host->viewport().pixel(camera,{target.mjd,target.velocityKmPerSecond[target.channels.size()/2]});
        const auto hit=host->viewport().coordinate(camera,point.toPoint());
        const int expectedEpoch=view.nativeView().epochAt(hit.x());
        const int expectedChannel=view.nativeView().channelAt(expectedEpoch,hit.y());
        QTest::mouseClick(host->canvas(),Qt::LeftButton,Qt::NoModifier,point.toPoint());
        QCOMPARE(view.xIndex,static_cast<unsigned long>(expectedEpoch));
        QCOMPARE(view.yIndex,static_cast<unsigned long>(expectedChannel));
        const auto rect=host->viewport().logicalPlot().toRect();
        const auto center=rect.center();
        QWheelEvent wheel(center,host->canvas()->mapToGlobal(center),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(host->canvas(),&wheel);
        QVERIFY(view.heatMapPlot->xAxis->range().size()<xr.span());
        QCOMPARE(view.lcsPlot->xAxis->range(),view.heatMapPlot->xAxis->range());
        QCOMPARE(view.spectrumPlot->xAxis->range(),view.heatMapPlot->yAxis->range());
        view.resetHeatMap();
        QCOMPARE(view.heatMapPlot->xAxis->range(),rt4plot::Range(xr.lower,xr.upper));
        view.setMapPressed(2,200);
        const auto selected=view.requestedVelocity();
        QCOMPARE(view.xIndex,2UL);
        // Context actions use persistent selection, not the menu location.
        QSignalSpy spectrumRequest(&view,&heat_map_widget::addSpectrumRequested);
        QTimer::singleShot(0,&view,[] {
            if(auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                menu->setActiveAction(menu->actions().front());
                QTest::keyClick(menu,Qt::Key_Return);
            }
        });
        const QPoint menuPoint=host->viewport().logicalPlot().center().toPoint();
        QContextMenuEvent context(QContextMenuEvent::Mouse,menuPoint,host->canvas()->mapToGlobal(menuPoint));
        QApplication::sendEvent(host->canvas(),&context);
        QCOMPARE(spectrumRequest.size(),1);
        QCOMPARE(spectrumRequest.front().front().toInt(),2);
        view.nextEpoch();
        QCOMPARE(view.requestedVelocity(),selected);
        QCOMPARE(view.xIndex,3UL);
        view.resetHeatMap();
        QCOMPARE(view.nativeView().timeRange().lower,range.lower);
        QCOMPARE(view.nativeView().generation(),generation);
        const auto key=view.nativeView().sampleKey(2,StokesI,0);
        data.setNormalizationCoeffs(100,200);
        view.normalizationB=true;
        view.displayMetadataChanged();
        view.updateHeatMap();
        QVERIFY(view.nativeView().sampleKey(2,StokesI,0)==key);
        view.hide();
        const auto frame=host->lastFrame().frame;
        const auto payload=host->resourceCounters().sampleBytes;
        view.choosePolV();
        QCoreApplication::processEvents();
        QCOMPARE(host->lastFrame().frame,frame);
        QCOMPARE(host->resourceCounters().sampleBytes,payload);
        view.show();
        QTRY_VERIFY(host->lastFrame().frame!=frame && host->lastFrame().complete);
        view.darthMode(true);
        const auto screenshots=qEnvironmentVariable("RT4SVPP_G2_SCREENSHOTS");
        if(!screenshots.isEmpty()) {
            QCoreApplication::processEvents();
            QVERIFY(view.grab().save(screenshots+"/native-dark-"+QString::number(view.devicePixelRatioF())+".png"));
            view.darthMode(false);
            QCoreApplication::processEvents();
            QVERIFY(view.grab().save(screenshots+"/native-light-"+QString::number(view.devicePixelRatioF())+".png"));
        }
        view.clearDataset();
        QVERIFY(!view.nativeView().data());
        QVERIFY(view.nativeView().generation()!=generation);
        host->recreate(rt4plot::BackendChoice::Software);
        view.firstPlotOnDynamicSpectrum();
        QTRY_VERIFY(host->lastFrame().complete);
        QVERIFY(view.nativeView().size()==data.size());
    }

    void nativeColorScaleParity()
    {
        const auto previous=qgetenv("RT4SVPP_MAP_BACKEND");
        const auto restore=qScopeGuard([&]{if(previous.isNull())qunsetenv("RT4SVPP_MAP_BACKEND");else qputenv("RT4SVPP_MAP_BACKEND",previous);});
        // Identical real input files, native sample selection, camera,
        // polarization, normalization, theme, range and logical client size.
        std::vector<std::string> files;
        const QDir sample(fixtures_);
        const auto names=sample.entryList({"*.fits"},QDir::Files,QDir::Name);
        for(int i=0;i<std::min(128,int(names.size()));++i)files.push_back(sample.absoluteFilePath(names[i]).toStdString());
        QVERIFY(!files.empty());
        auto session=definition(sample.absolutePath(),InputType::Files,files);
        const auto nativeBackend=qgetenv("RT4SVPP_G2_NATIVE_BACKEND").isEmpty()?QByteArray("software"):qgetenv("RT4SVPP_G2_NATIVE_BACKEND");
        const auto shots=qEnvironmentVariable("RT4SVPP_G2F_SCREENSHOTS");
        std::array<rt4plot::Range,2> afterWheel,afterDrag,automatic;
        QSize referenceWindow,referenceMap,referenceBar;
        QRect referenceMapRect,referenceBarRect;
        for(int backend=0;backend<2;++backend){
            qputenv("RT4SVPP_MAP_BACKEND",backend?nativeBackend:QByteArray("software"));
            body window;
            window.resize(1024,600);window.show();
            auto* welcome=window.findChild<WelcomeWidget*>();
            emit welcome->sessionRequested(session);
            auto* view=window.dynspecWidget;
            auto* host=view->renderHost();
            auto* scale=view->nativeColorScale();
            QVERIFY(host);
            if(backend){
                QVERIFY(scale);
                QCOMPARE(view->heatMapPlot->parentWidget(),view->heatMapWidget_w);
                QCOMPARE(scale->parentWidget(),view->colorbarWidget_w);
                QVERIFY(view->heatMapWidget_w->isVisible()&&view->colorbarWidget_w->isVisible());
            }
            view->setMapPressed(view->dataTable->size()/2,1000);
            view->choosePolI();
            auto settle=[&]{
                QCoreApplication::sendPostedEvents();
                QCoreApplication::processEvents();
                if(host)host->capture();else view->heatMapPlot->replot();
                QCoreApplication::processEvents();
            };
            auto getRange=[&]{return view->colorMapping().range();};
            QWidget* bar=scale;
            auto barRect=[&]{return scale->barRect();};
            for(bool log:{false,true}){
                view->setLogScale->setChecked(log);view->setLogScale_slot();
                view->resetHeatMap();settle();
                if(host)QTRY_VERIFY(host->lastFrame().complete);
                const auto autoRange=getRange();
                if(!backend)automatic[log]=autoRange;
                else QCOMPARE(autoRange,automatic[log]);
                if(log){
                    // Capture matched reference and new full workspaces.
                    for(bool dark:{true,false}){
                        window.set_dark_mode(dark);settle();
                        if(!shots.isEmpty())QVERIFY(window.grab().save(shots+QString("/%1-%2-%3.png").arg(backend?"native":"software",dark?"dark":"light",QString::number(window.devicePixelRatioF()))));
                    }
                    if(!backend){
                        referenceWindow=window.size();referenceMap=view->heatMapPlot->size();referenceBar=bar->size();
                        referenceMapRect=view->heatMapPlot->axisRect()->rect();referenceBarRect=barRect();
                    }else{
                        QCOMPARE(window.size(),referenceWindow);
                        qInfo()<<"map dimensions software/native"<<referenceMap<<host->canvas()->size()<<referenceMapRect<<host->viewport().logicalPlot();
                        qInfo()<<"bar dimensions software/native"<<referenceBar<<bar->size()<<referenceBarRect<<barRect();
                        QCOMPARE(host->canvas()->size(),referenceMap);
                        QCOMPARE(bar->size(),referenceBar);
                        QCOMPARE(host->viewport().logicalPlot().toRect(),referenceMapRect);
                        QCOMPARE(barRect(),referenceBarRect);
                    }
                }
                const auto bytes=host?host->resourceCounters().sampleBytes:0;
                const auto p=barRect().center();
                QWheelEvent wheel(p,bar->mapToGlobal(p),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                QApplication::sendEvent(bar,&wheel);settle();
                const auto zoomed=getRange();
                QVERIFY(zoomed.size()<autoRange.size());
                if(!backend)afterWheel[log]=zoomed;
                else {
                    QVERIFY(std::abs(zoomed.lower-afterWheel[log].lower)<autoRange.size()*.005);
                    QVERIFY(std::abs(zoomed.upper-afterWheel[log].upper)<autoRange.size()*.005);
                    QCOMPARE(host->lastFrame().colorRange.lower,zoomed.lower);
                    QCOMPARE(host->lastFrame().colorRange.upper,zoomed.upper);
                }
                // Left drag with the same fractional distance and anchor.
                const auto start=barRect().center();
                const auto end=start+QPoint(barRect().width()/10,0);
                QTest::mousePress(bar,Qt::LeftButton,Qt::NoModifier,start);
                QMouseEvent move(QEvent::MouseMove,end,bar->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(bar,&move);
                QTest::mouseRelease(bar,Qt::LeftButton,Qt::NoModifier,end);
                settle();
                const auto dragged=getRange();
                QVERIFY(dragged.lower<zoomed.lower&&dragged.upper<zoomed.upper);
                if(!backend)afterDrag[log]=dragged;
                else {
                    QVERIFY(std::abs(dragged.lower-afterDrag[log].lower)<autoRange.size()*.005);
                    QVERIFY(std::abs(dragged.upper-afterDrag[log].upper)<autoRange.size()*.005);
                    QCOMPARE(host->resourceCounters().sampleBytes,bytes);
                    QCOMPARE(host->lastFrame().colorRange.lower,dragged.lower);
                    QCOMPARE(host->lastFrame().colorRange.upper,dragged.upper);
                    QVERIFY(!scale->setRange({2,1}));
                    if(log)QVERIFY(!scale->setRange({0,1}));
                }
                // Palette and selection preserve manual thresholds.
                view->setColorGradient(rt4plot::Palette::Thermal);view->nextEpoch();settle();
                QCOMPARE(getRange(),dragged);
                view->setColorGradient(rt4plot::Palette::Jet);
                view->setMapPressed(view->dataTable->size()/2,1000);
                view->resetHeatMap();settle();QCOMPARE(getRange(),autoRange);
                // Explicit thresholds can also be supplied through the shared
                // model; map navigation restores the exact automatic range.
                if(backend){
                    // A changed selected epoch may legitimately upload the
                    // native spectrum row if it was subpixel in the map.
                    // Isolate the resident threshold-only transaction.
                    settle();
                    const auto beforeThreshold=host->resourceCounters().sampleBytes;
                    QVERIFY(scale->setRange({dragged.lower,dragged.upper}));settle();
                    QCOMPARE(getRange(),dragged);
                    QCOMPARE(view->colorMapping().range(),dragged);
                    QCOMPARE(host->lastFrame().colorRange.lower,dragged.lower);
                    QCOMPARE(host->resourceCounters().sampleBytes,beforeThreshold);
                }else scale->setRange(dragged);
                QWidget* canvas=backend?host->canvas():static_cast<QWidget*>(view->heatMapPlot);
                const auto center=backend?host->viewport().logicalPlot().center().toPoint():view->heatMapPlot->axisRect()->rect().center();
                QWheelEvent mapWheel(center,canvas->mapToGlobal(center),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
                QApplication::sendEvent(canvas,&mapWheel);settle();
                auto exact=[&]{return MapProbe{*view}.visibleColorRange(view->heatMapPlot->xAxis->range(),view->heatMapPlot->yAxis->range(),log);};
                QCOMPARE(getRange(),exact());
                // Panning a zoomed map restores automatic thresholds too.
                if(backend)QVERIFY(scale->setRange({dragged.lower,dragged.upper}));
                else scale->setRange(dragged);
                const auto panStart=backend?host->viewport().logicalPlot().center().toPoint():view->heatMapPlot->axisRect()->rect().center();
                const auto panEnd=panStart+QPoint(12,6);
                QTest::mousePress(canvas,Qt::MiddleButton,Qt::NoModifier,panStart);
                QMouseEvent panMove(QEvent::MouseMove,panEnd,canvas->mapToGlobal(panEnd),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);
                QApplication::sendEvent(canvas,&panMove);
                QTest::mouseRelease(canvas,Qt::MiddleButton,Qt::NoModifier,panEnd);settle();
                QCOMPARE(getRange(),exact());
                // Explicit manual range is reset by the same data-display
                // mutations as the original view, not by style/selection.
                if(backend)QVERIFY(scale->setRange({dragged.lower,dragged.upper}));
                else scale->setRange(dragged);
                view->dataTable->setNormalizationCoeffs(100,200);
                view->normalizationB=true;view->displayMetadataChanged();view->updateHeatMap();settle();
                QCOMPARE(getRange(),exact());
                view->dataTable->clearNormalization();
                view->normalizationB=false;view->displayMetadataChanged();view->updateHeatMap();settle();
                QCOMPARE(getRange(),exact());
                view->choosePolV();settle();QCOMPARE(getRange(),exact());
                view->choosePolI();view->resetHeatMap();settle();QCOMPARE(getRange(),autoRange);
            }
            window.resize(1440,900);settle();
            if(host){
                const auto rect=host->viewport().logicalPlot().toRect();
                QCOMPARE(scale->barRect().left(),rect.left());
                QCOMPARE(scale->barRect().width(),rect.width());
                QCOMPARE(scale->barRect().height(),20);
            }
        }
    }

    void nativeChartProvidersAndExport()
    {
        rt4plot::ResourceManager manager;
        rt4plot::Chart chart(nullptr,&manager);
        chart.resize(640,420);chart.setBackground(QColor("#252525"));
        chart.xAxis->setRange(60000,60000.000004);chart.yAxis->setRange(-5,10);
        chart.xAxis->setNumberFormat("f");chart.xAxis->setNumberPrecision(7);
        std::vector<rt4plot::Point> raw{{60000,1},{60000.000001,7},{60000.000002,NAN},{60000.000003,-4},{60000.000004,2}};
        auto* series=chart.addGraph();series->setSource(raw.size(),[&](std::size_t i){return raw[i];});
        series->setPen(QPen(Qt::cyan,1,Qt::DashLine));series->setSelectable(true);
        series->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc,5));
        auto* errors=new rt4plot::ErrorSeries(&chart);errors->setDataPlottable(series);
        errors->setSource(raw.size(),[](std::size_t i){return rt4plot::ErrorPoint{.25*i,.5*i};});
        chart.setInteractions(rt4plot::Chart::Zoom|rt4plot::Chart::Select);
        chart.show();chart.replot();QTRY_VERIFY(chart.host()->lastFrame().complete);
        const auto originalX=chart.xAxis->range(),originalY=chart.yAxis->range();
        const auto originalRect=chart.axisRect()->rect();
        for(int i=0;i<int(raw.size());++i){
            QCOMPARE(series->data()->at(i).key,raw[i].key);
            if(std::isfinite(raw[i].value))QCOMPARE(series->data()->at(i).value,raw[i].value);
            else QVERIFY(std::isnan(series->data()->at(i).value));
        }
        const QPoint click(qRound(chart.xAxis->coordToPixel(raw[1].key)),qRound(chart.yAxis->coordToPixel(raw[1].value)));
        QTest::mouseClick(chart.host()->canvas(),Qt::LeftButton,Qt::NoModifier,click);
        QCOMPARE(series->selection().index,1);
        QTemporaryDir dir;QVERIFY(dir.isValid());
        const auto image=chart.renderImage({1200,700},1.5);
        QCOMPARE(image.size(),QSize(1800,1050));QCOMPARE(image.devicePixelRatio(),1.5);
        QVERIFY(image.dotsPerMeterX()>5000);
        const auto path=dir.filePath("trace.pdf");
        QVERIFY(chart.exportPdf(path,{1200,700}));
        QFile pdf(path);QVERIFY(pdf.open(QIODevice::ReadOnly));QVERIFY(pdf.read(5)=="%PDF-");
        QCOMPARE(chart.xAxis->range(),originalX);QCOMPARE(chart.yAxis->range(),originalY);
        QCOMPARE(chart.axisRect()->rect(),originalRect);
        QCOMPARE(series->data()->at(1).value,7.);
        raw[1].value=8.;QCOMPARE(series->data()->at(1).value,8.); // authoritative external source, no copy
        chart.replot();QVERIFY(!chart.renderImage({400,300}).isNull());
    }

    void integrationCacheLifecycle()
    {
        auto data=gpu_test::synthetic(128,128,false,98765,16);
        const auto check=[&](const auto& result){
            QCOMPARE(result->revision.dataset,data.dataRevision().dataset);
            for(std::size_t i=0;i<data.size();++i)for(std::size_t p=0;p<polarizationCount;++p){
                const auto& o=data.observation(i);
                QCOMPARE((*result->flux)[p][i],spectral_analysis::integrate(o.velocityKmPerSecond,o.flux[p],result->selection.first,result->selection.last));
                QCOMPARE((*result->errors)[p][i],spectral_analysis::integrationNoise(o.velocityKmPerSecond,o.rms[p],result->selection.first,result->selection.last));
            }
        };
        auto first=data.integrationResult(2,60);check(first);
        auto metrics=data.integrationMetrics();QCOMPARE(metrics.fluxComputations,std::uint64_t(1));
        auto hit=data.integrationResult(2,60);QCOMPARE(hit->flux.get(),first->flux.get());QCOMPARE(hit->errors.get(),first->errors.get());
        data.setNormalizationCoeffs(3,8);data.clearNormalization();
        QCOMPARE(data.integrationResult(2,60)->flux.get(),first->flux.get());
        QCOMPARE(data.integrationMetrics().completed,metrics.completed);
        data.setRmsWindows({2,5,99,105});
        auto noise=data.integrationResult(2,60);check(noise);
        QCOMPARE(noise->flux.get(),first->flux.get());QVERIFY(noise->errors!=first->errors);
        QCOMPARE(data.integrationMetrics().fluxComputations,metrics.fluxComputations);
        metrics=data.integrationMetrics();
        data.rotate(4,2,true);
        QVERIFY(!data.cachedIntegration(2,60));
        auto edited=data.integrationResult(2,60);check(edited);
        QCOMPARE(data.integrationMetrics().fluxEpochs-metrics.fluxEpochs,std::uint64_t(1));
        QCOMPARE(data.integrationMetrics().noiseEpochs-metrics.noiseEpochs,std::uint64_t(1));
        QCOMPARE((*edited->flux)[0][2],(*noise->flux)[0][2]);
        auto other=data.integrationResult(3,61);check(other);
        metrics=data.integrationMetrics();
        QCOMPARE(data.integrationResult(2,60)->flux.get(),edited->flux.get());
        QTemporaryDir out;QVERIFY(out.isValid());
        data.setExportFormat(spectral_container::ExportFormat::Csv,',');
        data.integrate4Pols(2,60,true,out.filePath("integrated.csv").toStdString());
        QVERIFY(QFileInfo::exists(out.filePath("integrated.csv")));
        QCOMPARE(data.integrationMetrics().completed,metrics.completed);
        data.requestIntegration(4,62);
        const auto oldRevision=data.dataRevision();
        data=gpu_test::synthetic(17,128,false,1234,1); // cancels/joins borrowed worker before moving storage
        QVERIFY(data.dataRevision().dataset!=oldRevision.dataset);
        QVERIFY(!data.cachedIntegration(4,62));
        auto replacement=data.integrationResult(4,62);check(replacement);
        QCOMPARE((*replacement->flux)[0].size(),std::size_t(17));
        data.requestIntegration(5,63);data.cancelIntegration();
        QVERIFY(!data.cachedIntegration(5,63));
        data.requestIntegration(5,63);QTRY_VERIFY(data.pollIntegration(5,63)!=nullptr);
        check(data.pollIntegration(5,63));
    }

    void lazyDiagnosticActivation()
    {
        body window;window.resize(1300,850);window.show();
        auto* view=window.dynspecWidget;auto* rms=window.rms_sec_w;
        *view->dataTable=gpu_test::synthetic(1800,128,false,12345,16);
        window.display_dynamic_spectrum();QCoreApplication::processEvents();
        QCOMPARE(view->dataTable->integrationMetrics().started,std::uint64_t(0));
        window.open_rms_section_slot();
        QTRY_VERIFY(!rms->integrationBusy()&&rms->displayedIntegration());
        QTRY_VERIFY(rms->intVsTime->host()->lastFrame().complete);
        const auto result=rms->displayedIntegration();const auto metrics=view->dataTable->integrationMetrics();
        auto* graph=rms->intVsTime->graph(0);const auto revision=graph->data()->revision();
        std::array<rt4plot::Chart*,3> charts{rms->RmsVsTime,rms->tsysVsTime,rms->intVsTime};
        std::array<rt4plot::Id,3> previous{};
        for(int i=0;i<3;++i)previous[i]=charts[i]->host()->lastFrame().frame;
        rms->selectObservationNumber(4);
        QVERIFY(view->selectedObservation() && view->selectedObservation()->epoch==3);
        rms->intVsTime->xAxis->scaleRange(.8);rms->intVsTime->replot();
        const auto camera=rms->intVsTime->xAxis->range();
        auto allReady=[&]{for(int i=0;i<3;++i){auto*h=charts[i]->host();if(h->lastFrame().frame==previous[i]||!h->lastFrame().complete||h->hasPendingFrame())return false;}return true;};
        QTRY_VERIFY(allReady());QTest::qWait(50);
        std::array<QRect,3> savedViewport{};
        for(int i=0;i<3;++i)savedViewport[i]=charts[i]->host()->viewport().physicalPlot;
        window.display_dynamic_spectrum();QTest::qWait(650);
        const auto before=view->heatMapPlot->resources().counters();
        for(int i=0;i<3;++i)previous[i]=charts[i]->host()->lastFrame().frame;
        window.open_rms_section_slot();
        QTRY_VERIFY(allReady());
        for(int i=0;i<3;++i)QCOMPARE(charts[i]->host()->viewport().physicalPlot,savedViewport[i]);
        QCOMPARE(rms->displayedIntegration()->flux.get(),result->flux.get());
        QCOMPARE(graph->data()->revision(),revision);QCOMPARE(graph->selection().index,3);
        QCOMPARE(rms->intVsTime->xAxis->range(),camera);
        QCOMPARE(view->dataTable->integrationMetrics().completed,metrics.completed);
        QCOMPARE(view->heatMapPlot->resources().counters().sampleBytes,before.sampleBytes);
        if(rms->intVsTime->host()->lastFrame().gpu)QCOMPARE(view->heatMapPlot->resources().counters().otherBytes,before.otherBytes);
        window.display_dynamic_spectrum();
        rms->integrationMode->setCurrentIndex(1);rms->integrationLower->setText("-20");rms->integrationUpper->setText("10");
        QTest::qWait(30);QCOMPARE(view->dataTable->integrationMetrics().completed,metrics.completed);
        window.open_rms_section_slot();window.display_dynamic_spectrum();
        QVERIFY(!rms->integrationBusy());
        rms->integrationUpper->setText("11");window.open_rms_section_slot();
        QTRY_VERIFY(!rms->integrationBusy()&&rms->displayedIntegration()&&rms->displayedIntegration()->selection.upper==11.);
        QCOMPARE(rms->displayedIntegration()->selection.lower,-20.);
        QCOMPARE(graph->data()->at(3).value,(*rms->displayedIntegration()->flux)[0][3]);
        const auto count=view->dataTable->integrationMetrics().completed;
        window.display_dynamic_spectrum();window.open_rms_section_slot();
        QCOMPARE(view->dataTable->integrationMetrics().completed,count);
        QVERIFY(view->heatMapPlot->resources().counters().peakOwnedBytes<=view->heatMapPlot->resources().budgets().overall);
    }

private:
    // Optional real-data extension of the synthetic collection management test.
    // Use only an independently verified, single-product directory. No writes.
    void profileMonitoring(const QString& path)
    {
        const QDir root(path);
        std::vector<std::string> paths;
        for (const auto& file : root.entryList({"*.fits"},QDir::Files))
            paths.push_back(root.absoluteFilePath(file).toStdString());
        QVERIFY(!paths.empty());
        auto rss=[] {
            QFile file("/proc/self/status");
            if (file.open(QFile::ReadOnly)) {
                for (const auto& line : file.readAll().split('\n'))
                    if (line.startsWith("VmRSS:")) return line.simplified().split(' ').at(1).toLongLong();
            }
            return qint64(0);
        };
        body window;
        window.resize(1152,720);
        window.show();
        auto& data=*window.dynspecWidget->dataTable;
        data.load(paths);
        window.display_dynamic_spectrum();
        auto* lc=window.lightCurveWidget;
        window.openIntegrateSection();
        auto* w=window.intWidget;
        auto* pol=w->findChild<QComboBox*>("profilePolarization");
        for (auto name : {"velocity_centroid","peak_velocity","fwhm"})
            w->findChild<QCheckBox*>(name)->setChecked(true);
        QCoreApplication::processEvents();
        const auto start=rss();
        const auto revision=data.dataRevision();
        for (const auto& bounds : {QStringList{"-4.25","-3.90"},QStringList{"-2.70","-2.25"},QStringList{"-8","3"}}) {
            window.integrationExportLower->setText(bounds[0]);
            window.integrationExportUpper->setText(bounds[1]);
            QElapsedTimer timer;
            timer.start();
            for (int p=0;p<4;++p) {
                pol->setCurrentIndex(p);
                w->findChild<QPushButton*>("collectProfiles")->click();
                QCOMPARE(lc->plot->graph(int(lc->curveCount())-1)->data()->size(),int(data.size()));
            }
            qInfo()<<"profile collection"<<bounds<<lc->curveCount()<<"curves"<<timer.elapsed()<<"ms, cumulative RSS change KiB"<<rss()-start;
            QCOMPARE(data.dataRevision(),revision);
            lc->curveList->item(0)->setCheckState(Qt::Unchecked);
            lc->resetZoom();
            lc->curveList->item(0)->setCheckState(Qt::Checked);
        }
        QCOMPARE(lc->curveCount(),std::size_t(48));
        QCOMPARE(data.integrationMetrics().started,std::uint64_t(3));
        window.closeIntegrateSection();
        window.openLightCurveA->trigger();
        auto* groups=lc->findChild<QComboBox*>("observableGroup");
        QCOMPARE(groups->count(),3);
        for (int i=0;i<groups->count();++i) {
            groups->setCurrentIndex(i);
            lc->resetZoom();
            QCoreApplication::processEvents();
        }
        lc->removeLast();
        QCOMPARE(lc->curveCount(),std::size_t(47));
        lc->clear();
        QCOMPARE(lc->curveCount(),std::size_t(0));
    }

private slots:
    void profileZeroInnovations()
    {
        using namespace spectral_analysis;
        using namespace profile_error;
        const std::atomic<bool> cancel{false};
        for (auto y : std::vector<std::vector<double>>{{0,5,0},{0,4.99,0},{0,8,7,9,7,6,0},
                 {0,20,0,20,0},{0,6,8},{0,NAN,9,0},{0,-1,2,-3,0},{0,0,0}}) {
            for (double step : {.02,-.04}) {
                auto values = y;
                values.insert(values.begin(),100);
                values.push_back(101);
                std::vector<double> v;
                for (std::size_t i=0; i<values.size(); ++i) v.push_back(-4+i*step);
                const int last = v.size()-1;
                SampleRow full(values);
                auto area=integrate(v,full,2,last);
                std::vector<bool> fixed(y.size());
                fixed.front()=true;
                for (bool signedV : {false,true}) {
                    auto f=measuredFeature(v,full,2,last,area,1.,signedV);
                    for (auto parameter : {Parameter::Centroid,Parameter::Width,Parameter::Peak}) {
                        ProfileProbe probe(f,true);
                        auto result=estimate({v.begin()+1,v.end()-1},y,fixed,1.,signedV,step<0,parameter,
                            {32,69,.9545},"zero",cancel,&probe);
                        probe.verify(result,parameter==Parameter::Width ? f.fwhm :
                            parameter==Parameter::Peak ? f.peakVelocity : f.centroid,32);
                    }
                }
            }
        }
    }

    void profileIntervalBinding()
    {
        using namespace light_curve;
        spectral_container data;
        data.setExportFormat(spectral_container::ExportFormat::Csv,';');
        light_curve_widget view(&data);
        view.resize(1050,650);
        view.show();
        auto profile=std::make_shared<Profile>();
        profile->selection=Selection::velocity(-8,3);
        auto batch=std::make_shared<profile_error::Batch>();
        batch->options={1000,69,.6827};
        auto append=[&](double mjd,double y,double low,double high) {
            auto& e=profile->epochs.emplace_back();
            e.mjd=mjd;
            e.observationNumber=profile->epochs.size()*3;
            e.observationPath="test"+std::to_string(e.observationNumber);
            e.diagnostics.fwhm=y;
            auto& r=batch->rows.emplace_back();
            r.status="truncated";
            r.lower=low;
            r.upper=high;
        };
        append(13,10,9,17);
        append(NAN,77,66,100);
        append(11,4,1,6);
        append(11,7,105,107);
        append(12,9,.2,.3);
        append(14,NAN,0,40);
        append(15,8,9,7);
        append(16,6,std::nextafter(6.,7.),9);
        append(17,8,0,NAN);
        view.addSnapshot({Kind::Fwhm,StokesI,data.dataRevision(),nullptr,profile});
        view.applyIntervals(0,batch);
        view.style();
        view.resetZoom();
        auto& curve=view.curves.front();
        QCOMPARE(curve.bounds.y.lower,1.);
        QCOMPARE(curve.bounds.y.upper,17.);
        auto* errors=curve.errors->data();
        QCOMPARE(errors->size(),std::size_t(8));
        const auto initial=errors->revision();
        const auto& snapshot=*curve.result;
        const auto& points=*curve.graph->data();
        for (int j : {0,3,6}) {
            auto i=curve.order->at(j);
            const auto& r=batch->rows.at(i);
            QCOMPARE(points.at(j)->value-errors->at(j).errorMinus,r.lower);
            QCOMPARE(points.at(j)->value+errors->at(j).errorPlus,r.upper);
        }
        for (int j : {1,2,4,5,7}) {
            QVERIFY(std::isnan(errors->at(j).errorMinus));
            QVERIFY(std::isnan(errors->at(j).errorPlus));
        }
        QTRY_VERIFY(view.plot->isVisible());
        view.plot->replot(rt4plot::Chart::Immediate);
        auto tip=[&](double x,double y){
            return view.measurementTip({qRound(view.plot->xAxis->coordToPixel(x)),qRound(view.plot->yAxis->coordToPixel(y))});
        };
        QVERIFY(tip(11,4).contains("Observation 9"));
        QVERIFY(tip(11,4).contains("[1, 6]"));
        QVERIFY(tip(11,7).contains("Observation 12"));
        QVERIFY(tip(11,7).contains("[105, 107]"));
        QVERIFY(tip(11,7).contains("outside"));
        QTemporaryDir tmp;
        QFile file(tmp.filePath("intervals.csv"));
        snapshot.write(data,file.fileName().toStdString());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto header=file.readLine().trimmed().split(';');
        for (std::size_t i=0;i<snapshot.size();++i) {
            const auto fields=file.readLine().trimmed().split(';');
            QCOMPARE(fields.size(),header.size());
            auto field=[&](const char* key){return fields.at(header.indexOf(key));};
            QCOMPARE(field("observation_number").toUInt(),(i+1)*3);
            QCOMPARE(field("measurement_outside_interval"),i==3||i==4?"true":"false");
            QCOMPARE(field("interval_status"),"truncated");
            if (i==3) {
                QCOMPARE(field("MJD").toDouble(),11.);
                QCOMPARE(field("value").toDouble(),7.);
                QCOMPARE(field("lower_km_s").toDouble(),105.);
                QCOMPARE(field("upper_km_s").toDouble(),107.);
            }
        }
        auto changed=std::make_shared<profile_error::Batch>(*batch);
        changed->rows[3].lower=5;
        changed->rows[3].upper=10;
        view.addSnapshot({Kind::Fwhm,Rhc,data.dataRevision(),nullptr,profile});
        view.applyIntervals(1,changed);
        QVERIFY(std::isnan(errors->at(1).errorPlus));
        QCOMPARE(view.curves.back().errors->data()->at(1).errorPlus,3.);
        view.applyIntervals(0,changed);
        QVERIFY(initial!=errors->revision());
        QCOMPARE(errors->at(1).errorMinus,2.);
        view.changeIntegralModel(IntegralModel::Independent);
        QVERIFY(!view.curves.front().result->intervals);
        QCOMPARE(errors->size(),std::size_t(0));

        // Optional archive replay. Keep the identity-bearing tables outside the checkout.
        const auto directory=qEnvironmentVariable("RT4069_PRIVATE");
        if (directory.isEmpty()) return;
        for (auto mass : {68,95}) {
            QFile input(QDir(directory).filePath(QString("desktop%1.tsv").arg(mass)));
            QVERIFY(input.open(QIODevice::ReadOnly));
            std::map<QByteArray,std::vector<QList<QByteArray>>> records;
            while (!input.atEnd()) {
                auto fields=input.readLine().trimmed().split('\t');
                QCOMPARE(fields.size(),8);
                records[fields[1]].push_back(fields);
            }
            for (auto pol : {StokesI,StokesV,Lhc,Rhc}) {
                const auto& group=records.at(polarizationName(pol));
                auto epochs=std::make_shared<Profile>();
                auto intervals=std::make_shared<profile_error::Batch>();
                intervals->options={1000,69,mass==68?.6827:.9545};
                for (auto& fields : group) {
                    auto& e=epochs->epochs.emplace_back();
                    e.observationNumber=epochs->epochs.size();
                    e.observationPath=fields[0].toStdString();
                    e.mjd=fields[2].toDouble();
                    e.diagnostics.fwhm=fields[3].toDouble();
                    auto& r=intervals->rows.emplace_back();
                    r.lower=fields[4].toDouble();
                    r.upper=fields[5].toDouble();
                    r.status=fields[6]=="truncated"?"truncated":"conditional";
                }
                view.addSnapshot({Kind::Fwhm,pol,data.dataRevision(),nullptr,epochs});
                view.applyIntervals(int(view.curveCount()-1),intervals);
                view.style();
                view.plot->replot(rt4plot::Chart::Immediate);
                const auto& trace=view.plot->scene().polylines.back();
                const auto& bound=view.curves.back();
                QCOMPARE(trace.count,group.size());
                QVERIFY(trace.uncertainty);
                for (std::size_t j=0;j<trace.count;++j) {
                    const auto i=bound.order ? bound.order->at(j) : j;
                    const auto& row=group[i];
                    const auto point=trace.point(j);
                    const auto error=trace.uncertainty(j);
                    const bool outside=row[7]=="True";
                    QVERIFY(point==QPointF(row[2].toDouble(),row[3].toDouble()));
                    QVERIFY(bound.result->sample(i).observationPath==row[0].toStdString());
                    QCOMPARE(bound.result->measurementOutsideInterval(i),outside);
                    if (outside) {
                        QVERIFY(std::isnan(error.x()) && std::isnan(error.y()));
                    } else {
                        QCOMPARE(point.y()-error.x(),row[4].toDouble());
                        QCOMPARE(point.y()+error.y(),row[5].toDouble());
                    }
                }
            }
        }
    }

    void profileIntervalPixels()
    {
        using namespace rt4plot;
        using namespace light_curve;
        // The optional private replay supplies original MJD, width and both quantiles.
        struct Sample { double mjd,y,lower,upper; };
        std::vector<Sample> samples{{11,4,1,6},{12,10,9,17},{13,7,13,16},{14,11,3,6}};
        auto path=qEnvironmentVariable("RT4SVPP_INTERVAL_ROWS");
        if (!path.isEmpty()) {
            std::ifstream input(path.toStdString());
            Sample row;
            while(input>>row.mjd>>row.y>>row.lower>>row.upper) samples.push_back(row);
            QVERIFY(input.eof() && samples.size()>4);
        }
        ResourceManager manager;
        Scene scene;
        scene.map=false;
        scene.axes=false;
        scene.background=Qt::black;
        const auto native=QApplication::platformName()!="offscreen"&&QApplication::platformName()!="minimal";
        RenderHost host(scene,manager,native?BackendChoice::OpenGL:BackendChoice::Software);
        host.resize(540,400);
        host.show();
        for (const auto& s : samples) {
            auto profile=std::make_shared<Profile>();
            auto& e=profile->epochs.emplace_back();
            e.diagnostics.fwhm=s.y;
            e.mjd=s.mjd;
            auto batch=std::make_shared<profile_error::Batch>();
            batch->options={1000,69,.6827};
            auto& r=batch->rows.emplace_back();
            r.status="conditional";
            r.lower=s.lower;
            r.upper=s.upper;
            Snapshot source{Kind::Fwhm,StokesI,{},nullptr,profile,0,batch};
            const double lo=std::min(s.y,s.lower),hi=std::max(s.y,s.upper),pad=(hi-lo)*.2;
            const bool outside=s.y<s.lower || s.y>s.upper;
            Polyline dots;
            dots.revision=nextIdentity();
            dots.count=1;
            dots.point=[s](std::size_t){return QPointF(s.mjd,s.y);};
            dots.color=Qt::green;
            dots.markerRadius=4;
            dots.errorColor=Qt::yellow;
            dots.whisker=16;
            dots.persistent=true;
            for (bool connected : {false,true}) {
                scene.camera={{Range{s.mjd-1,s.mjd+(connected?2:1)},false},{Range{lo-pad,hi+(connected?2:1)*pad},false}};
                dots.connected=connected;
                for (bool legacy : {true,false}) {
                    auto error=legacy ? ErrorPoint{s.y-r.lower,r.upper-s.y} : light_curve_plot::intervalError(source,0);
                    dots.uncertainty=[error](std::size_t){return QPointF(error.errorMinus,error.errorPlus);};
                    dots.uncertaintyRevision=nextIdentity();
                    scene.polylines={dots};
                    host.requestFrame();
                    QTRY_VERIFY(host.lastFrame().complete&&host.lastFrame().usable);
                    QCOMPARE(host.lastFrame().gpu,native);
                    auto image=host.capture();
                    auto has=[&](double y,QColor color){
                        auto pixel=host.viewport().pixel(scene.camera,{s.mjd,y})*host.viewport().dpr;
                        for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx) {
                            auto q=pixel.toPoint()+QPoint(dx,dy);
                            if(image.rect().contains(q)&&image.pixelColor(q)==color)return true;
                        }
                        return false;
                    };
                    QVERIFY(has(s.y,Qt::green));
                    QCOMPARE(has(s.lower,Qt::yellow),legacy||!outside);
                    QCOMPARE(has(s.upper,Qt::yellow),legacy||!outside);
                }
            }
        }
    }


    void profileIntervalNumerics()
    {
        using namespace profile_error;
        std::atomic<bool> stop=false;
        const std::vector<double> x{0,1,2,3,4,5,6};
        const std::vector<bool> fixed(7,false);
        const auto run=[&](Parameter p, Options options){
            return estimate(x,{0,20,0,0,0,20,0},fixed,1,false,true,p,options,"repeat",stop);
        };
        auto r=run(Parameter::Centroid,{});
        QCOMPARE(QString(r.status),QString("bounded"));
        QVERIFY(r.lower<3 && r.upper>3);
        auto peaks=run(Parameter::Peak,{2000,69,.6827});
        QCOMPARE(QString(peaks.status),QString("disconnected"));
        QVERIFY(std::abs(peaks.retention-.5)<.05);
        QCOMPARE(peaks.retention,run(Parameter::Peak,{2000,69,.6827}).retention);
        QVERIFY(!peaks.drawable());
        QCOMPARE(peaks.peakCounts.size(),std::size_t(2));
        QCOMPARE(peaks.peakCounts.front().second+peaks.peakCounts.back().second,peaks.detected);
        const auto unstable=estimate({0,1,2,3,4},{0,8,0,-7.95,0},std::vector<bool>(5,false),
                                     1,true,false,Parameter::Centroid,{},"signed",stop);
        QCOMPARE(QString(unstable.status),QString("disconnected"));
        QVERIFY(!unstable.drawable());
    }

    void compactCurveDates()
    {
        using mjd_display::range;
        QCOMPARE(range(58000,58001.125),QString("58000.00000–58001.12500"));
        QCOMPARE(range(58999.999999,59000.125004),QString("59000.00000–59000.12500"));
        QCOMPARE(range(58000.000001,58000.000002),QString("58000.000001–58000.000002"));
        const double first=58739.55372685185, last=59341.88960648148;
        const QString compact="58739.55373–59341.88961";
        const QString detailed="58739.55372685185–59341.88960648148";
        QCOMPARE(range(first,last),compact);
        QCOMPARE(range(first,last,true),detailed);
        const auto adjacent=range(first,std::nextafter(first,last)).split("–");
        QCOMPARE(adjacent.size(),2);
        QVERIFY(adjacent.first()!=adjacent.last());

        QTemporaryDir root;
        QVERIFY(root.isValid());
        body window;
        auto* map=window.dynspecWidget;
        auto& data=*map->dataTable;
        auto rows=gpu_test::synthetic(12,256,false,124,1).observations();
        for (int i=0;i<12;++i) {
            rows[i].mjd=i==11 ? last : first+i*50;
            rows[i].jd=rows[i].mjd+2400000.5;
        }
        data=spectral_container(std::move(rows),std::filesystem::u8path(root.path().toStdString()));
        data.setExportFormat(spectral_container::ExportFormat::Csv,',');
        window.display_dynamic_spectrum();
        CurveTimeRange time(map,&window);
        time.reset();
        time.findChild<QComboBox*>("curveTimeMode")->setCurrentIndex(2);
        auto* start=time.findChild<QLineEdit*>("curveStartMjd");
        auto* end=time.findChild<QLineEdit*>("curveEndMjd");
        auto* summary=time.findChild<QLabel*>("curveTimeSummary");
        QVERIFY(start->text().toDouble()==first);
        QVERIFY(end->text().toDouble()==last);
        QVERIFY(summary->text().contains(compact+" · 12 obs."));
        QVERIFY(summary->toolTip().contains(detailed));
        auto* lc=window.lightCurveWidget;
        const auto epochs=time.selection();
        QVERIFY(epochs);
        QCOMPARE(epochs->first,1);
        QCOMPARE(epochs->last,12);
        lc->addCurve(data.lightCurveAtVelocity(2,0,0,epochs),Lhc);
        end->setText(start->text());
        QVERIFY(time.selection());
        lc->addCurve(data.lightCurveAtVelocity(2,0,0,time.selection()),Lhc);
        QCOMPARE(lc->curves[1].result->size(),1u);
        QVERIFY(lc->plot->graph(1)->name().contains("58739.55373–58739.55373 · 1 obs."));
        QVERIFY(lc->plot->graph(0)->name().contains(compact));
        QVERIFY(lc->curveList->item(0)->text().contains(compact));
        QVERIFY(lc->curveList->item(0)->text().contains("12 obs."));
        QVERIFY(lc->curveList->item(0)->toolTip().contains(detailed));
        lc->curveList->setCurrentRow(0);
        auto* analysis=lc->openAnalysis();
        QVERIFY(analysis);
        QVERIFY(analysis->analysisTitle->text().contains(compact));
        QVERIFY(analysis->analysisTitle->toolTip().contains(detailed));
        analysis->periodMin->setText("10");
        analysis->periodMax->setText("150");
        analysis->computeButton->click();
        QTRY_VERIFY(analysis->currentResult());
        QVERIFY(analysis->analysisTitle->toolTip().contains(detailed));
        const auto& samples=analysis->result()->input.samples;
        QCOMPARE(samples.size(),12u);
        for (std::size_t i=0;i<samples.size();++i) {
            QCOMPARE(analysis->source()->sample(i).observationNumber,i+1);
            QVERIFY(samples[i].mjd==data.observation(i).mjd);
        }
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        analysis->exportPeriodogram();
        const auto files=QDir(root.path()).entryList({"*periodogram.csv"},QDir::Files);
        QCOMPARE(files.size(),1);
        const auto csv=contents(root.filePath(files.first()));
        QVERIFY(csv.contains(detailed.toUtf8()));
        QVERIFY(!csv.contains(compact.toUtf8()));
        QVERIFY(csv.contains("source_first_MJD = "+QByteArray::number(first,'g',17)));
        QVERIFY(csv.contains("source_last_MJD = "+QByteArray::number(last,'g',17)));
    }

    void lightCurveTimeRange()
    {
        using namespace light_curve;
        QTemporaryDir root;
        QVERIFY(root.isValid());
        body window;
        window.resize(1366,768);
        window.show();
        auto* map=window.dynspecWidget;
        auto& data=*map->dataTable;
        auto rows=gpu_test::synthetic(36,256,true,124,1,true).observations();
        for (int i=0;i<36;++i) {
            rows[i].mjd=60000.125+(i/2)*.25+(i>=34?40:0)+(i==35?.125:0);
            rows[i].jd=rows[i].mjd+2400000.5;
        }
        data=spectral_container(std::move(rows),std::filesystem::u8path(root.path().toStdString()));
        data.setExportFormat(spectral_container::ExportFormat::Csv,',');
        window.display_dynamic_spectrum();
        CurveTimeRange time(map,&window);
        time.reset();
        auto* mode=time.findChild<QComboBox*>("curveTimeMode");
        auto* start=time.findChild<QLineEdit*>("curveStartMjd");
        auto* end=time.findChild<QLineEdit*>("curveEndMjd");
        auto* axis=map->heatMapPlot->xAxis;
        axis->setRange(60000.375,60001.625);
        mode->setCurrentIndex(0);
        const auto viewport=time.selection();
        QVERIFY(viewport);
        QCOMPARE(viewport->first,3);
        QCOMPARE(viewport->last,14);
        QVERIFY(time.findChild<QLabel*>("curveTimeSummary")->text().contains("12 obs."));
        auto* lc=window.lightCurveWidget;
        const auto selected=data.lightCurveAtVelocity(2,0,0,viewport);
        lc->addCurve(selected,Lhc);
        mode->setCurrentIndex(1);
        QVERIFY(time.selection());
        QCOMPARE(time.selection()->first,1);
        QCOMPARE(time.selection()->last,36);
        const auto all=data.lightCurveAtVelocity(2);
        const auto direct=root.filePath("direct.csv");
        data.exportVelocityAverage(all,data.includesIsoTime(),direct.toStdString());
        const auto baseline=contents(direct);
        data.exportVelocityAverage(data.lightCurveAtVelocity(2,0,0,time.selection()),data.includesIsoTime(),direct.toStdString());
        QCOMPARE(contents(direct),baseline);
        mode->setCurrentIndex(2);
        end->setText("60040");
        for (QString value : {"","x","nan","inf","60041","60005"}) {
            start->setText(value);
            QVERIFY(!time.selection());
        }
        start->setText("60044.375");
        end->setText(start->text());
        QVERIFY(time.selection());
        QCOMPARE(time.selection()->first,35);
        QCOMPARE(time.selection()->last,35);
        const auto single=std::make_shared<const spectral_container::VelocityAverage>(
            data.lightCurveAtVelocity(2,0,0,time.selection()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,time_series::suggestedPeriods(time_series::prepare(single,Lhc,{0,1e6,false})));
        start->setText("60002.125");
        end->setText("60003.375");
        QVERIFY(time.selection());
        QCOMPARE(time.selection()->first,17);
        QCOMPARE(time.selection()->last,28);
        lc->addCurve(data.lightCurveAtVelocity(2,0,0,time.selection()),Lhc);
        const auto source=lc->curves[0].result;
        lc->curveList->setCurrentRow(0);
        auto* analysis=lc->openAnalysis();
        QVERIFY(analysis);
        QCOMPARE(analysis->source(),source);
        const auto input=time_series::prepare(source,{0,1e6,false});
        QCOMPARE(input.statistics.unique,6u);
        auto result=time_series::scan(input,time_series::makeGrid(input,.25,1,5),1);
        axis->setRange(60000,60001);
        map->resetHeatMap();
        QCOMPARE(analysis->source(),source);
        QCOMPARE(start->text(),QString("60002.125"));
        QCOMPARE(end->text(),QString("60003.375"));
        const auto folded=time_series::fold(result.input,.7,60000.375);
        QCOMPARE(input.statistics.source,12u);
        QCOMPARE(input.statistics.duplicates,6u);
        QCOMPARE(folded.size(),6u);
        for (auto point : folded) {
            const auto& sample=input.samples.at(point.sampleIndex);
            QCOMPARE(sample.mjd,all.epochs.at(sample.sourceIndex+2).mjd);
            QCOMPARE(sample.amplitude,all.epochs.at(sample.sourceIndex+2).flux[Lhc]);
        }
        const auto label=lc->plot->graph(0)->name();
        QVERIFY(label.contains("60000.37500–60001.62500"));
        QVERIFY(lc->plot->graph(1)->name().contains("60002.12500–60003.37500"));
        time_series::exportResult(result,time_series::ExportKind::Folded,.7,60000.375,false,
                                  lc->curves[0].detailedName.toStdString(),direct.toStdString(),',',true);
        QVERIFY(contents(direct).contains("source_first_MJD"));
        QVERIFY(contents(direct).contains("60001.625"));
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        lc->exportCurves();
        QCOMPARE(lc->curves.size(),2u);
        QVERIFY(source->fileName(data)!=lc->curves[1].result->fileName(data));
        for (int i=0;i<2;++i) {
            const auto curve=lc->curves[i].result;
            QCOMPARE(curve->size(),12u);
            for (int j=0;j<12;++j) {
                const auto& expected=all.epochs.at(2+14*i+j);
                const auto actual=curve->sample(j);
                QCOMPARE(actual.observationPath,expected.observationPath);
                QCOMPARE(actual.observationNumber,expected.observationNumber);
                QCOMPARE(actual.value,expected.flux[Lhc]);
            }
            const auto individual=root.filePath("individual.csv");
            curve->write(data,individual.toStdString());
            QCOMPARE(contents(individual),contents(QString::fromStdString(curve->fileName(data))));
            if (!i) {
                data.exportVelocityAverage(selected,data.includesIsoTime(),direct.toStdString());
                QCOMPARE(contents(individual),contents(direct));
            }
        }
        start->setText("60003.625");
        end->setText("60004.125");
        const auto subset=time.selection();
        QVERIFY(subset);
        const auto average=data.averageVelocityInterval(-5,5,0,0,0,subset);
        const auto reference=data.averageVelocityInterval(-5,5);
        QCOMPARE(average.epochs.size(),6u);
        for (int i=0;i<6;++i) {
            QCOMPARE(average.epochs[i].observationNumber,std::size_t(29+i));
            QCOMPARE(average.epochs[i].flux[Rhc],reference.epochs[i+28].flux[Rhc]);
        }
        QVERIFY(std::isnan(average.epochs[2].flux[Rhc]));
        const auto integrated=data.integrationResult(Selection::velocity(-5,5));
        const std::vector<Kind> kinds{Kind::VelocityIntegral,Kind::VelocityCentroid,Kind::PeakVelocity,Kind::Fwhm};
        const auto full=collect(data,*integrated,1,36,Rhc,kinds);
        const auto partial=collect(data,*integrated,subset->first,subset->last,Rhc,kinds);
        data.exportIntegration(*integrated,false,direct.toStdString(),true,{},subset);
        const auto lines=contents(direct).trimmed().split('\n');
        QCOMPARE(lines.size(),7);
        const auto number=lines.front().split(',').indexOf("observation_number");
        QVERIFY(number>=0);
        for (int i=0;i<6;++i)
            QCOMPARE(lines[i+1].split(',').at(number).toInt(),29+i);
        QCOMPARE(partial.size(),4u);
        for (unsigned k=0;k<4;++k) {
            QCOMPARE(partial[k].size(),6u);
            QVERIFY(std::isnan(partial[k].sample(2).value));
            for (int i=0;i<6;++i) {
                QCOMPARE(partial[k].sample(i).observationNumber,std::size_t(29+i));
                QCOMPARE(partial[k].sample(i).value,full[k].sample(i+28).value);
            }
        }
    }

    void profileCollection()
    {
        const auto archive=qEnvironmentVariable("RT4SVPP_PROFILE_ARCHIVE");
        if (!archive.isEmpty()) profileMonitoring(archive);
        using namespace light_curve;
        QTemporaryDir output;
        QVERIFY(output.isValid());
        body window;
        window.resize(1152,720);
        window.show();
        auto& data=*window.dynspecWidget->dataTable;
        data=spectral_container(gpu_test::synthetic(100,256,false,124,1).observations(),
                                std::filesystem::u8path(output.path().toStdString()));
        data.setExportFormat(spectral_container::ExportFormat::Csv,';');
        window.display_dynamic_spectrum();
        auto* lc=window.lightCurveWidget;
        lc->addCurve(data.lightCurveAtVelocity(2),StokesI);
        lc->addCurve(data.averageVelocityInterval(-5,5),StokesI);
        window.openIntegrateSection();
        auto* w=window.intWidget;
        auto* add=w->findChild<QPushButton*>("collectProfiles");
        auto* first=w->findChild<QLineEdit*>("curveStartMjd");
        auto* last=w->findChild<QLineEdit*>("curveEndMjd");
        auto* pol=w->findChild<QComboBox*>("profilePolarization");
        auto* integral=w->findChild<QCheckBox*>("velocity_integral");
        auto* width=w->findChild<QCheckBox*>("fwhm");
        auto* centroid=w->findChild<QCheckBox*>("velocity_centroid");
        auto* peak=w->findChild<QCheckBox*>("peak_velocity");
        QVERIFY(first && last && pol && integral && width && centroid && peak && add);
        QCOMPARE(first->text().toDouble(),data.observation(0).mjd);
        QCOMPARE(last->text().toDouble(),data.observation(99).mjd);
        QVERIFY(integral->isChecked() && !centroid->isChecked() && !peak->isChecked() && !width->isChecked());
        integral->click();
        QVERIFY(!add->isEnabled());
        for (auto* box : {integral,centroid,width,peak}) box->click();
        QVERIFY(!window.integrationDiagnostics->isChecked());
        window.integrationDiagnostics->setChecked(true);
        window.integrationExportMode->setCurrentIndex(2);
        QVERIFY(!add->isEnabled() && w->make->isEnabled());
        window.integrationExportMode->setCurrentIndex(1);
        window.integrationExportLower->setText("-5");
        window.integrationExportUpper->setText("5");
        w->findChild<QComboBox*>("curveTimeMode")->setCurrentIndex(2);
        first->setText(QString::number(data.observation(1).mjd,'g',17));
        last->setText(QString::number(data.observation(0).mjd,'g',17));
        QVERIFY(!add->isEnabled());
        last->setText(QString::number(data.observation(98).mjd,'g',17));
        pol->setCurrentIndex(StokesI);
        QVERIFY(add->isEnabled());
        add->click();
        QVERIFY(w->isVisible() && window.integrationDiagnostics->isChecked());
        QCOMPARE(lc->curveCount(),std::size_t(6));
        QCOMPARE(data.integrationMetrics().started,std::uint64_t(1));
        QVERIFY(QDir(output.path()).entryList(QDir::Files).isEmpty());
        const auto result=data.cachedIntegration(Selection::velocity(-5,5));
        QVERIFY(result);
        auto* plot=lc->plot;
        QCOMPARE(plot->graph(2)->data()->size(),98);
        QCOMPARE(plot->graph(2)->data()->at(0)->value,(*result->flux)[0][1]);
        QCOMPARE(plot->graph(2)->data()->at(0)->key,data.observation(1).mjd);
        auto* groups=lc->findChild<QComboBox*>("observableGroup");
        QVERIFY(groups);
        QCOMPARE(groups->count(),4);
        QVERIFY(plot->graph(3)->visible() && plot->graph(5)->visible() && !plot->graph(4)->visible());
        for (int i : {3,4,5}) {
            auto* errors=static_cast<rt4plot::ErrorSeries*>(plot->plottable(plot->graphCount()+i));
            QVERIFY(!errors->visible() && errors->data()->size()==0);
        }
        QVERIFY(lc->curveList->item(4)->text().contains("unavailable"));
        for (auto* box : {integral,width,peak}) box->click();
        pol->setCurrentIndex(Rhc);
        window.integrationExportUpper->setText("10");
        add->click();
        QCOMPARE(lc->curveCount(),std::size_t(7));
        QVERIFY(plot->graph(6)->name().endsWith("RHC"));
        QCOMPARE(plot->graph(2)->data()->at(0)->value,(*result->flux)[0][1]);
        window.closeIntegrateSection();
        window.openLightCurveA->trigger();
        QTRY_VERIFY(plot->host()->lastFrame().complete);
        if (qEnvironmentVariableIsSet("RT4SVPP_PROFILE_GPU")) QTRY_VERIFY(plot->host()->lastFrame().gpu);
        auto group=[&](QString prefix) {
            const int index=groups->findText(prefix,Qt::MatchStartsWith);
            QVERIFY(index>=0);
            groups->setCurrentIndex(index);
            QVERIFY(plot->yAxis->label().startsWith(prefix));
        };
        group("Amplitude (K)");
        QVERIFY(plot->graph(0)->visible() && plot->graph(1)->visible() && !plot->graph(2)->visible());
        plot->xAxis->setRange(60000.2,60000.5);
        plot->yAxis->setRange(-7,1);
        group("Integrated flux density (K km/s)");
        QVERIFY(!plot->graph(0)->visible() && plot->graph(2)->visible());
        lc->resetZoom();
        for (int i=1;i<99;++i) {
            const auto v=(*result->flux)[0][i],e=(*result->errors)[0][i];
            QVERIFY(plot->yAxis->range().contains(v-e) && plot->yAxis->range().contains(v+e));
        }
        const auto fit=plot->yAxis->range();
        group("FWHM");
        QVERIFY(plot->graph(4)->visible() && !plot->graph(3)->visible() && !plot->graph(5)->visible());
        group("Line velocity");
        lc->curveList->item(3)->setCheckState(Qt::Unchecked);
        QVERIFY(!plot->graph(3)->visible() && plot->graph(5)->visible());
        for (bool dark : {false,true}) {
            window.set_dark_mode(dark);
            group("Amplitude");
            QCOMPARE(plot->xAxis->range(),rt4plot::Range(60000.2,60000.5));
            QCOMPARE(plot->yAxis->range(),rt4plot::Range(-7,1));
            group("Integrated");
            QCOMPARE(plot->yAxis->range(),fit);
            group("Line velocity");
            QVERIFY(!plot->graph(3)->visible());
            QCoreApplication::processEvents();
            const auto directory=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
            if (!directory.isEmpty()) {
                QVERIFY(QDir().mkpath(directory));
                QVERIFY(window.grab().save(QDir(directory).filePath(dark?"profile-dark.png":"profile-light.png")));
            }
        }
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        lc->exportCurves();
        QCOMPARE(QDir(output.path()).entryList({"*.csv"},QDir::Files).size(),7);
        data.setExportFormat(spectral_container::ExportFormat::Text,',');
        lc->curveList->setCurrentRow(4);
        QTimer::singleShot(0,&window,[]{
            if (auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for (auto* action : menu->actions()) if (action->text().startsWith("Export selected")) {
                    menu->setActiveAction(action);
                    QTest::keyClick(menu,Qt::Key_Return);
                    return;
                }
                menu->close();
            }
        });
        emit lc->curveList->customContextMenuRequested(lc->curveList->visualItemRect(lc->curveList->item(4)).center());
        const auto files=QDir(output.path()).entryList({"*fwhm*.txt"},QDir::Files);
        QCOMPARE(files.size(),1);
        QVERIFY(contents(output.filePath(files.front())).contains("unavailable"));
        data.setExportFormat(spectral_container::ExportFormat::Csv,';');
        lc->curveList->setCurrentRow(3);
        auto requestIntervals=[&]{
            QTimer::singleShot(0,&window,[&window]{
                auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if (!menu) return;
                for (auto* action : menu->actions()) if (action->text().startsWith("Experimental")) {
                    QTimer::singleShot(0,&window,[]{
                        auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                        if (!dialog) return;
                        dialog->findChild<QComboBox*>("profileIntervalMethod")->setCurrentIndex(1);
                        dialog->accept();
                    });
                    menu->setActiveAction(action);
                    QTest::keyClick(menu,Qt::Key_Return);
                    return;
                }
                menu->close();
            });
            emit lc->curveList->customContextMenuRequested(lc->curveList->visualItemRect(lc->curveList->item(3)).center());
        };
        requestIntervals();
        auto* bars=static_cast<rt4plot::ErrorSeries*>(plot->plottable(plot->graphCount()+3));
        QCOMPARE(bars->data()->size(),std::size_t(98));
        std::vector<TimeSeriesWidget*> analyses;
        for (int i : {2,3,4,5}) {
            lc->curveList->setCurrentRow(i);
            auto* analysis=lc->openAnalysis();
            QVERIFY(analysis);
            analyses.push_back(analysis);
            const auto& source=*analysis->source();
            QCOMPARE(source.profile,analyses.front()->source()->profile);
            if(i==3) {
                QVERIFY(source.intervals);
                const auto csv=output.filePath("intervals.csv");
                source.write(data,csv.toStdString());
                QVERIFY(contents(csv).contains("delta_fieller_v1"));
            }
            QCOMPARE(source.sample(0).observationNumber,std::size_t(2));
            QCOMPARE(analysis->weighted->isEnabled(),i==2);
            QCOMPARE(analysis->weighted->isChecked(),i==2);
            QCOMPARE(analysis->calibration->isEnabled(),i==2);
            QCOMPARE(analysis->errorBars->isChecked(),i==2);
            QCOMPARE(analysis->errorBars->isEnabled(),i==2);
            if (i==2) analysis->calibration->click();
            QVERIFY(analysis->computeButton->isEnabled());
            analysis->computeButton->click();
            QTRY_VERIFY_WITH_TIMEOUT(!analysis->busy(),5000);
            QVERIFY2(analysis->currentResult(),qPrintable(analysis->status->text()));
            const auto& input=analysis->result()->input;
            QVERIFY(analysis->phasePlot->yAxis->label().contains(QString::fromUtf8(source.observable().title)));
            QCOMPARE(input.selection.weighted,i==2);
            for (const auto& sample : input.samples) {
                const auto original=source.sample(sample.sourceIndex);
                QCOMPARE(sample.mjd,original.mjd);
                QCOMPARE(sample.amplitude,original.value);
                if (i!=2) QVERIFY(std::isnan(sample.rms) && std::isnan(sample.effective));
            }
            analysis->phaseOffset->setValue(250);
            analysis->twoCycles->setChecked(true);
            QCOMPARE(analysis->phasePlot->graph(0)->data()->size(),int(input.samples.size()*2));
            if (i==3) {
                analysis->exportPeriodogram();
                analysis->exportWindow();
                analysis->exportFolded();
                const auto exports=QDir(output.path()).entryList({"*velocity_centroid_I*analysis*.csv"},QDir::Files);
                QCOMPARE(exports.size(),3);
                for (const auto& file : exports) {
                    const auto text=contents(output.filePath(file));
                    QVERIFY(text.contains("source_type = velocity_centroid") && text.contains("unit = km/s"));
                    QVERIFY(text.contains("uncertainty_method = unavailable") && text.contains("first_epoch = 2"));
                    if (file.contains("folded")) QVERIFY(text.contains(";velocity_centroid;measurement_uncertainty;"));
                }
            }
        }
        lc->tabs->setCurrentIndex(0);
        lc->findChild<QToolButton*>("removeCollected")->click();
        lc->removeLast();
        QCOMPARE(lc->curveCount(),std::size_t(5));
        lc->clear();
        for (auto* analysis : analyses) QVERIFY(analysis->currentResult());
        QCOMPARE(analyses.back()->source()->kind,Kind::PeakVelocity);
        lc->reset();
        QCOMPARE(lc->tabs->count(),1);
        for (auto snapshot : collect(data,*result,2,99,StokesI,
                                     {Kind::VelocityIntegral,Kind::Fwhm,Kind::PeakVelocity,Kind::VelocityCentroid}))
            lc->addSnapshot(snapshot);
        lc->curveList->setCurrentRow(3);
        requestIntervals();
        auto* cached=static_cast<rt4plot::ErrorSeries*>(plot->plottable(plot->graphCount()+3));
        QCOMPARE(cached->data()->size(),std::size_t(98));
        data.setIntegralModel(IntegralModel::Independent);
        lc->changeIntegralModel(IntegralModel::Independent);
        QCOMPARE(cached->data()->size(),std::size_t(0));
        QVERIFY(!cached->visible());
    }

    void dashboardProfileCollection()
    {
        body window;
        window.resize(1200,840);
        window.show();
        auto& data=*window.dynspecWidget->dataTable;
        data=gpu_test::synthetic(90,256,true,12345,1,true);
        window.display_dynamic_spectrum();
        window.open_rms_section_slot();
        auto* rms=window.rms_sec_w;
        auto* lc=window.lightCurveWidget;
        QTRY_VERIFY(rms->collectionResult());
        const auto full=rms->displayedIntegration();
        const auto started=data.integrationMetrics().started;
        QTimer::singleShot(0,&window,[]{
            auto* dialog=QApplication::activeModalWidget();
            QVERIFY(dialog);
            dialog->findChild<QCheckBox*>("peak_velocity")->click();
            dialog->findChild<QComboBox*>("profilePolarization")->setCurrentIndex(Lhc);
            dialog->findChild<QPushButton*>("collectProfiles")->click();
        });
        rms->collectIntegration->click();
        QCOMPARE(lc->curveCount(),std::size_t(2));
        QCOMPARE(data.integrationMetrics().started,started);
        QCOMPARE(lc->plot->graph(0)->data()->at(1)->value,(*full->flux)[Lhc][1]);
        data.setIntegralModel(IntegralModel::Hanning);
        lc->changeIntegralModel(IntegralModel::Hanning);
        QCOMPARE(data.integrationResult(full->selection)->flux.get(),full->flux.get());
        QCOMPARE(lc->plot->graph(0)->data()->at(1)->value,(*full->flux)[Lhc][1]);
        data.setIntegralModel(IntegralModel::Auto);
        lc->changeIntegralModel(IntegralModel::Auto);
        rms->integrationMode->setCurrentIndex(1);
        rms->integrationLower->setText("-4");
        rms->integrationUpper->setText("4");
        QVERIFY(!rms->collectionResult() && !rms->collectIntegration->isEnabled());
        rms->recalculateIntegration->click();
        QTRY_VERIFY(rms->collectionResult());
        window.openIntegrateSection();
        window.integrationExportLower->setText("-4");
        window.integrationExportUpper->setText("4");
        auto* button=window.intWidget->findChild<QPushButton*>("collectProfiles");
        bool cancelled=false;
        QTimer::singleShot(0,&window,[&]{
            auto* dialog=QApplication::activeModalWidget();
            if (dialog && dialog->objectName()=="profileCollection") {
                dialog->findChild<QPushButton*>("cancelProfileCollection")->click();
                cancelled=true;
            }
        });
        button->click();
        QVERIFY(cancelled);
        QCOMPARE(lc->curveCount(),std::size_t(2));
        window.closeIntegrateSection();
        data.setRmsWindows({1,3,5,8});
        QVERIFY(!rms->collectionResult());
        QVERIFY_EXCEPTION_THROWN(data.validateIntegrationResult(*full),std::invalid_argument);
        // A reentrant session change during a borrowed read must be refused.
        // Once the worker joins the same replacement succeeds and clears all results.
        QTemporaryDir root;
        copyFixture(earlyFixture,root.filePath("one.fits"));
        auto* welcome=window.findChild<WelcomeWidget*>();
        auto replacement=definition(root.path(),InputType::Files,{"one.fits"});
        window.openIntegrateSection();
        window.integrationExportMode->setCurrentIndex(0);
        data.integrationResult(light_curve::Selection::full());
        bool attempted=false;
        QTimer::singleShot(0,&window,[&]{
            emit welcome->sessionRequested(replacement);
            attempted=true;
            QCOMPARE(data.size(),std::size_t(90));
        });
        button->click();
        QVERIFY(attempted);
        QCOMPARE(lc->curveCount(),std::size_t(3));
        window.closeIntegrateSection();
        data.requestIntegration(light_curve::Selection::velocity(-7,1));
        emit welcome->sessionRequested(replacement);
        QCOMPARE(data.size(),std::size_t(1));
        QCOMPARE(lc->curveCount(),std::size_t(0));
        QVERIFY(!rms->collectionResult());
    }

    void nativeExportForms()
    {
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const auto nativeDialogs = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore = qScopeGuard([&]{ QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogs); });
        body window;
        window.resize(1400,900);
        window.show();
        auto* map = window.dynspecWidget;
        auto& data = *map->dataTable;
        data = spectral_container(gpu_test::synthetic(31,128,true,12345,2,true).observations(),
                                  std::filesystem::u8path(output.path().toStdString()));
        data.setExportFormat(spectral_container::ExportFormat::Csv, ';');
        window.display_dynamic_spectrum();
        auto* plot = map->heatMapPlot;
        const double low = -12.345678901234567, high = 8.765432109876543;
        plot->yAxis->setRange(high, low);
        plot->xAxis->setRange(data.observation(2).mjd, data.observation(5).mjd);
        plot->replot();
        auto saveAs = [&](QString name) {
            QTimer::singleShot(0, &window, [&,name] {
                auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                if (!dialog) return;
                dialog->setDirectory(output.path());
                dialog->selectFile(name);
                QMetaObject::invokeMethod(dialog, "accept");
            });
        };
        window.openIntegrateSection();
        auto capture = [&](QWidget* widget, const QString& name) {
            const auto directory = qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
            if (directory.isEmpty()) return;
            QVERIFY(QDir().mkpath(directory));
            for (bool dark : {false,true}) {
                window.set_dark_mode(dark);
                QCoreApplication::processEvents();
                QVERIFY(widget->grab().save(QDir(directory).filePath(name+(dark ? "-dark.png" : "-light.png"))));
            }
        };
        capture(window.intWidget,"diagnostic-export");
        auto* diagnostics = window.integrationDiagnostics;
        QCOMPARE(diagnostics->text(), "Include spectral feature diagnostics");
        QVERIFY(!diagnostics->isChecked() && diagnostics->isVisible());
        auto* warning = window.intWidget->findChild<QLabel*>("integrationFeatureWarning");
        QVERIFY(warning && warning->isVisible());
        QCOMPARE(warning->text(), "(useless if multiple features integrated)");
        QVERIFY(diagnostics->toolTip().contains("isolated"));
        for (auto* form : {window.averOverVelocityWidget,window.averOverTimeWidget,
                           window.normalizationSelector,window.lcsExtractorWidget}) {
            QVERIFY(!form->findChild<QLabel*>("integrationFeatureWarning"));
            for (auto* box : form->findChildren<QCheckBox*>()) QVERIFY(box->text()!=diagnostics->text());
        }
        diagnostics->setChecked(true);
        saveAs("diagnostics.csv");
        window.intWidget->make->click();
        const auto exported = contents(output.filePath("diagnostics.csv"));
        QVERIFY(exported.startsWith("MJD;year;") && exported.contains(";RHC_centroid_km_s"));
        window.openIntegrateSection();
        QVERIFY(!diagnostics->isChecked());
        window.openWDSection();
        auto* form = window.exDynspWidget;
        QCOMPARE(form->startEpochSpinBox->value(),1);
        QCOMPARE(form->endEpochSpinBox->value(),31);
        QVERIFY(form->lower->text().toDouble()!=low);
        form->useViewport->click();
        capture(form,"native-export");
        QCOMPARE(form->mode->currentIndex(),0);
        QVERIFY(form->lower->isVisible() && form->upper->isVisible());
        QVERIFY(form->lower->text().toDouble()==low && form->upper->text().toDouble()==high);
        QCOMPARE(form->startEpochSpinBox->value(),3);
        QCOMPARE(form->endEpochSpinBox->value(),6); // both duplicates in the last visible cell
        QCOMPARE(form->endEpochSpinBox->maximum(),31);
        form->mode->setCurrentIndex(1);
        QVERIFY(!form->lower->isVisible() && !form->startChannelSpinBox->isVisible());
        form->mode->setCurrentIndex(2);
        QVERIFY(form->startChannelSpinBox->isVisible() && form->endChannelSpinBox->isVisible());
        form->mode->setCurrentIndex(0);
        for (const auto* invalid : {"nan","1e999","10",""}) {
            form->lower->setText(invalid);
            QVERIFY(!form->make->isEnabled() && form->explanation->text().contains("ordered"));
        }
        form->lower->setText("-100");
        form->upper->setText("100");
        form->startEpochSpinBox->setValue(8);
        QVERIFY(!form->make->isEnabled());
        form->startEpochSpinBox->setValue(1);
        form->endEpochSpinBox->setValue(31);
        QVERIFY(form->make->isEnabled());
        saveAs("native.csv");
        form->make->click();
        auto* summary = window.findChild<QMessageBox*>("dynamicExportSummary");
        QVERIFY(summary && summary->isVisible() && summary->informativeText().contains("native.csv"));
        QVERIFY(summary->detailedText().contains("Partial — epoch 1, MJD"));
        QVERIFY(summary->detailedText().contains("Empty — epoch 31, MJD"));
        QVERIFY(contents(output.filePath("native.csv")).startsWith("nr;MJD;year;channel;"));
        summary->accept();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);

        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        window.openWDSection();
        form->useViewport->click();
        QCOMPARE(form->startEpochSpinBox->value(),3);
        form->mode->setCurrentIndex(1);
        const auto path = QString::fromStdString(data.getDynSpecFileName(3,6));
        QVERIFY(put(path,"previous"));
        QTimer::singleShot(0,&window,[&]{
            if (auto* cancel=window.findChild<QPushButton*>("cancelScientificExport")) cancel->click();
        });
        form->make->click();
        QCOMPARE(contents(path),QByteArray("previous"));
        QVERIFY(form->isVisible());
        form->mode->setCurrentIndex(0);
        form->lower->setText("500");
        form->upper->setText("501");
        form->make->click();
        summary = window.findChild<QMessageBox*>("dynamicExportSummary");
        QVERIFY(summary && summary->text().contains("No file was written"));
        QCOMPARE(contents(path),QByteArray("previous"));
        summary->accept();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        form->mode->setCurrentIndex(1);
        form->make->click();
        QCOMPARE(window.findChildren<QMessageBox*>("dynamicExportSummary").size(),1);
        QVERIFY(contents(path).startsWith("nr;MJD;year;channel;"));
        window.findChild<QMessageBox*>("dynamicExportSummary")->accept();
        window.openWDSection();
        window.filesM->findChild<QAction*>("closeCurrentSession")->trigger();
        QVERIFY(!form->isVisible() && data.empty());
    }

    void integrationExportViewportDefaults()
    {
        using Selection=spectral_container::IntegrationSelection;
        body window;window.resize(1400,900);window.show();
        auto* view=window.dynspecWidget;auto& data=*view->dataTable;
        data=gpu_test::synthetic(62,128,true,12345,1,true);
        window.display_dynamic_spectrum();QCoreApplication::processEvents();
        auto* plot=view->heatMapPlot;
        const rt4plot::Range initial{-12.345678901234567,8.765432109876543};
        const rt4plot::Range current{-5.123456789012345,16.987654321098765};
        plot->yAxis->setRange(initial);
        plot->xAxis->setRange(data.observation(1).mjd,data.observation(3).mjd);
        plot->replot();
        QCOMPARE(plot->yAxis->range(),initial);
        const auto started=data.integrationMetrics().started;
        window.openIntegrateSection();
        QCOMPARE(window.integrationExportMode->currentIndex(),0);
        window.intWidget->findChild<QPushButton*>("integrationUseViewport")->click();
        QCOMPARE(window.integrationExportMode->currentIndex(),1);
        auto verifyBounds=[&](rt4plot::Range range){
            QCOMPARE(window.integrationExportLower->text(),QString::number(range.lower,'g',17));
            QCOMPARE(window.integrationExportUpper->text(),QString::number(range.upper,'g',17));
            // Exact equality rather than a fuzzy floating-point comparison.
            QVERIFY(QLocale::c().toDouble(window.integrationExportLower->text())==range.lower);
            QVERIFY(QLocale::c().toDouble(window.integrationExportUpper->text())==range.upper);
        };
        verifyBounds(initial);
        plot->yAxis->setRange(current);plot->replot();QCoreApplication::processEvents();
        verifyBounds(initial);
        QCOMPARE(data.integrationMetrics().started,started);
        auto* useViewport=window.intWidget->findChild<QPushButton*>("integrationUseViewport");
        QVERIFY(useViewport&&useViewport->isVisible());
        window.integrationExportMode->setCurrentIndex(0); // full native remains available
        QVERIFY(window.intWidget->make->isEnabled());
        useViewport->click();
        QCOMPARE(window.integrationExportMode->currentIndex(),1);
        verifyBounds(current);
        plot->yAxis->setRange(initial);plot->replot();
        verifyBounds(current);
        QCOMPARE(data.integrationMetrics().started,started);

        // Export the captured velocity interval, including epochs outside the time viewport.
        QTemporaryDir output;QVERIFY(output.isValid());
        data.setExportFormat(spectral_container::ExportFormat::Csv,',');
        data.setIncludeVelocityInfo(true);
        const auto nativeDialogs=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,nativeDialogs);});
        QTimer::singleShot(0,&window,[&]{
            if(auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())){
                dialog->setDirectory(output.path());dialog->selectFile("viewport.csv");
                QMetaObject::invokeMethod(dialog,"accept");
            }
        });
        window.intWidget->make->click();
        QVERIFY(QFileInfo::exists(output.filePath("viewport.csv")));
        auto* sampling=window.findChild<QAction*>("lastIntegrationSampling");
        QVERIFY(sampling && sampling->isEnabled());
        sampling->trigger();
        auto* report=window.findChild<QMessageBox*>("integrationSamplingReport");
        QVERIFY(report);
        const auto rows=report->detailedText().split('\n');
        QCOMPARE(rows.size(),int(data.size()));
        for(int i=0;i<rows.size();++i) {
            const auto [a,b]=Selection::velocity(current.lower,current.upper).channelsFor(data.observation(i));
            QVERIFY(rows[i].startsWith(QString("E%1 · MJD").arg(i+1)));
            QVERIFY(rows[i].contains(a ? QString("ch %1–%2").arg(a).arg(b) : QString("No native centers")));
        }
        report->accept();
        const auto result=data.cachedIntegration(Selection::velocity(current.lower,current.upper));
        QVERIFY(result);
        QCOMPARE((*result->flux)[StokesI].size(),data.size());
        const auto exported=contents(output.filePath("viewport.csv"));
        QCOMPARE(exported.trimmed().split('\n').size(),qsizetype(data.size()+1));
        data.exportIntegration(*result,false,output.filePath("direct.csv").toStdString());
        QCOMPARE(exported,contents(output.filePath("direct.csv")));
        QCOMPARE(data.integrationMetrics().started,started+1);
        window.openIntegrateSection();
        QCOMPARE(window.integrationExportMode->currentIndex(),0);
        useViewport->click();
        verifyBounds(initial);
        auto* map=window.dynspecWidget;
        map->setMapPressed(1,63);
        map->setMinVelOnHeatMap();
        const auto selected=map->analysisVelocity;
        QVERIFY(selected);
        plot->yAxis->setRange(current);
        QVERIFY(map->analysisVelocity==selected);
        window.openIntegrateSection();
        QCOMPARE(window.integrationExportMode->currentIndex(),1);
        verifyBounds(*selected);
        plot->yAxis->setRange(current);
        map->resetHeatMap();
        QCOMPARE(plot->yAxis->range(),map->nativeView().velocityRange());
        QVERIFY(!map->analysisVelocity);
        verifyBounds(*selected);
        QCOMPARE(data.integrationMetrics().started,started+1);
        window.closeIntegrateSection();
        window.openIntegrateSection();
        QCOMPARE(window.integrationExportMode->currentIndex(),0);
        window.closeIntegrateSection();
        window.openWDSection();
        const auto* form=window.exDynspWidget;
        QCOMPARE(form->startEpochSpinBox->value(),1);
        QCOMPARE(form->endEpochSpinBox->value(),int(data.size()));
        QCOMPARE(form->lower->text().toDouble(),map->nativeView().velocityRange().lower);
        QCOMPARE(form->upper->text().toDouble(),map->nativeView().velocityRange().upper);
        window.closeWDSection();
    }

    void nativeVelocityIntegrationWorkflow()
    {
        using Selection=spectral_container::IntegrationSelection;
        body window;window.resize(1400,900);window.show();
        auto* view=window.dynspecWidget;auto* rms=window.rms_sec_w;auto& data=*view->dataTable;
        data=gpu_test::synthetic(62,128,true,12345,1,true);
        window.display_dynamic_spectrum();QCoreApplication::processEvents();
        window.open_rms_section_slot();
        QTRY_VERIFY(!rms->integrationBusy()&&rms->displayedIntegration());
        QCOMPARE(rms->integrationMode->currentIndex(),0);
        QVERIFY(rms->tabTools->isVisible());
        rms->tabTools->setCurrentWidget(rms->otherTools);
        QVERIFY(rms->integrationMode->isVisible());
        QVERIFY(rms->displayedIntegration()->selection==Selection::full());
        auto full=rms->displayedIntegration();
        const auto metrics=data.integrationMetrics();
        QCOMPARE(rms->intVsTime->graph(0)->data()->size(),int(data.size()));
        data.setExportFormat(spectral_container::ExportFormat::Csv,',');data.setIncludeVelocityInfo(true);
        QTemporaryDir out;QVERIFY(out.isValid());
        window.openIntegrateSection();QCOMPARE(window.integrationExportMode->currentIndex(),0);
        window.integrationExportMode->setCurrentIndex(0);
        QVERIFY(window.intWidget->make->isEnabled());
        const auto capture=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!capture.isEmpty()){
            QDir().mkpath(capture);
            for(bool dark:{false,true}){
                window.set_dark_mode(dark);QCoreApplication::processEvents();
                QVERIFY(window.intWidget->grab().save(QDir(capture).filePath(dark?"integrate-full-dark.png":"integrate-full-light.png")));
            }
        }
        // Export exact displayed result through the real form, not a second scan.
        const auto nativeDialogs=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,nativeDialogs);});
        auto save=[&](const QString& name){
            QTimer::singleShot(0,&window,[&,name]{
                if(auto* f=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())){
                    f->setDirectory(out.path());f->selectFile(name);QMetaObject::invokeMethod(f,"accept");
                }
            });
            window.intWidget->make->click();
            QVERIFY(QFileInfo::exists(out.filePath(name)));
        };
        save("full.csv");
        QCOMPARE(data.integrationMetrics().completed,metrics.completed);
        data.exportIntegration(*full,false,out.filePath("direct.csv").toStdString());
        QCOMPARE(contents(out.filePath("full.csv")),contents(out.filePath("direct.csv")));
        window.openIntegrateSection();window.integrationExportMode->setCurrentIndex(1);
        window.integrationExportLower->setText("2");window.integrationExportUpper->setText("1");
        QVERIFY(!window.intWidget->make->isEnabled());
        window.integrationExportUpper->setText("2");
        QVERIFY(window.intWidget->make->isEnabled());
        window.integrationExportMode->setCurrentIndex(2);
        window.integrationReference->setValue(6);
        window.intWidget->startingChannelInt->setValue(2);window.intWidget->endingChannelInt->setValue(10);
        const auto& axis=data.observation(5).velocityKmPerSecond;
        const auto range=Selection::velocity(std::min(axis[1],axis[9]),std::max(axis[1],axis[9]));
        if(!capture.isEmpty()){
            for(bool dark:{false,true}){
                window.set_dark_mode(dark);QCoreApplication::processEvents();
                QVERIFY(window.intWidget->grab().save(QDir(capture).filePath(dark?"integrate-reference-dark.png":"integrate-reference-light.png")));
            }
        }
        save("reference.csv");
        auto shared=data.integrationResult(range);
        data.exportIntegration(*shared,false,out.filePath("reference-direct.csv").toStdString());
        QCOMPARE(contents(out.filePath("reference.csv")),contents(out.filePath("reference-direct.csv")));
        rms->integrationMode->setCurrentIndex(1);
        rms->integrationLower->setText(QString::number(range.lower,'g',17));rms->integrationUpper->setText(QString::number(range.upper,'g',17));
        rms->recalculateIntegration->click();
        QTRY_VERIFY(!rms->integrationBusy()&&rms->displayedIntegration()&&rms->displayedIntegration()->selection==range);
        QCOMPARE(rms->displayedIntegration()->flux.get(),shared->flux.get());
        // Independently stale uncertainty and per-epoch revision updates for native mode.
        auto before=data.integrationMetrics();
        data.setRmsWindows({2,4,20,22});
        auto noise=data.integrationResult(range);
        QCOMPARE(noise->flux.get(),shared->flux.get());
        QCOMPARE(data.integrationMetrics().fluxComputations,before.fluxComputations);
        before=data.integrationMetrics();
        data.rotate(2,1,true);
        auto edit=data.integrationResult(range);
        QCOMPARE(data.integrationMetrics().fluxEpochs-before.fluxEpochs,std::uint64_t(1));
        QCOMPARE(data.integrationMetrics().noiseEpochs-before.noiseEpochs,std::uint64_t(1));
        QVERIFY(edit->flux!=noise->flux);
        QVERIFY_EXCEPTION_THROWN(data.exportIntegration(*shared,false,out.filePath("stale.csv").toStdString()),std::invalid_argument);
        QVERIFY_EXCEPTION_THROWN(data.exportIntegration(*noise,false,out.filePath("stale.csv").toStdString(),true),
                                 std::invalid_argument);
        QVERIFY(!QFileInfo::exists(out.filePath("stale.csv")));
        const auto exact=Selection::velocity(range.lower,std::nextafter(range.upper,INFINITY));
        QVERIFY(!data.cachedIntegration(exact));
        data.requestIntegration(exact);data.cancelIntegration();
        QVERIFY(!data.cachedIntegration(exact));
        data.requestIntegration(exact);QTRY_VERIFY(data.pollIntegration(exact));
        if(!capture.isEmpty()){
            rms->fillWithData();QTRY_VERIFY(!rms->integrationBusy());
            for(bool dark:{false,true}){
                window.set_dark_mode(dark);QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(capture).filePath(dark?"diagnostics-native-dark.png":"diagnostics-native-light.png")));
            }
        }
    }

    void diagnosticViewportSnapshot()
    {
        using Selection=spectral_container::IntegrationSelection;
        body window;
        window.resize(1440,900);
        window.show();
        auto* map=window.dynspecWidget;
        auto* rms=window.rms_sec_w;
        auto& data=*map->dataTable;
        auto records=gpu_test::synthetic(62,128,true,12345,1,true).observations();
        records[1].intensityUnit="Jy";
        data=spectral_container(std::move(records));
        window.display_dynamic_spectrum();
        QCoreApplication::processEvents();
        const rt4plot::Range original{-43.123456789012345,8.876543210987655};
        map->heatMapPlot->yAxis->setRange(original);
        window.open_rms_section_slot();
        rms->tabTools->setCurrentWidget(rms->otherTools);
        QTRY_VERIFY(rms->displayedIntegration());
        QCOMPARE(rms->displayedIntegration()->selection,Selection::full());
        auto* refresh=rms->findChild<QPushButton*>("diagnosticUseViewport");
        QVERIFY(refresh && refresh->isVisible());
        rms->integrationMode->setCurrentIndex(2);
        const auto snapshot=Selection::velocity(original.lower,original.upper);
        QTRY_VERIFY(rms->displayedIntegration() && rms->displayedIntegration()->selection==snapshot);
        QVERIFY(rms->integrationLower->isReadOnly() && rms->integrationUpper->isReadOnly());
        QCOMPARE(rms->integrationLower->text().toDouble(),original.lower);
        QCOMPARE(rms->integrationUpper->text().toDouble(),original.upper);
        const auto result=rms->displayedIntegration();
        QVERIFY(rms->intVsTime->toolTip().contains("Conflicting"));
        QCOMPARE(rms->intVsTime->graph(0)->data()->size(),int(data.size()));
        QVERIFY(std::isnan(data.observation(0).systemTemperature));
        QVERIFY(std::isnan((*result->flux)[StokesI][30]));
        QVERIFY(std::isnan((*result->errors)[StokesI][30]));
        QCOMPARE(rms->intVsTime->graph(0)->data()->at(30).key,data.observation(30).mjd);
        const auto computations=data.integrationMetrics().completed;
        window.display_dynamic_spectrum();
        map->heatMapPlot->yAxis->setRange(3.,16.);
        window.open_rms_section_slot();
        QTRY_VERIFY(rms->displayedIntegration() && rms->displayedIntegration()->selection==snapshot);
        QCOMPARE(data.integrationMetrics().completed,computations);
        data.setExportFormat(spectral_container::ExportFormat::Csv,',');
        data.setIncludeVelocityInfo(true);
        QTemporaryDir target;
        QVERIFY(target.isValid());
        const auto nativeDialogs=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,nativeDialogs);});
        onExportDialog(&window,[&]{
            if (auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                dialog->setDirectory(target.path());dialog->selectFile("dashboard.csv");QMetaObject::invokeMethod(dialog,"accept");
            }
        });
        rms->exportTintVsTme->click();
        const auto exported=contents(target.filePath("dashboard.csv"));
        QVERIFY(!exported.isEmpty());
        QVERIFY(exported.contains("partial") && exported.contains("unavailable"));
        data.exportIntegration(*data.integrationResult(snapshot),false,target.filePath("shared.csv").toStdString());
        QCOMPARE(exported,contents(target.filePath("shared.csv")));
        QCOMPARE(data.integrationMetrics().completed,computations);
        refresh->click();
        QTRY_VERIFY(rms->displayedIntegration() && rms->displayedIntegration()->selection==Selection::velocity(3.,16.));

        const auto captures=qEnvironmentVariable("RT4SVPP_E4_SCREENSHOTS");
        if (!captures.isEmpty()) {
            const QSize sizes[]={{1024,650},{1440,900},{2560,900}};
            for (bool dark:{false,true}) {
                window.set_dark_mode(dark);
                for (int i=0;i<3;++i) {
                    window.resize(sizes[i]);QCoreApplication::processEvents();
                    const auto name=QString("diagnostics-%1-%2.png").arg(i).arg(dark?"dark":"light");
                    QVERIFY(window.grab().save(QDir(captures).filePath(name)));
                }
            }
        }
        rms->clearData();
        QVERIFY(!rms->displayedIntegration());
    }

    void temporalGapOverlay()
    {
        body window;
        window.resize(1440,900);
        window.show();
        auto* map=window.dynspecWidget;
        auto* host=map->renderHost();
        const double epochs[]={60000,60001,60001,60008,60010,60035};
        auto records=gpu_test::synthetic(6,256,true,745,1,true).observations();
        for (std::size_t i=0;i<records.size();++i) records[i].mjd=epochs[i];
        *map->dataTable=spectral_container(std::move(records));
        window.display_dynamic_spectrum();
        const auto settled = [](rt4plot::RenderHost* canvas) {
            return canvas->lastFrame().complete && !canvas->hasPendingFrame();
        };
        QTRY_VERIFY(settled(host) && settled(map->spectrumPlot->host()) && settled(map->lcsPlot->host()));
        const auto& native=map->nativeView();
        const auto edges=native.timeEdges();
        const auto originalCamera=map->heatMapPlot->xAxis->range();
        const auto key=native.generation();
        const auto sample=rt4plot::exactStatistics(native,originalCamera,native.velocityRange(),StokesI,false);
        const auto initial=map->heatMapPlot->renderImage(map->heatMapPlot->size(),1.5);
        auto& resources=map->heatMapPlot->resources();
        const auto before=resources.counters();
        QVERIFY(native.temporalCoverage().gaps().empty());
        auto frame=host->lastFrame().frame;
        auto* options=window.dynSpecM->findChild<QAction*>("dynamicSpectrumObservationGaps");
        QVERIFY(options);
        QTimer::singleShot(0,&window,[]{
            auto* dialog=QApplication::activeModalWidget();
            dialog->findChild<QComboBox*>("observationGapDisplayMode")->setCurrentIndex(1);
            dialog->findChild<QLineEdit*>("observationGapThresholdDays")->setText("7");
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        options->trigger();
        QCOMPARE(QSettings("NCU","RT4SV++").value("DynamicSpectrum/gapThresholdDays").toDouble(),7.);
        const auto gaps = [&] {
            std::vector<rt4plot::Range> intervals;
            for (const auto& gap : native.temporalCoverage().gaps()) intervals.emplace_back(gap.centers.lower,gap.centers.upper);
            return intervals;
        };
        QCOMPARE(gaps(),(std::vector<rt4plot::Range>{{60010,60035}}));
        map->setObservationGapDisplay(GapDisplayMode::Markers,3.);
        QCOMPARE(gaps(),(std::vector<rt4plot::Range>{{60001,60008},{60010,60035}}));
        QTRY_VERIFY(host->lastFrame().complete && host->lastFrame().frame!=frame);
        const auto after=resources.counters();
        QCOMPARE(after.sampleBytes,before.sampleBytes);
        QCOMPARE(after.axisBytes,before.axisBytes);
        if (qEnvironmentVariableIsSet("RT4SVPP_E4_REQUIRE_GPU")) QVERIFY(host->lastFrame().gpu);
        auto marked=map->heatMapPlot->renderImage(map->heatMapPlot->size(),1.5);
        QVERIFY(initial!=marked);
        QCOMPARE(native.generation(),key);
        QCOMPARE(native.timeEdges(),edges);
        QCOMPARE(map->heatMapPlot->xAxis->range(),originalCamera);
        const auto updated=rt4plot::exactStatistics(native,originalCamera,native.velocityRange(),StokesI,false);
        QCOMPARE(sample.finite,updated.finite);
        QCOMPARE(sample.percentile,updated.percentile);
        const int beforeMidpoint=native.epochAt(60004.49);
        const int afterMidpoint=native.epochAt(60004.51);
        QCOMPARE(beforeMidpoint,1);
        QCOMPARE(afterMidpoint,3);
        const double velocity=native.record(3).velocityKmPerSecond[40];
        auto click=[&](double mjd){
            auto* plot=map->heatMapPlot;
            const QPoint position(qRound(plot->xAxis->coordToPixel(mjd)),qRound(plot->yAxis->coordToPixel(velocity)));
            QTest::mouseClick(host->canvas(),Qt::LeftButton,Qt::NoModifier,position);
        };
        // At this zoom, the click resolves the same original midpoint cells.
        map->heatMapPlot->xAxis->setRange(60003.5,60005.5);
        QCoreApplication::processEvents();
        click(60004.49);QCOMPARE(map->xIndex,static_cast<unsigned long>(beforeMidpoint));
        click(60004.51);QCOMPARE(map->xIndex,static_cast<unsigned long>(afterMidpoint));
        QVERIFY(map->heatMapPlot->renderImage(map->heatMapPlot->size(),1.5)!=marked);
        map->heatMapPlot->xAxis->setRange(originalCamera);
        QCoreApplication::processEvents();
        QTemporaryDir output;
        QVERIFY(output.isValid());
        const auto dialogs=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,dialogs);});
        auto* png=window.dynSpecM->findChild<QAction*>("dynamicSpectrumExportPng");
        QVERIFY(png);
        QTimer::singleShot(0,&window,[&]{
            if (auto* chooser=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                chooser->setDirectory(output.path());chooser->selectFile("gaps.png");QMetaObject::invokeMethod(chooser,"accept");
            }
        });
        png->trigger();
        const QImage exported(output.filePath("gaps.png"));
        QVERIFY(!exported.isNull());
        const auto captures=qEnvironmentVariable("RT4SVPP_E4_SCREENSHOTS");
        if (!captures.isEmpty()) {
            const QSize sizes[]={{1024,650},{1440,900},{2560,900}};
            for (bool dark:{false,true}) {
                window.set_dark_mode(dark);
                for (int i=0;i<3;++i) {
                    window.resize(sizes[i]);QCoreApplication::processEvents();
                    const auto name=QString("gaps-%1-%2.png").arg(i).arg(dark?"dark":"light");
                    QVERIFY(window.grab().save(QDir(captures).filePath(name)));
                }
            }
            QVERIFY(marked.save(QDir(captures).filePath("dynamic-spectrum-plot.png")));
        }
        map->setObservationGapDisplay(GapDisplayMode::Disabled,0.);
        QVERIFY(native.temporalCoverage().gaps().empty());
        map->clearDataset();
        QVERIFY(native.temporalCoverage().gaps().empty());
    }

    void temporalGapMasking()
    {
        using Mode = GapDisplayMode;
        QSettings settings("NCU","RT4SV++");
        settings.setValue("DynamicSpectrum/gapThresholdDays", 10.);
        {
            body migrated;
            QCOMPARE(migrated.dynspecWidget->nativeView().temporalCoverage().mode(),Mode::Markers);
        }
        settings.setValue("DynamicSpectrum/gapThresholdDays", 0.);
        {
            body disabled;
            QCOMPARE(disabled.dynspecWidget->nativeView().temporalCoverage().mode(),Mode::Disabled);
        }
        settings.setValue("DynamicSpectrum/gapThresholdDays", 10.);
        settings.setValue("DynamicSpectrum/gapDisplayMode", "disabled");
        body window;
        window.resize(1440,900);
        window.show();
        auto* map = window.dynspecWidget;
        auto* plot = map->heatMapPlot;
        auto* host = map->renderHost();
        auto& native = map->nativeView();
        QCOMPARE(native.temporalCoverage().mode(),Mode::Disabled);
        const double epochs[]={60000,60001,60002,60042,60043};
        auto records = gpu_test::synthetic(5,256,false,146,1,true).observations();
        for (std::size_t i=0;i<records.size();++i) records[i].mjd=epochs[i];
        *map->dataTable=spectral_container(std::move(records));
        window.display_dynamic_spectrum();
        QTRY_VERIFY(host->lastFrame().complete && !host->hasPendingFrame());
        if (qEnvironmentVariableIsSet("RT4SVPP_E60_REQUIRE_GPU")) QVERIFY(host->lastFrame().gpu);
        map->setMapPressed(2,95);
        const double velocity = native.record(2).velocityKmPerSecond[95];
        const auto camera = plot->xAxis->range();
        const auto gen = native.generation();
        const auto raw = native.sampleKey(2,StokesI,0);
        const auto position = [&] (double t) {
            return QPoint(qRound(plot->xAxis->coordToPixel(t)),qRound(plot->yAxis->coordToPixel(velocity)));
        };
        const auto before = plot->renderImage(plot->size(),1.5);
        auto* choices = window.dynSpecM->findChild<QAction*>("dynamicSpectrumObservationGaps");
        const auto captures=qEnvironmentVariable("RT4SVPP_E60_SCREENSHOTS");
        if (!captures.isEmpty()) QVERIFY(QDir().mkpath(captures));
        QTimer::singleShot(0,&window,[&] {
            auto* dialog = QApplication::activeModalWidget();
            dialog->findChild<QComboBox*>("observationGapDisplayMode")->setCurrentIndex(2);
            if (!captures.isEmpty()) QVERIFY(dialog->grab().save(QDir(captures).filePath("gap-settings.png")));
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        QVERIFY(choices);
        choices->trigger();
        QCOMPARE(native.temporalCoverage().mode(),Mode::Masked);
        QCOMPARE(settings.value("DynamicSpectrum/gapDisplayMode").toString(),QString("masked"));
        QCOMPARE(settings.value("DynamicSpectrum/gapThresholdDays").toDouble(),10.);
        QCOMPARE(native.generation(),gen);
        QVERIFY(native.sampleKey(2,StokesI,0)==raw);
        QCOMPARE(plot->xAxis->range(),camera);
        QCOMPARE(map->xIndex,2UL);
        QCOMPARE(native.visibleTimeCell(2).upper,60007.);
        QCOMPARE(native.visibleTimeCell(3).lower,60037.);
        const auto checks = [&] {
            QSignalSpy spectra(map,&heat_map_widget::addSpectrumRequested);
            QSignalSpy curves(map,&heat_map_widget::addLightCurveRequested);
            auto* canvas=host->canvas();
            const auto inside = position(60022.);
            QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,inside);
            QCOMPARE(map->xIndex,2UL);
            QContextMenuEvent menu(QContextMenuEvent::Mouse,inside,canvas->mapToGlobal(inside));
            // Escape the old blocking menu if the regression resurfaces.
            bool opened = false;
            QTimer closeMenu;
            closeMenu.setSingleShot(true);
            connect(&closeMenu,&QTimer::timeout,&window,[&] {
                if (auto* popup=QApplication::activePopupWidget()) { opened=true; popup->close(); }
            });
            closeMenu.start(0);
            QApplication::sendEvent(plot,&menu);
            closeMenu.stop();
            QVERIFY(!opened);
            QCOMPARE(spectra.count(),0);
            QCOMPARE(curves.count(),0);
            QHelpEvent tooltip(QEvent::ToolTip,inside,canvas->mapToGlobal(inside));
            QApplication::sendEvent(plot,&tooltip);
            QVERIFY(QToolTip::text().contains("No observation"));
            QVERIFY(QToolTip::text().contains("40 days"));
            QToolTip::hideText();
            QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,position(60040.));
            QCOMPARE(map->xIndex,3UL);
        };
        checks();
        QVERIFY(plot->renderImage(plot->size(),1.5)!=before);
        const auto frame = host->lastFrame().frame;
        plot->xAxis->setRange(60009.,60035.);
        plot->replot();
        QTRY_VERIFY(host->lastFrame().complete && host->lastFrame().frame!=frame);
        QCOMPARE(map->xIndex,3UL);
        QCOMPARE(rt4plot::exactStatistics(native,{60009.,60035.},native.velocityRange(),StokesI,false).finite,std::size_t(0));
        plot->xAxis->setRange(camera);
        plot->replot();
        {
            QTemporaryDir output;
            QVERIFY(output.isValid());
            const auto priorDialogs = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
            QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
            const auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,priorDialogs);});
            auto* png = window.dynSpecM->findChild<QAction*>("dynamicSpectrumExportPng");
            QVERIFY(png);
            QTimer::singleShot(0,&window,[&] {
                if (auto* chooser=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                    chooser->setDirectory(output.path());
                    chooser->selectFile("masked.png");
                    QMetaObject::invokeMethod(chooser,"accept");
                }
            });
            png->trigger();
            QImage exported(output.filePath("masked.png"));
            const auto expected = plot->renderImage(plot->size(),plot->devicePixelRatioF());
            QVERIFY(!exported.isNull());
            exported.setDevicePixelRatio(expected.devicePixelRatio());
            QCOMPARE(exported.convertToFormat(QImage::Format_ARGB32), expected.convertToFormat(QImage::Format_ARGB32));
        }
        if (!captures.isEmpty()) {
            const auto save = [&](const QString& name) {
                for (bool dark : {false,true}) {
                    window.set_dark_mode(dark);
                    const auto previous = host->lastFrame().frame;
                    plot->replot();
                    QTRY_VERIFY(host->lastFrame().complete && host->lastFrame().frame!=previous);
                    const auto stem=QString("%1-%2").arg(name,dark?"dark":"light");
                    QVERIFY(window.grab().save(QDir(captures).filePath(stem+".png")));
                    QVERIFY(plot->renderImage(plot->size(),1.5).save(QDir(captures).filePath(stem+"-plot.png")));
                }
            };
            save("synthetic");
            const auto list=qEnvironmentVariable("RT4SVPP_E60_OBSERVATIONS");
            if (!list.isEmpty()) {
                spectral_container observed;
                observed.load({list.toStdString()});
                map->clearDataset();
                *map->dataTable=std::move(observed);
                window.display_dynamic_spectrum();
                map->setObservationGapDisplay(Mode::Masked,30.);
                QVERIFY(!native.temporalCoverage().gaps().empty());
                save("cepheus-a");
            }
        }
        map->clearDataset();
        QCOMPARE(native.temporalCoverage().capacityBytes(),std::size_t(0));
        QCOMPARE(native.temporalCoverage().mode(),Mode::Masked);
        body restored;
        QCOMPARE(restored.dynspecWidget->nativeView().temporalCoverage().mode(),Mode::Masked);
        QCOMPARE(restored.dynspecWidget->nativeView().temporalCoverage().threshold(),10.);
    }

    void nativeSpectrumPreviewClipping()
    {
        rt4plot::ResourceManager resources;
        rt4plot::Spectrum3DView view;
        rt4plot::Scene scene;
        scene.map=scene.axes=scene.exactColor=false;
        scene.spectrum=&view;
        scene.palette=rt4plot::Palette::Jet;
        scene.background=QColor(27,27,30);
        scene.foreground=Qt::white;
        view.camera.azimuth=0.;
        view.camera.elevation=88.;
        auto mesh=std::make_shared<spectrum3d::Mesh>();
        mesh->bounds={spectrum3d::Extent{0.,10.},{60000.,60010.},{-1.,1.}};
        mesh->vertices={{-.5f,-.5f,0.f},{.5f,-.5f,0.f},{.5f,.5f,0.f},{-.5f,.5f,0.f}};
        mesh->native={{1,1},{1,2},{2,2},{2,1}};
        mesh->triangles={0,1,2,0,2,3};
        view.mesh=mesh;
        view.bounds=mesh->bounds;
        const auto backend=qEnvironmentVariableIsSet("RT4SVPP_E61_PREVIEW_REQUIRE_GPU")
            ? rt4plot::BackendChoice::OpenGL : rt4plot::BackendChoice::Software;
        rt4plot::RenderHost host(scene,resources,backend);
        host.resize(580,420);
        host.show();
        QTRY_VERIFY(host.lastFrame().complete && host.lastFrame().usable && !host.hasPendingFrame());
        QCOMPARE(host.lastFrame().gpu,backend==rt4plot::BackendChoice::OpenGL);
        const auto saturated=[](const QImage& image,bool right){
            int count=0;
            const int center=image.width()/2, middle=image.height()/2;
            const int offset=image.height()/7, border=image.height()/30;
            for(int y=middle-offset;y<middle+offset;++y)
                for(int x=right?center+border:center-offset;x<(right?center+offset:center-border);++x){
                    const auto pixel=image.pixel(x,y);
                    if(std::max({qRed(pixel),qGreen(pixel),qBlue(pixel)})-
                       std::min({qRed(pixel),qGreen(pixel),qBlue(pixel)})>100)++count;
                }
            return count;
        };
        const auto original=host.capture();
        QVERIFY(saturated(original,false)>1000);
        QVERIFY(saturated(original,true)>1000);
        QVERIFY(rt4plot::pickSpectrum(view,host.canvas()->size(),host.canvas()->rect().center()).has_value());
        const auto before=resources.counters();

        view.viewportPreview=true;
        view.bounds[0]={5.,15.};
        view.bounds[1]={60002.,60008.};
        const auto preview=host.capture();
        QVERIFY(saturated(preview,false)>1000);
        QCOMPARE(saturated(preview,true),0);
        QVERIFY(!rt4plot::pickSpectrum(view,host.canvas()->size(),host.canvas()->rect().center()));
        QCOMPARE(resources.counters().otherBytes,before.otherBytes);
        QCOMPARE(resources.counters().geometryBytes,before.geometryBytes);
        const auto capture=qEnvironmentVariable("RT4SVPP_E61_PREVIEW_SCREENSHOTS");
        if(!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            QVERIFY(original.save(QDir(capture).filePath("published.png")));
            QVERIFY(preview.save(QDir(capture).filePath("clipped-preview.png")));
        }

        view.bounds[2]={.1,.9};
        const auto outOfAmplitude=host.capture();
        QCOMPARE(saturated(outOfAmplitude,false)+saturated(outOfAmplitude,true),0);
        view.bounds[2]=mesh->bounds[2];
        view.bounds[0]={11.,21.};
        const auto disjoint=host.capture();
        QCOMPARE(saturated(disjoint,false)+saturated(disjoint,true),0);

        auto line=std::make_shared<spectrum3d::Mesh>();
        line->bounds=mesh->bounds;
        line->vertices={{-.5f,0.f,0.f},{.5f,0.f,0.f}};
        line->native={{1,1},{2,2}};
        line->lines={0,1};
        view.mesh=line;
        view.bounds[0]={4.,6.};
        const auto crossing=host.capture();
        QVERIFY(saturated(crossing,false)>5);
        QVERIFY(saturated(crossing,true)>5);
    }

    void nativeSpectrumNavigationPreview()
    {
        body window;
        window.resize(1150,770);
        window.show();
        auto* map=window.dynspecWidget;
        *map->dataTable=gpu_test::synthetic(500,160,false,4382,1,true);
        window.display_dynamic_spectrum();
        const auto full=map->physicalViewport();
        const auto middle=[](rt4plot::Range range){
            return rt4plot::Range{range.lower+.3*range.size(),range.lower+.7*range.size()};
        };
        map->setPhysicalViewport(middle(full[0]),middle(full[1]));
        window.displaySpectrum3D();
        auto* workspace=window.findChild<Spectrum3DWidget*>();
        QVERIFY(workspace);
        auto* host=workspace->renderHost();
        auto* axis=workspace->findChild<QComboBox*>("spectrum3DWheelAxis");
        auto* pol=workspace->findChild<QComboBox*>("spectrum3DPolarization");
        auto* mode=workspace->findChild<QComboBox*>("spectrum3DMode");
        auto* status=workspace->findChild<QLabel*>("spectrum3DStatus");
        QVERIFY(axis && pol && mode && status);
        const auto settled=[&]{
            return workspace->display().mesh && !workspace->refinementPending() &&
                !workspace->display().viewportPreview && host->lastFrame().usable &&
                host->lastFrame().complete && !host->hasPendingFrame();
        };
        QTRY_VERIFY(settled());
        if(qEnvironmentVariableIsSet("RT4SVPP_E61_PREVIEW_REQUIRE_GPU"))QVERIFY(host->lastFrame().gpu);
        else if(qEnvironmentVariable("RT4SVPP_MAP_BACKEND")=="software")QVERIFY(!host->lastFrame().gpu);
        const auto wheel=[&](int axisIndex,int angle,Qt::KeyboardModifiers mods=Qt::NoModifier){
            axis->setCurrentIndex(axisIndex+1);
            auto* canvas=host->canvas();
            const QPointF point=canvas->rect().center();
            QWheelEvent event(point,point,{},{0,angle},Qt::NoButton,mods,Qt::NoScrollPhase,false);
            QApplication::sendEvent(canvas,&event);
        };
        const auto mouse=[&](QEvent::Type type,int offset){
            auto* canvas=host->canvas();
            const QPointF point=QPointF(canvas->rect().center())+QPointF(offset,0);
            const auto button=type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton;
            const auto held=type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton;
            QMouseEvent event(type,point,point,button,held,Qt::ShiftModifier);
            QApplication::sendEvent(canvas,&event);
        };
        const auto pose=workspace->display().camera.matrix(1.);
        const auto initial=workspace->physicalRanges();
        const auto published=workspace->display().mesh;
        const auto original=host->capture();
        const auto checkPreview=[&]{
            QCOMPARE(workspace->display().mesh,published);
            QVERIFY(workspace->display().viewportPreview);
            QVERIFY(workspace->refinementPending());
            QVERIFY(status->text().contains("Navigation preview"));
            const auto bounds=workspace->physicalRanges();
            QCOMPARE(workspace->display().bounds[0],bounds[0]);
            QCOMPARE(workspace->display().bounds[1],bounds[1]);
            QCOMPARE(map->physicalViewport()[0],rt4plot::Range(bounds[0].lower,bounds[0].upper));
            QCOMPARE(workspace->display().camera.matrix(1.),pose);
            QVERIFY(!rt4plot::pickSpectrum(workspace->display(),host->canvas()->size(),host->canvas()->rect().center()));
        };
        wheel(0,240);
        QVERIFY(workspace->physicalRanges()[0].lower>initial[0].lower);
        checkPreview();
        wheel(0,-120);
        checkPreview();
        wheel(0,120,Qt::ShiftModifier);
        const auto beforeDrag=workspace->physicalRanges()[0];
        mouse(QEvent::MouseButtonPress,0);
        mouse(QEvent::MouseMove,95);
        QVERIFY(workspace->physicalRanges()[0].lower<beforeDrag.lower);
        checkPreview();
        mouse(QEvent::MouseMove,-87);
        QVERIFY(workspace->physicalRanges()[0].lower>beforeDrag.lower);
        mouse(QEvent::MouseButtonRelease,-87);
        checkPreview();
        const auto preview=host->capture();
        QVERIFY(!preview.isNull() && preview!=original);
        const auto colored=[&]{
            for(int y=preview.height()/3;y<2*preview.height()/3;++y)
                for(int x=preview.width()/3;x<2*preview.width()/3;++x) {
                    const auto pixel=preview.pixel(x,y);
                    if(std::max({qRed(pixel),qGreen(pixel),qBlue(pixel)})-
                       std::min({qRed(pixel),qGreen(pixel),qBlue(pixel)})>100)return true;
                }
            return false;
        };
        QVERIFY(colored());
        QTRY_VERIFY(settled());
        QVERIFY(workspace->display().mesh!=published);
        QCOMPARE(workspace->display().mesh->bounds[0],workspace->physicalRanges()[0]);
        QCOMPARE(workspace->display().mesh->bounds[1],workspace->physicalRanges()[1]);

        mode->setCurrentIndex(int(spectrum3d::Mode::Waterfall));
        QTRY_VERIFY(settled());
        const auto waterfall=workspace->display().mesh;
        wheel(2,120);
        QCOMPARE(workspace->display().mesh,waterfall);
        QVERIFY(workspace->display().viewportPreview);
        QCOMPARE(workspace->display().bounds[2],workspace->physicalRanges()[2]);
        pol->setCurrentIndex(1);
        QVERIFY(!workspace->display().mesh);
        QVERIFY(!workspace->display().viewportPreview);
        QTRY_VERIFY(settled());
        wheel(1,120);
        QVERIFY(workspace->display().viewportPreview);
        map->rowsChanged(0,1u<<StokesV);
        QVERIFY(!workspace->display().mesh);
        QVERIFY(!workspace->display().viewportPreview);
        QTRY_VERIFY(settled());
        wheel(0,120);
        QVERIFY(workspace->display().viewportPreview);
        workspace->clearDataset();
        QVERIFY(!workspace->display().mesh);
        QVERIFY(!workspace->display().viewportPreview);
        QCOMPARE(workspace->workingBytes(),std::size_t(0));
    }

    void nativeSpectrumPhysicalPan()
    {
        body window;
        window.resize(1250,830);
        window.show();
        auto* map=window.dynspecWidget;
        *map->dataTable=gpu_test::synthetic(500,160,false,4382,1,true);
        window.display_dynamic_spectrum();
        const auto full=map->physicalViewport();
        const auto middle=[](rt4plot::Range range){
            return rt4plot::Range{range.lower+.4*range.size(),range.lower+.6*range.size()};
        };
        map->setPhysicalViewport(middle(full[0]),middle(full[1]));
        window.displaySpectrum3D();
        auto* view=window.findChild<Spectrum3DWidget*>();
        QVERIFY(view);
        auto* axisControl=view->findChild<QComboBox*>("spectrum3DWheelAxis");
        auto* sync=view->findChild<QCheckBox*>("spectrum3DSynchronize");
        QVERIFY(axisControl && sync && sync->isChecked());
        auto* host=view->renderHost();
        const auto settled=[&]{
            return view->display().mesh && !view->refinementPending() &&
                host->lastFrame().usable && host->lastFrame().complete;
        };
        QTRY_VERIFY(settled());
        if(qEnvironmentVariableIsSet("RT4SVPP_E61_PAN_REQUIRE_GPU"))QVERIFY(host->lastFrame().gpu);
        else if(qEnvironmentVariable("RT4SVPP_MAP_BACKEND")=="software")QVERIFY(!host->lastFrame().gpu);
        const auto wheel=[&](int axis,QPoint angle,Qt::KeyboardModifiers modifiers){
            axisControl->setCurrentIndex(axis+1);
            auto* canvas=host->canvas();
            const QPointF point=canvas->rect().center();
            QWheelEvent event(point,point,{},angle,Qt::NoButton,modifiers,Qt::NoScrollPhase,false);
            QApplication::sendEvent(canvas,&event);
        };
        const auto mouse=[&](QEvent::Type type,QPointF offset){
            auto* canvas=host->canvas();
            const QPointF point=QPointF(canvas->rect().center())+offset;
            const auto button=type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton;
            const auto held=type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton;
            QMouseEvent event(type,point,point,button,held,Qt::ShiftModifier);
            QApplication::sendEvent(canvas,&event);
        };
        const auto width=[](spectrum3d::Extent range){return range.upper-range.lower;};
        const auto close=[](double actual,double expected,spectrum3d::Extent scale){
            const auto tolerance=8*std::numeric_limits<double>::epsilon()*
                std::max({1.,std::abs(scale.lower),std::abs(scale.upper)});
            return std::abs(actual-expected)<=tolerance;
        };
        const auto sameWidth=[&](spectrum3d::Extent actual,spectrum3d::Extent expected){
            return close(width(actual),width(expected),expected);
        };
        const auto equalsMap=[&]{
            const auto& ranges=view->physicalRanges();
            const auto viewport=map->physicalViewport();
            return viewport[0]==rt4plot::Range(ranges[0].lower,ranges[0].upper) &&
                viewport[1]==rt4plot::Range(ranges[1].lower,ranges[1].upper);
        };
        const auto pose=view->display().camera.matrix(1.);
        const auto automatic=view->display().bounds[2];
        QVERIFY(!view->physicalRanges()[2].valid());
        wheel(2,{0,120},Qt::ShiftModifier);
        QVERIFY(view->physicalRanges()[2].lower>automatic.lower);
        QVERIFY(sameWidth(view->physicalRanges()[2],automatic));
        QTRY_VERIFY(settled());
        for(int axis=0;axis<3;++axis) {
            const auto initial=view->display().bounds;
            wheel(axis,{0,240},Qt::NoModifier);
            QTRY_VERIFY(settled());
            const auto zoomed=view->physicalRanges();
            QVERIFY(width(zoomed[axis])<width(initial[axis]));
            const auto beforeMap=map->physicalViewport();
            wheel(axis,axis==0?QPoint(120,0):QPoint(0,120),Qt::ShiftModifier);
            const auto wheeled=view->physicalRanges();
            QVERIFY(wheeled[axis].lower>zoomed[axis].lower);
            QVERIFY(close(wheeled[axis].lower-zoomed[axis].lower,.1*width(zoomed[axis]),zoomed[axis]));
            QVERIFY(sameWidth(wheeled[axis],zoomed[axis]));
            QTRY_VERIFY(settled());
            QSignalSpy notifications(map,&heat_map_widget::physicalViewportChanged);
            const QPointF offset=axis==2?QPointF(0,55):QPointF(-55,0);
            mouse(QEvent::MouseButtonPress,{});
            mouse(QEvent::MouseMove,offset*.5);
            QVERIFY(view->physicalRanges()[axis].lower>wheeled[axis].lower);
            mouse(QEvent::MouseMove,offset);
            mouse(QEvent::MouseButtonRelease,offset);
            const auto dragged=view->physicalRanges();
            QVERIFY(dragged[axis].lower>wheeled[axis].lower);
            QVERIFY(sameWidth(dragged[axis],zoomed[axis]));
            for(int other=0;other<3;++other)if(other!=axis)QCOMPARE(dragged[other],zoomed[other]);
            QCOMPARE(view->display().camera.matrix(1.),pose);
            QVERIFY(equalsMap());
            if(axis==2)QCOMPARE(map->physicalViewport(),beforeMap);
            QTRY_VERIFY(settled());
            QCOMPARE(notifications.count(),axis==2?0:1);
            QCOMPARE(view->display().mesh->bounds,dragged);
        }

        for(int axis=0;axis<2;++axis) {
            const auto previous=view->physicalRanges()[axis];
            wheel(axis,{0,12000},Qt::ShiftModifier);
            auto panned=view->physicalRanges()[axis];
            QCOMPARE(panned.upper,full[axis].upper);
            QVERIFY(sameWidth(panned,previous));
            QTRY_VERIFY(settled());
            const auto finalMesh=view->display().mesh;
            wheel(axis,{0,120},Qt::ShiftModifier);
            QCOMPARE(view->physicalRanges()[axis],panned);
            QCOMPARE(view->display().mesh,finalMesh);
            QVERIFY(!view->refinementPending());
            mouse(QEvent::MouseButtonPress,{});
            mouse(QEvent::MouseMove,{-80,0});
            QCOMPARE(view->physicalRanges()[axis],panned);
            mouse(QEvent::MouseMove,{-55,0});
            mouse(QEvent::MouseButtonRelease,{-55,0});
            QVERIFY(view->physicalRanges()[axis].upper<panned.upper);
            QVERIFY(sameWidth(view->physicalRanges()[axis],previous));
            wheel(axis,{0,-12000},Qt::ShiftModifier);
            panned=view->physicalRanges()[axis];
            QCOMPARE(panned.lower,full[axis].lower);
            QVERIFY(sameWidth(panned,previous));
            wheel(axis,{0,120},Qt::ShiftModifier);
            QVERIFY(view->physicalRanges()[axis].lower>panned.lower);
            QVERIFY(sameWidth(view->physicalRanges()[axis],previous));
            QVERIFY(equalsMap());
        }

        sync->setChecked(false);
        const auto beforeMap=map->physicalViewport();
        const auto independent=view->physicalRanges();
        wheel(0,{0,120},Qt::ShiftModifier);
        QCOMPARE(map->physicalViewport(),beforeMap);
        QVERIFY(view->physicalRanges()[0].lower>independent[0].lower);
        sync->setChecked(true);
        QVERIFY(equalsMap());
        QCOMPARE(view->physicalRanges()[2],independent[2]);
        auto fullVelocity=view->physicalRanges();
        fullVelocity[0]={full[0].lower,full[0].upper};
        view->setPhysicalRanges(fullVelocity);
        QTRY_VERIFY(settled());
        const auto meshAtFull=view->display().mesh;
        wheel(0,{0,120},Qt::ShiftModifier);
        QCOMPARE(view->physicalRanges(),fullVelocity);
        QCOMPARE(view->display().mesh,meshAtFull);
        QVERIFY(!view->refinementPending());
        const auto beforeCamera=view->physicalRanges();
        wheel(2,{0,120},Qt::ControlModifier|Qt::ShiftModifier);
        QCOMPARE(view->physicalRanges(),beforeCamera);
        QVERIFY(view->display().camera.zoom>1.);
        QTRY_VERIFY(settled());

        const auto capture=qEnvironmentVariable("RT4SVPP_E61_PAN_SCREENSHOTS");
        if(!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            axisControl->setCurrentIndex(1);
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(QDir(capture).filePath("physical-pan.png")));
        }
    }

    void nativeSpectrumViewport()
    {
        body window;
        window.resize(1250,830);
        window.show();
        auto* map=window.dynspecWidget;
        const auto count=std::size_t(850);
        *map->dataTable=gpu_test::synthetic(count,160,false,4382,1,true);
        window.display_dynamic_spectrum();
        const auto full=map->physicalViewport();
        const auto slice=[](rt4plot::Range range,double low,double high){
            return rt4plot::Range{range.lower+range.size()*low,range.lower+range.size()*high};
        };
        const std::array<rt4plot::Range,2> initial{{slice(full[0],.25,.33),slice(full[1],.2,.3)}};
        map->setPhysicalViewport(initial[0],initial[1]);
        window.displaySpectrum3D();
        auto* view=window.findChild<Spectrum3DWidget*>();
        QVERIFY(view);
        auto* sync=view->findChild<QCheckBox*>("spectrum3DSynchronize");
        auto* wheelAxis=view->findChild<QComboBox*>("spectrum3DWheelAxis");
        auto* quality=view->findChild<QComboBox*>("spectrum3DQuality");
        QVERIFY(sync && sync->isChecked() && wheelAxis && quality);
        const auto settled=[&]{return view->display().mesh && !view->refinementPending();};
        const auto equalsMap=[&]{
            const auto mapped=map->physicalViewport();
            const auto& domain=view->physicalRanges();
            return domain[0].lower==mapped[0].lower && domain[0].upper==mapped[0].upper &&
                   domain[1].lower==mapped[1].lower && domain[1].upper==mapped[1].upper;
        };
        QTRY_VERIFY(settled());
        QVERIFY(equalsMap());
        QVERIFY(view->display().mesh->detail==spectrum3d::Detail::Native);
        QVERIFY(view->display().mesh->rowsRead<count/8);
        auto* host=view->renderHost();
        const auto wheel=[&](int axis){
            wheelAxis->setCurrentIndex(axis);
            auto* canvas=host->canvas();
            const QPointF center=canvas->rect().center();
            QWheelEvent event(center,center,{},QPoint(0,240),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QApplication::sendEvent(canvas,&event);
        };
        for(int axis=0;axis<3;++axis) {
            const auto previous=view->physicalRanges();
            const auto display=view->display().bounds;
            const auto camera=view->display().camera.matrix(1.);
            wheel(axis+1);
            QTRY_VERIFY(settled());
            const auto now=view->physicalRanges();
            QVERIFY(now[axis].lower>display[axis].lower && now[axis].upper<display[axis].upper);
            for(int other=0;other<3;++other) if(other!=axis) QVERIFY(now[other]==previous[other]);
            QCOMPARE(view->display().camera.matrix(1.),camera);
            QVERIFY(equalsMap());
        }
        const auto beforeCamera=view->physicalRanges();
        const auto meshBeforeCamera=view->display().mesh;
        wheel(0);
        QCOMPARE(view->physicalRanges(),beforeCamera);
        QCOMPARE(view->display().mesh,meshBeforeCamera);
        QVERIFY(view->display().camera.zoom>1.);

        sync->setChecked(false);
        QCOMPARE(QSettings("NCU","RT4SV++").value("Spectrum3D/synchronizeViewport").toBool(),false);
        const auto independent=view->physicalRanges();
        window.display_dynamic_spectrum();
        QSignalSpy changes(map,&heat_map_widget::physicalViewportChanged);
        map->setPhysicalViewport(initial[0],full[1]);
        QTRY_COMPARE(changes.count(),1);
        QCOMPARE(view->physicalRanges(),independent);
        window.displaySpectrum3D();
        QVERIFY(!equalsMap());
        const auto control=[&](const QString& name){
            for(auto* button:view->findChildren<QPushButton*>()) if(button->text()==name) return button;
            return static_cast<QPushButton*>(nullptr);
        };
        auto* copy=control("Use Dynamic Spectrum viewport");
        auto* axes=control("Axis ranges and scales…");
        auto* reset=control("Reset camera");
        QVERIFY(copy && axes && reset);
        copy->click();
        QTRY_VERIFY(settled());
        QVERIFY(equalsMap());
        QCOMPARE(view->physicalRanges()[2],independent[2]);
        QVERIFY(!sync->isChecked());
        auto requested=view->physicalRanges();
        requested[0]=independent[0];
        view->setPhysicalRanges(requested);
        QVERIFY(!equalsMap());
        sync->setChecked(true);
        QTRY_VERIFY(settled());
        QVERIFY(equalsMap());
        QCOMPARE(QSettings("NCU","RT4SV++").value("Spectrum3D/synchronizeViewport").toBool(),true);

        const auto beforeScale=view->physicalRanges();
        const auto beforeScaleMesh=view->display().mesh;
        QTimer::singleShot(0,view,[view]{
            auto* panel=view->findChild<QDialog*>();
            QVERIFY(panel);
            auto finish=qScopeGuard([&]{panel->reject();});
            for(int axis=0;axis<3;++axis) {
                auto* scale=panel->findChild<QDoubleSpinBox*>(QStringLiteral("spectrum3DScale%1").arg(axis));
                QVERIFY(scale);
                scale->setValue(1.2+axis*.3);
            }
            panel->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            finish.dismiss();
        });
        axes->click();
        QCOMPARE(view->display().camera.velocity,1.2);
        QCOMPARE(view->display().camera.time,1.5);
        QCOMPARE(view->display().camera.amplitude,1.8);
        QCOMPARE(view->physicalRanges(),beforeScale);
        QCOMPARE(view->display().mesh,beforeScaleMesh);
        const auto capture=qEnvironmentVariable("RT4SVPP_E6_SCREENSHOTS");
        if(!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(QDir(capture).filePath("synthetic-independent-zoom-and-scale.png")));
        }
        reset->click();
        QCOMPARE(view->display().camera.zoom,1.);
        QCOMPARE(view->physicalRanges(),beforeScale);

        const auto editRange=[&](bool resetAll){
            QTimer::singleShot(0,view,[&,resetAll]{
                auto* panel=view->findChild<QDialog*>();
                QVERIFY(panel);
                auto finish=qScopeGuard([&]{panel->reject();});
                if(resetAll) {
                    for(auto* button:panel->findChildren<QPushButton*>())
                        if(button->text()=="Reset all ranges and camera")button->click();
                } else {
                    for(int axis=0;axis<2;++axis) {
                        const auto range=initial[axis];
                        panel->findChild<QLineEdit*>(QStringLiteral("spectrum3DMin%1").arg(axis))
                            ->setText(QString::number(range.lower,'g',17));
                        panel->findChild<QLineEdit*>(QStringLiteral("spectrum3DMax%1").arg(axis))
                            ->setText(QString::number(range.upper,'g',17));
                    }
                    panel->findChild<QPushButton*>("spectrum3DResetRange2")->click();
                    panel->findChild<QPushButton*>("spectrum3DResetScale1")->click();
                }
                panel->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                finish.dismiss();
            });
            axes->click();
        };
        editRange(false);
        QTRY_VERIFY(settled());
        QCOMPARE(map->physicalViewport(),initial);
        QVERIFY(!view->physicalRanges()[2].valid());
        QCOMPARE(view->display().camera.time,.88);
        quality->setCurrentIndex(int(spectrum3d::Quality::Coverage));
        QTRY_VERIFY(settled());
        QCOMPARE(view->display().mesh->detail,spectrum3d::Detail::Coverage);
        quality->setCurrentIndex(int(spectrum3d::Quality::Native));
        QTRY_VERIFY(settled());
        QCOMPARE(view->display().mesh->detail,spectrum3d::Detail::Native);
        wheel(0);
        editRange(true);
        QTRY_VERIFY(settled());
        QCOMPARE(map->physicalViewport(),full);
        QCOMPARE(view->display().camera.zoom,1.);
        QVERIFY(!view->physicalRanges()[2].valid());
        QVERIFY(equalsMap());
    }

    void nativeSpectrum3D()
    {
        body window;
        window.resize(1250,800);
        window.show();
        auto* map=window.dynspecWidget;
        QVERIFY(!window.findChild<Spectrum3DWidget*>());
        auto records=gpu_test::synthetic(9,256,true,677,1,true).observations();
        for (std::size_t i=0;i<records.size();++i) {
            records[i].mjd=60000.+i+(i>=5?38.:0.);
            for (auto p : {StokesI,StokesV,Lhc,Rhc})
                records[i].flux[p].edit([&](auto& samples) {
                    samples[samples.size()/2]+=3.+i;
                });
        }
        records[2].mjd=records[1].mjd;
        *map->dataTable=spectral_container(std::move(records));
        window.display_dynamic_spectrum();
        map->setObservationGapDisplay(GapDisplayMode::Masked,10.);
        map->setMapPressed(2,95);
        const auto initial=map->nativeView().sampleKey(2,StokesI,0);
        const auto value=map->nativeView().record(2).flux[StokesI][95];
        window.displaySpectrum3D();
        auto* workspace=window.findChild<Spectrum3DWidget*>();
        QVERIFY(workspace && workspace->isVisible());
        auto* host=workspace->renderHost();
        const auto settled=[&]{return workspace->display().mesh && !workspace->refinementPending() && host->lastFrame().complete;};
        QTRY_VERIFY(settled());
        if(qEnvironmentVariableIsSet("RT4SVPP_E6_REQUIRE_GPU")) QVERIFY(host->lastFrame().gpu);
        QCOMPARE(workspace->display().mesh->epochs,std::size_t(8));
        QVERIFY(workspace->display().selection && workspace->display().selection->native.front().observation==2U);
        auto* observation=workspace->findChild<QSpinBox*>("spectrum3DObservation");
        QVERIFY(observation);
        observation->setValue(2);
        QCOMPARE(map->xIndex,1UL);
        observation->setValue(3);
        QCOMPARE(map->xIndex,2UL);
        for(std::size_t i=0;i<workspace->display().mesh->triangles.size();i+=3){
            const auto& mesh=*workspace->display().mesh;
            const auto first=mesh.native[mesh.triangles[i]].observation;
            for(std::size_t j=i+1;j<i+3;++j) QCOMPARE(mesh.native[mesh.triangles[j]].observation<5,first<5);
        }
        auto* selection=workspace->findChild<QLabel*>("spectrum3DStatus");
        QVERIFY(selection->text().contains("Observation 3"));
        auto* mode=workspace->findChild<QComboBox*>("spectrum3DMode");
        auto* projection=workspace->findChild<QComboBox*>("spectrum3DProjection");
        auto* pol=workspace->findChild<QComboBox*>("spectrum3DPolarization");
        auto* palette=workspace->findChild<QComboBox*>("spectrum3DPalette");
        QVERIFY(mode && projection && pol && palette);
        const auto previous=workspace->display().mesh;
        projection->setCurrentIndex(1);
        workspace->findChild<QDoubleSpinBox*>("spectrum3DExaggeration")->setValue(1.7);
        palette->setCurrentIndex(0);
        QCOMPARE(workspace->display().mesh,previous);
        auto* canvas=host->canvas();
        const auto center=canvas->rect().center();
        QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,center);
        QTest::mouseMove(canvas,center+QPoint(44,23));
        QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,center+QPoint(44,23));
        QVERIFY(workspace->display().camera.azimuth!=-41.);
        QCOMPARE(workspace->display().mesh,previous);
        mode->setCurrentIndex(0);
        pol->setCurrentIndex(1);
        QTRY_VERIFY(settled());
        QVERIFY(workspace->display().mesh->triangles.empty());
        map->setMapPressed(7,50);
        QVERIFY(selection->text().contains("Observation 8"));
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(workspace->exportPng(directory.filePath("waterfall.png")));
        QVERIFY(!QImage(directory.filePath("waterfall.png")).isNull());
        QVERIFY(map->nativeView().sampleKey(2,StokesI,0)==initial);
        QCOMPARE(map->nativeView().record(2).flux[StokesI][95],value);
        window.display_dynamic_spectrum();
        QVERIFY(!workspace->isVisible());
        window.displaySpectrum3D();
        QVERIFY(workspace->isVisible());
        QTRY_VERIFY(settled());
        QCOMPARE(projection->currentIndex(),1);
        const auto controls=workspace->findChildren<QPushButton*>();
        const auto reset=std::find_if(controls.begin(),controls.end(),[](auto* control){
            return control->text()==QObject::tr("Reset camera");
        });
        QVERIFY(reset!=controls.end());
        (*reset)->click();
        const auto pickAndCompare=[&]{
            auto* active=host->canvas();
            QPoint point;
            std::optional<spectrum3d::NativePoint> native;
            for(int y=active->height()/4;y<active->height()*3/4 && !native;y+=12){
                for(int x=active->width()/4;x<active->width()*3/4 && !native;x+=12){
                    point={x,y};
                    native=rt4plot::pickSpectrum(workspace->display(),active->size(),point);
                }
            }
            QVERIFY(native.has_value());
            QTest::mouseClick(active,Qt::LeftButton,Qt::NoModifier,point);
            QCOMPARE(std::size_t(map->xIndex),native->observation);
            QCOMPARE(std::size_t(map->yIndex),native->channel);
        };
        pickAndCompare();
        mode->setCurrentIndex(1);
        QTRY_VERIFY(settled());
        pickAndCompare();
        for (auto polarization : {Lhc,Rhc}) {
            pol->setCurrentIndex(polarization);
            QTRY_VERIFY(settled());
            const auto epoch=std::size_t(map->xIndex);
            const auto channel=std::size_t(map->yIndex);
            const auto amplitude=map->nativeView().record(epoch).flux[polarization][channel];
            QVERIFY(selection->text().contains(pol->currentText()));
            QVERIFY(selection->text().contains(QString::number(amplitude,'g',10)));
        }
        map->setObservationGapDisplay(GapDisplayMode::Markers,10.);
        QTRY_VERIFY(settled());
        QVERIFY(!workspace->display().gaps.empty());
        const auto markerMesh=workspace->display().mesh;
        map->setObservationGapDisplay(GapDisplayMode::Disabled,10.);
        QVERIFY(workspace->display().gaps.empty());
        QCOMPARE(workspace->display().mesh,markerMesh);
        map->setObservationGapDisplay(GapDisplayMode::Masked,10.);
        QTRY_VERIFY(settled());
        const auto capture=qEnvironmentVariable("RT4SVPP_E6_SCREENSHOTS");
        if (!capture.isEmpty()) {
            QVERIFY(QDir().mkpath(capture));
            const auto captureMode=[&](const QString& name){
                for (int kind : {0,1}) {
                    mode->setCurrentIndex(kind);
                    pol->setCurrentIndex(kind?0:1);
                    projection->setCurrentIndex(kind?0:1);
                    workspace->findChild<QCheckBox*>("spectrum3DWireframe")->setChecked(kind!=0);
                    QTRY_VERIFY(settled());
                    for (bool dark : {true,false}) {
                        window.set_dark_mode(dark);
                        QCoreApplication::processEvents();
                        const auto filename=QString("%1-%2-%3").arg(name,kind?"surface":"waterfall",dark?"dark":"light");
                        QVERIFY(window.grab().save(QDir(capture).filePath(filename+".png")));
                        QVERIFY(workspace->exportPng(QDir(capture).filePath(filename+"-export.png")));
                    }
                }
            };
            captureMode("synthetic");
            const auto observed=qEnvironmentVariable("RT4SVPP_E6_OBSERVATIONS");
            if(!observed.isEmpty()){
                spectral_container replacement;
                replacement.setStoragePreference(StoragePreference::ExactLazy);
                replacement.load({observed.toStdString()});
                workspace->clearDataset();
                map->clearDataset();
                *map->dataTable=std::move(replacement);
                map->firstPlotOnDynamicSpectrum();
                map->setObservationGapDisplay(GapDisplayMode::Masked,20.);
                workspace->refreshDataset();
                QTRY_VERIFY(settled());
                QVERIFY(!map->nativeView().temporalCoverage().gaps().empty());
                captureMode("cepheus-a");
                const auto& coverage=map->nativeView().temporalCoverage();
                const auto gap=std::find_if(coverage.gaps().begin(),coverage.gaps().end(),[&](const auto& item){
                    return item.rightEpoch>36 && item.rightEpoch+36<coverage.centers().size();
                });
                QVERIFY(gap!=coverage.gaps().end());
                const auto target=coverage.representatives()[gap->rightEpoch-14];
                const auto& record=map->nativeView().record(target);
                std::size_t peak=0;
                for(std::size_t n=1;n<record.flux[StokesI].size();++n)
                    if(record.flux[StokesI][n]>record.flux[StokesI][peak])peak=n;
                const double velocity=record.velocityKmPerSecond[peak];
                const double spacing=std::abs(record.velocityKmPerSecond[2]-record.velocityKmPerSecond[1]);
                const rt4plot::Range x{velocity-14*spacing,velocity+14*spacing};
                const rt4plot::Range y{coverage.centers()[gap->rightEpoch-32],coverage.centers()[gap->rightEpoch+32]};
                window.display_dynamic_spectrum();
                map->setPhysicalViewport(x,y);
                QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(capture).filePath("cepheus-a-shared-dynamic.png")));
                window.displaySpectrum3D();
                map->setMapPressed(target,peak);
                mode->setCurrentIndex(1);
                pol->setCurrentIndex(0);
                QTRY_VERIFY(settled());
                QCOMPARE(workspace->display().mesh->detail,spectrum3d::Detail::Native);
                QCOMPARE(workspace->display().mesh->represented,std::size_t(65));
                QVERIFY(workspace->display().mesh->pairs<64 && workspace->display().mesh->pairs>0);
                for(bool dark:{true,false}) {
                    window.set_dark_mode(dark);
                    QCoreApplication::processEvents();
                    const auto name=QString("cepheus-a-shared-surface-%1").arg(dark?"dark":"light");
                    QVERIFY(window.grab().save(QDir(capture).filePath(name+".png")));
                    QVERIFY(workspace->exportPng(QDir(capture).filePath(name+"-export.png")));
                }
            }
        }
        workspace->clearDataset();
        QCOMPARE(workspace->workingBytes(),std::size_t(0));
        QVERIFY(!workspace->display().mesh);
    }

    void liveFpsCounter()
    {
        using namespace rt4plot;
        body window;window.resize(1300,850);window.show();
        auto* view=window.dynspecWidget;
        *view->dataTable=gpu_test::synthetic(60,128,false,12345,1);
        window.display_dynamic_spectrum();
        auto& manager=view->heatMapPlot->resources();
        auto* label=window.findChild<QLabel*>("renderingFps");
        auto* selector=window.findChild<QComboBox*>("renderingBackendSelector");
        QVERIFY(label&&selector&&label->isVisible());
        selector->setCurrentIndex(2);
        QTRY_VERIFY(manager.primaryFrameActivity().name=="Dynamic Spectrum");
        auto exercise=[&]{
            const auto start=manager.primaryFrameActivity();
            for(int i=0;i<24;++i){view->setMapPressed(i%60,30+i%5);QTest::qWait(25);}
            const auto end=manager.primaryFrameActivity();
            QVERIFY(end.count>start.count);
            QTRY_VERIFY(label->text().contains(" FPS"));
        };
        QTRY_VERIFY(!manager.primaryFrameActivity().swapEvents);
        exercise();QVERIFY(label->toolTip().contains("software paint"));
        QTRY_COMPARE_WITH_TIMEOUT(label->text(),QString("Idle"),3000);
        const auto quiet=manager.primaryFrameActivity().count;
        QTest::qWait(400);QCOMPARE(manager.primaryFrameActivity().count,quiet);
        const auto old=manager.primaryFrameActivity().surface;
        window.open_rms_section_slot();
        QTRY_VERIFY(manager.primaryFrameActivity().surface!=old);
        QTRY_VERIFY(label->toolTip().contains("RMS"));
        QTRY_COMPARE_WITH_TIMEOUT(label->text(),QString("Idle"),3000);
        window.display_dynamic_spectrum();
        selector->setCurrentIndex(1);
        const bool native=QApplication::platformName()!="offscreen"&&QApplication::platformName()!="minimal";
        if(native){
            QTRY_COMPARE_WITH_TIMEOUT(view->renderHost()->diagnostics().actual,ActualBackend::GPU,10000);
            QTRY_VERIFY(manager.primaryFrameActivity().swapEvents);
            exercise();QVERIFY(label->toolTip().contains("frameSwapped"));
            QTRY_COMPARE_WITH_TIMEOUT(label->text(),QString("Idle"),3000);
        }
        selector->setCurrentIndex(2);
        QTRY_VERIFY(!manager.primaryFrameActivity().swapEvents);
        auto* button=window.findChild<QToolButton*>("renderingDiagnosticsButton");QVERIFY(button);button->click();
        auto* setting=window.findChild<QCheckBox*>("renderingShowFps");QVERIFY(setting&&setting->isChecked());
        setting->setChecked(false);QVERIFY(label->isHidden());QCOMPARE(QSettings("NCU","RT4SV++").value("Rendering/showFps").toBool(),false);
        setting->setChecked(true);QVERIFY(label->isVisible());QCOMPARE(label->text(),QString("Idle"));
    }

    void noiseEstimatorHistoryAndCache()
    {
        auto session = Session::fromArguments(CliOptions{});
        session.options.inputFiles = {QDir(fixtures_).absoluteFilePath(earlyFixture).toStdString()};
        spectral_container data;
        session.load(data);
        QCOMPARE(data.noiseEstimator(), NoiseEstimator::Clipped);
        const auto snapshot = data.averageOverVelocity(100, 105);
        QCOMPARE(snapshot.noiseEstimator, NoiseEstimator::Clipped);
        const auto before = data.integrationResult(100, 105);
        const auto beforeRev = data.dataRevision();
        const auto sample = data.observation(0).flux[StokesI][101];
        data.setNoiseConfiguration(data.rmsWindows(), NoiseEstimator::LegacyRms, false);
        const auto legacy = data.integrationResult(100, 105);
        QCOMPARE(legacy->flux.get(), before->flux.get());
        QVERIFY(legacy->errors != before->errors);
        QCOMPARE(data.dataRevision().flux, beforeRev.flux);
        QVERIFY(data.dataRevision().rms != beforeRev.rms);
        QCOMPARE(snapshot.noiseEstimator, NoiseEstimator::Clipped);
        data.setNoiseConfiguration({100, 100, 400, 400}, NoiseEstimator::Pooled);
        QVERIFY(std::isnan(data.observation(0).rms[StokesI]));
        QCOMPARE(data.observation(0).flux[StokesI][101], sample);

        session.options.integralModel = IntegralModel::Hanning;
        session_history::record(session);
        QSettings settings("NCU", "RT4SV++");
        auto root = QJsonDocument::fromJson(settings.value("Sessions/history").toByteArray()).object();
        auto entries = root.value("entries").toArray();
        QVERIFY(!entries.isEmpty());
        auto entry = entries[0].toObject();
        QCOMPARE(session_history::read().front().options.integralModel, IntegralModel::Hanning);
        entry.remove("integralModel");
        entry.remove("noiseEstimator");
        entries[0] = entry;
        root.insert("entries", entries);
        settings.setValue("Sessions/history", QJsonDocument(root).toJson());
        const auto restored = session_history::read();
        QVERIFY(!restored.empty());
        QCOMPARE(restored.front().options.noiseEstimator, NoiseEstimator::LegacyRms);
        spectral_container restoredData;
        auto historical = restored.front();
        historical.load(restoredData);
        QCOMPARE(restoredData.integralModel(), IntegralModel::Independent);
        QCOMPARE(restoredData.observation(0).rms[StokesI],
                 spectral_analysis::rms(restoredData.observation(0).flux[StokesI], restoredData.rmsWindows(),
                                        NoiseEstimator::LegacyRms));
    }

    void sharedObservationSelection()
    {
        body window;
        window.resize(1420,910);
        window.show();
        auto* map=window.dynspecWidget;
        auto* rms=window.rms_sec_w;
        auto records=gpu_test::synthetic(14,256,false,2935,1,true).observations();
        for(std::size_t i=0;i<records.size();++i){
            records[i].mjd=60000.+i+(i>=8?45.:0.);
            records[i].systemTemperature=30.+i;
        }
        records[2].mjd=records[1].mjd;
        records[2].systemTemperature=records[1].systemTemperature;
        records[2].rms=records[1].rms;
        records[4].systemTemperature=NAN;
        records[4].flux[StokesI].edit([](auto& values){values[126]=NAN;});
        auto& table=*map->dataTable;
        table=spectral_container(std::move(records));
        window.display_dynamic_spectrum();
        map->setObservationGapDisplay(GapDisplayMode::Masked,10.);
        QTRY_VERIFY(map->renderHost()->lastFrame().complete && !map->renderHost()->hasPendingFrame());
        if(qEnvironmentVariableIsSet("RT4SVPP_E8_REQUIRE_GPU"))QTRY_VERIFY(map->renderHost()->lastFrame().gpu);
        auto mapFrame=map->renderHost()->lastFrame().frame;
        const auto initialMap=map->physicalViewport();
        auto* mapPlot=map->heatMapPlot;
        const int centerChannel=int(table.observation(6).velocityKmPerSecond.size()/2);
        const double centerVelocity=table.observation(6).velocityKmPerSecond[centerChannel];
        const QPoint mapPoint(qRound(mapPlot->xAxis->coordToPixel(table.observation(6).mjd)),
                              qRound(mapPlot->yAxis->coordToPixel(centerVelocity)));
        QTest::mouseClick(mapPlot->host()->canvas(),Qt::LeftButton,Qt::NoModifier,mapPoint);
        QCOMPARE(map->xIndex,6UL);
        QTRY_VERIFY(!map->renderHost()->hasPendingFrame() && !map->spectrumPlot->host()->hasPendingFrame());
        const auto mapResources=map->heatMapPlot->resources().counters();
        mapFrame=map->renderHost()->lastFrame().frame;
        QSignalSpy changes(map,&heat_map_widget::observationSelectionChanged);
        map->setMapPressed(2,centerChannel);
        QTRY_VERIFY(map->renderHost()->lastFrame().frame!=mapFrame && map->renderHost()->lastFrame().complete);
        QCOMPARE(map->renderHost()->lastFrame().mapRasterBuilds,std::size_t(0));
        QTRY_VERIFY(!map->spectrumPlot->host()->hasPendingFrame());
        QCOMPARE(map->heatMapPlot->resources().counters().sampleUploads,mapResources.sampleUploads);
        QCOMPARE(map->heatMapPlot->resources().counters().axisUploads,mapResources.axisUploads);
        QVERIFY(!window.findChild<Spectrum3DWidget*>());
        QCOMPARE(changes.size(),1);
        map->setMapPressed(2,10);
        QCOMPARE(changes.size(),1);
        window.open_rms_section_slot();
        QTRY_VERIFY(rms->displayedIntegration());
        QTRY_VERIFY(rms->intVsTime->host()->lastFrame().complete);
        auto* chooser=rms->findChild<QPushButton*>("diagnosticChooseObservation");
        const auto selectedNumber=[&]{const auto selected=rms->selectedObservation();return selected?int(selected->epoch)+1:0;};
        auto* go=rms->findChild<QPushButton*>("diagnosticGoToObservation");
        QVERIFY(chooser && go);
        QCOMPARE(selectedNumber(),3);
        QCOMPARE(rms->RmsVsTime->graph(0)->selection().index,2);
        QCOMPARE(rms->tsysVsTime->graph(0)->selection().index,2);
        QCOMPARE(rms->intVsTime->graph(0)->selection().index,2);
        const auto click=[](rt4plot::Chart* plot,double x,double y){
            const auto p=QPoint(qRound(plot->xAxis->coordToPixel(x)),qRound(plot->yAxis->coordToPixel(y)));
            QTest::mouseClick(plot->host()->canvas(),Qt::LeftButton,Qt::NoModifier,p);
        };
        auto* rmsPlot=rms->RmsVsTime;
        auto* tsys=rms->tsysVsTime;
        auto* flux=rms->intVsTime;
        rms->setObservationSeries(*rmsPlot->graph(0),[&](std::size_t epoch){
            return epoch==4?std::numeric_limits<double>::quiet_NaN():table.observation(epoch).rms[StokesI];
        });
        rmsPlot->replot();
        if(qEnvironmentVariableIsSet("RT4SVPP_E8_REQUIRE_GPU"))
            QTRY_VERIFY(rmsPlot->host()->lastFrame().gpu && tsys->host()->lastFrame().gpu && flux->host()->lastFrame().gpu);
        const auto timeRange=rmsPlot->xAxis->range(),rmsRange=rmsPlot->yAxis->range();
        const auto integral=rms->displayedIntegration();
        const auto revision=rmsPlot->graph(0)->data()->revision();
        const auto lcs=map->lcsPlot->graph(0)->data()->revision();
        const auto integration=table.integrationMetrics();
        const auto resources=map->heatMapPlot->resources().counters();
        const auto velocity=map->requestedVelocity();
        const auto second=table.observation(2).mjd;
        click(tsys,second,table.observation(2).systemTemperature);
        QCOMPARE(selectedNumber(),3); // Exact overlap keeps the selected duplicate.
        QCOMPARE(changes.size(),1);
        QTimer::singleShot(0,rms,[&]{
            auto* dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QCOMPARE(dialog->intValue(),3);
            dialog->setIntValue(2);
            dialog->accept();
        });
        chooser->click();
        QCOMPARE(map->xIndex,1UL);
        QCOMPARE(rmsPlot->graph(0)->selection().index,1);
        rms->selectObservationNumber(5);
        QCOMPARE(map->xIndex,4UL);
        QVERIFY(rmsPlot->graph(0)->selection().empty());
        QVERIFY(tsys->graph(0)->selection().empty());
        QVERIFY(flux->graph(0)->selection().empty());
        click(tsys,table.observation(4).mjd,tsys->yAxis->range().center());
        QCOMPARE(map->xIndex,4UL); // No invented measurement.
        const auto subset=std::make_shared<const Rms_sec_widget::ObservationIndices>(
            Rms_sec_widget::ObservationIndices{1,2,6,9,12});
        rms->setObservationSeries(*tsys->graph(0),[&](std::size_t i){return table.observation(i).systemTemperature;},subset);
        tsys->replot();
        click(tsys,table.observation(6).mjd,table.observation(6).systemTemperature);
        QCOMPARE(map->xIndex,6UL);
        QCOMPARE(tsys->graph(0)->selection().index,2);
        QCOMPARE(rmsPlot->graph(0)->selection().index,6);
        QCOMPARE(flux->graph(0)->selection().index,6);
        const auto fluxPoint=flux->graph(0)->data()->at(11);
        click(flux,fluxPoint.key,fluxPoint.value);
        QCOMPARE(map->xIndex,11UL);
        QVERIFY(tsys->graph(0)->selection().empty());
        const auto rmsPoint=rmsPlot->graph(0)->data()->at(9);
        click(rmsPlot,rmsPoint.key,rmsPoint.value);
        QCOMPARE(map->xIndex,9UL);
        click(tsys,60024.,tsys->yAxis->range().center()); // Masked time gap.
        QCOMPARE(map->xIndex,9UL);
        QTRY_VERIFY(!rmsPlot->host()->hasPendingFrame() && !tsys->host()->hasPendingFrame() && !flux->host()->hasPendingFrame());
        const auto settledResources=map->heatMapPlot->resources().counters();
        for(int i=1;i<=14;++i)rms->selectObservationNumber(i);
        QCOMPARE(changes.size(),20);
        QCOMPARE(map->xIndex,13UL);
        QTRY_VERIFY(!rmsPlot->host()->hasPendingFrame() && !tsys->host()->hasPendingFrame() && !flux->host()->hasPendingFrame());
        QCOMPARE(map->requestedVelocity(),velocity);
        QCOMPARE(rms->displayedIntegration(),integral);
        QCOMPARE(table.integrationMetrics().started,integration.started);
        QCOMPARE(table.integrationMetrics().completed,integration.completed);
        QCOMPARE(rmsPlot->graph(0)->data()->revision(),revision);
        QCOMPARE(map->lcsPlot->graph(0)->data()->revision(),lcs);
        const auto after=map->heatMapPlot->resources().counters();
        QCOMPARE(after.sampleUploads,resources.sampleUploads);
        QCOMPARE(after.axisUploads,resources.axisUploads);
        QCOMPARE(after.geometryBytes,settledResources.geometryBytes);
        QVERIFY(after.otherBytes-settledResources.otherBytes<64*1024); // Bounded selection decorations only.
        QVERIFY(map->physicalViewport()==initialMap);
        QCOMPARE(rmsPlot->xAxis->range(),timeRange);
        QCOMPARE(rmsPlot->yAxis->range(),rmsRange);

        rmsPlot->xAxis->setRange(60000.,60007.);
        const auto plotWidth=rmsPlot->xAxis->range().size();
        rms->selectObservationNumber(13);
        QCOMPARE(rmsPlot->xAxis->range().upper,60007.);
        go->click();
        QCOMPARE(rmsPlot->xAxis->range().size(),plotWidth);
        QVERIFY(rmsPlot->xAxis->range().contains(table.observation(12).mjd));
        QVERIFY(map->physicalViewport()==initialMap);
        const auto directory=qEnvironmentVariable("RT4SVPP_E8_SCREENSHOTS");
        if(!directory.isEmpty()){
            QVERIFY(QDir().mkpath(directory));
            for(bool dark:{true,false}){
                window.set_dark_mode(dark);
                QCoreApplication::processEvents();
                const auto shot=QDir(directory).filePath(dark?"diagnostic-selection-dark.png":"diagnostic-selection-light.png");
                QVERIFY(window.grab().save(shot));
            }
        }

        window.displaySpectrum3D();
        auto* spectrum=window.findChild<Spectrum3DWidget*>();
        QVERIFY(spectrum);
        const auto settled=[&]{return spectrum->display().mesh && !spectrum->refinementPending();};
        QTRY_VERIFY(settled());
        auto* spectrumNumber=spectrum->findChild<QSpinBox*>("spectrum3DObservation");
        auto* quality=spectrum->findChild<QComboBox*>("spectrum3DQuality");
        QCOMPARE(spectrumNumber->value(),13);
        for(int detail:{2,1}){
            quality->setCurrentIndex(detail);
            QTRY_VERIFY(settled());
            const auto mesh=spectrum->display().mesh;
            const auto jobs=spectrum->geometryJobsStarted();
            spectrumNumber->setValue(3);
            QVERIFY(rms->selectedObservation() && rms->selectedObservation()->epoch==2);
            const int ordinal=detail==2?2:4;
            rms->selectObservationNumber(ordinal);
            QCOMPARE(map->xIndex,static_cast<unsigned long>(ordinal-1));
            QCOMPARE(spectrumNumber->value(),ordinal);
            QCOMPARE(spectrum->display().mesh,mesh);
            QCOMPARE(spectrum->geometryJobsStarted(),jobs);
            QVERIFY(spectrum->display().selection && spectrum->display().selection->native.front().observation==std::size_t(ordinal-1));
        }
        auto viewport=spectrum->physicalRanges();
        viewport[0].lower+=(viewport[0].upper-viewport[0].lower)*.15;
        spectrum->setPhysicalRanges(viewport);
        QVERIFY(spectrum->refinementPending());
        rms->selectObservationNumber(7);
        QCOMPARE(spectrumNumber->value(),7);
        QCOMPARE(map->xIndex,6UL);
        QTRY_VERIFY(settled());
        QVERIFY(spectrum->display().selection && spectrum->display().selection->native.front().observation==6U);
        window.open_rms_section_slot();
        QCOMPARE(selectedNumber(),7);
    }

    void embeddedThreePanelNavigation()
    {
        body window;
        window.resize(1600,1000);
        window.show();
        auto* view=window.dynspecWidget;
        auto& data=*view->dataTable;
        const auto input=qEnvironmentVariable("RT4SVPP_EMBEDDED_INPUT");
        if (input.isEmpty()) data=gpu_test::synthetic(40,512,true,741,2,true);
        else if (QFileInfo(input).isDir()) {
            const QDir root(input);
            std::vector<std::string> files;
            for (const auto& file:root.entryList({"*.fits"},QDir::Files))
                files.push_back(root.absoluteFilePath(file).toStdString());
            data.load(files);
        } else data.load({input.toStdString()});
        QVERIFY(data.size()>=4);
        window.display_dynamic_spectrum();
        view->choosePolLHC();
        auto* map=view->heatMapPlot;
        auto* spectrum=view->spectrumPlot;
        auto* curve=view->lcsPlot;
        const auto& native=view->nativeView();
        const auto generation=native.generation();
        const auto first=input.isEmpty()?4u:0u;
        const std::size_t second=input.isEmpty()?17:data.size()-1;
        const int channel=input.isEmpty()?123:qEnvironmentVariableIntValue("RT4SVPP_EMBEDDED_CHANNEL");
        const auto v1=data.observation(first).velocityKmPerSecond[channel];
        const auto times=native.timeRange();
        view->setPhysicalViewport({v1-4,v1+4},times);
        QTest::qWait(100);
        auto click=[](rt4plot::Chart* chart,QPoint p) {
            QTest::mouseClick(chart->host()->canvas(),Qt::LeftButton,Qt::NoModifier,p);
        };
        auto mapPoint=[&](std::size_t epoch,double velocity) {
            const auto rect=map->axisRect()->rect();
            return QPoint(std::clamp(qRound(map->xAxis->coordToPixel(data.observation(epoch).mjd)),rect.left(),rect.right()),
                          qRound(map->yAxis->coordToPixel(velocity)));
        };
        const auto shots=qEnvironmentVariable("RT4SVPP_EMBEDDED_SHOTS");
        auto verify=[&](std::size_t epoch,double requested,QString name) {
            QTest::qWait(80);
            QVERIFY(map->isVisible() && spectrum->isVisible() && curve->isVisible());
            QVERIFY(!window.ssWidget->isVisible() && !window.lightCurveWidget->isVisible());
            QCOMPARE(native.generation(),generation);
            QCOMPARE(view->xIndex,epoch);
            QCOMPARE(view->requestedVelocity(),requested);
            QCOMPARE(view->selectedPolarization(),Lhc);
            const auto& obs=data.observation(epoch);
            const int bin=VelocityGrid(obs.velocityKmPerSecond).nearest(requested);
            QVERIFY(bin>=0);
            QCOMPARE(view->yIndex,std::size_t(bin));
            const auto& hit=map->scene().interaction.selection;
            QVERIFY(hit);
            QCOMPARE(hit->epoch,epoch);
            QCOMPARE(hit->mjd,obs.mjd);
            QCOMPARE(hit->velocity,obs.velocityKmPerSecond[bin]);
            QCOMPARE(hit->channel,std::size_t(bin));
            QCOMPARE(spectrum->graph(0)->native()->trace.epoch,epoch);
            QCOMPARE(spectrum->graph(0)->dataCount(),int(obs.channels.size()));
            const auto dot=spectrum->graph(1)->data()->at(0).key;
            QVERIFY(view->spectrumVline->start->key()==dot);
            QVERIFY(view->spectrumVline->end->key()==dot);
            QVERIFY(hit->velocity==dot);
            QVERIFY(view->leftLabel->text().contains("Vel: "+QString::number(dot,'f',3)+" km/s"));
            QCOMPARE(view->lcsVline->start->key(),obs.mjd);
            const auto value=obs.flux[Lhc][bin];
            QVERIFY(std::isfinite(value));
            QCOMPARE(curve->graph(1)->data()->at(0).key,obs.mjd);
            QCOMPARE(curve->graph(1)->data()->at(0).value,value);
            QCOMPARE(spectrum->graph(1)->data()->at(0).key,obs.velocityKmPerSecond[bin]);
            QCOMPARE(spectrum->graph(1)->data()->at(0).value,value);
            QVERIFY(view->leftLabel->text().contains(QString::number(obs.mjd,'f',6)));
            QVERIFY(view->leftLabel->text().contains(QString("Channel: %1\n").arg(bin+1)));
            QVERIFY(view->rightLabel->text().endsWith(QString("Number: %1").arg(epoch+1)));
            QVERIFY(view->rightLabel->text().contains("Value: "+QString::number(value,'f',3)));
            for (std::size_t i=0;i<data.size();++i) {
                const auto& row=data.observation(i);
                const int c=VelocityGrid(row.velocityKmPerSecond).nearest(requested);
                const auto point=curve->graph(0)->data()->at(i);
                QCOMPARE(point.key,row.mjd);
                if (c<0 || !std::isfinite(row.flux[Lhc][c])) QVERIFY(std::isnan(point.value));
                else QCOMPARE(point.value,row.flux[Lhc][c]);
            }
            qInfo()<<name<<data.size()<<QString::fromStdString(obs.filename)<<epoch+1
                   <<QString::number(requested,'g',15)<<bin+1<<obs.restFrequencyMHz;
            if (!shots.isEmpty()) QVERIFY(window.grab().save(shots+"/"+name+".png"));
        };
        QSignalSpy changes(view,&heat_map_widget::nativeSelectionChanged);
        click(map,mapPoint(first,v1));
        QCOMPARE(view->xIndex,first);
        QCOMPARE(view->requestedVelocity(),v1);
        const auto viewport=view->physicalViewport();
        auto axes=[&]{return std::array<rt4plot::Range,4>{spectrum->xAxis->range(),
            spectrum->yAxis->range(),curve->xAxis->range(),curve->yAxis->range()};};
        auto manualZoom=[&] {
            spectrum->xAxis->setRange(v1-3.5,v1+3.5);
            spectrum->yAxis->scaleRange(.7,spectrum->yAxis->range().center());
            // Keep the last observation inside the plot for the curve click.
            curve->xAxis->scaleRange(1.08,times.center());
            curve->yAxis->scaleRange(1.3,curve->yAxis->range().center());
            curve->replot();
            spectrum->replot();
        };
        auto selectAndRepeat=[&](rt4plot::Chart* source,QPoint pixel) {
            const auto before=axes();
            const auto count=changes.size();
            click(source,pixel);
            QCOMPARE(changes.size(),count+1);
            QCOMPARE(view->physicalViewport(),viewport);
            QCOMPARE(spectrum->xAxis->range(),viewport[0]);
            QCOMPARE(curve->xAxis->range(),viewport[1]);
            const auto fitted=axes();
            for (std::size_t i=0;i<fitted.size();++i) QVERIFY(fitted[i]!=before[i]);
            const auto spectrumRevision=spectrum->graph(0)->data()->revision();
            const auto curveRevision=curve->graph(0)->data()->revision();
            manualZoom();
            click(source,pixel);
            QCOMPARE(axes(),fitted);
            QCOMPARE(view->physicalViewport(),viewport);
            QCOMPARE(changes.size(),count+1);
            QCOMPARE(spectrum->graph(0)->data()->revision(),spectrumRevision);
            QCOMPARE(curve->graph(0)->data()->revision(),curveRevision);
        };
        verify(first,v1,"a-map");
        manualZoom();
        const auto revision=curve->graph(0)->data()->revision();
        const auto point=curve->graph(0)->data()->at(second);
        QVERIFY(std::isfinite(point.value));
        const QPoint pixel(qRound(curve->xAxis->coordToPixel(point.key)),qRound(curve->yAxis->coordToPixel(point.value)));
        QVERIFY(curve->axisRect()->rect().contains(pixel));
        selectAndRepeat(curve,pixel);
        QCOMPARE(view->xIndex,second);
        QCOMPARE(curve->graph(0)->data()->revision(),revision);
        verify(second,v1,"b-curve");
        manualZoom();
        const auto pos=QPoint(qRound(spectrum->xAxis->coordToPixel(v1+1.5)),spectrum->axisRect()->rect().center().y());
        const auto v2=spectrum->xAxis->pixelToCoord(pos.x());
        selectAndRepeat(spectrum,pos);
        QCOMPARE(view->requestedVelocity(),v2);
        QVERIFY(curve->graph(0)->data()->revision()!=revision);
        verify(second,v2,"c-spectrum");
        manualZoom();
        const auto back=mapPoint(input.isEmpty()?8:1,v1+.8);
        const int epoch=native.epochAt(map->xAxis->pixelToCoord(back.x()));
        QVERIFY(epoch>=0 && std::size_t(epoch)!=second);
        const int bin=native.channelAt(epoch,map->yAxis->pixelToCoord(back.y()));
        QVERIFY(bin>=0);
        selectAndRepeat(map,back);
        verify(epoch,data.observation(epoch).velocityKmPerSecond[bin],"d-map");
        QCOMPARE(view->physicalViewport(),viewport);
        QCOMPARE(changes.size(),4);

        const int rounds=qEnvironmentVariableIntValue("RT4SVPP_RELEASE_ROUNDS");
        if (rounds>0) {
            // Alternate real canvas clicks at opposite ends of the observation
            // series and at two velocities. Only initialization is outside timing.
            click(map,mapPoint(first,v1));
            QTest::qWait(100);
            for (int i=0;i<rounds;++i) {
                const auto row=curve->graph(0)->data()->at(i%2 ? first : second);
                QVERIFY(std::isfinite(row.value));
                // With the full time range fitted, the final MJD can round
                // one pixel beyond the inclusive right edge of the canvas.
                const auto rect=curve->axisRect()->rect();
                const QPoint p(std::clamp(qRound(curve->xAxis->coordToPixel(row.key)),rect.left(),rect.right()),
                               qRound(curve->yAxis->coordToPixel(row.value)));
                const auto target=light_curve_plot::pick(*curve,p);
                QVERIFY(target && target->epoch!=view->xIndex);
                const double previous=view->requestedVelocity();
                measurePreviewRelease(*view,curve,p);
                QCOMPARE(view->xIndex,target->epoch);
                QCOMPARE(view->requestedVelocity(),previous);
                const auto selected=view->xIndex;
                const QPoint q(qRound(spectrum->xAxis->coordToPixel(i%2 ? v1 : v1+1.5)),pos.y());
                const double velocity=spectrum->xAxis->pixelToCoord(q.x());
                measurePreviewRelease(*view,spectrum,q);
                QCOMPARE(view->xIndex,selected);
                QCOMPARE(view->requestedVelocity(),velocity);
            }
        }
    }

    void embeddedNativeCoverageAndTies()
    {
        std::vector<Observation> rows(7);
        const double times[]={0,1,1,2,3,5,5};
        for (std::size_t i=0;i<rows.size();++i) {
            auto& row=rows[i];
            row.mjd=59000+times[i];
            row.filename=std::to_string(i);
            row.source="preview";
            row.channels=SharedAxis({1,2,3,4,5});
            row.velocityKmPerSecond=i==2 ? SharedAxis({4,2,0,-2,-4}) :
                i==4 ? SharedAxis({9,10,11,12,13}) : SharedAxis({-2,-1,0,1,2});
            row.rms.fill(.25);
            for (std::size_t p=0;p<polarizationCount;++p) {
                std::vector<double> values(5,2.*(std::min<std::size_t>(i,5)+1)+p);
                values[0]=2.; // Common normalization window in native channel 1.
                if (i==3) values[3]=NAN;
                row.flux[p]=SampleRow(std::move(values));
            }
        }
        spectral_container data(std::move(rows));
        data.setNormalizationCoeffs(1,1);
        heat_map_widget view(&data);
        view.resize(1450,900);
        view.show();
        view.normalizationB=true;
        view.firstPlotOnDynamicSpectrum();
        auto* spectrum=view.spectrumPlot;
        auto* curve=view.lcsPlot;
        QTest::qWait(80);
        QSignalSpy changes(&view,&heat_map_widget::nativeSelectionChanged);
        auto clickVelocity=[&](double v) {
            const QPoint point(qRound(spectrum->xAxis->coordToPixel(v)),spectrum->axisRect()->rect().center().y());
            const double requested=spectrum->xAxis->pixelToCoord(point.x());
            QTest::mouseClick(spectrum->host()->canvas(),Qt::LeftButton,Qt::NoModifier,point);
            QCOMPARE(view.requestedVelocity(),requested);
        };
        clickVelocity(10.3);
        QVERIFY(!view.hasSelectedChannel());
        QCOMPARE(view.spectrumVline->start->key(),view.requestedVelocity());
        QVERIFY(view.leftLabel->text().contains("Unavailable"));
        QVERIFY(view.rightLabel->text().contains("Unavailable"));
        QVERIFY(curve->graph(1)->data()->empty() && spectrum->graph(1)->data()->empty());
        QCOMPARE(curve->graph(0)->data()->at(4).value,5.);
        clickVelocity(.73);
        curve->yAxis->setRange(0,8);
        curve->replot();
        const double stable=view.requestedVelocity();
        QCOMPARE(view.yIndex,3UL);
        QVERIFY(std::isnan(curve->graph(0)->data()->at(3).value));
        QVERIFY(std::isnan(curve->graph(0)->data()->at(4).value));
        auto clickPoint=[&](double day,double amplitude) {
            const QPoint pixel(qRound(curve->xAxis->coordToPixel(59000+day)),
                               qRound(curve->yAxis->coordToPixel(amplitude)));
            QVERIFY(curve->axisRect()->rect().contains(pixel));
            QTest::mouseClick(curve->host()->canvas(),Qt::LeftButton,Qt::NoModifier,pixel);
        };
        const auto manualAmplitude=curve->yAxis->range();
        clickPoint(2,4); // Missing sample.
        clickPoint(3,5); // No velocity coverage.
        clickPoint(4,3); // Gap.
        clickPoint(5,6); // Two indistinguishable measurements.
        QCOMPARE(curve->yAxis->range(),manualAmplitude);
        QCOMPARE(changes.size(),2);
        for (auto pol:{StokesI,StokesV,Lhc,Rhc}) {
            if (pol==StokesV) view.choosePolV();
            if (pol==Lhc) view.choosePolLHC();
            if (pol==Rhc) view.choosePolRHC();
            QTest::qWait(40);
            for (unsigned long epoch:{2UL,1UL}) {
                clickPoint(1,epoch+1+int(pol)*.5);
                QCOMPARE(view.xIndex,epoch);
                QCOMPARE(view.yIndex,epoch==2 ? 2UL : 3UL);
                QCOMPARE(view.requestedVelocity(),stable);
                const auto center=data.observation(epoch).velocityKmPerSecond[view.yIndex];
                QVERIFY(center!=stable);
                QVERIFY(view.spectrumVline->start->key()==center);
                QVERIFY(spectrum->graph(1)->data()->at(0).key==center);
                QVERIFY(view.heatMapPlot->scene().interaction.selection->velocity==center);
                QCOMPARE(view.selectedPolarization(),pol);
                QVERIFY(view.normalizationB);
                QCOMPARE(spectrum->graph(1)->data()->at(0).value,epoch+1+int(pol)*.5);
            }
        }
    }

    void embeddedPreviewGesturesAndReload()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        copyFixture(earlyFixture,directory.filePath("first.fits"));
        copyFixture(nextFixture,directory.filePath("second.fits"));
        copyFixture(lateFixture,directory.filePath("third.fits"));
        body window;
        window.resize(1400,900);
        window.show();
        auto session=definition(directory.path(),InputType::Files,{"first.fits","second.fits","third.fits"});
        session.options.flaggedFile="flags.dat";
        QVERIFY(put(directory.filePath("flags.dat"),{}));
        emit window.findChild<WelcomeWidget*>()->sessionRequested(session);
        auto* view=window.dynspecWidget;
        auto* spectrum=view->spectrumPlot;
        auto* curve=view->lcsPlot;
        QTest::qWait(80);
        QSignalSpy changes(view,&heat_map_widget::nativeSelectionChanged);
        for (auto* chart:{spectrum,curve}) {
            auto* canvas=chart->host()->canvas();
            const auto center=chart->axisRect()->rect().center();
            const auto end=center+QPoint(36,24);
            const auto before=chart->xAxis->range();
            QTest::mouseClick(canvas,Qt::RightButton,Qt::NoModifier,center);
            QTest::mouseClick(canvas,Qt::LeftButton,Qt::ShiftModifier,center);
            QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,center);
            QTest::mouseMove(canvas,end);
            QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,end);
            QVERIFY(chart->xAxis->range()!=before);
            QWheelEvent wheel(center,canvas->mapToGlobal(center),QPoint(),QPoint(0,120),
                              Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QCoreApplication::sendEvent(canvas,&wheel);
            QVERIFY(chart->xAxis->range().span()<before.span());
        }
        QCOMPARE(changes.size(),0);
        const auto generation=view->nativeView().generation();
        auto clickLast=[&] {
            auto* series=curve->graph(0);
            const auto point=series->data()->at(series->dataCount()-1);
            const QPoint p(qRound(curve->xAxis->coordToPixel(point.key)),qRound(curve->yAxis->coordToPixel(point.value)));
            QVERIFY(curve->axisRect()->rect().contains(p));
            QTest::mouseClick(curve->host()->canvas(),Qt::LeftButton,Qt::NoModifier,p);
        };
        view->resetHeatMap();
        QTest::qWait(60);
        clickLast();
        QCOMPARE(view->xIndex,2UL);
        QVERIFY(put(directory.filePath("flags.dat"),"second.fits\n"));
        window.reload_slot();
        QVERIFY(view->nativeView().generation()!=generation);
        QCOMPARE(view->nativeView().size(),std::size_t(2));
        QCOMPARE(view->xIndex,0UL);
        clickLast();
        QCOMPARE(view->xIndex,1UL);
        QCOMPARE(view->dataTable->observation(view->xIndex).filename,std::string("third.fits"));
    }

    void linkedSpectrumSelection()
    {
        body window;
        window.resize(1500,950);
        window.show();
        auto* map=window.dynspecWidget;
        auto& data=*map->dataTable;
        const auto archive=qEnvironmentVariable("RT4SVPP_SELECTION_INPUT");
        if (archive.isEmpty()) data=gpu_test::synthetic(64,512,true,124,2,true);
        else if (QFileInfo(archive).isDir()) {
            const QDir root(archive);
            std::vector<std::string> paths;
            for (const auto& file:root.entryList({"*.fits"},QDir::Files))
                paths.push_back(root.absoluteFilePath(file).toStdString());
            data.load(paths);
        } else data.load({archive.toStdString()});
        QVERIFY(data.size()>=3);
        window.display_dynamic_spectrum();
        map->choosePolLHC();
        const auto channel=qEnvironmentVariableIntValue("RT4SVPP_SELECTION_CHANNEL");
        map->setMapPressed(0,channel ? channel : data.observation(0).channels.size()/2+4);
        const auto velocity=map->requestedVelocity();
        const auto generation=map->nativeView().generation();
        auto ranges=map->physicalViewport();
        ranges[0].lower+=ranges[0].span()*.05;
        map->setPhysicalViewport(ranges[0],ranges[1]);
        const auto camera=map->physicalViewport();
        const auto target=archive.isEmpty()?std::size_t(17):data.size()-1;
        auto* lc=window.lightCurveWidget;
        lc->addCurve(map->selectedLightCurve(),Lhc);
        window.openLightCurveA->trigger();
        auto* plot=lc->plot;
        auto* graph=plot->graph(0);
        const auto sample=graph->data()->at(target);
        QVERIFY(std::isfinite(sample.value));
        const auto radius=archive.isEmpty()?.04:std::max(.01,(sample.key-data.observation(target-1).mjd)*2);
        plot->xAxis->setRange(sample.key-radius,sample.key+radius);
        plot->replot();
        QTest::qWait(80);
        const auto x=plot->xAxis->range();
        const auto p=QPointF(plot->xAxis->coordToPixel(sample.key),plot->yAxis->coordToPixel(sample.value)).toPoint();
        QVERIFY(plot->axisRect()->rect().contains(p));
        QSignalSpy changes(map,&heat_map_widget::nativeSelectionChanged);
        const auto revision=map->lcsPlot->graph(0)->data()->revision();
        const auto click=[&]{QTest::mouseClick(plot->host()->canvas(),Qt::LeftButton,Qt::NoModifier,p);};
        click();
        QCOMPARE(map->xIndex,target);
        QCOMPARE(changes.size(),1);
        QTest::mouseDClick(plot->host()->canvas(),Qt::LeftButton,Qt::NoModifier,p);
        QTest::mouseClick(plot,Qt::RightButton,Qt::NoModifier,p);
        QTest::mousePress(plot,Qt::LeftButton,Qt::NoModifier,p-QPoint(40,40));
        QTest::mouseRelease(plot,Qt::LeftButton,Qt::NoModifier,p);
        QCOMPARE(map->xIndex,target);
        QCOMPARE(changes.size(),1);
        QCOMPARE(map->requestedVelocity(),velocity);
        QCOMPARE(map->lcsPlot->graph(0)->data()->revision(),revision);
        QCOMPARE(graph->selection().index,int(target));
        QCOMPARE(plot->xAxis->range(),x);
        QCOMPARE(window.rms_sec_w->selectedObservation(),map->selectedObservation());
        QVERIFY(lc->isVisible());
        const auto screenshots=qEnvironmentVariable("RT4SVPP_SELECTION_SHOTS");
        if (!screenshots.isEmpty()) QVERIFY(window.grab().save(screenshots+"/curve.png"));
        qInfo()<<"admitted"<<data.size()<<"from"<<QString::fromStdString(data.observation(0).filename)
               <<"to"<<QString::fromStdString(data.observation(target).filename)
               <<"velocity"<<QString::number(velocity,'g',14)<<"native channel"<<map->yIndex+1;
        window.display_single_spectrum();
        auto* spectrum=window.ssWidget->SingleSpectrumWidget;
        QTest::qWait(80);
        QCOMPARE(spectrum->graphCount(),1);
        QCOMPARE(spectrum->graph(0)->native()->trace.epoch,target);
        QCOMPARE(spectrum->graph(0)->native()->trace.pol,Lhc);
        spectrum->xAxis->scaleRange(.8,spectrum->xAxis->range().center());
        spectrum->replot();
        const auto zoom=spectrum->xAxis->range();
        const auto position=spectrum->axisRect()->rect().center()+QPoint(28,0);
        const double requested=spectrum->xAxis->pixelToCoord(position.x());
        QTest::mouseClick(spectrum->host()->canvas(),Qt::LeftButton,Qt::NoModifier,position);
        QCOMPARE(map->requestedVelocity(),requested);
        QCOMPARE(changes.size(),2);
        QCOMPARE(map->xIndex,target);
        QCOMPARE(spectrum->xAxis->range(),zoom);
        QVERIFY(window.ssWidget->isVisible());
        QVERIFY(map->lcsPlot->graph(0)->data()->revision()!=revision);
        QCOMPARE(map->selectedLightCurve().centralVelocity,requested);
        QCOMPARE(graph->data()->at(target).value,sample.value);
        if (!screenshots.isEmpty()) QVERIFY(window.grab().save(screenshots+"/spectrum.png"));
        window.display_dynamic_spectrum();
        QTest::qWait(100);
        QCOMPARE(map->physicalViewport(),camera);
        QCOMPARE(map->selectedPolarization(),Lhc);
        const auto& hit=map->heatMapPlot->scene().interaction.selection;
        QVERIFY(hit);
        QCOMPARE(hit->epoch,target);
        QCOMPARE(hit->velocity,data.observation(target).velocityKmPerSecond[hit->channel]);
        QCOMPARE(hit->channel,std::size_t(VelocityGrid(data.observation(target).velocityKmPerSecond).nearest(requested)));
        qInfo()<<"spectrum click"<<QString::number(requested,'g',14)<<"channel"<<hit->channel+1;
        if (!screenshots.isEmpty()) QVERIFY(window.grab().save(screenshots+"/map.png"));
        auto* dynamic=map->heatMapPlot;
        const auto rect=dynamic->axisRect()->rect();
        const auto center=QPoint(rect.left()+rect.width()/4,rect.center().y());
        QTest::mouseClick(dynamic->host()->canvas(),Qt::LeftButton,Qt::NoModifier,center);
        QVERIFY(map->xIndex!=target);
        QCOMPARE(graph->selection().index,int(map->xIndex));
        const auto reverse=map->xIndex;
        window.display_single_spectrum();
        QCOMPARE(spectrum->graph(0)->native()->trace.epoch,std::size_t(reverse));
        QCOMPARE(spectrum->xAxis->range(),zoom);
        window.openLightCurveA->trigger();
        map->selectVelocity(2.4);
        const auto stable=map->requestedVelocity();
        QElapsedTimer timer;
        timer.start();
        for (int i=0;i<100;++i) {
            const auto epoch=std::size_t(i)%data.size();
            map->selectObservation({generation,epoch});
            QCOMPARE(map->requestedVelocity(),stable);
            const auto bin=VelocityGrid(data.observation(epoch).velocityKmPerSecond).nearest(stable);
            QCOMPARE(map->hasSelectedChannel(),bin>=0);
            if (bin>=0) QCOMPARE(map->yIndex,std::size_t(bin));
            else QVERIFY(!hit);
        }
        qInfo()<<"100 observation updates including assertions, before paint (ms)"<<timer.nsecsElapsed()/1e6;
    }

    void linkedCurveProvenance()
    {
        body window;
        window.resize(1500,950);
        window.show();
        auto* map=window.dynspecWidget;
        auto& data=*map->dataTable;
        data=gpu_test::synthetic(120,512,false,555,2);
        window.display_dynamic_spectrum();
        map->setMapPressed(0,256);
        auto* lc=window.lightCurveWidget;
        auto curve=map->selectedLightCurve();
        // Non-contiguous, reordered and duplicate-time source with an exact overlap.
        auto& rows=curve.epochs;
        rows={rows[11],rows[10],rows[22],rows[37],rows[36]};
        for (int i=0;i<5;++i) rows[i].flux[StokesI]=i<3?i:4;
        rows[2].flux[StokesI]=NAN;
        lc->addCurve(curve,StokesI);
        window.openLightCurveA->trigger();
        auto* plot=lc->plot;
        QTest::qWait(80);
        auto pixel=[](rt4plot::Chart* c,rt4plot::Point point){
            return QPointF(c->xAxis->coordToPixel(point.key),c->yAxis->coordToPixel(point.value));};
        auto* graph=plot->graph(0);
        const auto pick=[&](QPointF pos){return light_curve_plot::pick(*plot,pos);};
        const auto hit=pixel(plot,graph->data()->at(0));
        QVERIFY(pick(hit) && pick(hit)->epoch==11);
        QVERIFY(!pick(pixel(plot,graph->data()->at(3))));
        QVERIFY(!pick(pixel(plot,{rows[2].mjd,2})));
        graph->setVisible(false);
        QVERIFY(!pick(hit));
        graph->setVisible(true);
        using namespace light_curve;
        const auto selection=Selection::velocity(-9,6);
        for (auto& snapshot:collect(data,*data.integrationResult(selection),5,100,StokesI,
                {Kind::VelocityIntegral,Kind::VelocityCentroid,Kind::PeakVelocity,Kind::Fwhm}))
            lc->addSnapshot(snapshot);
        const auto jobs=data.integrationMetrics().started;
        auto* mode=lc->findChild<QComboBox*>("curveLayout");
        mode->setCurrentIndex(1);
        QTest::qWait(100);
        int checked=0;
        for (auto* panel:lc->panels->findChildren<rt4plot::Chart*>("curvePanelPlot")) {
            for (auto* series:panel->graphs()) {
                if (series->dataCount()!=96) continue;
                bool found=false;
                for (int i=0;i<96 && !found;++i) {
                    const auto pos=pixel(panel,series->data()->at(i)).toPoint();
                    const auto id=light_curve_plot::pick(*panel,pos);
                    if (!id || id->epoch!=std::size_t(i+4) || id==map->selectedObservation()) continue;
                    QTest::mouseClick(panel->host()->canvas(),Qt::LeftButton,Qt::NoModifier,pos);
                    QVERIFY(map->selectedObservation()==id);
                    QCOMPARE(series->selection().index,i);
                    ++checked;
                    found=true;
                }
            }
        }
        QCOMPARE(checked,4);
        QCOMPARE(data.integrationMetrics().started,jobs);
        QCOMPARE(mode->currentIndex(),1);
        lc->curveList->setCurrentRow(1);
        auto* tab=lc->openAnalysis();
        tab->computeButton->click();
        QTRY_VERIFY(tab->currentResult());
        tab->twoCycles->setChecked(true);
        tab->selectedPeriod->setText("0.12");
        auto* phase=tab->phasePlot;
        for (bool normalized:{false,true}) {
            tab->normalizeEachCycle->setChecked(normalized);
            QTest::qWait(80);
            auto* values=phase->graph(0);
            bool clicked=false;
            for (int i=values->dataCount()/2;i<values->dataCount();++i) {
                const auto pos=pixel(phase,values->data()->at(i)).toPoint();
                const auto id=light_curve_plot::pick(*phase,pos);
                if (!id || id==map->selectedObservation()) continue;
                const auto& sample=tab->result()->input.samples;
                QVERIFY(std::any_of(sample.begin(),sample.end(),[&](const auto& s){
                    return tab->source()->sample(s.sourceIndex).observationNumber==id->epoch+1;
                }));
                QTest::mouseClick(phase->host()->canvas(),Qt::LeftButton,Qt::NoModifier,pos);
                QVERIFY(map->selectedObservation()==id);
                QCOMPARE(lc->tabs->currentWidget(),tab);
                QCOMPARE(tab->normalizeEachCycle->isChecked(),normalized);
                clicked=true;
                break;
            }
            QVERIFY(clicked);
        }
    }

    void sharedObservationSelectionLifecycle()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        copyFixture(earlyFixture,directory.filePath("first.fits"));
        copyFixture(nextFixture,directory.filePath("second.fits"));
        copyFixture(lateFixture,directory.filePath("third.fits"));
        body window;
        window.show();
        auto* welcome=window.findChild<WelcomeWidget*>("welcomeScreen");
        auto* map=window.dynspecWidget;
        auto* rms=window.rms_sec_w;
        auto definitionFor=[&](StoragePreference mode){
            auto session=definition(directory.path(),InputType::Files,{"first.fits","second.fits","third.fits"});
            session.options.flaggedFile="flags.dat";
            session.options.storageMode=mode;
            return session;
        };
        for(auto mode:{StoragePreference::ExactLazy,StoragePreference::ExactFull}){
            QVERIFY(put(directory.filePath("flags.dat"),{}));
            emit welcome->sessionRequested(definitionFor(mode));
            QCOMPARE(map->nativeView().size(),std::size_t(3));
            const auto payload=map->dataTable->storagePayload();
            if(mode==StoragePreference::ExactLazy)QCOMPARE(payload.fullStokes,std::uint64_t(0));
            else QVERIFY(payload.fullStokes>0);
            window.open_rms_section_slot();
            rms->selectObservationNumber(2);
            const auto previous=map->selectedObservation();
            QVERIFY(previous && previous->epoch==1);
            auto* collection=window.lightCurveWidget;
            collection->addCurve(map->selectedLightCurve(),StokesI);
            const auto resolve=collection->plot->graph(0)->observationAt;
            QVERIFY(resolve(1)==previous);
            QCOMPARE(map->dataTable->storagePayload().samples(),payload.samples());
            rms->showSelectedSpectrum->click();
            QVERIFY(rms->popupWindowOpened);
            rms->flagOnPopupWindow->click();
            QVERIFY(contents(directory.filePath("flags.dat")).contains("second.fits"));
            QVERIFY(map->selectedObservation()==previous);
            window.reload_slot();
            QVERIFY(!rms->popupWindowOpened);
            QCOMPARE(map->nativeView().size(),std::size_t(2));
            const auto restored=map->selectedObservation();
            QVERIFY(restored && restored->generation!=previous->generation && restored->epoch==0);
            QVERIFY(!resolve(1));
            QCOMPARE(collection->curveCount(),std::size_t(0));
            collection->addCurve(map->selectedLightCurve(),StokesI);
            const auto filtered=collection->plot->graph(0)->observationAt(1);
            QVERIFY(filtered && filtered->epoch==1);
            map->selectObservation(*filtered);
            QCOMPARE(map->dataTable->observation(map->xIndex).filename,std::string("third.fits"));
            map->selectObservation(*restored);
            QVERIFY(rms->selectedObservation()==restored);
            map->selectObservation(*previous);
            rms->showObservationSelection(previous);
            QVERIFY(map->selectedObservation()==restored && rms->selectedObservation()==restored);
            rms->selectObservationNumber(2);
            QCOMPARE(map->nativeView().record(map->xIndex).filename,std::string("third.fits"));
            window.filesM->findChild<QAction*>("closeCurrentSession")->trigger();
            QVERIFY(!map->selectedObservation() && !rms->selectedObservation());
            QVERIFY(rms->RmsVsTime->graph(0)->selection().empty());
        }
    }

    void nativeRmsDiagnostics()
    {
        auto data=gpu_test::synthetic(12,2048,false,1205,1);
        data.setNoiseConfiguration(data.rmsWindows(), NoiseEstimator::Pooled, false);
        rt4plot::DatasetView view;view.publish(data);rt4plot::ResourceManager manager;
        Rms_sec_widget rms(&data,&manager,&view);
        rms.resize(1440,900);rms.show();rms.fillWithData();QCoreApplication::processEvents();
        auto* plot=rms.RmsVsTime;
        QCOMPARE(plot->graph(0)->data()->size(),12);
        QVERIFY(plot->yAxis->label().contains("Pooled noise"));
        const int index=5;const auto& epoch=data.observation(index);
        QCOMPARE(plot->graph(0)->data()->at(index).key,epoch.mjd);
        QCOMPARE(plot->graph(0)->data()->at(index).value,epoch.rms[StokesI]);
        QCOMPARE(rms.tsysVsTime->graph(0)->data()->at(index).value,epoch.systemTemperature);
        const QPoint p(qRound(plot->xAxis->coordToPixel(epoch.mjd)),qRound(plot->yAxis->coordToPixel(epoch.rms[StokesI])));
        QTest::mouseClick(plot->host()->canvas(),Qt::LeftButton,Qt::NoModifier,p);
        QVERIFY(!plot->selectedGraphs().isEmpty());
        const int selected=plot->selectedGraphs().front()->selection().index;
        QCOMPARE(selected,index);
        QVERIFY(rms.selectedObservation() && rms.selectedObservation()->epoch==std::size_t(index));
        QVERIFY(rms.tsysVsTime->graph(0)->selection().empty()); // Tsys is missing in this fixture.
        rms.showSelectedSpectrum->click();QVERIFY(rms.popupWindow->isVisible());
        QCOMPARE(rms.indexOfTheSpectrum,index);
        QCOMPARE(rms.spectrumOnPopupWindow->graph(0)->data()->size(),2048);
        QCOMPARE(rms.spectrumOnPopupWindow->graph(0)->data()->at(100).value,epoch.flux[StokesI][100]);
        QCOMPARE(&rms.spectrumOnPopupWindow->resources(),&manager);
        const auto stylesheet = qApp->styleSheet();
        const auto restoreStyle = qScopeGuard([&] { qApp->setStyleSheet(stylesheet); });
        const auto screenshots = qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        for (const bool dark : {true, false}) {
            QFile material(":/styles/material.qss");
            QFile theme(dark ? ":/styles/dark.qss" : ":/styles/light.qss");
            QVERIFY(material.open(QIODevice::ReadOnly));
            QVERIFY(theme.open(QIODevice::ReadOnly));
            qApp->setStyleSheet(QString::fromUtf8(material.readAll() + theme.readAll()));
            rms.darthMode(dark);
            QCoreApplication::processEvents();
            QVERIFY(rms.labelOnPopupWindow->text().contains("difference (right"));
            if (!screenshots.isEmpty()) {
                QVERIFY(QDir().mkpath(screenshots));
                const auto filename = dark ? "noise-popup-dark.png" : "noise-popup-light.png";
                QVERIFY(rms.popupWindow->grab().save(QDir(screenshots).filePath(filename)));
            }
        }
        rms.closePopupWindowSlot();
        data.setNoiseConfiguration(data.rmsWindows(), NoiseEstimator::LegacyRms, false);
        rms.fillWithData();
        QVERIFY(plot->yAxis->label().contains("Legacy RMS"));
        rms.clearData();
        QCOMPARE(plot->graph(0)->data()->size(),0);
    }

    void spectralStorageSettings()
    {
        const auto GiB = std::uint64_t{1} << 30;
        body window;
        window.resize(1150,760);
        window.show();
        auto* data = window.dynspecWidget->dataTable;
        data->setMemoryProvider([GiB] {
            return MemoryInformation{8 * GiB, 7 * GiB, {}, {}, {}, false};
        });
        auto* welcome = window.findChild<WelcomeWidget*>();
        QVERIFY(welcome);
        const auto dir = QDir(fixtures_).absolutePath();
        auto session = definition(dir, InputType::Files, {earlyFixture.toStdString()});
        emit welcome->sessionRequested(session);
        QVERIFY(data->storageDecision());
        QCOMPARE(data->storageDecision()->effective, ExactStorage::Lazy);
        const auto generation = window.dynspecWidget->nativeView().generation();

        auto* action = window.advancedM->findChild<QAction*>("spectralStorageSettings");
        QVERIFY(action);
        QString capture = qEnvironmentVariable("RT4SVPP_E51_SCREENSHOTS");
        if (!capture.isEmpty()) QVERIFY(QDir().mkpath(capture));
        for (const bool dark : {true,false}) {
            window.set_dark_mode(dark);
            bool edited = false;
            QTimer::singleShot(0, &window, [&] {
                auto* panel = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (!panel) return;
                auto* choice = panel->findChild<QComboBox*>("spectralStoragePreference");
                auto* effective = panel->findChild<QLabel*>("effectiveSpectralStorage");
                if (!choice || !effective) { panel->reject(); return; }
                choice->setCurrentIndex(2);
                edited = effective->text().contains("Reload required");
                if (!capture.isEmpty()) {
                    QCoreApplication::processEvents();
                    edited &= panel->grab().save(QDir(capture).filePath(dark ? "storage-dark.png" : "storage-light.png"));
                }
                panel->accept();
            });
            action->trigger();
            QVERIFY(edited);
        }
        QCOMPARE(QSettings("NCU","RT4SV++").value("Performance/spectralStorageMode").toString(),
                 QString("exact_full"));
        QCOMPARE(data->storageDecision()->effective, ExactStorage::Lazy);
        QCOMPARE(window.dynspecWidget->nativeView().generation(), generation);
        window.reload_slot();
        QCOMPARE(data->storageDecision()->effective, ExactStorage::Full);
        QVERIFY(!data->observation(0).flux[StokesI].isDerived());

        auto* diagnostics = window.findChild<QToolButton*>("renderingDiagnosticsButton");
        QVERIFY(diagnostics);
        diagnostics->click();
        auto* pane = window.findChild<QPlainTextEdit*>("spectralStorageDiagnostics");
        QVERIFY(pane);
        auto* dialog = window.findChild<QDialog*>("renderingDiagnosticsDialog");
        QVERIFY(dialog);
        auto* tabs = dialog->findChild<QTabWidget*>();
        QVERIFY(tabs);
        tabs->setCurrentWidget(pane);
        QVERIFY(pane->toPlainText().contains("Active dataset: Exact Full"));
        QVERIFY(pane->toPlainText().contains("Authoritative sample capacity"));
        if (!capture.isEmpty()) {
            for (const bool dark : {true,false}) {
                window.set_dark_mode(dark);
                QCoreApplication::processEvents();
                QVERIFY(dialog->grab().save(QDir(capture).filePath(dark ? "diagnostics-dark.png" : "diagnostics-light.png")));
            }
        }
        dialog->hide();

        // A startup override can be used without replacing the saved setting.
        session.options.storageMode = StoragePreference::ExactLazy;
        emit welcome->sessionRequested(session);
        QCOMPARE(data->storageDecision()->effective, ExactStorage::Lazy);
        QCOMPARE(QSettings("NCU","RT4SV++").value("Performance/spectralStorageMode").toString(),
                 QString("exact_full"));
        window.reload_slot();
        QCOMPARE(data->storageDecision()->effective, ExactStorage::Full);
    }

    void nativeResourcePublication()
    {
        const auto previous=qgetenv("RT4SVPP_MAP_BACKEND");
        qputenv("RT4SVPP_MAP_BACKEND",qgetenv("RT4SVPP_G2_NATIVE_BACKEND").isEmpty()?QByteArray("software"):qgetenv("RT4SVPP_G2_NATIVE_BACKEND"));
        const auto restore=qScopeGuard([&]{if(previous.isNull())qunsetenv("RT4SVPP_MAP_BACKEND");else qputenv("RT4SVPP_MAP_BACKEND",previous);});
        body window;
        window.resize(1440,900);
        window.show();
        auto* welcome=window.findChild<WelcomeWidget*>();
        QVERIFY(welcome);
        const auto path=QDir(fixtures_).absolutePath();
        auto session=definition(path,InputType::Files,{earlyFixture.toStdString(),nextFixture.toStdString()});
        emit welcome->sessionRequested(session);
        auto* view=window.dynspecWidget;
        auto* host=view->renderHost();
        QVERIFY(host);
        QTRY_VERIFY(host->lastFrame().complete && view->nativeView().size()==2);
        auto generation=view->nativeView().generation();
        auto key=view->nativeView().sampleKey(0,StokesI,0);
        const auto other=view->nativeView().sampleKey(1,StokesI,0);
        view->choosePolI();
        view->rotateAllPols->setChecked(false);
        view->rotatePlus();
        QVERIFY(!(view->nativeView().sampleKey(0,StokesI,0)==key));
        QVERIFY(view->nativeView().sampleKey(1,StokesI,0)==other);
        key=view->nativeView().sampleKey(0,StokesI,0);
        view->recal();
        QVERIFY(!(view->nativeView().sampleKey(0,StokesI,0)==key));
        // Discard the in-memory edit and replace the dataset, never the FITS files.
        AcknowledgeMessages ack;
        emit welcome->sessionRequested(session);
        QVERIFY(view->nativeView().generation()!=generation);
        generation=view->nativeView().generation();
        auto bad=definition(path,InputType::Files,{"missing-g2.fits"});
        emit welcome->sessionRequested(bad);
        QCOMPARE(view->nativeView().generation(),generation);
        QCOMPARE(view->nativeView().size(),std::size_t(2));
        QTRY_VERIFY(host->lastFrame().complete);
        const auto screenshots=qEnvironmentVariable("RT4SVPP_G2_SCREENSHOTS");
        if(!screenshots.isEmpty()) {
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(screenshots+"/application-dark-"+QString::number(window.devicePixelRatioF())+".png"));
            window.darthModeA->trigger();
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(screenshots+"/application-light-"+QString::number(window.devicePixelRatioF())+".png"));
        }
        auto* close=window.filesM->findChild<QAction*>("closeCurrentSession");
        QVERIFY(close);
        close->trigger();
        QVERIFY(!view->nativeView().data());
        QCOMPARE(host->resourceCounters().entries,std::size_t(0));
    }

    void rotationActions()
    {
        QTemporaryDir root;
        const auto first = root.filePath("first.fits"), second = root.filePath("second.fits");
        copyFixture(earlyFixture, first);
        copyFixture(nextFixture, second);
        spectral_container data;
        data.load({first.toStdString(), second.toStdString()});
        heat_map_widget view(&data);
        view.resize(1200, 750);
        view.firstPlotOnDynamicSpectrum();
        view.show();
        QSignalSpy changes(&view, &heat_map_widget::nativeSpectraChanged);
        QVERIFY(!view.undoRotation->isEnabled() && !view.undoAllRotations->isEnabled());
        const auto original = data.observation(0).flux;
        view.numberOfRotatedChannelsSpinBox->setValue(5);
        QTimer::singleShot(0, &view, [] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QSpinBox*>("rotationLast")->setValue(2);
            dialog->accept();
        });
        view.rotateRange->trigger();
        QCOMPARE(changes.count(), 1);
        QVERIFY(view.undoRotation->toolTip().contains("+5 ch · LHC + RHC"));
        view.setMapPressed(1, 100);
        view.rotateAllPols->setChecked(false);
        view.numberOfRotatedChannelsSpinBox->setValue(8195);
        view.choosePolV();
        view.rotateMinus();
        QVERIFY(view.undoRotation->toolTip().contains("Epoch 2 · Last -8195 ch · V"));
        view.choosePolLHC();
        view.numberOfRotatedChannelsSpinBox->setValue(1);
        view.undoRotation->trigger();
        QVERIFY(!data.observation(1).fitsStokesEdited);
        view.undoRotation->trigger();
        QVERIFY(!view.undoRotation->isEnabled() && view.undoAllRotations->isEnabled());
        QVERIFY(!data.observation(1).dirty() && data.observation(0).dirty());
        view.setMinEpochOnHeatMap();
        const auto camera = view.physicalViewport();
        {
            AcknowledgeMessages decline(QMessageBox::No);
            view.undoAllRotations->trigger();
            QCOMPARE(decline.confirmations, 1);
            QVERIFY(decline.question.contains("1 observation,"));
            QVERIFY(decline.question.contains("entire loaded dataset"));
            QVERIFY(data.observation(0).dirty());
        }
        AcknowledgeMessages accept;
        view.undoAllRotations->trigger();
        QCOMPARE(changes.count(), 5);
        QCOMPARE(accept.confirmations, 1);
        QVERIFY(!view.undoAllRotations->isEnabled() && !data.hasEdits());
        QVERIFY(data.observation(0).flux == original);
        QVERIFY(view.physicalViewport() == camera && view.xIndex == 1);
    }

    void undoAllMixedObjects()
    {
        QTemporaryDir root;
        const auto real = qEnvironmentVariable("RT4_ROTATION_FIXTURES");
        std::vector<std::string> paths;
        for (const auto& name : {QString("g30p398_57525988.fits"), QString("g24p148_57755369.fits")}) {
            const auto label = name.section('_', 0, 0);
            QVERIFY(QDir(root.path()).mkdir(label));
            const auto path = root.filePath(label + "/" + name);
            if (real.isEmpty()) {
                copyFixture(paths.empty() ? earlyFixture : nextFixture, path);
                fitsfile* file = nullptr;
                int status = 0;
                fits_open_diskfile(&file, path.toUtf8().constData(), READWRITE, &status);
                fits_movabs_hdu(file, 2, nullptr, &status);
                fits_update_key(file, TSTRING, "OBJECT", label.toUtf8().data(), nullptr, &status);
                fits_close_file(file, &status);
                QCOMPARE(status, 0);
            } else {
                QVERIFY(QFile::copy(QDir(real).filePath(name), path));
            }
            paths.push_back(path.toStdString());
        }
        spectral_container data;
        data.load(paths);
        QVERIFY(data.observation(0).source != data.observation(1).source);
        const auto initial = data.observation(0).flux;
        data.rotate(1, 1);
        QCOMPARE(data.saveModifiedEpochs(1).size(), std::size_t(1));
        const auto saved = data.observation(0).flux, original = data.observation(1).flux;
        QVERIFY(saved != initial);

        heat_map_widget view(&data);
        view.resize(1200, 750);
        view.firstPlotOnDynamicSpectrum();
        view.show();
        view.setMapPressed(0, 100);
        view.numberOfRotatedChannelsSpinBox->setValue(5);
        view.rotatePlus();
        view.setMapPressed(1, 100);
        view.numberOfRotatedChannelsSpinBox->setValue(3);
        view.rotatePlus();
        const auto first = data.observation(0).flux, second = data.observation(1).flux;
        QVERIFY(first != saved && second != original);
        const auto full = view.physicalViewport();
        view.setMinEpochOnHeatMap();
        const auto camera = view.physicalViewport();
        QVERIFY(camera != full);
        const QString prompt = "Undo all unsaved rotations in the entire loaded dataset?\n\n"
            "This will affect 2 observations, including any outside the current view.\n\n"
            "Previously saved changes will be preserved.";
        QCOMPARE(view.undoAllRotations->toolTip(), prompt);
        {
            AcknowledgeMessages decline(QMessageBox::No);
            const auto shots = qEnvironmentVariable("RT4SVPP_G2_SCREENSHOTS");
            if (!shots.isEmpty()) decline.capturePath = shots + "/undo-all.png";
            view.undoAllRotations->trigger();
            QCOMPARE(decline.question, prompt);
            QVERIFY(data.observation(0).flux == first && data.observation(1).flux == second);
            QCOMPARE(data.observation(0).rotations.size(), std::size_t(1));
            QCOMPARE(data.observation(1).rotations.size(), std::size_t(1));
            QCOMPARE(data.observation(0).rotations.back().channels, 5);
            QCOMPARE(data.observation(1).rotations.back().channels, 3);
            QVERIFY(view.physicalViewport() == camera && view.xIndex == 1 && view.yIndex == 100);
        }
        AcknowledgeMessages accept;
        view.undoAllRotations->trigger();
        QCOMPARE(accept.question, prompt);
        QVERIFY(data.observation(0).flux == saved && data.observation(1).flux == original);
        QVERIFY(!view.undoAllRotations->isEnabled() && !data.hasEdits());
        QVERIFY(view.physicalViewport() == camera && view.xIndex == 1 && view.yIndex == 100);
    }

    void nativePartialSaveRevision()
    {
        const auto previous=qgetenv("RT4SVPP_MAP_BACKEND");
        qputenv("RT4SVPP_MAP_BACKEND",qgetenv("RT4SVPP_G2_NATIVE_BACKEND").isEmpty()?QByteArray("software"):qgetenv("RT4SVPP_G2_NATIVE_BACKEND"));
        const auto restore=qScopeGuard([&]{if(previous.isNull())qunsetenv("RT4SVPP_MAP_BACKEND");else qputenv("RT4SVPP_MAP_BACKEND",previous);});
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto first=root.filePath("first.fits"),second=root.filePath("second.fits");
        copyFixture(earlyFixture,first);
        copyFixture(nextFixture,second);
        spectral_container data;
        data.load({first.toStdString(),second.toStdString()});
        heat_map_widget view(&data);
        view.resize(1200,750);view.firstPlotOnDynamicSpectrum();view.show();
        view.rotateAllPols->setChecked(false);view.choosePolLHC();
        const auto initial = data.observation(0).flux;
        QVERIFY(data.canReload() && initial[Lhc][maskedEdgeChannels] != 0.);
        view.setMapPressed(0,100);view.rotatePlus();
        view.choosePolI();
        view.setMapPressed(1,100);
        view.updateHeatMap();
        QCoreApplication::processEvents();
        view.choosePolLHC();
        view.setMapPressed(0,100);
        QCOMPARE(data.observation(0).flux[Lhc][maskedEdgeChannels-1], initial[Lhc][maskedEdgeChannels]);
        {
            AcknowledgeMessages decline(QMessageBox::No);
            view.saveEditedSpectra();
            QCOMPARE(decline.confirmations, 1);
        }
        QCOMPARE(data.observation(0).flux[Lhc][maskedEdgeChannels-1], initial[Lhc][maskedEdgeChannels]);
        view.rotateMinus();
        QVERIFY(data.observation(0).flux == initial);
        view.rotatePlus();
        view.setMapPressed(1,100);view.rotatePlus();
        const auto key0=view.nativeView().sampleKey(0,Lhc,0);
        const auto key1=view.nativeView().sampleKey(1,Lhc,0);
        QVERIFY(data.observation(0).dirty()&&data.observation(1).dirty());
        // Force the second write to fail after the first has been verified
        // and replaced. Only disposable copies are touched.
        const auto path=std::filesystem::u8path(second.toStdString());
        std::filesystem::last_write_time(path,std::filesystem::last_write_time(path)+std::chrono::hours(1));
        bool errorSeen=false,consistent=false;
        QTimer answer;
        connect(&answer,&QTimer::timeout,&view,[&] {
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if(auto* question=qobject_cast<QMessageBox*>(dialog)) {
                if(auto* yes=question->button(QMessageBox::Yes))yes->click();
            } else if(dialog&&dialog->windowTitle()=="Spectrum save error") {
                errorSeen=true;
                consistent=!data.observation(0).dirty()&&data.observation(1).dirty()&&
                    !(view.nativeView().sampleKey(0,Lhc,0)==key0)&&
                    view.nativeView().sampleKey(1,Lhc,0)==key1;
                dialog->accept();
            }
        });
        answer.start(5);
        view.saveEditedSpectra();
        answer.stop();
        QVERIFY(errorSeen);
        QVERIFY(consistent);
        QVERIFY(data.observation(0).rotations.empty());
        QVERIFY(view.undoRotation->isEnabled());
        view.undoRotation->trigger();
        QVERIFY(!data.hasEdits());
        view.setMapPressed(0, 100);
        QVERIFY(!view.undoRotation->isEnabled() && !view.undoAllRotations->isEnabled());
    }

    void definitionsAndHistory()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto cwd = root.path();
        copyFixture(earlyFixture, root.filePath("z-early.fits"));
        copyFixture(nextFixture, root.filePath("a-next.fits"));

        spectral_container data;
        auto expanded = definition(cwd, InputType::Automatic, {"a-next.fits", "z-early.fits"});
        expanded.load(data);
        QCOMPARE(data.observation(0).filename, std::string("z-early.fits"));
        QCOMPARE(expanded.completeFitsPattern(), QString("*.fits"));
        expanded.options.aovOperations = {{1, 200}, {CliOptions::ALL, CliOptions::ALL}};
        expanded.options.aotOperations = {{CliOptions::ALL, CliOptions::ALL}};
        auto entry = session_history::record(expanded, true);
        QCOMPARE(entry.inputType, InputType::Pattern);
        QCOMPARE(entry.options.inputFiles, expanded.options.inputFiles);
        QCOMPARE(entry.inferredPattern, QString("*.fits"));

        auto history = session_history::read();
        QCOMPARE(history.size(), std::size_t(1));
        QCOMPARE(history.front().id, entry.id);
        QCOMPARE(history.front().workingDirectory, cwd);
        QCOMPARE(history.front().options.aovOperations, expanded.options.aovOperations);
        QCOMPARE(history.front().options.aotOperations, expanded.options.aotOperations);
        QCOMPARE(history.front().resolvedFiles, expanded.resolvedFiles);
        QVERIFY(history.front().lastOpened.isValid());
        entry.name = "Renamed";
        session_history::update(entry);
        QCOMPARE(session_history::record(expanded, true).id, entry.id);
        QCOMPARE(session_history::read().front().name, entry.name);

        auto fixed = history.front();
        fixed.useFixedFiles();
        copyFixture(lateFixture, root.filePath("m-late.fits"));
        auto subset = definition(cwd, InputType::Automatic, {"a-next.fits"});
        subset.load(data);
        QVERIFY(subset.completeFitsPattern().isEmpty());

        fixed.load(data);
        QCOMPARE(data.size(), std::size_t(2));
        entry.load(data);
        QCOMPARE(data.size(), std::size_t(3));
        QVERIFY(QFile::remove(root.filePath("a-next.fits")));
        entry.load(data);
        QCOMPARE(data.size(), std::size_t(2));
        QCOMPARE(data.observation(1).filename, std::string("m-late.fits"));
        QVERIFY_EXCEPTION_THROWN(fixed.load(data), std::runtime_error);
        QCOMPARE(data.size(), std::size_t(2));

        session_history::update(fixed);
        QCOMPARE(session_history::read().front().inputType, InputType::Files);
        session_history::remove(entry.id);
        QVERIFY(session_history::read().empty());
    }

    void updateMenuPreference()
    {
        const auto checkActions = [](body& window, bool expected) {
            QAction* automatic = nullptr;
            QAction* manual = nullptr;
            for (auto* action : window.advancedM->actions()) {
                if (action->text() == QStringLiteral("Automatically check for updates"))
                    automatic = action;
                if (action->text() == QStringLiteral("Check for updates…"))
                    manual = action;
            }
            QVERIFY(automatic);
            QVERIFY(automatic->isCheckable());
            QCOMPARE(automatic->isChecked(), expected);
            QVERIFY(manual);
            QVERIFY(manual->isEnabled());
            automatic->trigger();
        };
        {
            body window;
            checkActions(window, false);
        }
        {
            body window;
            checkActions(window, true);
        }
        QVERIFY(!QSettings("NCU", "RT4SV++").value("Updates/automatic").toBool());
    }

    void menuOrganization_data()
    {
        QTest::addColumn<bool>("darkMode");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void menuOrganization()
    {
        QFETCH(bool, darkMode);
        QSettings settings("NCU", "RT4SV++");
        settings.setValue("Appearance/darkMode", darkMode);
        const auto session = definition(QDir(fixtures_).absolutePath(), InputType::Files,
                                        {earlyFixture.toStdString(), nextFixture.toStdString()});
        const QStringList names = {"Jet", "Grayscale", "Thermal", "Polar", "Hot", "Cold"};
        const QVector<rt4plot::Palette> presets = {
            rt4plot::Palette::Jet, rt4plot::Palette::Grayscale,
            rt4plot::Palette::Thermal, rt4plot::Palette::Polar,
            rt4plot::Palette::Hot, rt4plot::Palette::Cold
        };
        const auto verifyGradient = [](body& window, rt4plot::Palette preset) {
            QCOMPARE(window.dynspecWidget->colorMapping().palette(),preset);
        };
        {
            body window;
            auto* help = window.helpM;
            QVERIFY(window.superMegaMenuBar->actions().contains(help->menuAction()));
            QCOMPARE(help->actions().size(), 2);
            QCOMPARE(help->actions().at(0)->text(), QString("Shortcuts"));
            QCOMPARE(help->actions().at(1)->text(), QString("About"));
            for (auto* action : window.advancedM->actions()) {
                QVERIFY(!help->actions().contains(action));
                QVERIFY(action->text() != "Help…");
                QVERIFY(action->text() != "About…");
                QVERIFY(action->text() != "Dynamic Spectrum Color Scale");
                QVERIFY(action->text() != "Color Scale");
            }

            const auto verifyVisibility = [&](bool dynamicVisible) {
                QVERIFY(help->menuAction()->isVisible());
                QVERIFY(help->menuAction()->isEnabled());
                for (auto* action : help->actions()) {
                    QVERIFY(action->isEnabled());
                    QVERIFY(action->isVisible());
                }
                QCOMPARE(window.dynSpecM->menuAction()->isVisible(), dynamicVisible);
            };
            const auto verifyDialog = [](QAction* action, const QString& title) {
                QString actualTitle;
                QTimer::singleShot(0, [&] {
                    if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                        actualTitle = dialog->windowTitle();
                        dialog->reject();
                    }
                });
                action->trigger();
                QCOMPARE(actualTitle, title);
            };
            verifyVisibility(false);
            verifyDialog(help->actions().at(0), "Help — Sessions and keyboard shortcuts");
            verifyDialog(help->actions().at(1), "About RT4SV++");

            emit window.findChild<WelcomeWidget*>()->sessionRequested(session);
            QVERIFY(window.dynspecWidget->isVisible());
            verifyVisibility(true);
            verifyDialog(help->actions().at(0), "Help — Sessions and keyboard shortcuts");
            verifyDialog(help->actions().at(1), "About RT4SV++");

            const auto dynamicActions = window.dynSpecM->actions();
            const int logIndex = dynamicActions.indexOf(window.logScale);
            QVERIFY(logIndex > 0);
            auto* colors = dynamicActions.at(logIndex - 1)->menu();
            QVERIFY(colors);
            QCOMPARE(colors->title(), QString("Color Scale"));
            QCOMPARE(colors->actions().size(), names.size());
            QVERIFY(colors->actions().first()->isChecked());
            for (int i = 0; i < names.size(); ++i) {
                auto* action = colors->actions().at(i);
                QCOMPARE(action->text(), names.at(i));
                QVERIFY(action->isCheckable());
                action->trigger();
                for (auto* choice : colors->actions())
                    QCOMPARE(choice->isChecked(), choice == action);
                verifyGradient(window, presets.at(i));
                QCOMPARE(settings.value("DynamicSpectrum/colorGradient").toString(), names.at(i));
            }
            window.logScale->trigger();
            QVERIFY(window.logScale->isChecked());
            QVERIFY(window.dynspecWidget->setLogScale->isChecked());
            QCOMPARE(window.dynspecWidget->colorMapping().logarithmic(), true);

            window.openSingleSpectrumA->trigger();
            QVERIFY(window.ssWidget->isVisible());
            verifyVisibility(false);
            window.openRmsSectionA->trigger();
            QVERIFY(window.rms_sec_w->isVisible());
            verifyVisibility(false);
            window.openLightCurveA->trigger();
            QVERIFY(window.lightCurveWidget->isVisible());
            verifyVisibility(false);
            auto* back = window.filesM->findChild<QAction*>("backToWelcome");
            QVERIFY(back);
            back->trigger();
            QVERIFY(window.findChild<WelcomeWidget*>()->isVisible());
            verifyVisibility(false);
        }
        {
            body window;
            emit window.findChild<WelcomeWidget*>()->sessionRequested(session);
            QVERIFY(window.dynspecWidget->isVisible());
            const auto actions = window.dynSpecM->actions();
            auto* colors = actions.at(actions.indexOf(window.logScale) - 1)->menu();
            QVERIFY(colors);
            for (auto* action : colors->actions())
                QCOMPARE(action->isChecked(), action->text() == "Cold");
            verifyGradient(window, rt4plot::Palette::Cold);
            QVERIFY(window.logScale->isChecked());
            QCOMPARE(window.dynspecWidget->colorMapping().logarithmic(), true);
        }
    }

    void pathContextAndInvalidEntries()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkdir("obs"));
        copyFixture(earlyFixture, root.filePath("obs/z-early.fits"));
        copyFixture(nextFixture, root.filePath("obs/a-next.fits"));
        QVERIFY(put(root.filePath("obs/list"), "a-next.fits\nz-early.fits\n"));
        QVERIFY(put(root.filePath("flags"), "a-next.fits\n"));

        auto session = definition(root.path(), InputType::List, {"obs/list"});
        session.options.flaggedFile = "flags";
        spectral_container data;
        session.load(data);
        QCOMPARE(data.size(), std::size_t(1));
        QCOMPARE(data.observation(0).filename, std::string("z-early.fits"));
        QCOMPARE(QFileInfo(QString::fromStdString(data.getAverOverTimeFileName(1, 1))).path(), root.path());
        QCOMPARE(QFileInfo(QString::fromStdString(data.getFileNameForAsciiSave(1))).path(), root.filePath("obs"));
        const auto entry = session_history::record(session);
        QCOMPARE(session_history::read().front().options.flaggedFile, std::string("flags"));
        data.flag(1);
        QVERIFY(contents(root.filePath("flags")).contains("z-early.fits\n"));

        QVERIFY(put(root.filePath("flags"), ""));
        QVERIFY(put(root.filePath("obs/list"), "a-next.fits\n"));
        session.load(data);
        QCOMPARE(data.observation(0).filename, std::string("a-next.fits"));
        auto missingContext = session;
        missingContext.workingDirectory = root.filePath("missing");
        QVERIFY_EXCEPTION_THROWN(missingContext.load(data), std::runtime_error);
        QVERIFY(QFile::remove(root.filePath("flags")));
        QVERIFY_EXCEPTION_THROWN(session.load(data), std::runtime_error);
        QVERIFY(QFile::remove(root.filePath("obs/list")));
        QVERIFY_EXCEPTION_THROWN(session.load(data), std::runtime_error);
        auto emptyGlob = definition(root.path(), InputType::Pattern, {"obs/unmatched*.fits"});
        QVERIFY_EXCEPTION_THROWN(emptyGlob.load(data), std::runtime_error);
        QCOMPARE(data.observation(0).filename, std::string("a-next.fits"));

        for (int index = 0; index < 21; ++index) {
            session.options.aovOperations = {{1, index + 1}};
            session_history::record(session);
        }
        QCOMPARE(session_history::read().size(), std::size_t(20));
        QSettings settings("NCU", "RT4SV++");
        const auto key = "Sessions/history";
        auto json = QJsonDocument::fromJson(settings.value(key).toByteArray()).object();
        auto entries = json["entries"].toArray();
        auto broken = entries[0].toObject();
        broken["aot"] = QJsonArray{QJsonArray{5, 2}};
        entries[0] = broken;
        json["entries"] = entries;
        settings.setValue(key, QJsonDocument(json).toJson());
        QCOMPARE(session_history::read().size(), std::size_t(19));
        json["version"] = 999;
        settings.setValue(key, QJsonDocument(json).toJson());
        QVERIFY(session_history::read().empty());
        settings.setValue(key, QByteArray("malformed"));
        QVERIFY(session_history::read().empty());
    }

    void welcomeResumeAndFailure_data()
    {
        QTest::addColumn<QString>("storagePreference");
        QTest::newRow("exact-lazy") << QString("exact_lazy");
        QTest::newRow("exact-full") << QString("exact_full");
    }

    void welcomeResumeAndFailure()
    {
        QFETCH(QString,storagePreference);
        QSettings("NCU","RT4SV++").setValue("Performance/spectralStorageMode",storagePreference);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("z-early.fits"));
        copyFixture(nextFixture, root.filePath("a-next.fits"));
        auto good = definition(root.path(), InputType::Pattern, {"*.fits"});
        spectral_container loaded;
        good.load(loaded);
        good = session_history::record(good);
        copyFixture(earlyFixture, root.filePath("bad.fits"));
        auto bad = definition(root.path(), InputType::Files, {"bad.fits"});
        bad.load(loaded);
        bad = session_history::record(bad);
        QVERIFY(put(root.filePath("bad.fits"), "broken FITS"));
        // The active definition uses two explicit paths so the corrupt FITS
        // belongs only to the failed restoration.
        CliOptions options;
        options.inputFiles = {root.filePath("z-early.fits").toStdString(),
                              root.filePath("a-next.fits").toStdString()};
        body window(nullptr, options);
        auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
        auto* back = window.filesM->findChild<QAction*>("backToWelcome");
        QVERIFY(welcome && back);
        auto* resume = welcome->findChild<QPushButton*>("resumeSession");
        QVERIFY(resume);
        QTRY_VERIFY(window.dynspecWidget->isVisible());
        QCOMPARE(window.dynspecWidget->maxObsNumber, 1UL);
        window.dynspecWidget->setObservationGapDisplay(GapDisplayMode::Masked,.001);
        const auto& activeCoverage = window.dynspecWidget->nativeView();
        QVERIFY(activeCoverage.temporalCoverage().hasMaskedCoverage());
        const auto gapRevision = activeCoverage.coverageRevision();

        window.display_single_spectrum();
        window.ssWidget->addSpectrumToPlot(0);
        const auto traceCount = window.ssWidget->SingleSpectrumWidget->graphCount();
        QVERIFY(traceCount > 0);
        auto* reference = window.ssWidget->findChild<QLineEdit*>("singleSpectrumReference");
        reference->setText("-12.5");
        QVERIFY(QMetaObject::invokeMethod(reference,"editingFinished"));
        auto* velocityAxis = window.ssWidget->SingleSpectrumWidget->xAxis;
        velocityAxis->setRange(-20, -8);
        const auto velocityRange = velocityAxis->range();
        for (auto* view : {static_cast<QWidget*>(window.dynspecWidget), static_cast<QWidget*>(window.ssWidget),
                           static_cast<QWidget*>(window.rms_sec_w)}) {
            if (view == window.dynspecWidget)
                window.display_dynamic_spectrum();
            else if (view == window.ssWidget)
                window.display_single_spectrum();
            else
                window.open_rms_section_slot();
            QVERIFY(view->isVisible());
            back->trigger();
            QVERIFY(welcome->isVisible());
            QVERIFY(!view->isVisible());
            resume->click();
            QVERIFY(view->isVisible());
            for(auto* p:{window.dynspecWidget->heatMapPlot,window.dynspecWidget->lcsPlot,
                         window.rms_sec_w->RmsVsTime,window.rms_sec_w->tsysVsTime,window.rms_sec_w->intVsTime}) {
                QCOMPARE(p->xAxis2->label(),QString("Decimal year"));
                QCOMPARE(p->xAxis2->range(),p->xAxis->range());
            }
        }

        window.display_single_spectrum();
        window.dynspecWidget->rotatePlus();
        window.displaySpectrum3D();
        auto* workspace=window.findChild<Spectrum3DWidget*>();
        QVERIFY(workspace);
        QTRY_VERIFY(workspace->display().mesh && !workspace->refinementPending());
        const auto editedMesh=workspace->display().mesh;
        window.display_single_spectrum();
        back->trigger();
        {
            AcknowledgeMessages response(QMessageBox::No);
            emit welcome->sessionRequested(bad);
            QCOMPARE(response.confirmations, 1);
            QVERIFY(response.lastError.isEmpty());
        }
        {
            AcknowledgeMessages response;
            emit welcome->sessionRequested(bad);
            QCOMPARE(response.confirmations, 1);
            QVERIFY(!response.lastError.isEmpty());
        }
        {
            auto invalidBatch = definition(root.path(), InputType::Files, {"a-next.fits", "z-early.fits"});
            invalidBatch.options.aovOperations = {{100, 110}};
            invalidBatch.options.aotOperations = {{1, 3}};
            AcknowledgeMessages response;
            emit welcome->sessionRequested(invalidBatch);
            QCOMPARE(response.confirmations, 1);
            QVERIFY(response.lastError.contains("--aot"));
            QVERIFY(QDir(root.path()).entryList({"*.dat"}, QDir::Files).isEmpty());
            QVERIFY(window.dynspecWidget->dataTable->hasEdits());
        }
        QCOMPARE(activeCoverage.coverageRevision(),gapRevision);
        QCOMPARE(workspace->display().mesh,editedMesh);
        QVERIFY(activeCoverage.temporalCoverage().hasMaskedCoverage());
        const auto unchanged = session_history::read();
        const auto failedEntry = std::find_if(unchanged.begin(), unchanged.end(), [&](const auto& entry) {
            return entry.id == bad.id;
        });
        QVERIFY(failedEntry != unchanged.end());
        QCOMPARE(failedEntry->lastOpened, bad.lastOpened);
        QVERIFY(QFile::remove(root.filePath("z-early.fits")));
        resume->click();
        QVERIFY(window.ssWidget->isVisible());
        QCOMPARE(window.ssWidget->SingleSpectrumWidget->graphCount(), traceCount);
        QCOMPARE(reference->text(),QString("-12.5"));
        QCOMPARE(velocityAxis->range().lower, velocityRange.lower);
        QCOMPARE(velocityAxis->range().upper, velocityRange.upper);
        QCOMPARE(window.dynspecWidget->maxObsNumber, 1UL);
        // The dirty confirmation after the failed restoration checks that
        // the original in-memory edits are still present.
        back->trigger();
        {
            AcknowledgeMessages response(QMessageBox::No);
            emit welcome->sessionRequested(good);
            QCOMPARE(response.confirmations, 1);
        }
    }

    void cancelBackgroundLoad_data()
    {
        QTest::addColumn<QString>("storagePreference");
        QTest::newRow("exact-lazy") << QString("exact_lazy");
        QTest::newRow("exact-full") << QString("exact_full");
    }

    void cancelBackgroundLoad()
    {
        QFETCH(QString,storagePreference);
        QSettings("NCU","RT4SV++").setValue("Performance/spectralStorageMode",storagePreference);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("early.fits"));
        copyFixture(nextFixture, root.filePath("next.fits"));
        body window;
        auto* welcome = window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(), InputType::Files, {"early.fits","next.fits"}));
        QCOMPARE(window.dynspecWidget->dataTable->size(), std::size_t(2));
        window.dynspecWidget->setObservationGapDisplay(GapDisplayMode::Masked,.001);
        const auto& coverage = window.dynspecWidget->nativeView();
        QVERIFY(coverage.temporalCoverage().hasMaskedCoverage());
        const auto coverageRevision=coverage.coverageRevision();
        const auto generation=window.dynspecWidget->nativeView().generation();
        window.displaySpectrum3D();
        auto* workspace=window.findChild<Spectrum3DWidget*>();
        QVERIFY(workspace);
        QTRY_VERIFY(workspace->display().mesh && !workspace->refinementPending());
        const auto originalMesh=workspace->display().mesh;
        window.display_single_spectrum();
        auto* single=window.ssWidget;
        single->addSpectrumToPlot(0,Rhc);
        auto* reference=single->findChild<QLineEdit*>("singleSpectrumReference");
        auto* traces=single->findChild<QTableView*>("singleSpectrumTraces")->model();
        reference->setText("-3.75");
        QVERIFY(QMetaObject::invokeMethod(reference,"editingFinished"));
        traces->setData(traces->index(0,0),Qt::Unchecked,Qt::CheckStateRole);
        auto* back = window.filesM->findChild<QAction*>("backToWelcome");
        back->trigger();
        window.dynspecWidget->dataTable->setLoadConfiguration({4,8});
        auto replacement = definition(root.path(), InputType::Files, std::vector<std::string>(4096, "next.fits"));
        bool observedDialog = false;
        int previousProgress = 0;
        bool monotonic = true;
        QTimer timer;
        connect(&timer, &QTimer::timeout, &window, [&] {
            if (auto* button = window.findChild<QPushButton*>("cancelObservationLoading")) {
                auto* dialog = window.findChild<QDialog*>("observationLoading");
                auto* bar = dialog ? dialog->findChild<QProgressBar*>() : nullptr;
                if (!bar || bar->maximum() == 0 || bar->value() <= 0) return;
                monotonic = monotonic && bar->value() >= previousProgress;
                previousProgress = bar->value();
                if (bar->value() >= bar->maximum()) return;
                observedDialog = true;
                button->click();
                timer.stop();
            }
        });
        timer.start(1);
        emit welcome->sessionRequested(replacement);
        QVERIFY(observedDialog && monotonic && previousProgress > 0);
        QCOMPARE(window.dynspecWidget->dataTable->size(), std::size_t(2));
        QCOMPARE(coverage.coverageRevision(),coverageRevision);
        QCOMPARE(window.dynspecWidget->nativeView().generation(),generation);
        QCOMPARE(workspace->display().mesh,originalMesh);
        QCOMPARE(window.dynspecWidget->dataTable->observation(0).filename, std::string("early.fits"));
        auto* panel = window.dynspecWidget->cv;
        panel->show();
        auto* properties = panel->findChild<QTableWidget*>("observationTable");
        QVERIFY(properties && properties->rowCount() > 1);
        QCOMPARE(properties->item(1, 1)->text(), QString("early.fits"));
        panel->hide();
        QVERIFY(welcome->isVisible());
        QVERIFY(!window.findChild<QDialog*>("observationLoading"));
        QCOMPARE(traces->rowCount(),1);
        QCOMPARE(traces->index(0,0).data(Qt::CheckStateRole).toInt(),int(Qt::Unchecked));
        QCOMPARE(reference->text(),QString("-3.75"));

        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{"next.fits"}));
        QVERIFY(window.dynspecWidget->nativeView().generation()!=generation);
        QVERIFY(!workspace->display().mesh);
        window.displaySpectrum3D();
        QTRY_VERIFY(workspace->display().mesh && !workspace->refinementPending());
        QCOMPARE(workspace->display().mesh->epochs,std::size_t(1));
        QVERIFY(workspace->display().mesh!=originalMesh);
        QVERIFY(coverage.temporalCoverage().gaps().empty());
        QCOMPARE(coverage.temporalCoverage().mode(),GapDisplayMode::Masked);
        QCOMPARE(traces->rowCount(),0);
        QVERIFY(reference->text().isEmpty());
        window.display_single_spectrum();
        single->addSpectrumToPlot(0,Rhc);
        QCOMPARE(traces->rowCount(),1);
        window.filesM->findChild<QAction*>("closeCurrentSession")->trigger();
        QCOMPARE(coverage.temporalCoverage().capacityBytes(),std::size_t(0));
        QCOMPARE(workspace->workingBytes(),std::size_t(0));
        QCOMPARE(traces->rowCount(),0);
        QCOMPARE(traces->rowCount(),0);
    }

    void parallelSavedBatchMatchesCli()
    {
        const auto executable = qEnvironmentVariable("RT4SVPP_TEST_EXECUTABLE");
        if (executable.isEmpty())
            QSKIP("Set RT4SVPP_TEST_EXECUTABLE for the CLI comparison");
#ifndef Q_OS_LINUX
        QSKIP("Subprocess history uses XDG_CONFIG_HOME");
#endif
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir cwd(root.path());
        copyFixture(earlyFixture,cwd.filePath("early.fits"));
        copyFixture(nextFixture,cwd.filePath("next.fits"));
        copyFixture(lateFixture,cwd.filePath("flagged.fits"));
        QByteArray list;
        for (int i = 0; i < 64; ++i) list += "next.fits\nearly.fits\nflagged.fits\n";
        QVERIFY(put(cwd.filePath("observations.txt"),list));
        QVERIFY(put(cwd.filePath("flags"),"flagged.fits\n"));
        QProcess process;
        process.setWorkingDirectory(root.path());
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(executable, {"--input","observations.txt","--aov","100","110","--aot","all","--flagged_files","flags"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(),0);
        QVERIFY(process.readAll().contains("Loaded 128 epochs"));
        auto history = session_history::read();
        QCOMPARE(history.size(),std::size_t(1));
        QCOMPARE(history[0].observationCount,128);
        const auto paths = cwd.entryList({"*.dat"},QDir::Files);
        QCOMPARE(paths.size(),2);
        std::map<QString,QByteArray> reference;
        for (const auto& name : paths) {
            reference[name] = contents(cwd.filePath(name));
            QVERIFY(!reference[name].isEmpty());
            QVERIFY(QFile::remove(cwd.filePath(name)));
        }
        body window;
        auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
        QVERIFY(welcome);
        {
            AcknowledgeMessages response;
            emit welcome->sessionRequested(history[0]);
            QVERIFY(response.lastError.isEmpty());
        }
        auto* data = window.dynspecWidget->dataTable;
        QCOMPARE(data->size(),std::size_t(128));
        if (observation_io::supportsParallelReads() && std::thread::hardware_concurrency() >= 3)
            QVERIFY(data->lastLoadMetrics().workers > 1);
        else
            QCOMPARE(data->lastLoadMetrics().workers,std::size_t(1));
        for (const auto& [name, bytes] : reference)
            QCOMPARE(contents(cwd.filePath(name)),bytes);
    }

    void freshCliMatchesRestoredBatch()
    {
        const auto executable = qEnvironmentVariable("RT4SVPP_TEST_EXECUTABLE");
        if (executable.isEmpty())
            QSKIP("Set RT4SVPP_TEST_EXECUTABLE to the rt4sv++ binary for the CLI comparison.");
#ifndef Q_OS_LINUX
        QSKIP("The subprocess comparison uses QSettings NativeFormat with XDG_CONFIG_HOME.");
#endif
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir cwd(root.path());
        QVERIFY(cwd.mkdir("obs"));
        copyFixture(earlyFixture, cwd.filePath("obs/z-early.fits"));
        copyFixture(nextFixture, cwd.filePath("obs/a-next.fits"));
        QVERIFY(put(cwd.filePath("flags"), "a-next.fits\n"));
        const QStringList averaging{"--aov", "100", "110", "--aot", "all", "--flagged_files", "flags"};
        const auto run = [&](const QStringList& arguments) {
            QProcess process;
            process.setWorkingDirectory(root.path());
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(executable, arguments);
            if (!process.waitForFinished(15000) || process.exitStatus() != QProcess::NormalExit ||
                process.exitCode() != 0)
                return QByteArray{};
            return process.readAll();
        };
        QVERIFY(run(QStringList{"--input", "obs/a-next.fits", "obs/z-early.fits"} + averaging).contains("Loaded 1 epochs"));
        auto history = session_history::read();
        QCOMPARE(history.size(), std::size_t(1));
        QCOMPARE(history[0].inputType, InputType::Pattern);
        QCOMPARE(history[0].observationCount, 1);
        QCOMPARE(history[0].inferredPattern, QString("obs/*.fits"));
        QCOMPARE(history[0].options.flaggedFile, std::string("flags"));
        copyFixture(lateFixture, cwd.filePath("obs/m-late.fits"));

        body window;
        auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
        auto* historyView = welcome->findChild<QTreeWidget*>("recentSessions");
        QVERIFY(welcome->isVisible());
        QVERIFY(!welcome->findChild<QPushButton*>("resumeSession")->isVisible());
        QCOMPARE(historyView->topLevelItemCount(), 1);
        {
            AcknowledgeMessages response;
            activateFirst(historyView);
            QTRY_VERIFY(window.dynspecWidget->isVisible());
            QVERIFY(response.lastError.isEmpty());
        }
        QCOMPARE(window.dynspecWidget->maxObsNumber, 1UL);
        const auto paths = cwd.entryList({"*averaged*1_to_2.dat", "*averaged*100_to_110.dat"}, QDir::Files);
        QCOMPARE(paths.size(), 2);
        // Discover the AOV output by the same data API used by both entry points.
        spectral_container updated;
        auto restored = session_history::read().front();
        restored.load(updated);
        QCOMPARE(restored.observationCount, 2);
        QCOMPARE(updated.observation(0).filename, std::string("z-early.fits"));
        QCOMPARE(updated.observation(1).filename, std::string("m-late.fits"));
        const auto aovPath = QString::fromStdString(updated.getAverOverVelFileName(100, 110));
        const auto aotPath = QString::fromStdString(updated.getAverOverTimeFileName(1, 2));
        const auto aov = contents(aovPath);
        const auto aot = contents(aotPath);
        QVERIFY(!aov.isEmpty());
        QVERIFY(!aot.isEmpty());
        QVERIFY(QFile::remove(aovPath));
        QVERIFY(QFile::remove(aotPath));
        QVERIFY(run(QStringList{"--input", "obs/*.fits"} + averaging).contains("Loaded 2 epochs"));
        QCOMPARE(contents(aovPath), aov);
        QCOMPARE(contents(aotPath), aot);
        QCOMPARE(session_history::read().size(), std::size_t(1));

        auto* back = window.filesM->findChild<QAction*>("backToWelcome");
        QVERIFY(back);
        back->trigger();
        QCOMPARE(historyView->topLevelItem(0)->text(4), QString("2"));
        QCOMPARE(QDir::currentPath(), launchDirectory_);
    }

    void extendedCliExports_data()
    {
        QTest::addColumn<QString>("format");
        QTest::addColumn<QString>("delimiter");
        QTest::addColumn<bool>("metadata");
        QTest::newRow("legacy") << QString("dat") << QString() << false;
        QTest::newRow("csv-default") << QString("csv") << QString() << false;
        QTest::newRow("csv-comma") << QString("csv") << QString("comma") << true;
        QTest::newRow("csv-semicolon") << QString("csv") << QString("semicolon") << true;
        QTest::newRow("txt") << QString("txt") << QString() << true;
    }

    void extendedCliExports()
    {
        const auto executable = qEnvironmentVariable("RT4SVPP_TEST_EXECUTABLE");
        if (executable.isEmpty())
            QSKIP("Set RT4SVPP_TEST_EXECUTABLE for the CLI comparison");
#ifndef Q_OS_LINUX
        QSKIP("Subprocess history uses XDG_CONFIG_HOME");
#endif
        QFETCH(QString, format);
        QFETCH(QString, delimiter);
        QFETCH(bool, metadata);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir cwd(root.path());
        copyFixture(earlyFixture, cwd.filePath("early,semi;.fits"));
        copyFixture(nextFixture, cwd.filePath("next.fits"));
        // Repeated observations preserve exact duplicate MJD and stable identities.
        QVERIFY(put(cwd.filePath("observations.lst"), "early,semi;.fits\nnext.fits\nearly,semi;.fits\n"));
        QSettings settings("NCU", "RT4SV++");
        const bool desktopMetadata = !metadata;
        const QString desktopFormat = format == "csv" ? "txt" : "csv";
        settings.setValue("Export/format", desktopFormat);
        settings.setValue("Export/csvSeparator", ";");
        settings.setValue("Export/includeIsoTime", desktopMetadata);
        settings.setValue("Export/includeVelocityInfo", desktopMetadata);
        settings.sync();

        const auto run = [&](const QStringList& args, int expectedExit) {
            QProcess process;
            process.setWorkingDirectory(root.path());
            process.setProcessChannelMode(QProcess::MergedChannels);
            auto env = QProcessEnvironment::systemEnvironment();
            env.remove("DISPLAY");
            env.remove("WAYLAND_DISPLAY");
            env.remove("QT_QPA_PLATFORM");
            process.setProcessEnvironment(env);
            process.start(executable, args);
            QVERIFY(process.waitForFinished(15000));
            QCOMPARE(process.exitStatus(), QProcess::NormalExit);
            QCOMPARE(process.exitCode(), expectedExit);
        };
        const QStringList operations{"--input", "observations.lst", "--aov", "100", "110",
                                     "--aot", "1", "1", "--aov", "101", "101", "--aot", "all"};
        QStringList options{"--format", format};
        if (!delimiter.isEmpty()) options << "--delimiter" << delimiter;
        if (metadata) options << "--include-isotime" << "--include-velocity-info";
        run(operations + options, 0);
        const auto paths = cwd.entryList({"*." + format}, QDir::Files);
        QCOMPARE(paths.size(), 4);
        std::map<QString, QByteArray> reference;
        for (const auto& name : paths) {
            reference[name] = contents(cwd.filePath(name));
            QVERIFY(!reference[name].isEmpty());
            if (name.contains("averaged_over_velocity")) {
                QCOMPARE(reference[name].contains("time_in_isoformat"), metadata);
                QCOMPARE(reference[name].contains("native_first_channel"), metadata);
                if (format == "csv") {
                    const auto sep = delimiter == "semicolon" ? ';' : ',';
                    QVERIFY(reference[name].contains(QByteArray("MJD") + sep + "year"));
                    if (metadata) QVERIFY(reference[name].contains("\"early,semi;.fits") ||
                                          reference[name].contains("/early,semi;.fits\""));
                }
            }
            if (name.contains("averaged_over_time")) {
                QVERIFY(!reference[name].contains("time_in_isoformat"));
                QVERIFY(!reference[name].contains("native_first_channel"));
            }
        }
        auto history = session_history::read();
        QCOMPARE(history.size(), std::size_t(1));
        QCOMPARE(history[0].options.exportFormat, format.toStdString());
        QCOMPARE(history[0].options.delimiter, delimiter.toStdString());
        QCOMPARE(history[0].options.includeIsoTime, metadata);
        QCOMPARE(history[0].options.includeVelocityInfo, metadata);
        if (format == "dat") {
            // Explicit DAT and the historical default must write identical bytes.
            run(operations, 0);
            for (const auto& [name, bytes] : reference)
                QCOMPARE(contents(cwd.filePath(name)), bytes);
            // Simulate a version-1 entry written before export fields existed.
            settings.sync();
            auto json = QJsonDocument::fromJson(settings.value("Sessions/history").toByteArray()).object();
            auto entries = json["entries"].toArray();
            auto legacy = entries[0].toObject();
            for (const auto* field : {"exportFormat", "delimiter", "includeIsoTime", "includeVelocityInfo"})
                legacy.remove(field);
            entries[0] = legacy;
            json["entries"] = entries;
            settings.setValue("Sessions/history", QJsonDocument(json).toJson(QJsonDocument::Compact));
            settings.sync();
            history = session_history::read();
            QCOMPARE(history.size(), std::size_t(1));
            QCOMPARE(history[0].options.exportFormat, std::string("dat"));
            QVERIFY(!history[0].options.includeIsoTime && !history[0].options.includeVelocityInfo);
        }

        for (const auto& name : paths) QVERIFY(QFile::remove(cwd.filePath(name)));
        // Invalid configuration or a later invalid epoch bound must not write an earlier AOV.
        for (const auto& bad : {QStringList{"--format", "bad"}, QStringList{"--delimiter", "comma"},
                               QStringList{"--include-isotime"}, QStringList{"--format", "txt", "--include-velocity-info", "--aot", "1", "4"}}) {
            run(operations + bad, 1);
            QVERIFY(cwd.entryList({"*.dat", "*.txt", "*.csv"}, QDir::Files).isEmpty());
        }
        body window;
        emit window.findChild<WelcomeWidget*>()->sessionRequested(history[0]);
        QVERIFY(window.dynspecWidget->isVisible());
        auto* data = window.dynspecWidget->dataTable;
        QCOMPARE(data->size(), std::size_t(3));
        QCOMPARE(data->observation(0).mjd, data->observation(1).mjd);
        for (const auto& [name, bytes] : reference)
            QCOMPARE(contents(cwd.filePath(name)), bytes);
        // The staged batch must restore the desktop configuration, not leave CLI options active.
        using Format = spectral_container::ExportFormat;
        QCOMPARE(data->getExportFormat(), desktopFormat == "csv" ? Format::Csv : Format::Text);
        QCOMPARE(data->getCsvSeparator(), ';');
        QCOMPARE(data->includesIsoTime(), desktopMetadata);
        QCOMPARE(data->includesVelocityInfo(), desktopMetadata);
        QCOMPARE(settings.value("Export/format").toString(), desktopFormat);
        QCOMPARE(settings.value("Export/csvSeparator").toString(), QString(";"));
        QCOMPARE(settings.value("Export/includeIsoTime").toBool(), desktopMetadata);
        QCOMPARE(settings.value("Export/includeVelocityInfo").toBool(), desktopMetadata);

        // Direct GUI scientific exporter calls with identical local-channel settings.
        data->setExportFormat(format == "csv" ? Format::Csv : format == "txt" ? Format::Text : Format::Legacy,
                              delimiter == "semicolon" ? ';' : ',');
        data->setIncludeIsoTime(metadata);
        data->setIncludeVelocityInfo(metadata);
        data->averageOverVelocity4Pols(100, 110, data->includesIsoTime());
        data->averageOverVelocity4Pols(101, 101, data->includesIsoTime());
        data->averOverTime4Pols(1, 1);
        data->averOverTime4Pols(1, 3);
        for (const auto& [name, bytes] : reference)
            QCOMPARE(contents(cwd.filePath(name)), bytes);

        // Distinct batch configurations must not overwrite one another in history.
        auto alternative = history[0];
        alternative.id.clear();
        alternative.options.exportFormat = format == "dat" ? "txt" : "dat";
        alternative.options.delimiter.clear();
        alternative.options.includeIsoTime = false;
        alternative.options.includeVelocityInfo = false;
        const auto distinct = session_history::record(alternative);
        QVERIFY(distinct.id != history[0].id);
        QCOMPARE(session_history::read().size(), std::size_t(2));

        // A genuine write error in AOT must leave previously completed AOVs intact.
        const auto blocked = QString::fromStdString(data->getAverOverTimeFileName(1, 1));
        const auto firstAov = QString::fromStdString(data->getAverOverVelFileName(100, 110));
        const auto secondAov = QString::fromStdString(data->getAverOverVelFileName(101, 101));
        const auto lastAot = QString::fromStdString(data->getAverOverTimeFileName(1, 3));
        for (const auto& name : paths) QVERIFY(QFile::remove(cwd.filePath(name)));
        QVERIFY(QDir().mkdir(blocked));
        run(operations + options, 1);
        QCOMPARE(contents(firstAov), reference.at(QFileInfo(firstAov).fileName()));
        QCOMPARE(contents(secondAov), reference.at(QFileInfo(secondAov).fileName()));
        QVERIFY(!QFileInfo::exists(lastAot));
    }

    void contextMenuClassification()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("first.fits"));
        copyFixture(nextFixture, root.filePath("next.fits"));
        auto session = definition(root.path(), InputType::Automatic, {"first.fits", "next.fits"});
        spectral_container loaded;
        session.load(loaded);
        session_history::record(session, true);

        body window;
        auto* tree = window.findChild<QTreeWidget*>("recentSessions");
        QVERIFY(tree);
        auto choose = [&](const QString& label) {
            QTimer::singleShot(0, tree, [label] {
                auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if (!menu)
                    return;
                for (auto* action : menu->actions()) {
                    if (action->text() == label) {
                        menu->setActiveAction(action);
                        QTest::keyClick(menu, Qt::Key_Return);
                        return;
                    }
                }
                menu->close();
            });
            emit tree->customContextMenuRequested(tree->visualItemRect(tree->topLevelItem(0)).center());
        };

        choose("Keep the last resolved files fixed");
        QCOMPARE(session_history::read().front().inputType, InputType::Files);
        QCOMPARE(tree->topLevelItem(0)->text(1), QString("Fixed files"));
        choose("Use *.fits as a dynamic pattern");
        QCOMPARE(session_history::read().front().inputType, InputType::Pattern);
        QCOMPARE(tree->topLevelItem(0)->text(1), QString("Dynamic pattern"));
    }

    void spectrumToolbar_data()
    {
        QTest::addColumn<bool>("darkMode");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void spectrumToolbar()
    {
        QFETCH(bool, darkMode);
        QSettings("NCU","RT4SV++").setValue("Appearance/darkMode", darkMode);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        std::vector<std::string> files;
        for (int i=0; i<100; ++i) {
            const auto name = QString("row-%1.fits").arg(i);
            copyFixture(i%2 ? earlyFixture : nextFixture, root.filePath(name));
            files.push_back(name.toStdString());
        }
        body window;
        window.show();
        emit window.findChild<WelcomeWidget*>()->sessionRequested(definition(root.path(), InputType::Files, files));
        auto* view = window.dynspecWidget;
        auto& data = *view->dataTable;
        QCOMPARE(data.size(), std::size_t(100));
        data.flag(1);
        const auto flags=root.filePath("flagged_obs.dat");
        const auto savedFlags=contents(flags);
        QVERIFY(!savedFlags.isEmpty());
        auto* bar = view->spectrumTools;
        auto* more = bar->findChild<QToolButton*>("spectrumOverflow");
        QVERIFY(more);
        QVERIFY(!view->findChild<QAction*>("resetAnalysisRange"));
        auto* menu = view->rotationTools->menu();
        QVERIFY(menu->actions().contains(view->saveCurrent));
        QVERIFY(menu->actions().contains(view->saveEdition));
        QList<QWidget*> controls{view->numberOfRotatedChannelsSpinBox};
        for (auto* button : bar->findChildren<QToolButton*>()) {
            QVERIFY(button->defaultAction()!=view->saveEdition);
            controls.append(button);
        }
        auto geometry = [&] {
            QCoreApplication::processEvents();
            QList<QRect> result;
            for (QWidget* w : QList<QWidget*>{bar,view->heatMapPlot,view->spectrumPlot,view->lcsPlot})
                result.append(QRect(w->mapTo(&window,QPoint()),w->size()));
            for (auto* w : controls)
                result.append(w->isVisible() ? QRect(w->mapTo(&window,QPoint()),w->size()) : QRect());
            return result;
        };
        auto checkRow = [&] {
            QRegion occupied;
            for (auto* w : controls) {
                if (!w->isVisible()) continue;
                QRect r(w->mapTo(bar,QPoint()),w->size());
                QVERIFY(bar->rect().contains(r));
                QVERIFY(r.contains(QPoint(r.center().x(),bar->rect().center().y())));
                QVERIFY(!occupied.intersects(r));
                occupied += r;
            }
            QVERIFY(view->rotationTools->isVisible());
            QVERIFY(!more->menu()->actions().contains(view->saveEdition));
            QCOMPARE(more->isVisible(), !more->menu()->isEmpty());
        };
        view->choosePolLHC();
        AcknowledgeMessages accept;
        QTimer dismiss;
        connect(&dismiss,&QTimer::timeout,view,[] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (dialog && dialog->windowTitle()=="Edited spectra") dialog->accept();
        });
        dismiss.start(5);
        for (const QSize size : {QSize(1024,768),QSize(1366,768),QSize(1920,1080),QSize(2560,1440)}) {
            window.resize(size);
            QCoreApplication::processEvents();
            view->setMapPressed(0,100);
            const auto clean = geometry();
            checkRow();
            if (size.width()==1024) QVERIFY(more->isVisible());
            if (size.width()==2560) QVERIFY(!more->isVisible());
            view->rotatePlus();
            QVERIFY(view->rotationTools->text().contains("1 unsaved"));
            QCOMPARE(geometry(),clean);
            view->rotatePlus();
            view->rotateMinus();
            view->numberOfRotatedChannelsSpinBox->setValue(123);
            view->rotateAllPols->setChecked(false);
            view->setMapPressed(99,1500);
            QCOMPARE(geometry(),clean);
            view->setMaxEpochOnHeatMap();
            view->setMaxVelOnHeatMap();
            view->setMapPressed(0,100);
            view->setMinEpochOnHeatMap();
            view->setMinVelOnHeatMap();
            QVERIFY(view->analysisVelocity);
            QCOMPARE(geometry(),clean);
            if (more->isVisible()) {
                auto* action = view->xDownBorder;
                if (more->menu()->actions().contains(action)) {
                    view->setMapPressed(1,100);
                    more->menu()->popup(bar->mapToGlobal(QPoint()));
                    more->menu()->setActiveAction(action);
                    QTest::keyClick(more->menu(),Qt::Key_Return);
                    QCOMPARE(view->minObsNumber,1UL);
                    view->setMapPressed(0,100);
                }
            }
            const auto path=root.filePath("row-0.fits");
            const auto bytes=contents(path);
            QVERIFY(!bytes.isEmpty());
            const auto rotated=data.observation(0).flux[Lhc][100];
            CurveTimeRange time(view,&window);
            time.reset();
            time.findChild<QComboBox*>("curveTimeMode")->setCurrentIndex(0);
            window.resetDS->trigger();
            QCOMPARE(data.observation(0).flux[Lhc][100],rotated);
            QCOMPARE(contents(path),bytes);
            QCOMPARE(contents(flags),savedFlags);
            QVERIFY(!view->analysisVelocity);
            QCOMPARE(view->minObsNumber,0UL);
            QVERIFY(data.hasEdits() && view->undoRotation->isEnabled());
            view->undoRotation->trigger();
            view->undoAllRotations->trigger();
            QVERIFY(!data.hasEdits());
            QCOMPARE(geometry(),clean);
            for (auto* save : {view->saveCurrent,view->saveEdition}) {
                view->rotatePlus();
                QVERIFY(save->isEnabled());
                const int before = accept.confirmations;
                save->trigger();
                QCOMPARE(accept.confirmations,before+1);
                QVERIFY(!data.hasEdits());
                QCOMPARE(geometry(),clean);
            }
        }
        const auto clean = geometry();
        int first = 1;
        for (int last : {9,10,99,100}) {
            data.rotateRange(first,last,1,15);
            emit view->nativeSpectraChanged();
            QVERIFY(view->rotationTools->text().contains(QString("%1 unsaved").arg(last)));
            QCOMPARE(geometry(),clean);
            first = last+1;
        }
        view->undoAllRotations->trigger();
        QCOMPARE(geometry(),clean);

        // Isolate the strip for a one-pixel sweep. Otherwise the parent grid
        // immediately restores its 6/10 share when a group changes visibility.
        view->grid->setEnabled(false);
        const int low = bar->minimumSizeHint().width(), high = bar->sizeHint().width();
        QList<int> counts;
        for (int width=high; width>=low; --width) {
            bar->resize(width,bar->height());
            QCOMPARE(bar->width(),width);
            checkRow();
            counts.append(more->menu()->actions().size());
        }
        QVERIFY(counts.first()==0 && counts.last()>0);
        for (int width=low; width<=high; ++width) {
            bar->resize(width,bar->height());
            QCOMPARE(bar->width(),width);
            checkRow();
            QCOMPARE(more->menu()->actions().size(),counts[high-width]);
        }
        view->grid->setEnabled(true);
        QCOMPARE(view->numberOfRotatedChannelsSpinBox->value(),123);
        QVERIFY(!view->rotateAllPols->isChecked());
    }

    void dynamicSpectrumNavigation_data()
    {
        QTest::addColumn<bool>("darkMode");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void dynamicSpectrumNavigation()
    {
        QFETCH(bool, darkMode);
        QSettings settings("NCU", "RT4SV++");
        settings.setValue("Appearance/darkMode", darkMode);
        settings.setValue("DynamicSpectrum/logScale", darkMode);
        body window;
        window.resize(1024, 600);
        const auto session = definition(QDir(fixtures_).absolutePath(), InputType::Files,
                                        {earlyFixture.toStdString(), nextFixture.toStdString(),
                                         lateFixture.toStdString()});
        emit window.findChild<WelcomeWidget*>()->sessionRequested(session);
        auto* view = window.dynspecWidget;
        view->choosePolLHC();
        view->dataTable->setNormalizationCoeffs(151, 175);
        view->normalizationB = true;
        view->updateHeatMap();
        QCoreApplication::processEvents();

        auto* plot = view->heatMapPlot;
        const auto epochs = MapProbe{*view}.fullTimeRange();
        const auto velocities = MapProbe{*view}.fullVelocityRange();
        const auto fullColors = MapProbe{*view}.dataRange();
        view->setMapPressed(1, 150);
        view->setMinEpochOnHeatMap();
        view->setMinVelOnHeatMap();
        QCOMPARE(plot->xAxis->range().lower, MapProbe{*view}.timeEdges()[1]);
        QCOMPARE(plot->yAxis->range().lower, MapProbe{*view}.velocityEdges()[150]);
        view->setMapPressed(2, 1500);
        view->setMaxEpochOnHeatMap();
        view->setMaxVelOnHeatMap();
        QCOMPARE(plot->xAxis->range().upper, MapProbe{*view}.timeEdges()[3]);
        QCOMPARE(plot->yAxis->range().upper, MapProbe{*view}.velocityEdges()[1501]);
        const auto restricted = plot->xAxis->range();
        const auto restrictedVelocity = plot->yAxis->range();
        QCOMPARE(view->minObsNumber, 1UL);
        QCOMPARE(view->minRangeVelIndex, 150UL);
        const auto center = plot->axisRect()->rect().center();
        QWheelEvent out(center, plot->mapToGlobal(center), QPoint(), QPoint(0, -1200),
                        Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(plot, &out);
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        QCOMPARE(view->minObsNumber, 1UL); // navigation did not change analysis selection
        QCOMPARE(view->maxRangeVelIndex, 1500UL);

        // Pan a narrow camera toward the earlier observation outside analysis bounds.
        plot->xAxis->setRange(restricted.lower, restricted.lower + restricted.size()/3);
        plot->yAxis->setRange(restrictedVelocity.lower, restrictedVelocity.lower + restrictedVelocity.size()/3);
        plot->replot();
        const auto zoomedEpochs = plot->xAxis->range();
        const auto zoomedVelocities = plot->yAxis->range();
        const auto rect = plot->axisRect()->rect();
        const auto start = rect.center();
        const auto end = start + QPoint(rect.width(), -rect.height());
        QTest::mousePress(plot, Qt::MiddleButton, Qt::NoModifier, start);
        QCOMPARE(plot->cursor().shape(), Qt::ClosedHandCursor);
        QMouseEvent move(QEvent::MouseMove, end, plot->mapToGlobal(end), Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
        QCoreApplication::sendEvent(plot, &move);
        QVERIFY(plot->xAxis->range().lower < zoomedEpochs.lower);
        QVERIFY(plot->yAxis->range().lower < zoomedVelocities.lower);
        QTest::mouseRelease(plot, Qt::MiddleButton, Qt::NoModifier, end);
        QCOMPARE(plot->cursor().shape(), Qt::CrossCursor);
        QCOMPARE(view->xIndex, 2UL);
        QCOMPARE(view->yIndex, 1500UL);
        view->setMapPressed(0, 40);
        QCOMPARE(view->xIndex, 0UL);
        QCOMPARE(view->yIndex, 40UL);

        QToolButton* reset = nullptr;
        for (auto* button : view->spectrumTools->findChildren<QToolButton*>()) {
            if (button->text() == QStringLiteral("Reset map")) reset = button;
        }
        QVERIFY(reset);
        QVERIFY(!reset->icon().isNull());
        window.activateWindow();
        QCoreApplication::processEvents();
        QTest::keyClick(plot,Qt::Key_B);
        QCOMPARE(plot->xAxis->range(),epochs);
        QCOMPARE(plot->yAxis->range(),velocities);
        QCOMPARE(view->minObsNumber,0UL);
        QCOMPARE(view->maxObsNumber,2UL);
        QCOMPARE(view->minRangeVelIndex,0UL);
        QCOMPARE(view->maxRangeVelIndex,2047UL);
        QVERIFY(!view->analysisVelocity);
        view->setMapPressed(1,150);
        view->setMinEpochOnHeatMap();
        view->setMinVelOnHeatMap();
        view->setMapPressed(0,40);
        QTest::mouseClick(reset, Qt::LeftButton);
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        QTRY_COMPARE(MapProbe{*view}.dataRange(), fullColors);
        QVERIFY(!view->analysisVelocity);
        QCOMPARE(view->minObsNumber, 0UL);
        QCOMPARE(view->minRangeVelIndex, 0UL);
        QCOMPARE(view->xIndex, 0UL);
        QCOMPARE(view->yIndex, 40UL);
        QVERIFY(view->polLHC);
        QVERIFY(view->normalizationB);
        const auto firstSample = QPoint(qRound(plot->xAxis->coordToPixel(MapProbe{*view}.timeCenters()[0])),
                                        qRound(plot->yAxis->coordToPixel(MapProbe{*view}.velocityCenters()[100])));
        QTest::mouseClick(plot, Qt::LeftButton, Qt::NoModifier, firstSample);
        QCOMPARE(view->xIndex, 0UL);
        QVERIFY(std::abs(int(view->yIndex)-100) < 15); // pixel quantization at wide view
        QWheelEvent wheel(center, plot->mapToGlobal(center), QPoint(), QPoint(0, 120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(plot, &wheel);
        QVERIFY(plot->xAxis->range().size() < epochs.size());
        QVERIFY(plot->yAxis->range().size() < velocities.size());
        QCoreApplication::processEvents();
        QCOMPARE(view->lcsPlot->xAxis->range(), plot->xAxis->range());
        QCOMPARE(view->spectrumPlot->xAxis->range(), plot->yAxis->range());
        view->resetHeatMap();
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        view->spectrumPlot->xAxis->setRange(-10, -5);
        view->lcsPlot->xAxis->setRange(epochs.lower, epochs.center());
        view->setMapPressed(view->xIndex, view->yIndex);
        QCOMPARE(view->spectrumPlot->xAxis->range(), velocities);
        QCOMPARE(view->lcsPlot->xAxis->range(), epochs);
        const auto bounds = plot->axisRect()->rect();
        const auto left = bounds.topLeft() + QPoint(bounds.width()/4,bounds.height()/4);
        const auto right = bounds.bottomRight() - QPoint(bounds.width()/4,bounds.height()/4);
        QTest::mousePress(plot, Qt::LeftButton, Qt::NoModifier, left);
        QTest::mouseMove(plot, right);
        QTest::keyClick(plot, Qt::Key_Escape);
        QTest::mouseRelease(plot, Qt::LeftButton, Qt::NoModifier, right);
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        QTest::mousePress(plot, Qt::LeftButton, Qt::NoModifier, left);
        QTest::mouseMove(plot, right);
        QTest::mouseRelease(plot, Qt::LeftButton, Qt::NoModifier, right);
        QVERIFY(plot->xAxis->range().size() < epochs.size());
        QVERIFY(plot->yAxis->range().size() < velocities.size());
        view->resetHeatMap();
        const QPoint axisOnly(bounds.center().x(), bounds.bottom()+5);
        QWheelEvent onlyX(axisOnly, plot->mapToGlobal(axisOnly), QPoint(), QPoint(0,120),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(plot, &onlyX);
        QVERIFY(plot->xAxis->range().size() < epochs.size());
        QCOMPARE(plot->yAxis->range(), velocities);
        QCOMPARE(plot->xAxis2->range(),plot->xAxis->range());
        view->resetHeatMap();plot->replot();
        const QPoint upper(plot->axisRect()->rect().center().x(),plot->axisRect()->rect().top()-8);
        QWheelEvent topWheel(upper,plot->mapToGlobal(upper),QPoint(),QPoint(0,120),
                             Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(plot,&topWheel);
        QVERIFY(plot->xAxis->range().size()<epochs.size());
        QCOMPARE(plot->yAxis->range(),velocities);
        QCOMPARE(plot->xAxis2->range(),plot->xAxis->range());
        QCOMPARE(view->lcsPlot->xAxis2->range(),view->lcsPlot->xAxis->range());
    }

    void heterogeneousGeometryAndSelection()
    {
        std::vector<Observation> records(4);
        const std::vector<std::vector<double>> axes{{-4,-2,1,7},{8,3,1,-1,-3},{20,22,24},{-3.5,-1.5,1.5,4.5}};
        for (std::size_t i=0;i<records.size();++i) {
            auto& record=records[i];
            record.source="native grids"; record.filename=std::to_string(i); record.mjd=55000+(i==3?5:i);
            record.velocityKmPerSecond=SharedAxis(axes[i]);
            std::vector<double> channels(axes[i].size());
            for(std::size_t j=0;j<channels.size();++j) channels[j]=j+1;
            record.channels=SharedAxis(channels);
            for(std::size_t pol=0;pol<4;++pol) {
                auto row=channels;
                for(auto& v:row) v+=10*i+100*pol;
                record.flux[pol]=SampleRow(std::move(row));
            }
            record.rms.fill(.1*(i+1));
        }
        records[3].flux[StokesI].edit([](auto& row) { row[2] = std::numeric_limits<double>::quiet_NaN(); });
        spectral_container data(std::move(records));
        heat_map_widget view(&data); view.resize(1300,800); view.show(); view.firstPlotOnDynamicSpectrum();
        QCoreApplication::processEvents();
        MapProbe probe{view};auto* map=&probe; auto* plot=view.heatMapPlot;
        QVERIFY(!map->homogeneous()); QCOMPARE(map->fullVelocityRange(),rt4plot::Range(-5,25));
        QCOMPARE(map->channelAt(1,8),0); QCOMPARE(map->channelAt(1,-4),4);
        QCOMPARE(map->channelAt(2,1),-1); QCOMPARE(map->channelAt(2,25),2);
        QCOMPARE(map->nativeCellRange(1,0),rt4plot::Range(5.5,10.5));
        view.setMapPressed(0,2);
        QCOMPARE(view.requestedVelocity(),1.0);
        QCOMPARE(view.lcsPlot->graph(0)->data()->at(1)->value,13.0);
        QVERIFY(std::isnan(view.lcsPlot->graph(0)->data()->at(2)->value));
        QVERIFY(std::isnan(view.lcsPlot->graph(0)->data()->at(3)->value));
        view.nextEpoch();
        QCOMPARE(view.xIndex,1UL); QCOMPARE(view.yIndex,2UL);
        QCOMPARE(view.spectrumPlot->graph(0)->data()->size(),5);
        view.nextEpoch();
        QVERIFY(!view.hasSelectedChannel()); QVERIFY(!view.heatMapPlot->scene().interaction.selection);
        QCOMPARE(view.requestedVelocity(),1.0);
        QCOMPARE(view.spectrumPlot->graph(0)->data()->size(),3);
        QVERIFY(view.leftLabel->text().contains("Unavailable"));
        view.prevEpoch(); QVERIFY(view.hasSelectedChannel());
        view.nextChan(); QCOMPARE(view.requestedVelocity(),-1.0);
        view.setMapPressed(0,2);
        auto check=[&](Polarization pol,bool log) {
            const rt4plot::Range time=map->fullTimeRange(),vel(-2,5);
            std::vector<double> values;
            double rms=0; int contributors=0;
            for(std::size_t i=0;i<data.size();++i) {
                auto ordered=axes[i]; const bool ascending=ordered.front()<ordered.back();
                if(!ascending)std::reverse(ordered.begin(),ordered.end());
                const auto axis=SharedAxis(ordered);VelocityGrid grid(axis);
                bool any=false;
                for(std::size_t j=0;j<ordered.size();++j) {
                    if(grid.edge(j+1)<=vel.lower||grid.edge(j)>=vel.upper)continue;
                    const auto ch=ascending?j:ordered.size()-1-j;
                    const auto value=data.observation(i).flux[pol][ch];
                    if(std::isfinite(value)){values.push_back(value);any=true;}
                }
                if(any){++contributors;rms+=data.observation(i).rms[pol];}
            }
            std::sort(values.begin(),values.end());
            const auto upper=values[values.size()-values.size()/1000-1];
            auto range=map->visibleColorRange(time,vel,log);
            QVERIFY(std::abs(range.lower-2*rms/contributors)<1e-12);
            QCOMPARE(range.upper,upper);
        };
        for(auto pol:{StokesI,StokesV,Lhc,Rhc}) {
            switch(pol){case StokesI:view.choosePolI();break;case StokesV:view.choosePolV();break;case Lhc:view.choosePolLHC();break;case Rhc:view.choosePolRHC();break;}check(pol,false);check(pol,true);
        }
        view.choosePolI();
        plot->replot();
        QVERIFY(!map->viewportRaster().isNull());
        auto pixelAt=[&](double time,double vel) {
            const auto raster=map->viewportRaster();
            const auto rect=plot->axisRect()->rect();
            const int x=std::clamp(int((plot->xAxis->coordToPixel(time)-rect.left())*raster.width()/rect.width()),0,raster.width()-1);
            const int y=std::clamp(int((plot->yAxis->coordToPixel(vel)-rect.top())*raster.height()/rect.height()),0,raster.height()-1);
            return raster.pixel(x,y);
        };
        QCOMPARE(qAlpha(pixelAt(55002,1)),0);
        QCOMPARE(qAlpha(pixelAt(55005,1)),0); // missing amplitude native bin extends to epoch 3's time bin
        QCOMPARE(pixelAt(55001,8),map->gradient().color(11.,map->dataRange()));
        for(auto pol:{StokesI,StokesV,Lhc,Rhc}) {
            switch(pol) {
            case StokesI:view.choosePolI();break;
            case StokesV:view.choosePolV();break;
            case Lhc:view.choosePolLHC();break;
            case Rhc:view.choosePolRHC();break;
            }
            for(bool logarithmic:{false,true}) {
                view.setLogScale->setChecked(logarithmic);view.setLogScale_slot();plot->replot();view.renderHost()->capture();
                auto gradient=map->gradient();
                QCOMPARE(pixelAt(55001,8),gradient.color(data.observation(1).flux[pol][0],map->dataRange(),logarithmic));
                QCOMPARE(qAlpha(pixelAt(55002,1)),0);
            }
        }
        view.setLogScale->setChecked(false);view.setLogScale_slot();view.choosePolI();
        data.setNormalizationCoeffs(3,3);
        view.normalizationB=true;view.updateHeatMap();plot->replot();view.renderHost()->capture();
        QCOMPARE(qAlpha(pixelAt(55005,4.5)),0);
        QCOMPARE(pixelAt(55001,8),map->gradient().color(11./13.,map->dataRange()));
        data.clearNormalization();view.normalizationB=false;view.updateHeatMap();plot->replot();
        const QPoint click(qRound(plot->xAxis->coordToPixel(55001)),qRound(plot->yAxis->coordToPixel(8)));
        QTest::mouseClick(plot,Qt::LeftButton,Qt::NoModifier,click);
        QCOMPARE(view.xIndex,1UL); QCOMPARE(view.yIndex,0UL);
        view.setMinVelOnHeatMap();
        QCOMPARE(plot->yAxis->range().lower,5.5);
        QCOMPARE(plot->yAxis->range().upper,25.);
        view.resetHeatMap(); QCOMPARE(plot->yAxis->range(),map->fullVelocityRange());
        QCOMPARE(view.requestedVelocity(),8.);
        plot->yAxis->setRange(19,25);plot->replot();
        QCOMPARE(plot->yAxis->range(),rt4plot::Range(19,25));
        QVERIFY(view.spectrumPlot->xAxis->range()==plot->yAxis->range());
        const auto panStart=plot->axisRect()->rect().center();
        QTest::mousePress(plot,Qt::MiddleButton,Qt::NoModifier,panStart);
        const auto panEnd=panStart-QPoint(0,plot->axisRect()->rect().height()/2);
        QMouseEvent move(QEvent::MouseMove,panEnd,plot->mapToGlobal(panEnd),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);
        QCoreApplication::sendEvent(plot,&move);
        QTest::mouseRelease(plot,Qt::MiddleButton,Qt::NoModifier,panEnd);
        QVERIFY(plot->yAxis->range().lower<19.);
        view.resetHeatMap();
        QCOMPARE(view.requestedVelocity(),8.);
        const auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            for(bool dark:{false,true}) {
                view.darthMode(dark);plot->replot();QCoreApplication::processEvents();
                QVERIFY(view.grab().save(QDir(screenshots).filePath(dark?"heterogeneous-dark.png":"heterogeneous-light.png")));
            }
        }
    }

    void heterogeneousFitsAovForm()
    {
        const auto fixtureDir=qEnvironmentVariable("RT4SVPP_VELOCITY_FIXTURES");
        if(fixtureDir.isEmpty()) QSKIP("Set RT4SVPP_VELOCITY_FIXTURES to generated native-grid FITS directory");
        QTemporaryDir root; QVERIFY(root.isValid());
        QStringList names{"identical-a.fits","identical-b.fits","subchannel.fits","one-channel.fits","fine.fits","partial.fits","disjoint.fits","missing.fits"};
        for(const auto& name:names) QVERIFY(QFile::copy(QDir(fixtureDir).filePath(name),root.filePath(name)));
        body window; window.resize(1300,800);window.show();
        auto* welcome=window.findChild<WelcomeWidget*>();
        std::vector<std::string> inputs;
        for(const auto& name:names) inputs.push_back(name.toStdString());
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,inputs));
        auto* view=window.dynspecWidget;
        QCOMPARE(view->dataTable->size(),std::size_t(8));
        QCOMPARE(view->heatMapPlot->xAxis->label(),QString("MJD"));
        view->setMapPressed(0,75);
        const auto mapScreenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!mapScreenshots.isEmpty()) {
            QDir().mkpath(mapScreenshots);
            for(bool dark:{false,true}) {
                window.set_dark_mode(dark);QCoreApplication::processEvents();
                view->resetHeatMap();
                QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(mapScreenshots).filePath(dark?"native-fits-dark.png":"native-fits-light.png")));
                view->heatMapPlot->yAxis->setRange(-1,3);
                view->heatMapPlot->replot();
                QCoreApplication::processEvents();
                auto* plot=view->heatMapPlot;
                const auto& raster=MapProbe{*view}.viewportRaster();
                const auto rect=plot->axisRect()->rect();
                const auto cell=MapProbe{*view}.temporalCellRange(1);
                const double time=cell.lower+0.25*cell.size(),velocity=1.3;
                const int representative=MapProbe{*view}.epochAt(time);
                const int rx=std::clamp(int((plot->xAxis->coordToPixel(time)-rect.left())*raster.width()/rect.width()),0,raster.width()-1);
                const int ry=std::clamp(int((plot->yAxis->coordToPixel(velocity)-rect.top())*raster.height()/rect.height()),0,raster.height()-1);
                const auto center=plot->yAxis->pixelToCoord(rect.top()+(ry+.5)*rect.height()/raster.height());
                const auto channel=MapProbe{*view}.channelAt(representative,center);
                const auto amplitude=MapProbe{*view}.sample(representative,channel);
                auto gradient=MapProbe{*view}.gradient();
                const auto expectedPixel=gradient.color(amplitude,MapProbe{*view}.dataRange());
                QCOMPARE(raster.pixel(rx,ry),expectedPixel);
                auto frame=plot->grab().toImage();
                const auto dpr=plot->devicePixelRatioF();
                const auto actual=frame.pixel(qRound(plot->xAxis->coordToPixel(time)*dpr),qRound(plot->yAxis->coordToPixel(velocity)*dpr));
                QCOMPARE(actual,expectedPixel);
                QVERIFY(window.grab().save(QDir(mapScreenshots).filePath(dark?"native-fits-zoom-dark.png":"native-fits-zoom-light.png")));
            }
        }
        view->resetHeatMap();
        const auto expectedCurve=view->selectedLightCurve();
        QTimer::singleShot(0,&window,[] {
            if(auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for(auto* action:menu->actions()) if(action->text()=="Add to Light Curve View") {
                    QTimer::singleShot(0,qApp,acceptFullTime);
                    menu->setActiveAction(action);QTest::keyClick(menu,Qt::Key_Return);return;
                }
                menu->close();
            }
        });
        const auto pointer=QPoint(qRound(view->heatMapPlot->xAxis->coordToPixel(view->dataTable->observation(6).mjd)),
                                  qRound(view->heatMapPlot->yAxis->coordToPixel(30)));
        emit view->heatMapPlot->customContextMenuRequested(pointer);
        QCOMPARE(window.lightCurveWidget->curveCount(),std::size_t(1));
        QCOMPARE(window.lightCurveWidget->plot->graph(0)->data()->at(4)->value,expectedCurve.epochs[4].flux[StokesI]);
        QVERIFY(std::isnan(window.lightCurveWidget->plot->graph(0)->data()->at(6)->value));
        QCOMPARE(view->requestedVelocity(),expectedCurve.centralVelocity);
        window.lightCurveWidget->clear();
        window.openAOVSection();
        QCOMPARE(window.aovMode->currentIndex(),0);
        const auto defaultLow=window.aovLower->text().toDouble(),defaultHigh=window.aovUpper->text().toDouble();
        QCOMPARE(defaultLow,view->dataTable->observation(0).velocityKmPerSecond[74]);
        QCOMPARE(defaultHigh,view->dataTable->observation(0).velocityKmPerSecond[76]);
        auto findButton=[&](const QString& text) {
            for(auto* b:window.averOverVelocityWidget->findChildren<QPushButton*>())if(b->text()==text)return b;
            return static_cast<QPushButton*>(nullptr);
        };
        auto* queue=findButton("Queue interval"); auto* add=findButton("Add to Light Curve View");
        QVERIFY(queue&&add);
        queue->click();
        window.aovMode->setCurrentIndex(1);
        window.aovReference->setValue(5);
        window.averOverVelocityWidget->startingChannelInt->setValue(140);
        window.averOverVelocityWidget->endingChannelInt->setValue(146);
        queue->click();
        QCOMPARE(window.aovIntervals->count(),2);
        const auto second=view->dataTable->averageReferenceChannels(5,140,146);
        const auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            for(bool dark:{false,true}) {
                window.set_dark_mode(dark);QCoreApplication::processEvents();
                QVERIFY(window.averOverVelocityWidget->grab().save(QDir(screenshots).filePath(dark?"velocity-aov-dark.png":"velocity-aov-light.png")));
            }
        }
        add->click();
        QCOMPARE(window.lightCurveWidget->curveCount(),std::size_t(2));
        QCOMPARE(window.lightCurveWidget->plot->graph(1)->data()->at(4)->value,second.epochs[4].flux[StokesI]);
        QVERIFY(std::isnan(window.lightCurveWidget->plot->graph(1)->data()->at(6)->value));
        const auto saved=window.lightCurveWidget->plot->graph(1)->data()->at(4)->value;
        view->setMapPressed(5,50);
        QCOMPARE(window.lightCurveWidget->plot->graph(1)->data()->at(4)->value,saved);
        view->dataTable->setExportFormat(spectral_container::ExportFormat::Csv,';');
        view->dataTable->setIncludeVelocityInfo(true);
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        window.lightCurveWidget->exportCurves();
        const auto collectedPath=QString::fromStdString(view->dataTable->getVelocityAverageFileName(second));
        const auto expectedPath=root.filePath("expected.csv");
        view->dataTable->exportVelocityAverage(second,view->dataTable->includesIsoTime(),expectedPath.toStdString());
        QCOMPARE(contents(collectedPath),contents(expectedPath));
        // The direct multi-interval export path is independent of collection.
        window.openAOVSection();
        window.aovLower->setText("20");window.aovUpper->setText("21");queue->click();
        window.aovLower->setText("29");window.aovUpper->setText("31");queue->click();
        QTimer acknowledge;
        connect(&acknowledge,&QTimer::timeout,&window,[] {
            if(auto* dialog=dynamic_cast<CustomMessageBox*>(QApplication::activeModalWidget())) dialog->accept();
        });
        acknowledge.start(5);
        window.averOverVelocityWidget->make->click();
        acknowledge.stop();
        for(auto interval:{std::pair<double,double>{20,21},{29,31}}) {
            auto result=view->dataTable->averageVelocityInterval(interval.first,interval.second);
            const auto path=QString::fromStdString(view->dataTable->getVelocityAverageFileName(result));
            QVERIFY(QFileInfo::exists(path));
            QVERIFY(contents(path).contains("native_channel_count"));
        }
        window.set_dark_mode(true);window.set_dark_mode(false);
        window.open_rms_section_slot();
        QTRY_VERIFY(!window.rms_sec_w->integrationBusy()&&window.rms_sec_w->displayedIntegration());
        const auto full=window.rms_sec_w->displayedIntegration();
        QVERIFY(full->selection==spectral_container::IntegrationSelection::full());
        for(std::size_t i=0;i<view->dataTable->size();++i){
            const auto& epoch=view->dataTable->observation(i);
            const auto expected=spectral_analysis::integrate(epoch.velocityKmPerSecond,epoch.flux[StokesI],1,epoch.channels.size());
            const auto plotted=window.rms_sec_w->intVsTime->graph(0)->data()->at(i).value;
            if(std::isnan(expected))QVERIFY(std::isnan(plotted));else QCOMPARE(plotted,expected);
        }
        window.filesM->findChild<QAction*>("closeCurrentSession")->trigger();
        QVERIFY(view->dataTable->empty());QCOMPARE(window.lightCurveWidget->curveCount(),std::size_t(0));
        QVERIFY(MapProbe{*view}.timeCenters().empty());
    }

    void nonuniformGeometry()
    {
        std::vector<Observation> records(3);
        for (int i = 0; i < 3; ++i) {
            auto& record = records[i];
            record.source = "geometry";
            record.mjd = 55000 + (i == 2 ? 5 : i);
            record.channels = {1, 2, 3, 4};
            record.velocityKmPerSecond = {-4, -2, 1, 7};
            for (auto& row : record.flux) row = {1.0+i, 2.0+i, 3.0+i, 4.0+i};
            record.rms.fill(0.1);
        }
        auto duplicateRecords = records;
        spectral_container data(std::move(records));
        heat_map_widget view(&data);
        view.resize(1200, 750);
        view.show();
        view.firstPlotOnDynamicSpectrum();
        QCoreApplication::processEvents();
        MapProbe probe{view};auto* map=&probe;
        QCOMPARE(view.heatMapPlot->xAxis->label(),QString("MJD"));
        QVERIFY(map->timeEdges() == std::vector<double>({54999.5, 55000.5, 55003, 55007}));
        QVERIFY(map->velocityEdges() == std::vector<double>({-5,-3,-0.5,4,10}));
        QCOMPARE(map->epochAt(55000.5), 1);
        QCOMPARE(map->epochAt(55007), 2);
        QCOMPARE(map->epochAt(55007.01), -1);
        QCOMPARE(map->channelAt(-0.5), 2);
        QCOMPARE(map->channelAt(10), 3);
        QCOMPARE(map->sample(2, 3), 6.0);
        QCOMPARE(map->dataRange().upper, 6.);
        const auto range = view.heatMapPlot->xAxis->range();
        QVERIFY(range == map->fullTimeRange());
        // Check a rendered cell far from the crosshair and axes.
        view.setMapPressed(0,0);
        auto* plot = view.heatMapPlot;
        plot->replot();
        auto frame = plot->grab().toImage();
        const double dpr = plot->devicePixelRatioF();
        const QPoint pixel(qRound(plot->xAxis->coordToPixel(55005)*dpr),
                           qRound(plot->yAxis->coordToPixel(7)*dpr));
        auto gradient = map->gradient();
        QCOMPARE(frame.pixel(pixel), gradient.color(6., map->dataRange()));
        QTest::mouseClick(plot, Qt::LeftButton, Qt::NoModifier,
                          QPoint(qRound(plot->xAxis->coordToPixel(55005)), qRound(plot->yAxis->coordToPixel(7))));
        QCOMPARE(view.xIndex, 2UL);
        QCOMPARE(view.yIndex, 3UL);
        QCOMPARE(view.nativeView().timeCell(view.xIndex).lower, 55003.);
        QCOMPARE(map->nativeCellRange(view.xIndex,view.yIndex).lower, 4.);
        const auto hoverPoint = QPoint(qRound(plot->xAxis->coordToPixel(55000)),
                                      qRound(plot->yAxis->coordToPixel(-2)));
        QHelpEvent hover(QEvent::ToolTip, hoverPoint, plot->mapToGlobal(hoverPoint));
        QCoreApplication::sendEvent(plot, &hover);
        QVERIFY(QToolTip::text().contains("Observation 1"));
        QVERIFY(QToolTip::text().contains("Channel 2"));
        QCOMPARE(view.xIndex, 2UL);
        QCOMPARE(view.yIndex, 3UL);
        QToolTip::hideText();
        duplicateRecords[1].mjd = duplicateRecords[0].mjd;
        data = spectral_container(std::move(duplicateRecords));
        view.firstPlotOnDynamicSpectrum();
        QCOMPARE(view.heatMapPlot->xAxis->label(),QString("MJD"));
        QVERIFY(map->timeCenters() == std::vector<double>({55000,55005}));
        QVERIFY(map->timeEdges() == std::vector<double>({54997.5,55002.5,55007.5}));
        QCOMPARE(map->epochAt(55000), 0);
        QCOMPARE(map->epochAt(55005), 2);
        QCOMPARE(map->temporalCellRange(0),map->temporalCellRange(1));
        view.setMapPressed(1,2);
        QCOMPARE(view.xIndex,1UL);
        QCOMPARE(view.nativeView().timeCell(view.xIndex).lower,54997.5);
        QCOMPARE(view.lcsPlot->graph(1)->data()->at(0)->key,55000.);
        QCOMPARE(view.lcsPlot->graph(0)->data()->size(), 3);
        QCOMPARE(view.lcsPlot->graph(0)->data()->at(1)->key, 55000.);
        QCOMPARE(data.observation(1).mjd, data.observation(0).mjd);
        auto sameTime=data.observations();
        for(auto& record:sameTime) record.mjd=55000;
        data=spectral_container(std::move(sameTime));
        view.firstPlotOnDynamicSpectrum();
        QCOMPARE(view.heatMapPlot->xAxis2->range(),view.heatMapPlot->xAxis->range());
        QCOMPARE(view.lcsPlot->xAxis2->range(),view.lcsPlot->xAxis->range());
        QCOMPARE(map->timeCenters().size(),std::size_t(1));
        QCOMPARE(map->fullTimeRange(),rt4plot::Range(54999.5,55000.5));
        QCOMPARE(map->epochAt(55000),0);
        view.setMapPressed(0,2);
        view.nextEpoch();
        QCOMPARE(view.xIndex,1UL);
        view.nextEpoch();
        QCOMPARE(view.xIndex,2UL);
        QCOMPARE(view.lcsPlot->graph(0)->data()->size(),3);
        for(int i=0;i<3;++i) QCOMPARE(view.lcsPlot->graph(0)->data()->at(i)->key,55000.);
        QCOMPARE(view.nativeView().timeCell(view.xIndex).lower,54999.5);
        QCOMPARE(view.nativeView().timeCell(view.xIndex).upper,55000.5);
        const auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()){
            QDir().mkpath(screenshots);
            view.heatMapPlot->replot();
            QVERIFY(view.grab().save(QDir(screenshots).filePath("duplicate-single-mjd.png")));
        }

    }

    void exactVisiblePercentileAndMissing()
    {
        std::vector<Observation> records(3);
        for (int i = 0; i < 3; ++i) {
            auto& record = records[i];
            record.mjd = 55000 + i;
            record.source = "percentile";
            std::vector<double> channels(1001), velocities(1001), values(1001);
            for (int channel = 0; channel < 1001; ++channel) {
                channels[channel] = channel + 1;
                velocities[channel] = channel * 0.25;
                values[channel] = channel * 7 + i;
            }
            record.channels = SharedAxis(std::move(channels));
            record.velocityKmPerSecond = SharedAxis(std::move(velocities));
            for (auto& pol : record.flux) pol = SampleRow(values);
            record.rms.fill(i + 1);
        }
        spectral_container dataset(std::move(records));
        rt4plot::DatasetView native;native.publish(dataset);
        bool norm=false;
        auto statistics=[&](rt4plot::Range t,rt4plot::Range v,bool log){return rt4plot::exactStatistics(native,t,v,StokesI,norm).range(log);};
        auto expected = [&](bool normalized, int firstEpoch) {
            std::vector<double> values;
            for (int epoch = firstEpoch; epoch < 3; ++epoch)
                for (int channel = 0; channel < 1001; ++channel)
                    values.push_back(dataset.observation(epoch).flux[StokesI][channel] /
                        (normalized ? dataset.observation(epoch).normalization[StokesI] : 1.));
            std::sort(values.begin(), values.end());
            return values[values.size()-1-values.size()/1000];
        };
        const auto fullTime = native.timeRange();
        const auto fullVelocity = native.velocityRange();
        auto range = statistics(fullTime, fullVelocity, false);
        QCOMPARE(range.lower, 4.);
        QCOMPARE(range.upper, expected(false,0));
        QCOMPARE(statistics(fullTime,fullVelocity,true), range);
        dataset.setNormalizationCoeffs(1,1);
        norm=true;native.displayChanged();
        QVERIFY(std::isnan(native.sample(0,10,StokesI,true)));
        range = statistics(fullTime,fullVelocity,false);
        QCOMPARE(range.upper, expected(true,1));
        // A viewport touching only the left edge of epoch 1 must not
        // include it in the statistics.
        QCOMPARE(statistics(rt4plot::Range(native.timeEdges()[1],fullTime.upper),fullVelocity,false), range);
    }

    void lightCurveCollectionAndUnits()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        for (auto name : {"a.fits", "b.fits", "c.fits"}) {
            const auto path = root.filePath(name);
            copyFixture(name[0] == 'c' ? nextFixture : earlyFixture, path);
            fitsfile* file = nullptr;
            int status = 0;
            fits_open_diskfile(&file, path.toUtf8().constData(), READWRITE, &status);
            fits_movabs_hdu(file, 2, nullptr, &status);
            fits_update_key(file, TSTRING, "TUNIT1", const_cast<char*>("K"), nullptr, &status);
            fits_update_key(file, TSTRING, "TUNIT2", const_cast<char*>("K"), nullptr, &status);
            fits_close_file(file, &status);
            QCOMPARE(status, 0);
        }
        body window;
        window.resize(1300, 800);
        auto* welcome = window.findChild<WelcomeWidget*>();
        auto session = definition(root.path(), InputType::Files, {"a.fits", "b.fits", "c.fits"});
        emit welcome->sessionRequested(session);
        auto* view = window.dynspecWidget;
        auto* collection = window.lightCurveWidget;
        QCOMPARE(collection->curveCount(), std::size_t(0));
        QCOMPARE(view->heatMapPlot->xAxis->label(),QString("MJD"));
        QVERIFY(view->nativeColorScale()->label().contains("(K)"));
        QVERIFY(view->spectrumPlot->yAxis->label().contains("(K)"));
        QVERIFY(view->lcsPlot->yAxis->label().contains("(K)"));
        QCOMPARE(window.ssWidget->SingleSpectrumWidget->yAxis->label(),QString("Amplitude"));
        emit view->addSpectrumRequested(0,StokesI);
        QVERIFY(window.ssWidget->SingleSpectrumWidget->yAxis->label().contains("(K)"));
        QVERIFY(collection->plot->yAxis->label().contains("(K)"));
        QCOMPARE(view->heatMapPlot->xAxis2->range(),view->heatMapPlot->xAxis->range());
        QCOMPARE(view->lcsPlot->xAxis2->range(),view->lcsPlot->xAxis->range());
        QVERIFY(view->spectrumPlot->xAxis2->label().isEmpty());
        view->setMapPressed(1, 1000);
        view->choosePolV();
        QTimer::singleShot(0, &window, [] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu) return;
            for (auto* action : menu->actions()) {
                if (action->text() == "Add to Light Curve View") {
                    QTimer::singleShot(0,qApp,acceptFullTime);
                    menu->setActiveAction(action);
                    QTest::keyClick(menu, Qt::Key_Return);
                    return;
                }
            }
            menu->close();
        });
        const auto pointer = QPoint(qRound(view->heatMapPlot->xAxis->coordToPixel(view->dataTable->observation(2).mjd)),
                                    qRound(view->heatMapPlot->yAxis->coordToPixel(MapProbe{*view}.velocityCenters()[1400])));
        emit view->heatMapPlot->customContextMenuRequested(pointer);
        QCOMPARE(collection->curveCount(), std::size_t(1));
        QCOMPARE(view->xIndex, 1UL);
        QCOMPARE(view->yIndex, 1000UL);
        auto* graph = collection->plot->graph(0);
        QCOMPARE(graph->data()->at(1)->key, view->dataTable->observation(1).mjd);
        QCOMPARE(graph->data()->at(1)->value, view->dataTable->observation(1).flux[StokesV][1000]);
        QVERIFY(graph->name().contains("Velocity"));
        QVERIFY(graph->name().endsWith("V"));
        const auto firstValue = graph->data()->at(1)->value;
        collection->plot->xAxis->setRange(1.2, 2.4);
        collection->legend->setChecked(false);
        view->setMapPressed(2, 1300);
        view->choosePolLHC();
        QCOMPARE(graph->data()->at(1)->value, firstValue);
        QCOMPARE(collection->plot->xAxis->range(), rt4plot::Range(1.2,2.4));
        QVERIFY(!collection->plot->legend->visible());

        window.openAOVSection();
        window.aovMode->setCurrentIndex(1);
        window.averOverVelocityWidget->startingChannelInt->setValue(100);
        window.averOverVelocityWidget->endingChannelInt->setValue(110);
        const auto expected = view->dataTable->averageOverVelocity(100,110);
        QPushButton* add = nullptr;
        for (auto* b : window.averOverVelocityWidget->findChildren<QPushButton*>())
            if (b->text() == "Add to Light Curve View") add = b;
        QVERIFY(add);
        add->click();
        QVERIFY(collection->isVisible());
        QCOMPARE(collection->curveCount(), std::size_t(2));
        QCOMPARE(collection->plot->graph(1)->data()->at(2)->value, expected.epochs[2].flux[Lhc]);
        QVERIFY(collection->plot->graph(1)->name().contains("AOV"));
        // Adding data outside the manual camera expands it; previous range
        // stays included, and the complete new visible curve is accessible.
        QVERIFY(collection->plot->xAxis->range().lower <= 1.2);
        QVERIFY(collection->plot->xAxis->range().upper >= view->dataTable->observation(2).mjd);
        collection->legend->setChecked(true);
        collection->resetZoom();

        QSettings("NCU", "RT4SV++").setValue("Export/automaticDestination", true);
        collection->exportCurves();
        QVERIFY(QFileInfo::exists(QString::fromStdString(view->dataTable->getAverOverVelFileName(100,110))));
        QVERIFY(QFileInfo::exists(QString::fromStdString(view->dataTable->getAverOverVelFileName(1001,1001))));
        const auto screenshots = qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            for (bool dark : {false,true}) {
                window.set_dark_mode(dark);
                QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(screenshots).filePath(dark ? "light-curve-dark.png" : "light-curve-light.png")));
            }
        }
        collection->removeLast();
        QCOMPARE(collection->curveCount(), std::size_t(1));
        window.open_rms_section_slot();
        QVERIFY(window.rms_sec_w->RmsVsTime->yAxis->label().contains("(K)"));
        QTRY_VERIFY(window.rms_sec_w->intVsTime->yAxis->label().contains("K km/s"));
        QVERIFY(window.rms_sec_w->tsysVsTime->yAxis->label().contains("(K)"));
        for(auto* diagnostic:{window.rms_sec_w->RmsVsTime,window.rms_sec_w->tsysVsTime,window.rms_sec_w->intVsTime}) {
            QCOMPARE(diagnostic->xAxis->label(),QString("MJD"));
            auto points=diagnostic->graph(0)->data();
            QCOMPARE(points->size(),int(view->dataTable->size()));
            for(int i=0;i<points->size();++i)
                QCOMPARE(points->at(i)->key,view->dataTable->observation(i).mjd);
            QVERIFY(diagnostic->xAxis->range().size()>0);
        }

        window.filesM->findChild<QAction*>("backToWelcome")->trigger();
        emit welcome->sessionRequested(session);
        QCOMPARE(collection->curveCount(), std::size_t(0));
        auto* close = window.filesM->findChild<QAction*>("closeCurrentSession");
        QVERIFY(close);
        close->trigger();
        QVERIFY(view->dataTable->empty());
        QVERIFY(welcome->isVisible());
        QVERIFY(collection->curveCount() == 0);
        QVERIFY(MapProbe{*view}.timeCenters().empty());
        const auto path = root.filePath("jy.fits");
        copyFixture(earlyFixture, path);
        fitsfile* file = nullptr;
        int status = 0;
        fits_open_diskfile(&file, path.toUtf8().constData(), READWRITE, &status);
        fits_movabs_hdu(file, 2, nullptr, &status);
        fits_update_key(file, TSTRING, "TUNIT1", const_cast<char*>("Jy"), nullptr, &status);
        fits_update_key(file, TSTRING, "TUNIT2", const_cast<char*>("Jy"), nullptr, &status);
        fits_close_file(file, &status);
        QCOMPARE(status, 0);
        emit welcome->sessionRequested(definition(root.path(), InputType::Files, {"jy.fits"}));
        QVERIFY(view->nativeColorScale()->label().contains("(Jy)"));
        QVERIFY(collection->plot->yAxis->label().contains("(Jy)"));
        QCOMPARE(view->heatMapPlot->xAxis2->range(),view->heatMapPlot->xAxis->range());
        QCOMPARE(view->lcsPlot->xAxis2->range(),view->lcsPlot->xAxis->range());
    }

    void statusBarAppearance()
    {
        QTemporaryDir root;QVERIFY(root.isValid());
        copyFixture(earlyFixture,root.filePath("epoch.fits"));
        body window;window.resize(1440,900);window.show();
        auto* bar=window.statusBar();
        const QString message="Conflicting amplitude units: raw arithmetic may be physically meaningless; no conversion.";
        QVERIFY(bar->isVisible());QVERIFY(bar->isSizeGripEnabled());
        auto* grip=bar->findChild<QSizeGrip*>();QVERIFY(grip);
        QVERIFY(!(window.windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)));
        const auto paintedGrip=[&](const QPixmap& pixmap, const QColor& background) {
            const auto image=pixmap.toImage();
            const auto dpr=pixmap.devicePixelRatio();
            const QRect area=grip->geometry();
            int painted=0;
            for(int y=qRound(area.y()*dpr); y<qRound((area.y()+area.height())*dpr); ++y)
                for(int x=qRound(area.x()*dpr); x<qRound((area.x()+area.width())*dpr); ++x)
                    if(image.valid(x,y) && image.pixelColor(x,y)!=background) ++painted;
            return painted;
        };
        bar->showMessage(message);
        int height=0;
        for(bool dark:{true,false}){
            window.set_dark_mode(dark);QCoreApplication::processEvents();
            QCOMPARE(bar->currentMessage(),message);
            QVERIFY(grip->isVisible());
            QCOMPARE(grip->geometry().bottomRight(),bar->rect().bottomRight());
            QCOMPARE(bar->height(),bar->sizeHint().height());
            if(height) QCOMPARE(bar->height(),height);
            height=bar->height();
            const auto pixmap=bar->grab();
            const auto image=pixmap.toImage();
            const int x=image.width()/2;
            QCOMPARE(image.pixelColor(x,0),QColor(dark?"#484848":"#D6C4CC"));
            QCOMPARE(image.pixelColor(x,image.height()/2),QColor(dark?"#252525":"#FBF0F3"));
            QCOMPARE(bar->palette().color(QPalette::WindowText),QColor(dark?"#FFFFFF":"#21191D"));
            QVERIFY2(paintedGrip(pixmap,QColor(dark?"#252525":"#FBF0F3"))>0,
                     "QSizeGrip is visible to Qt but the style paints no resize glyph");
            const auto directory=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
            if(!directory.isEmpty()){
                QVERIFY(QDir().mkpath(directory));
                QVERIFY(pixmap.save(QDir(directory).filePath(dark?"statusbar-dark.png":"statusbar-light.png")));
                QVERIFY(window.grab().save(QDir(directory).filePath(dark?"statusbar-window-dark.png":"statusbar-window-light.png")));
            }
        }
        // Let Qt manage visibility on maximization/restoration. Never force a
        // resize grip onto a maximized or full-screen window.
        // On Wayland the compositor's configure arrives asynchronously;
        // let the maximize configure settle before requesting restoration.
        window.showMaximized();
        QTRY_VERIFY(window.isMaximized());
        QTRY_VERIFY(!grip->isVisible());
        QTest::qWait(200);
        window.showNormal();
        QTest::qWait(200);
        QTRY_VERIFY(!window.isMaximized());
        QTRY_VERIFY(grip->isVisible());
        QVERIFY(paintedGrip(bar->grab(),QColor("#FBF0F3"))>0);
        QCOMPARE(bar->currentMessage(),message);
        auto* welcome=window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{"epoch.fits"}));
        QVERIFY(bar->isVisible());QVERIFY(bar->currentMessage().isEmpty());
        QTRY_VERIFY(!window.isMaximized() && grip->isVisible());
        bar->showMessage(message);
        window.filesM->findChild<QAction*>("closeCurrentSession")->trigger();
        QVERIFY(bar->isVisible());QVERIFY(bar->currentMessage().isEmpty());
        QTRY_VERIFY(!window.isMaximized() && grip->isVisible());
    }

    void mixedUnitsMaintenance()
    {
        QTemporaryDir root;QVERIFY(root.isValid());
        const QString names[]={"jy.fits","kelvin.fits","conflict.fits"};
        const QString fixtures[]={earlyFixture,nextFixture,lateFixture};
        const char* left[]={"Jy","K","K"};const char* right[]={"Jy","K","Jy"};
        for(int i=0;i<3;++i) {
            auto path=root.filePath(names[i]);copyFixture(fixtures[i],path);
            fitsfile* f=nullptr;int status=0;
            fits_open_diskfile(&f,path.toUtf8().constData(),READWRITE,&status);
            fits_movabs_hdu(f,2,nullptr,&status);
            fits_update_key(f,TSTRING,"TUNIT1",const_cast<char*>(left[i]),nullptr,&status);
            fits_update_key(f,TSTRING,"TUNIT2",const_cast<char*>(right[i]),nullptr,&status);
            fits_close_file(f,&status);QCOMPARE(status,0);
        }
        copyFixture(lateFixture,root.filePath("unknown.fits"));
        body window;window.resize(1440,900);window.show();
        auto* welcome=window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{"jy.fits","kelvin.fits","conflict.fits"}));
        auto* view=window.dynspecWidget;auto* data=view->dataTable;
        QCOMPARE(data->size(),std::size_t(3));QVERIFY(data->mixedUnits());
        QVERIFY(window.statusBar()->isVisible());QVERIFY(window.statusBar()->currentMessage().contains("physically meaningless"));
        QVERIFY(view->nativeColorScale()->label().contains("mixed units"));
        const QString screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        auto capture=[&](QWidget* widget,QString name) {
            if(!screenshots.isEmpty()){QDir().mkpath(screenshots);QCoreApplication::processEvents();QVERIFY(widget->grab().save(QDir(screenshots).filePath(name+".png")));}
        };
        for(bool dark:{true,false}){
            window.set_dark_mode(dark);
            auto suffix=dark?"-dark":"-light";
            view->choosePolI();view->setMapPressed(0,1000);
            QVERIFY(view->spectrumPlot->yAxis->label().contains("(Jy)"));
            capture(&window,QString("mixed-unit-jy")+suffix);
            view->setMapPressed(1,1000);
            QVERIFY(view->spectrumPlot->yAxis->label().contains("(K)"));
            capture(&window,QString("mixed-unit-k")+suffix);
            view->setMapPressed(2,1000);
            QVERIFY(view->spectrumPlot->yAxis->label().contains("mixed units"));
            QCOMPARE(MapProbe{*view}.sample(2,1000),data->observation(2).flux[StokesI][1000]);
            QVERIFY(std::isfinite(MapProbe{*view}.sample(2,1000)));
            capture(&window,QString("mixed-unit-stokes")+suffix);
            view->choosePolLHC();QVERIFY(view->spectrumPlot->yAxis->label().contains("(K)"));
            view->choosePolRHC();QVERIFY(view->spectrumPlot->yAxis->label().contains("(Jy)"));
            capture(&window,QString("mixed-unit-native-rhc")+suffix);
        }
        auto* single=window.ssWidget;
        window.openSingleSpectrumA->trigger();
        single->addSpectrumToPlot(0,StokesI);QVERIFY(single->SingleSpectrumWidget->yAxis->label().contains("(Jy)"));
        for(bool dark:{true,false}){window.set_dark_mode(dark);capture(&window,dark?"single-jy-dark":"single-jy-light");}
        single->pop();single->addSpectrumToPlot(1,StokesI);QVERIFY(single->SingleSpectrumWidget->yAxis->label().contains("(K)"));
        for(bool dark:{true,false}){window.set_dark_mode(dark);capture(&window,dark?"single-k-dark":"single-k-light");}
        single->addSpectrumToPlot(2,Rhc);QVERIFY(single->SingleSpectrumWidget->yAxis->label().contains("mixed units"));
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        bool completed=false;
        QTimer::singleShot(0,&window,[&]{
            if(auto* dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget())){
                completed=dlg->windowTitle()=="Message to you";dlg->accept();
            }
        });
        window.averOverTimeWidget->startingChannelInt->setRange(1,3);
        window.averOverTimeWidget->endingChannelInt->setRange(1,3);
        window.averOverTimeWidget->startingChannelInt->setValue(1);
        window.averOverTimeWidget->endingChannelInt->setValue(2);
        window.averOverTimeWidget->make->click();
        QVERIFY(completed);
        QVERIFY(QFileInfo::exists(QString::fromStdString(data->getAverOverTimeFileName(1,2))));
        QVERIFY(contents(QString::fromStdString(data->getAverOverTimeFileName(1,2))).contains("Amplitude unit warning"));
        // Mixed snapshots use every numerically valid epoch.
        spectral_container::VelocityAverage source{};
        source.intensityUnit="mixed units";source.lowerVelocity=source.upperVelocity=source.centralVelocity=1;
        for(int i=0;i<24;++i){
            spectral_container::VelocityAverageEpoch epoch{};
            epoch.mjd=55000+i;epoch.observationNumber=i+1;epoch.flux.fill(3+std::sin(i*.7));epoch.rms.fill(.1);
            std::array<std::string,4> units;units.fill(i%3==0?"K":i%3==1?"Jy":"");epoch.units=units;source.epochs.push_back(epoch);
        }
        auto* collection=window.lightCurveWidget;window.openLightCurveA->trigger();
        collection->addCurve(source,StokesI);collection->curveList->setCurrentRow(0);
        collection->connected->setChecked(true);
        QCOMPARE(collection->plot->graph(0)->lineStyle(),rt4plot::Series::Connected);
        collection->connected->setChecked(false);
        QCOMPARE(collection->plot->graph(0)->lineStyle(),rt4plot::Series::Disconnected);
        collection->connected->setChecked(true);
        collection->markers->setChecked(false);
        QCOMPARE(collection->plot->graph(0)->scatterStyle().shape(),rt4plot::MarkerStyle::None);
        collection->markers->setChecked(true);
        QCOMPARE(collection->plot->graph(0)->scatterStyle().shape(),rt4plot::MarkerStyle::Disc);
        auto* analysis=collection->openAnalysis();QVERIFY(analysis);
        QVERIFY(analysis->computeButton->isEnabled());
        analysis->periodMin->setText("4");analysis->periodMax->setText("20");
        QVERIFY(analysis->computeButton->isEnabled());analysis->computeButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!analysis->busy(),15000);QVERIFY(analysis->currentResult());
        QCOMPARE(analysis->result()->input.unit,std::string("mixed units"));QCOMPARE(analysis->result()->input.samples.size(),std::size_t(24));
        QVERIFY(analysis->phasePlot->yAxis->label().contains("(mixed units)"));
        analysis->phaseOffset->setValue(250);
        QVERIFY(analysis->currentResult());QCOMPARE(analysis->phasePlot->graph(0)->data()->size(),24);
        for(bool dark:{true,false}){window.set_dark_mode(dark);capture(&window,dark?"mixed-all-analysis-dark":"mixed-all-analysis-light");}
        for(const auto& known:std::vector<std::string>{"jy.fits","kelvin.fits"}) {
            emit welcome->sessionRequested(definition(root.path(),InputType::Files,{known,"unknown.fits"}));
            QTRY_COMPARE(data->size(),std::size_t(2));
            QVERIFY(data->mixedUnits());QVERIFY(!data->unitDiagnostic().conflicting);
            QVERIFY(window.statusBar()->currentMessage().contains("Uncertain amplitude units"));
            view->choosePolI();view->setMapPressed(1,1000);
            QVERIFY(view->nativeColorScale()->label().contains("uncertain units"));
            QVERIFY(view->spectrumPlot->yAxis->label().contains("undeclared"));
            QVERIFY(std::isfinite(MapProbe{*view}.sample(1,1000)));
            for(bool dark:{true,false}){window.set_dark_mode(dark);capture(&window,QString::fromStdString(known)+(dark?"-unknown-dark":"-unknown-light"));}
        }
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{"jy.fits"}));
        QVERIFY(window.statusBar()->isVisible());QVERIFY(window.statusBar()->currentMessage().isEmpty());QVERIFY(!data->mixedUnits());
    }

    void updateReleaseHandoff()
    {
        body window;window.resize(1024,650);window.show();QMenu menu;
        const QUrl url("https://github.com/dachshund-ncu/rt4svpp/releases/tag/v9.1.2");
        QUrl received;int calls=0;bool succeeds=true;
        UpdateNotifications notification(window,menu,"2.0.1",[&](const QUrl& page){received=page;++calls;return succeeds;});
        auto launch=[&](){
            notification.showResult({UpdateResult::Available,"9.1.2",url,{}});
            auto* dialog=window.findChild<QDialog*>("updateAvailable");
            QVERIFY(dialog);
            auto* release=dialog->findChild<QPushButton*>("updateOpen");
            QVERIFY(release);
            release->setFocus();
            QTest::keyClick(release,Qt::Key_Return);
        };
        launch();QTRY_COMPARE(calls,1);QCOMPARE(received,url);
        QVERIFY(!window.findChild<QDialog*>("releaseUrlFallback"));
        succeeds=false;launch();QTRY_COMPARE(calls,2);
        auto* fallback=window.findChild<QDialog*>("releaseUrlFallback");
        QVERIFY(fallback);
        QVERIFY(fallback->findChild<QTextEdit*>("updateMessage")->toPlainText().contains(url.toString()));
        auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()){
            QDir().mkpath(screenshots);
            for(bool dark:{true,false}){window.set_dark_mode(dark);QCoreApplication::processEvents();QVERIFY(fallback->grab().save(QDir(screenshots).filePath(dark?"update-fallback-dark.png":"update-fallback-light.png")));}
        }
        auto* copy=fallback->findChild<QPushButton*>("updateCopy");
        QVERIFY(copy);copy->click();QCOMPARE(QApplication::clipboard()->text(),url.toString());
        QCoreApplication::processEvents();
        notification.showResult({UpdateResult::Available,"9.1.2",QUrl("file:///tmp/release"),{}});
        auto* invalid=window.findChild<QDialog*>("updateNotice",Qt::FindDirectChildrenOnly);
        QVERIFY(invalid);QVERIFY(invalid->findChild<QTextEdit*>("updateMessage")->toPlainText().contains("Invalid or unsupported"));
        QCOMPARE(calls,2);invalid->close();
    }

    void updateDialogLayout()
    {
        class LongLabels : public QTranslator {
            bool isEmpty() const override { return false; }
            QString translate(const char* context, const char* text, const char*, int) const override
            {
                if (qstrcmp(context,"UpdateNotifications")==0 && qstrcmp(text,"Open release page")==0)
                    return QStringLiteral("Open the release page in your browser");
                return {};
            }
        } translation;
        body theme;
        QWidget window;
        window.resize(280, 400);
        window.show();
        QMenu menu;
        const QString installed="2.20.1234567890123456789012345678901234567890";
        const QString version="9.123456789012345678901234567890123456789012345678901234567890.3";
        const QUrl url("https://github.com/dachshund-ncu/rt4svpp/releases/tag/v9.1.2");
        UpdateNotifications notification(window, menu, installed, [](const QUrl&) { return true; });
        qApp->installTranslator(&translation);
        auto remove=qScopeGuard([&] { qApp->removeTranslator(&translation); });
        for (bool dark : {true,false}) {
            theme.set_dark_mode(dark);
            notification.showResult({UpdateResult::Available,version,url,{}});
            auto* dialog=window.findChild<QDialog*>("updateAvailable");
            QVERIFY(dialog);
            QCoreApplication::processEvents();
            const auto* message=dialog->findChild<QTextEdit*>("updateMessage");
            QVERIFY(message->toPlainText().contains("Installed version "+installed));
            QVERIFY(message->toPlainText().contains("Available version "+version));
            QVERIFY(message->document()->size().width()<=message->viewport()->width()+1);
            QVERIFY(message->document()->size().height()<=message->viewport()->height()+1);
            const auto ink=message->viewport()->grab().toImage();
            const auto background=qGray(ink.pixel(ink.width()-2,ink.height()-2));
            QVERIFY(dark ? background<80 : background>170);
            int strongPixels=0;
            for (int y=0;y<ink.height();++y)
                for (int x=0;x<ink.width();++x)
                    if (std::abs(qGray(ink.pixel(x,y))-background)>100) ++strongPixels;
            QVERIFY(strongPixels>80);
            for (auto* button:dialog->findChildren<QPushButton*>()) {
                QVERIFY(button->width()>=button->fontMetrics().horizontalAdvance(button->text())+32);
                QVERIFY(dialog->rect().contains(button->geometry()));
            }
            auto* open=dialog->findChild<QPushButton*>("updateOpen");
            auto* copy=dialog->findChild<QPushButton*>("updateCopy");
            QCOMPARE(open->text(),QString("Open the release page in your browser"));
            QVERIFY(copy->y()>open->y());
            QCOMPARE(open->property("buttonRole").toString(),QString("primary"));
            QVERIFY(dialog->findChild<QPushButton*>("updateClose")->isDefault());
            const QString screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
            if (!screenshots.isEmpty()) {
                QDir().mkpath(screenshots);
                QVERIFY(dialog->grab().save(QDir(screenshots).filePath(dark?"update-long-dark.png":"update-long-light.png")));
            }
            if (dark) {
                QTest::keyClick(dialog,Qt::Key_Escape);
                QTRY_VERIFY(!window.findChild<QDialog*>("updateAvailable"));
                QVERIFY(QSettings("NCU","RT4SV++").value("Updates/skippedVersion").toString().isEmpty());
            } else {
                dialog->findChild<QPushButton*>("updateSkip")->click();
                QTRY_VERIFY(!window.findChild<QDialog*>("updateAvailable"));
                QCOMPARE(QSettings("NCU","RT4SV++").value("Updates/skippedVersion").toString(), version);
            }
        }
    }

    // Same physical fixture as the Online light_panels.test.cjs reference.
    void multiPanelRanges()
    {
        using namespace light_curve;
        using Chart=rt4plot::Chart;
        body window;
        window.resize(1300,950);
        window.show();
        auto& data=*window.dynspecWidget->dataTable;
        data=gpu_test::synthetic(100,256,false,124,1);
        window.display_dynamic_spectrum();
        window.openLightCurveA->trigger();
        auto* lc=window.lightCurveWidget;
        spectral_container::VelocityAverage a{};
        a.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;
        a.intensityUnit="Jy";
        auto point=[&](double mjd,double value,double error){
            spectral_container::VelocityAverageEpoch e{};
            e.mjd=mjd;
            e.observationNumber=a.epochs.size()+1;
            e.flux.fill(value);
            e.rms.fill(error);
            a.epochs.push_back(e);
        };
        point(59000,-2,1);
        point(59002,NAN,200);
        point(59012,4,.5);
        lc->addCurve(a,StokesI);
        a.epochs.clear();
        a.mode=spectral_container::VelocityAverage::Mode::VelocityInterval;
        point(59004,3,NAN);
        lc->addCurve(a,StokesI);
        auto profile=std::make_shared<Profile>();
        for(double mjd:{58996.,59002.,59016.}) {
            ProfileEpoch e{};
            e.mjd=mjd;
            e.observationNumber=profile->epochs.size()+1;
            e.amplitudeUnit.add("Jy");
            e.integral=6;
            e.uncertainty=NAN;
            profile->epochs.push_back(e);
        }
        lc->addSnapshot({Kind::VelocityIntegral,StokesI,data.dataRevision(),nullptr,profile});
        auto* mode=lc->findChild<QComboBox*>("curveLayout");
        mode->setCurrentIndex(1);
        auto charts=[&]{return lc->panels->findChildren<Chart*>("curvePanelPlot");};
        QCOMPARE(charts().size(),2);
        auto* flux=charts().first();
        auto* integral=charts().last();
        QTest::qWait(100);
        QCOMPARE(flux->graphCount(),2);
        QCOMPARE(flux->xAxis->range(),rt4plot::Range(58995,59017));
        QCOMPARE(flux->yAxis->range(),rt4plot::Range(-3.375,4.875));
        QCOMPARE(integral->yAxis->range(),rt4plot::Range(5.7,6.3));
        QPointF pos(flux->xAxis->coordToPixel(59002),flux->axisRect()->rect().center().y());
        QMouseEvent move(QEvent::MouseMove,pos,flux->mapToGlobal(pos),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(flux,&move);
        QVERIFY(flux->parentWidget()->findChild<QLabel*>("panelReadout")->text().contains("No nearby"));
        auto text=integral->parentWidget()->findChild<QLabel*>("panelReadout")->text();
        QVERIFY(text.contains("59002") && !text.contains("±"));
        for(int i:{2,0,1}) {
            lc->curveList->item(i)->setCheckState(Qt::Unchecked);
            lc->panels->resetFigure();
            QCOMPARE(flux->xAxis->range(),i==2 ? rt4plot::Range(58999.4,59012.6) : rt4plot::Range(59003.5,59004.5));
        }
        a.intensityUnit="K";
        lc->addCurve(a,StokesI);
        a.intensityUnit.clear();
        lc->addCurve(a,StokesI);
        a.epochs.front().units.emplace();
        (*a.epochs.front().units)[Lhc]="K";
        lc->addCurve(a,StokesI);
        lc->addCurve(a,StokesI);
        QCOMPARE(charts().size(),6);
        a.epochs.clear();
        a.intensityUnit="Jy";
        for(int i=0;i<65000;++i) point(50000+i*.013,i,.1);
        lc->addCurve(a,StokesI);
        const auto revision=flux->graph(2)->data()->revision();
        QElapsedTimer timer;
        timer.start();
        for(int i=0;i<20;++i) mode->setCurrentIndex((i+2)%4);
        qInfo()<<"65000 samples, 20 layout changes ms before paint"<<timer.elapsed();
        QCOMPARE(flux->graph(2)->data()->revision(),revision);
        QCOMPARE(flux->graph(2)->data()->size(),65000);
        lc->reset();
        QVERIFY(charts().isEmpty());
        QCOMPARE(mode->currentIndex(),0);
    }

    void multiPanelLightCurve()
    {
        using namespace light_curve;
        using Chart=rt4plot::Chart;
        body window;
        window.resize(1520,1000);
        window.show();
        auto& data=*window.dynspecWidget->dataTable;
        const auto archive=qEnvironmentVariable("RT4SVPP_PANEL_ARCHIVE");
        if(archive.isEmpty()) data=gpu_test::synthetic(100,256,false,124,1);
        else {
            const QDir root(archive);
            std::vector<std::string> paths;
            for(const auto& file:root.entryList({"*.fits"},QDir::Files))
                paths.push_back(root.absoluteFilePath(file).toStdString());
            data.load(paths);
            qInfo()<<"Monitoring archive"<<paths.size()<<"inputs"<<data.size()<<"admitted";
        }
        window.display_dynamic_spectrum();
        window.openLightCurveA->trigger();
        auto* lc=window.lightCurveWidget;
        auto* mode=lc->findChild<QComboBox*>("curveLayout");
        auto* manage=lc->findChild<QPushButton*>("managePanels");
        QVERIFY(mode && manage);
        QCOMPARE(mode->currentText(),"Single");
        mode->setCurrentIndex(1);
        QVERIFY(!manage->isEnabled());
        mode->setCurrentIndex(0);
        lc->addCurve(data.lightCurveAtVelocity(-4.1),StokesI);
        lc->addCurve(data.averageVelocityInterval(-4.25,-3.9),StokesI);
        auto add=[&](Selection sel,std::vector<Kind> kinds){
            for(auto& c:collect(data,*data.integrationResult(sel),1,data.size(),StokesI,kinds)) lc->addSnapshot(c);
        };
        add(Selection::velocity(-4.25,-3.9),{Kind::VelocityIntegral});
        add(Selection::velocity(-2.70,-2.25),{Kind::VelocityIntegral});
        add(archive.isEmpty()?Selection::full():Selection::velocity(-8,3),
            {Kind::VelocityCentroid,Kind::PeakVelocity,Kind::Fwhm});
        const auto integrations=data.integrationMetrics().started;
        lc->curveList->setCurrentRow(1);
        auto* tab=lc->openAnalysis();
        QVERIFY(tab);
        tab->computeButton->click();
        QTRY_VERIFY(tab->currentResult());
        tab->normalizeEachCycle->click();
        auto* trials=tab->result()->trials.data();
        lc->tabs->setCurrentIndex(0);
        const auto singleX=lc->plot->xAxis->range();
        auto* view=lc->panels;
        auto plots=[&]{
            auto charts=view->findChildren<Chart*>("curvePanelPlot");
            charts.removeIf([](Chart* c){return !c->isVisible();});
            std::sort(charts.begin(),charts.end(),[](auto* a,auto* b){
                auto p=a->parentWidget()->pos(), q=b->parentWidget()->pos();
                return p.y()!=q.y()?p.y()<q.y():p.x()<q.x();
            });
            return charts;
        };
        mode->setCurrentIndex(1);
        QTRY_COMPARE(plots().size(),4);
        QTest::qWait(150);
        auto stacked=plots();
        auto* amp=stacked[0];
        auto* integral=stacked[1];
        QCOMPARE(amp->graphCount(),2);
        QCOMPARE(integral->graphCount(),2);
        QCOMPARE(stacked[2]->graphCount(),2);
        for(int i=0;i<stacked.size();++i) {
            QCOMPARE(stacked[i]->xAxis2->visible(),i==0);
            QCOMPARE(stacked[i]->xAxis->tickLabels(),i==stacked.size()-1);
            QCOMPARE(stacked[i]->xAxis->tickVector(),amp->xAxis->tickVector());
            const auto heading=stacked[i]->parentWidget()->findChild<QLabel*>("panelReadout")->parentWidget()->accessibleName();
            if(i==2) QVERIFY(heading.contains("velocity"));
            if(i==3) QVERIFY(heading.contains("FWHM"));
            QVERIFY(heading.contains("km/s"));
        }
        QCOMPARE(amp->graph(1)->data()->revision(),lc->plot->graph(1)->data()->revision());
        QVERIFY(!static_cast<rt4plot::ErrorSeries*>(stacked[2]->plottable(2))->visible());
        if(qEnvironmentVariableIsSet("RT4SVPP_PROFILE_GPU")) QTRY_VERIFY(amp->host()->lastFrame().gpu);
        auto* reset=lc->findChild<QToolButton*>("resetCollectedZoom");
        reset->click();
        QTest::qWait(80);
        const auto initial=amp->xAxis->range(),before=amp->yAxis->range();
        for(auto* c:stacked) {
            QCOMPARE(c->xAxis->range(),initial);
            QCOMPARE(c->axisRect()->rect().left(),amp->axisRect()->rect().left());
            QCOMPARE(c->axisRect()->rect().right(),amp->axisRect()->rect().right());
        }
        const auto initialRect=amp->axisRect()->rect();
        auto center=integral->axisRect()->rect().center();
        QWheelEvent wheel(center,integral->mapToGlobal(center),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(integral,&wheel);
        QVERIFY(amp->xAxis->range().size()<initial.size());
        QCOMPARE(amp->yAxis->range(),before);
        auto zoom=amp->xAxis->range();
        QTest::mousePress(integral,Qt::MiddleButton,{},center);
        QTest::mouseMove(integral,center+QPoint(15,9));
        QTest::mouseRelease(integral,Qt::MiddleButton,{},center+QPoint(15,9));
        QVERIFY(amp->xAxis->range()!=zoom);
        for(auto* c:stacked) QCOMPARE(c->xAxis->range(),amp->xAxis->range());
        auto x=amp->xAxis->range(),y=integral->yAxis->range();
        QElapsedTimer timer;
        timer.start();
        for(int i=0;i<20;++i) mode->setCurrentIndex((i+2)%4);
        qInfo()<<"20 layout changes ms (before paint)"<<timer.elapsed();
        QCOMPARE(plots().size(),4);
        QCOMPARE(amp->xAxis->range(),x);
        QCOMPARE(integral->yAxis->range(),y);
        QCOMPARE(lc->plot->xAxis->range(),singleX);
        lc->findChild<QPushButton*>("resetPanelTime")->click();
        QCOMPARE(amp->xAxis->range(),initial);
        QCOMPARE(integral->yAxis->range(),y);
        integral->parentWidget()->findChild<QPushButton*>("resetPanelY")->click();
        QVERIFY(integral->yAxis->range()!=y);
        QTest::qWait(80);
        const auto point=QPoint(qRound(amp->xAxis->coordToPixel(amp->graph(0)->data()->at(0)->key)),amp->axisRect()->rect().center().y());
        QMouseEvent move(QEvent::MouseMove,point,amp->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(amp,&move);
        for(auto* c:stacked) QVERIFY(c->findChild<QWidget*>("mjdCursor")->isVisible());
        QVERIFY(amp->parentWidget()->findChild<QLabel*>("panelReadout")->text().contains("MJD"));
        QTest::qWait(50);
        QCOMPARE(amp->axisRect()->rect(),initialRect);
        const auto captures=qEnvironmentVariable("RT4SVPP_PANEL_OUTPUT");
        QTemporaryDir tmp;
        QDir dir(captures.isEmpty()?tmp.path():captures);
        QVERIFY(dir.mkpath("."));
        auto capture=[&](QString name){
            QTest::qWait(130);
            QVERIFY(window.grab().save(dir.filePath(name+"-screen.png")));
            QVERIFY(view->saveFigure(dir.filePath(name+".png"),true));
            QVERIFY(view->saveFigure(dir.filePath(name+".pdf"),true));
            const auto image=QImage(dir.filePath(name+".png"));
            QVERIFY(!image.isNull() && image.width()>=2000);
            QVERIFY(contents(dir.filePath(name+".pdf")).startsWith("%PDF-"));
        };
        auto measure=[&](QString name) {
            QTest::qWait(220);
            const auto* viewport=view->viewport();
            qint64 area=0;
            for(auto* c:plots()) {
                const auto rect=c->axisRect()->rect().translated(c->mapTo(viewport,QPoint()));
                const auto visible=rect.intersected(viewport->rect());
                area+=visible.width()*visible.height();
                qInfo()<<name<<rect<<visible<<c->xAxis->range().lower<<c->xAxis->range().upper
                       <<c->yAxis->range().lower<<c->yAxis->range().upper;
            }
            qInfo()<<name<<window.size()<<lc->size()<<area<<double(area)/(lc->width()*lc->height());
            QVERIFY(window.grab().save(dir.filePath(name+"-screen.png")));
        };
        if(!captures.isEmpty()) {
            window.resize(1920,1080);
            QEvent leave(QEvent::Leave);
            QApplication::sendEvent(amp,&leave);
            measure("stacked");
            for(auto* c:plots()) {
                const auto rect=c->axisRect()->rect().translated(c->mapTo(view->viewport(),QPoint()));
                QVERIFY(view->viewport()->rect().contains(rect));
            }
        }
        capture("stacked");
        if(!captures.isEmpty()) {
            window.resize(3440,1440);
            measure("wide");
            window.resize(980,800);
            measure("narrow");
            QVERIFY(amp->xAxis->tickLabels());
            window.resize(1920,1080);
            mode->setCurrentIndex(0);
            lc->findChild<QComboBox*>("observableGroup")->setCurrentIndex(0);
            reset->click();
            capture("multiple");
            lc->curveList->item(1)->setCheckState(Qt::Unchecked);
            capture("one");
            lc->curveList->item(1)->setCheckState(Qt::Checked);
            mode->setCurrentIndex(1);
            QTest::qWait(150);
        }
        // Zoom to the longest observed gap and inspect its midpoint.
        const auto* samples=amp->graph(0)->data();
        rt4plot::Range gap(0,0);
        for(int i=1;i<samples->size();++i) {
            const rt4plot::Range interval(samples->at(i-1)->key,samples->at(i)->key);
            if(interval.size()>gap.size()) gap=interval;
        }
        QVERIFY(gap.size()>0);
        amp->xAxis->setRange(gap);
        QTest::qWait(70);
        const QPointF midpoint=amp->axisRect()->rect().center();
        QMouseEvent gapMove(QEvent::MouseMove,midpoint,amp->mapToGlobal(midpoint),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(amp,&gapMove);
        for(auto* c:stacked) QVERIFY(c->parentWidget()->findChild<QLabel*>("panelReadout")->text().contains("No nearby"));
        reset->click();
        mode->setCurrentIndex(3);
        capture("grid");
        auto edit=[&](auto fn) {
            QTimer::singleShot(0,lc,[&]{
                auto* d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if(d) {fn(d); d->accept();}
            });
            manage->click();
        };
        edit([](QDialog* d){
            auto* p=d->findChild<QComboBox*>("panelChoice");
            auto* c=d->findChild<QComboBox*>("panelCurve");
            auto* dest=d->findChild<QComboBox*>("panelDestination");
            c->setCurrentIndex(3);
            QCOMPARE(dest->count(),0);
            d->findChild<QPushButton*>("splitPanel")->click();
            QCOMPARE(p->count(),5);
            QCOMPARE(dest->count(),1);
            for(int i=0;i<3;i++) d->findChild<QPushButton*>("movePanelUp")->click();
            QCOMPARE(p->currentIndex(),1);
            auto* title=d->findChild<QLineEdit*>("panelTitle");
            title->setText("Second window");
            emit title->editingFinished();
            for(int i:{0,3,4}) {
                p->setCurrentIndex(i);
                d->findChild<QCheckBox*>("showPanel")->click();
            }
        });
        mode->setCurrentIndex(2);
        QTRY_COMPARE(plots().size(),2);
        reset->click();
        capture("side");
        QCOMPARE(lc->curveList->currentRow(),1);
        QCOMPARE(lc->curveList->item(0)->checkState(),Qt::Checked);
        QVERIFY(tab->normalizeEachCycle->isChecked() && tab->result()->trials.data()==trials);
        QCOMPARE(data.integrationMetrics().started,integrations);
        edit([](QDialog* d){
            d->findChild<QComboBox*>("panelChoice")->setCurrentIndex(1);
            d->findChild<QPushButton*>("removePanel")->click();
            QCOMPARE(d->findChild<QComboBox*>("panelChoice")->count(),4);
            d->findChild<QPushButton*>("newPanel")->click();
            d->findChild<QPushButton*>("movePanelCurve")->click();
            d->findChild<QPushButton*>("automaticPanels")->click();
        });
        QCOMPARE(lc->curveCount(),std::size_t(7));
        mode->setCurrentIndex(1);
        QTRY_COMPARE(plots().size(),4);
        if(!captures.isEmpty()) {
            for(int i=0;i<12;++i) lc->addCurve(data.lightCurveAtVelocity(-4.3+i*.03),StokesI);
            mode->setCurrentIndex(3);
            reset->click();
            capture("dense");
        }
        for(int i=0;i<lc->curveList->count();++i) lc->curveList->item(i)->setCheckState(Qt::Unchecked);
        reset->click();
        for(auto* c:plots()) QVERIFY(!c->graph(0)->visible());
        lc->clear();
        QVERIFY(plots().isEmpty());
        QVERIFY(tab->currentResult());
        lc->reset();
        QCOMPARE(lc->tabs->count(),1);
    }

    void normalizeFoldedCycles()
    {
        using namespace light_curve;
        QTemporaryDir output;
        QVERIFY(output.isValid());
        body window;
        window.resize(1440,900);
        window.show();
        auto& data=*window.dynspecWidget->dataTable;
        data=spectral_container(gpu_test::synthetic(100,256,false,124,1).observations(),
                                std::filesystem::u8path(output.path().toStdString()));
        data.setExportFormat(spectral_container::ExportFormat::Csv,',');
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        window.display_dynamic_spectrum();
        window.openLightCurveA->trigger();
        auto* lc=window.lightCurveWidget;
        spectral_container::VelocityAverage amplitude{};
        amplitude.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;
        amplitude.intensityUnit="K";
        auto profile=std::make_shared<Profile>();
        for (int i=0;i<80;++i) {
            spectral_container::VelocityAverageEpoch e{};
            const int cycle=i/10, j=i%10;
            e.mjd=60000+i;
            e.observationNumber=i+1;
            e.observationPath="epoch"+std::to_string(i);
            const double level=cycle==2 ? 0 : std::max(0,5-std::abs(j-4));
            e.flux.fill((cycle+1)*level-cycle);
            e.rms.fill(.2);
            amplitude.epochs.push_back(e);
            ProfileEpoch row{};
            row.mjd=e.mjd;
            row.observationPath=e.observationPath;
            row.observationNumber=e.observationNumber;
            row.integral=e.flux[0];
            row.uncertainty=.4;
            row.diagnostics.centroid=-5.+level*.05;
            row.diagnostics.peakVelocity=-4.+std::floor(level*.5)*.1;
            row.diagnostics.fwhm=i==11 ? NAN : .2+level*.01;
            profile->epochs.push_back(row);
        }
        lc->addCurve(amplitude,StokesI);
        amplitude.mode=spectral_container::VelocityAverage::Mode::VelocityInterval;
        lc->addCurve(amplitude,StokesI);
        for (auto k : {Kind::VelocityIntegral,Kind::VelocityCentroid,Kind::Fwhm,Kind::PeakVelocity})
            lc->addSnapshot({k,StokesI,data.dataRevision(),nullptr,profile});
        auto unavailable=std::make_shared<light_curve::Profile>(*profile);
        for(auto& row:unavailable->epochs) row.diagnostics.fwhm=NAN;
        lc->addSnapshot({Kind::Fwhm,StokesI,data.dataRevision(),nullptr,unavailable});
        lc->curveList->setCurrentRow(6);
        QVERIFY(!lc->openAnalysis());
        auto* analyze=lc->findChild<QPushButton*>("openPeriodogram");
        QVERIFY(!analyze->isEnabled() && analyze->text().contains("unavailable"));
        lc->removeLast();
        TimeSeriesWidget* first=nullptr;
        for (int row=0; row<6; ++row) {
            lc->curveList->setCurrentRow(row);
            auto* a=lc->openAnalysis();
            QVERIFY(a);
            auto* toggle=a->findChild<QCheckBox*>("normalizeEachCycle");
            QVERIFY(toggle && !toggle->isChecked());
            QCOMPARE(toggle->text(),QString("Normalize each cycle (min–max)"));
            if (row<3) a->calibration->click();
            a->periodMin->setText("3");
            a->periodMax->setText("30");
            a->computeButton->click();
            QTRY_VERIFY_WITH_TIMEOUT(a->currentResult(),5000);
            a->findChild<QTabWidget*>("analysisControlTabs")->setCurrentIndex(1);
            a->selectedPeriod->setText("10");
            a->referenceMjd->setText("60000");
            QTRY_VERIFY(toggle->isVisible() && !toggle->visibleRegion().isEmpty());
            auto* plot=a->phasePlot;
            auto* points=plot->graph(0);
            auto* model=plot->graph(1);
            const auto title=plot->yAxis->label();
            const auto& input=a->result()->input;
            const auto trials=a->result()->trials;
            const auto peaks=a->result()->peaks;
            const auto fits=a->property("selectedPeriodFits");
            rt4plot::ErrorSeries* errors=nullptr;
            for (int i=0;i<plot->plottableCount();++i)
                if (auto* e=qobject_cast<rt4plot::ErrorSeries*>(plot->plottable(i))) errors=e;
            QVERIFY(errors);
            auto verify=[&](double period,double anchor,bool normalized) {
                std::map<int,std::vector<double>> values;
                for (auto& sample:input.samples)
                    values[int(std::floor((sample.mjd-anchor)/period))].push_back(sample.amplitude);
                auto folded=time_series::fold(input,period,a->referenceMjd->text().toDouble());
                std::stable_sort(folded.begin(),folded.end(),[](auto x,auto y){return x.phase<y.phase;});
                int n=0;
                for (int repeat=0;repeat<=int(a->twoCycles->isChecked());++repeat) {
                    for (auto point:folded) {
                        auto& sample=input.samples[point.sampleIndex];
                        const auto& group=values.at(int(std::floor((sample.mjd-anchor)/period)));
                        const auto [low,high]=std::minmax_element(group.begin(),group.end());
                        if (normalized && *low==*high) continue;
                        const double span=normalized ? *high-*low : 1;
                        QVERIFY(n<points->data()->size());
                        QCOMPARE(points->data()->at(n)->key,point.phase+repeat);
                        QCOMPARE(points->data()->at(n)->value,(sample.amplitude-(normalized ? *low : 0))/span);
                        if (row<3) QCOMPARE(errors->data()->at(n).errorPlus,sample.effective/span);
                        else QVERIFY(!errors->visible() && !a->weighted->isEnabled() && !a->calibration->isEnabled());
                        ++n;
                    }
                }
                QCOMPARE(points->data()->size(),n);
                QCOMPARE(plot->yAxis->label(),normalized ? QString("Normalized value [0–1]") : title);
            };
            auto capture=[&](QString name) {
                const auto directory=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
                if (row || directory.isEmpty()) return;
                QVERIFY(QDir().mkpath(directory));
                QTest::qWait(150);
                QVERIFY(window.grab().save(QDir(directory).filePath(name)));
            };
            verify(10,60000,false);
            capture("desktop-physical.png");
            QVERIFY(model->data()->size()>0);
            QTest::mouseClick(toggle,Qt::LeftButton,Qt::NoModifier,QPoint(9,toggle->height()/2));
            QVERIFY(toggle->isChecked());
            verify(10,60000,true);
            QVERIFY(a->cycleSummary->text().contains("1 constant"));
            QVERIFY(!a->modelOverlay->isEnabled() && model->data()->size()==0);
            if (qEnvironmentVariableIsSet("RT4SVPP_PROFILE_GPU")) QTRY_VERIFY(plot->host()->lastFrame().gpu);
            capture("desktop-normalized.png");
            if (!first) first=a;
            else QVERIFY(first->normalizeEachCycle->isChecked());
            for (int offset : {100,250,500,750,1000}) {
                a->phaseOffset->setValue(offset);
                verify(10,60000,true);
            }
            a->twoCycles->click();
            verify(10,60000,true);
            toggle->click();
            verify(10,60000,false);
            QVERIFY(a->modelOverlay->isEnabled() && model->data()->size()>0);
            QCOMPARE(a->phaseOffset->value(),1000);
            toggle->click();
            QCOMPARE(a->property("selectedPeriodFits"),fits);
            a->selectedPeriod->setText("7.5");
            verify(7.5,60000,true);
            a->referenceMjd->setText("60012");
            verify(7.5,60012,true);
            a->selectedPeriod->setText("0.5");
            QCOMPARE(points->data()->size(),0);
            QVERIFY(a->cycleSummary->text().contains("No cycle") && toggle->isEnabled());
            toggle->click();
            verify(.5,60012,false);
            a->selectedPeriod->setText("10");
            toggle->click();
            QCOMPARE(a->result()->peaks,peaks);
            QCOMPARE(a->result()->trials.size(),trials.size());
            for (std::size_t i=0;i<trials.size();++i) {
                const auto& t=a->result()->trials[i];
                QCOMPARE(t.power,trials[i].power);
                QCOMPARE(t.fap,trials[i].fap);
                QCOMPARE(t.window,trials[i].window);
                QCOMPARE(t.weightedWindow,trials[i].weightedWindow);
            }
        }
        lc->clear();
        first->exportFolded();
        auto files=QDir(output.path()).entryList({"*folded.csv"},QDir::Files);
        QCOMPARE(files.size(),1);
        auto table=contents(output.filePath(files.front()));
        QVERIFY(table.contains("cycle_index") && table.contains("normalized_effective_uncertainty"));
        QVERIFY(table.contains("phase_anchor_mjd = 60012"));
        int rows=0;
        for (auto line:table.split('\n')) if (!line.isEmpty() && line[0]>='0' && line[0]<='9') ++rows;
        QCOMPARE(rows,80);
    }

    void timeSeriesAnalysisWorkflow()
    {
        QTemporaryDir root;QVERIFY(root.isValid());
        copyFixture(earlyFixture,root.filePath("epoch.fits"));
        body window;window.resize(1440,900);window.show();
        auto* welcome=window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{"epoch.fits"}));
        auto* collection=window.lightCurveWidget;
        window.openLightCurveA->trigger();
        auto makeCurve=[](int size) {
            spectral_container::VelocityAverage curve{};
            curve.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;
            curve.intensityUnit="K";curve.lowerVelocity=curve.upperVelocity=curve.centralVelocity=1.24;
            for(int i=0;i<size;++i){
                spectral_container::VelocityAverageEpoch e{};e.mjd=55000+i*.81+.1*std::sin(i*.71);
                e.observationNumber=i+1;e.observationPath="observation "+std::to_string(i);
                e.flux={2.,3+2*std::sin(2*3.141592653589793*(e.mjd-55000)/17.3),4.,5.};
                e.rms.fill(.2+.01*(i%5));e.native={12,12,1,1.23,1.23,1.23};
                if(i==6){auto invalid=e;invalid.flux[StokesV]=std::numeric_limits<double>::quiet_NaN();invalid.observationPath="missing first";curve.epochs.push_back(invalid);}
                curve.epochs.push_back(e);
                if(i==6||i==15){auto duplicate=e;duplicate.flux[StokesV]=90;duplicate.rms[StokesV]=.0001;duplicate.observationPath="later duplicate";curve.epochs.push_back(duplicate);}
            }
            return curve;
        };
        auto first=makeCurve(220);auto second=makeCurve(220);
        const auto sourceSize=first.epochs.size();
        collection->addCurve(first,StokesV);collection->addCurve(second,StokesI);
        QCOMPARE(collection->curveCount(),std::size_t(2));
        QCOMPARE(collection->plot->graph(0)->data()->size(),int(sourceSize)); // no ordinary dedup
        QCoreApplication::processEvents();
        auto* key=collection->findChild<QLabel*>("panelReadout")->parentWidget();
        QVERIFY(key->isVisible());
        QCOMPARE(collection->curveList->currentRow(),0);
        collection->curveList->setCurrentRow(1);
        QTest::mouseClick(key,Qt::LeftButton,Qt::NoModifier,QPoint(16,key->height()/2));
        QCOMPARE(collection->curveList->currentRow(),0);
        auto* list=collection->curveList;
        auto* otherRow=list->item(1);
        QCOMPARE(list->item(0)->checkState(),Qt::Checked);
        QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,
                          QPoint(8,list->visualItemRect(otherRow).center().y()));
        QCOMPARE(otherRow->checkState(),Qt::Unchecked);
        QCOMPARE(list->currentRow(),0);
        list->item(0)->setCheckState(Qt::Unchecked);
        QVERIFY(collection->findChild<QPushButton*>("openPeriodogram")->text().contains("hidden"));
        QTimer::singleShot(0,&window,[] {
            if(auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())){
                for(auto* action:menu->actions())if(action->text()=="Periodogram"){menu->setActiveAction(action);QTest::keyClick(menu,Qt::Key_Return);return;}
                menu->close();
            }
        });
        emit collection->curveList->customContextMenuRequested(collection->curveList->visualItemRect(collection->curveList->item(1)).center());
        auto* analysis=qobject_cast<TimeSeriesWidget*>(collection->tabs->currentWidget());
        QVERIFY(analysis);QCOMPARE(analysis->polarization(),StokesV);
        QCOMPARE(analysis->source()->size(),sourceSize);
        QVERIFY(analysis->sampleStatistics->text().contains("Duplicate MJD excluded: 2"));
        QVERIFY(analysis->sampleStatistics->text().contains("Unique valid: 220"));
        auto* other=collection->openAnalysis();QVERIFY(other&&other!=analysis);
        QCOMPARE(other->source().get(),analysis->source().get());
        QCOMPARE(collection->tabs->count(),3);
        collection->curveList->setCurrentRow(1);
        auto* distinct=collection->openAnalysis();QVERIFY(distinct&&distinct->source().get()!=analysis->source().get());
        QCOMPARE(distinct->polarization(),StokesI);
        emit collection->tabs->tabCloseRequested(collection->tabs->indexOf(distinct));
        collection->curveList->setCurrentRow(0);
        other->weighted->setChecked(false);other->calibration->setChecked(true);
        QVERIFY(analysis->weighted->isChecked());QVERIFY(!analysis->calibration->isChecked());
        analysis->computeButton->click();other->computeButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!analysis->busy()&&!other->busy(),15000);
        QVERIFY(analysis->currentResult());QVERIFY(other->currentResult());
        QCOMPARE(analysis->result()->input.statistics.duplicates,std::size_t(2));
        QCOMPARE(analysis->result()->input.statistics.invalid,std::size_t(1));
        QCOMPARE(analysis->result()->input.samples.size(),std::size_t(220));
        QVERIFY(!analysis->result()->peaks.empty());
        QVERIFY(std::abs(1/analysis->result()->trials[analysis->result()->peaks.front()].frequency-17.3)<1.0);
        const auto count=analysis->result()->trials.size();
        QCOMPARE(analysis->periodogram->graph(0)->data()->size(),int(count));
        QCOMPARE(analysis->spectralWindow->graph(0)->data()->size(),int(count));
        QCOMPARE(analysis->periodogram->graph(0)->data()->at(3)->value,analysis->result()->trials[count-4].power);
        analysis->weightedWindow->setChecked(true);
        QCOMPARE(analysis->spectralWindow->graph(0)->data()->at(3)->value,analysis->result()->trials[count-4].weightedWindow);
        analysis->periodogram->xAxis->setRange(10,20);QCOMPARE(analysis->spectralWindow->xAxis->range(),rt4plot::Range(10,20));
        analysis->spectralWindow->xAxis->setRange(12,25);QCOMPARE(analysis->periodogram->xAxis->range(),rt4plot::Range(12,25));
        const auto phaseAnchor=analysis->referenceMjd->text().toDouble();
        const auto otherReference=other->referenceMjd->text();
        analysis->selectedPeriod->setText("20");
        const auto unshifted=time_series::fold(analysis->result()->input,20.,phaseAnchor);
        analysis->phaseOffset->setValue(1000);QCOMPARE(analysis->referenceMjd->text().toDouble(),phaseAnchor+20);
        const auto wrapped=time_series::fold(analysis->result()->input,20.,analysis->referenceMjd->text().toDouble());
        QCOMPARE(wrapped.size(),unshifted.size());
        for (std::size_t i=0;i<wrapped.size();++i)
            QVERIFY(std::abs(std::remainder(wrapped[i].phase-unshifted[i].phase,1.))<1e-10);
        analysis->phaseOffset->setValue(250);QCOMPARE(analysis->referenceMjd->text().toDouble(),phaseAnchor+5);
        QCOMPARE(analysis->phaseOffsetLabel->text(),QString("0.250"));
        QCOMPARE(other->phaseOffset->value(),0);QCOMPARE(other->referenceMjd->text(),otherReference);
        analysis->selectedPeriod->setText("40");QCOMPARE(analysis->referenceMjd->text().toDouble(),phaseAnchor+10);
        analysis->referenceMjd->setText("55020");QCOMPARE(analysis->phaseOffset->value(),0);
        analysis->selectedPeriod->setText("17.3");
        const auto* stableResult=&*analysis->result();
        const auto scanRequests=analysis->property("glsScanRequests").toULongLong();
        const auto periodFits=analysis->property("selectedPeriodFits").toULongLong();
        QVERIFY(scanRequests>0 && periodFits>0);
        const auto firstTrial=stableResult->trials.front();
        analysis->phaseOffset->setValue(500);
        QCOMPARE(analysis->referenceMjd->text().toDouble(),55020+0.5*17.3);
        analysis->phasePlot->xAxis->setRange(.2,.8);
        for(int i=0;i<40;++i){analysis->phaseOffset->setValue(1000);analysis->phaseOffset->setValue(123);QCOMPARE(analysis->referenceMjd->text().toDouble(),55020+0.123*17.3);}
        QCOMPARE(analysis->phasePlot->xAxis->range(),rt4plot::Range(.2,.8));QCOMPARE(&*analysis->result(),stableResult);
        QCOMPARE(analysis->property("glsScanRequests").toULongLong(),scanRequests);
        QCOMPARE(analysis->property("selectedPeriodFits").toULongLong(),periodFits);
        QCOMPARE(stableResult->trials.front().frequency,firstTrial.frequency);
        QCOMPARE(stableResult->trials.front().power,firstTrial.power);
        QCOMPARE(stableResult->trials.front().window,firstTrial.window);
        QCOMPARE(stableResult->trials.front().fap,firstTrial.fap);
        const auto effectiveReference=analysis->referenceMjd->text().toDouble();
        auto shifted=time_series::fold(analysis->result()->input,17.3,effectiveReference);
        std::stable_sort(shifted.begin(),shifted.end(),[](auto a,auto b){return a.phase<b.phase;});
        QCOMPARE(analysis->phasePlot->graph(0)->data()->at(0)->key,shifted.front().phase);
        const auto fittedModel=time_series::fit(analysis->result()->input,1/17.3);
        const double sameTime=effectiveReference+0.375*17.3;
        const double basePhase=(sameTime-55020.)/17.3;
        const double shiftedValue=analysis->phasePlot->graph(1)->data()->at(96)->value;
        QVERIFY(std::abs(shiftedValue-fittedModel.evaluatePhase(basePhase,55020.))<1e-10);
        QCOMPARE(analysis->phasePlot->graph(1)->data()->at(0)->value,fittedModel.evaluatePhase(0,effectiveReference));
        auto* pngButton=analysis->findChild<QPushButton*>("exportAnalysisPng");
        QVERIFY(pngButton);
        const QString chooserSentinel=root.filePath("preserve.txt");
        QVERIFY(put(chooserSentinel,"original"));
        for (const auto format : {spectral_container::ExportFormat::Text,spectral_container::ExportFormat::Csv}) {
            window.dynspecWidget->dataTable->setExportFormat(format, ';');
            const QString dataSuffix=format==spectral_container::ExportFormat::Csv?"csv":"txt";
            for (const auto& name : {QString("periodogram"),QString("window"),QString("folded"),QString("plots")}) {
                bool offered=false;
                const QString suffix=name=="plots"?"png":dataSuffix;
                QTimer::singleShot(0,analysis,[&] {
                    if (auto* chooser=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                        offered=chooser->selectedFiles().value(0).endsWith("_"+name+"."+suffix)
                             && chooser->nameFilters().join(" ").contains("*."+suffix);
                        chooser->reject();
                    }
                });
                if (name=="plots") pngButton->click();
                else if(name=="periodogram") analysis->exportPeriodogram();
                else if(name=="window") analysis->exportWindow();
                else analysis->exportFolded();
                QVERIFY(offered);
                QVERIFY(QDir(root.path()).entryList({"*_analysis_*."+suffix},QDir::Files).isEmpty());
                QCOMPARE(contents(chooserSentinel),QByteArray("original"));
                QCOMPARE(&*analysis->result(),stableResult);
            }
        }
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        auto* phaseData=window.dynspecWidget->dataTable;
        phaseData->setExportFormat(spectral_container::ExportFormat::Csv,';');
        analysis->exportFolded();
        QFileInfo offsetBase(QString::fromStdString(phaseData->getVelocityAverageFileName(*analysis->source()->amplitude)));
        auto offsetExport=contents(offsetBase.absolutePath()+"/"+offsetBase.completeBaseName()+"_analysis_1_folded.csv");
        QVERIFY(offsetExport.contains(("reference_MJD = "+QString::number(effectiveReference,'g',17)).toUtf8()));
        QVERIFY(window.statusBar()->currentMessage().endsWith("_analysis_1_folded.csv"));
        collection->tabs->setCurrentWidget(analysis);
        QCoreApplication::processEvents();
        pngButton->click();
        const auto pngPath=offsetBase.absolutePath()+"/"+offsetBase.completeBaseName()+"_analysis_1_plots.png";
        QVERIFY(!QImage(pngPath).isNull());
        QVERIFY(window.statusBar()->currentMessage().endsWith("_analysis_1_plots.png"));
        QCOMPARE(&*analysis->result(),stableResult);
        const auto phaseScreens=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!phaseScreens.isEmpty()){
            QDir().mkpath(phaseScreens);collection->tabs->setCurrentWidget(analysis);
            auto* controls=analysis->findChild<QTabWidget*>("analysisControlTabs");controls->setCurrentIndex(1);
            analysis->phaseOffset->setValue(500);analysis->resetZoom();
            for(bool dark:{true,false}){window.set_dark_mode(dark);QCoreApplication::processEvents();QVERIFY(window.grab().save(QDir(phaseScreens).filePath(dark?"phase-offset-dark.png":"phase-offset-light.png")));}
        }
        analysis->resetPhaseOffset->click();QCOMPARE(analysis->phaseOffset->value(),0);QCOMPARE(analysis->referenceMjd->text().toDouble(),55020.);
        analysis->selectedPeriod->setText("17.3");analysis->referenceMjd->setText("55020");analysis->updateFold();
        QCOMPARE(analysis->phasePlot->graph(0)->data()->size(),220);
        analysis->twoCycles->setChecked(true);QCOMPARE(analysis->phasePlot->graph(0)->data()->size(),440);
        QVERIFY(analysis->phasePlot->graph(1)->data()->size()>0);
        auto points=time_series::fold(analysis->result()->input,17.3,55020);
        std::stable_sort(points.begin(),points.end(),[](auto a,auto b){return a.phase<b.phase;});
        rt4plot::ErrorSeries* errors=nullptr;for(int i=0;i<analysis->phasePlot->plottableCount();++i)
            if(auto* e=qobject_cast<rt4plot::ErrorSeries*>(analysis->phasePlot->plottable(i)))errors=e;
        QVERIFY(errors);QCOMPARE(errors->data()->size(),440);
        for(int i=0;i<220;++i){
            const auto& sample=analysis->result()->input.samples[points[i].sampleIndex];
            QCOMPARE(analysis->phasePlot->graph(0)->data()->at(i)->key,points[i].phase);
            QCOMPARE(analysis->phasePlot->graph(0)->data()->at(i)->value,sample.amplitude);
            QCOMPARE(errors->data()->at(i).errorPlus,sample.effective);
            QCOMPARE(analysis->phasePlot->graph(0)->data()->at(i+220)->key,points[i].phase+1);
        }
        collection->tabs->setCurrentWidget(analysis);analysis->resetZoom();QCoreApplication::processEvents();
        auto* periodPlot=analysis->periodogram;
        const auto oldX=periodPlot->xAxis->range(),oldY=periodPlot->yAxis->range();
        const auto center=periodPlot->axisRect()->rect().center();
        const QPoint bottom(center.x(),periodPlot->axisRect()->rect().bottom()+8);
        QWheelEvent wheel(bottom,periodPlot->mapToGlobal(bottom),QPoint(),QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(periodPlot,&wheel);
        QVERIFY(periodPlot->xAxis->range().size()<oldX.size());QCOMPARE(periodPlot->yAxis->range(),oldY);
        QCOMPARE(periodPlot->xAxis->range(),analysis->spectralWindow->xAxis->range());
        const auto panned=periodPlot->xAxis->range();
        QTest::mousePress(periodPlot,Qt::MiddleButton,Qt::NoModifier,center);
        QPoint end=center+QPoint(40,0);
        QMouseEvent move(QEvent::MouseMove,end,periodPlot->mapToGlobal(end),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);
        QCoreApplication::sendEvent(periodPlot,&move);QTest::mouseRelease(periodPlot,Qt::MiddleButton,Qt::NoModifier,end);
        QVERIFY(periodPlot->xAxis->range()!=panned);QCOMPARE(periodPlot->xAxis->range(),analysis->spectralWindow->xAxis->range());
        analysis->resetZoom();
        const auto full=periodPlot->xAxis->range();
        QPoint a=center-QPoint(40,30),b=center+QPoint(40,30);
        QTest::mousePress(periodPlot,Qt::LeftButton,Qt::NoModifier,a);
        QMouseEvent box(QEvent::MouseMove,b,periodPlot->mapToGlobal(b),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QCoreApplication::sendEvent(periodPlot,&box);QTest::keyClick(periodPlot,Qt::Key_Escape);
        QTest::mouseRelease(periodPlot,Qt::LeftButton,Qt::NoModifier,b);
        QCOMPARE(periodPlot->xAxis->range(),full);
        QTest::mousePress(periodPlot,Qt::LeftButton,Qt::NoModifier,a);QCoreApplication::sendEvent(periodPlot,&box);
        QTest::mouseRelease(periodPlot,Qt::LeftButton,Qt::NoModifier,b);
        QVERIFY(periodPlot->xAxis->range().size()<full.size());QCOMPARE(periodPlot->xAxis->range(),analysis->spectralWindow->xAxis->range());
        analysis->resetZoom();
        analysis->peakTable->setCurrentIndex(analysis->peakTable->model()->index(0,0));
        const auto peak=analysis->result()->trials[analysis->result()->peaks.front()].frequency;
        const QPoint click(qRound(periodPlot->xAxis->coordToPixel(1/peak)),periodPlot->axisRect()->rect().center().y());
        const double clickedPeriod=periodPlot->xAxis->pixelToCoord(click.x());
        const auto& trials=analysis->result()->trials;
        auto nearest=std::min_element(trials.rbegin(),trials.rend(),[&](const auto& a,const auto& b) {
            return std::abs(1/a.frequency-clickedPeriod)<std::abs(1/b.frequency-clickedPeriod);
        });
        QTest::mouseClick(periodPlot,Qt::LeftButton,Qt::NoModifier,click);
        QCOMPARE(analysis->selectedPeriod->text().toDouble(),1/nearest->frequency);
        // Removing the source leaves no implicit replacement, even with a neighbor.
        collection->curveList->setCurrentRow(1);
        collection->removeLast();
        QCOMPARE(collection->curveList->currentRow(),-1);
        QVERIFY(!collection->openAnalysis());
        // Ordinary curve removal does not invalidate shared analysis snapshot.
        collection->clear();QCOMPARE(collection->curveCount(),std::size_t(0));QCOMPARE(collection->tabs->count(),3);
        QVERIFY(analysis->currentResult());QCOMPARE(analysis->source()->size(),sourceSize);
        auto* data=window.dynspecWidget->dataTable;
        data->setExportFormat(spectral_container::ExportFormat::Csv,';');data->setIncludeVelocityInfo(true);
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        analysis->exportPeriodogram();analysis->exportWindow();analysis->exportFolded();
        QFileInfo base(QString::fromStdString(data->getVelocityAverageFileName(*analysis->source()->amplitude)));
        auto prefix=base.absolutePath()+"/"+base.completeBaseName()+"_analysis_1_";
        auto folded=contents(prefix+"folded.csv");
        QVERIFY(folded.contains("duplicate_MJD_excluded = 2"));QVERIFY(folded.contains("unique_valid_samples = 220"));
        QVERIFY(!folded.contains("later duplicate"));QVERIFY(!folded.contains("missing first"));
        QVERIFY(folded.contains("native_first_channel"));
        int dataRows=0;for(auto line:folded.split('\n'))if(!line.startsWith('#')&&!line.isEmpty()&&!line.startsWith("observation_number"))++dataRows;
        QCOMPARE(dataRows,220);
        QVERIFY(QFileInfo::exists(prefix+"periodogram.csv"));QVERIFY(QFileInfo::exists(prefix+"window.csv"));
        QVERIFY(!analysis->logarithmicX->isChecked());
        const auto* resultIdentity=&*analysis->result();
        const auto trialsBefore=analysis->result()->trials;
        const auto statusBefore=analysis->status->text(),periodBefore=analysis->selectedPeriod->text();
        const auto currentX=periodPlot->xAxis->range(),currentY=periodPlot->yAxis->range();
        const auto wY=analysis->spectralWindow->yAxis->range();
        const auto phaseRange=analysis->phasePlot->xAxis->range();
        for(auto format:{spectral_container::ExportFormat::Csv,spectral_container::ExportFormat::Text}) {
            data->setExportFormat(format,';');
            const QString extension=format==spectral_container::ExportFormat::Csv?".csv":".txt";
            analysis->exportPeriodogram();analysis->exportWindow();analysis->exportFolded();
            const auto p=contents(prefix+"periodogram"+extension),w=contents(prefix+"window"+extension),f=contents(prefix+"folded"+extension);
            QVERIFY(!p.isEmpty()&&!w.isEmpty()&&!f.isEmpty());
            analysis->logarithmicX->setChecked(true);
            QCOMPARE(periodPlot->xAxis->scaleType(),rt4plot::ChartAxis::Logarithmic);
            QCOMPARE(analysis->spectralWindow->xAxis->scaleType(),rt4plot::ChartAxis::Logarithmic);
            QCOMPARE(analysis->phasePlot->xAxis->scaleType(),rt4plot::ChartAxis::Linear);
            QCOMPARE(periodPlot->xAxis->range(),currentX);
            QCOMPARE(analysis->spectralWindow->xAxis->range(),currentX);
            QCOMPARE(periodPlot->yAxis->range(),currentY);
            QCOMPARE(analysis->spectralWindow->yAxis->range(),wY);
            QCOMPARE(analysis->phasePlot->xAxis->range(),phaseRange);
            QCOMPARE(analysis->selectedPeriod->text(),periodBefore);
            QCOMPARE(analysis->status->text(),statusBefore);
            QVERIFY(analysis->currentResult()&&!analysis->busy());
            QCOMPARE(&*analysis->result(),resultIdentity);
            for(std::size_t i=0;i<trialsBefore.size();++i){
                const auto& a=trialsBefore[i];const auto& b=analysis->result()->trials[i];
                QCOMPARE(a.frequency,b.frequency);QCOMPARE(a.power,b.power);
                QCOMPARE(a.window,b.window);QCOMPARE(a.weightedWindow,b.weightedWindow);QCOMPARE(a.fap,b.fap);
            }
            analysis->exportPeriodogram();analysis->exportWindow();analysis->exportFolded();
            QCOMPARE(contents(prefix+"periodogram"+extension),p);
            QCOMPARE(contents(prefix+"window"+extension),w);
            QCOMPARE(contents(prefix+"folded"+extension),f);
            analysis->logarithmicX->setChecked(false);
            QCOMPARE(periodPlot->xAxis->scaleType(),rt4plot::ChartAxis::Linear);
            QCOMPARE(periodPlot->xAxis->range(),currentX);
        }
        data->setExportFormat(spectral_container::ExportFormat::Text,',');
        analysis->exportFolded();QVERIFY(contents(prefix+"folded.txt").contains("unique_valid_samples = 220"));
        // Stale controls must not publish earlier work.
        analysis->epochMax->setText("55080");QVERIFY(!analysis->currentResult());
        analysis->computeButton->click();analysis->epochMax->setText("55070");
        QTRY_VERIFY_WITH_TIMEOUT(!analysis->busy(),15000);QVERIFY(!analysis->currentResult());
        analysis->computeButton->click();QTRY_VERIFY_WITH_TIMEOUT(!analysis->busy(),15000);QVERIFY(analysis->currentResult());
        collection->tabs->setCurrentWidget(analysis);analysis->resetZoom();
        const auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()){
            QDir().mkpath(screenshots);
            for(bool dark:{false,true}){
                window.set_dark_mode(dark);window.resize(1440,900);QCoreApplication::processEvents();
                auto* settings=analysis->findChild<QTabWidget*>("analysisControlTabs");
                settings->setCurrentIndex(0);QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(screenshots).filePath(dark?"analysis-dark.png":"analysis-light.png")));
                settings->setCurrentIndex(1);QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(screenshots).filePath(dark?"analysis-fold-dark.png":"analysis-fold-light.png")));
                window.resize(1024,600);QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(screenshots).filePath(dark?"analysis-compact-dark.png":"analysis-compact-light.png")));
                window.resize(1920,850);QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(screenshots).filePath(dark?"analysis-wide-dark.png":"analysis-wide-light.png")));
            }
        }
        window.filesM->findChild<QAction*>("backToWelcome")->trigger();
        QCOMPARE(collection->tabs->count(),3);QVERIFY(analysis->currentResult());
        emit welcome->resumeRequested();
        QVERIFY(collection->isVisible());
        emit collection->tabs->tabCloseRequested(collection->tabs->indexOf(other));QCOMPARE(collection->tabs->count(),2);
        // Long request cancellation / closure while job is running.
        auto large=makeCurve(5000);collection->addCurve(std::move(large),StokesV);
        auto* longAnalysis=collection->openAnalysis();QVERIFY(longAnalysis);
        longAnalysis->periodMin->setText(".1");longAnalysis->periodMax->setText("100");longAnalysis->samplesPerPeak->setText("1");
        QVERIFY(longAnalysis->computeButton->isEnabled());
        longAnalysis->computeButton->click();QVERIFY(longAnalysis->busy());
        QTRY_VERIFY_WITH_TIMEOUT(longAnalysis->progressBar->value()>0||!longAnalysis->busy(),5000);
        QVERIFY(longAnalysis->busy());
        QElapsedTimer cancellation;cancellation.start();longAnalysis->cancelButton->click();
        while(longAnalysis->busy()&&cancellation.elapsed()<15000)QTest::qWait(2);
        QVERIFY(!longAnalysis->busy());QVERIFY(!longAnalysis->currentResult());
        qInfo()<<"Time series cancellation ms"<<cancellation.elapsed();
        longAnalysis->computeButton->click();QVERIFY(longAnalysis->busy());
        emit collection->tabs->tabCloseRequested(collection->tabs->indexOf(longAnalysis));
        collection->cancelAnalyses();
        collection->tabs->setCurrentIndex(0);
        QVERIFY(collection->curveCount()==1);
        if(!screenshots.isEmpty()){
            for(bool dark:{false,true}){window.set_dark_mode(dark);window.resize(1280,800);QCoreApplication::processEvents();QVERIFY(window.grab().save(QDir(screenshots).filePath(dark?"collected-modern-dark.png":"collected-modern-light.png")));}
        }
        auto* replacing=collection->openAnalysis();QVERIFY(replacing);
        replacing->periodMin->setText(".1");replacing->periodMax->setText("100");replacing->samplesPerPeak->setText("1");
        replacing->computeButton->click();QVERIFY(replacing->busy());
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{"epoch.fits"}));
        QCOMPARE(collection->tabs->count(),1);QCOMPARE(collection->curveCount(),std::size_t(0));
        QCOMPARE(data->size(),std::size_t(1));
        window.filesM->findChild<QAction*>("closeCurrentSession")->trigger();
        QCOMPARE(collection->tabs->count(),1);QCOMPARE(collection->curveCount(),std::size_t(0));
    }

    void decimalYearPresentation()
    {
        namespace dy=decimal_year_axis;
        QCOMPARE(dy::year(51544),2000.);
        QCOMPARE(dy::year(0),1858.+320./365.);
        QCOMPARE(dy::year(dy::mjd(QDate(2000,3,1))+.5),2000.+60.5/366.);
        QCOMPARE(dy::year(dy::mjd(QDate(1900,3,1))+.5),1900.+59.5/365.);
        QCOMPARE(dy::year(dy::mjd(QDate(2100,3,1))),2100.+59./365.);
        QCOMPARE(dy::year(dy::mjd(QDate(2024,12,31))+.5),2024.+365.5/366.);
        QCOMPARE(dy::year(dy::mjd(QDate(2025,1,1))),2025.);
        for(double date:{51544.12345,dy::mjd(QDate(1900,7,1))+.75,60000.5})
            QVERIFY(std::abs(dy::time(dy::year(date))-date)<1e-9);
        spectral_container dummy;
        light_curve_widget view(&dummy);
        view.resize(1100,700);view.show();
        auto* plot=view.plot;
        auto check=[&](const rt4plot::Range& range){
            plot->xAxis->setRange(range);plot->replot();
            QCOMPARE(plot->xAxis2->range(),range);
            QCOMPARE(plot->xAxis2->label(),QString("Decimal year"));
            QVERIFY(!plot->xAxis2->grid()->visible());
            const auto ticks=plot->xAxis2->tickVector(); const auto labels=plot->xAxis2->tickVectorLabels();
            QVERIFY(!ticks.isEmpty());QCOMPARE(ticks.size(),labels.size());
            for(int i=0;i<ticks.size();++i){
                bool ok=false;
                const double decimal=plot->locale().toDouble(labels[i],&ok);
                QVERIFY(ok);
                QVERIFY(std::abs(dy::time(decimal)-ticks[i])<1e-7);
                QCOMPARE(plot->xAxis2->coordToPixel(ticks[i]),plot->xAxis->coordToPixel(ticks[i]));
                QVERIFY(range.contains(ticks[i]));
            }
        };
        check(rt4plot::Range(51000,53000));check(rt4plot::Range(51544-.5,51544+.5));
        check(rt4plot::Range(60000,60000+.001));check(rt4plot::Range(60000,60000.0000001));
        plot->xAxis->setRange(55000,55010);plot->replot();
        const auto rect=plot->axisRect()->rect();
        const QPoint top(rect.center().x(),rect.top()-8);
        const auto x=plot->xAxis->range(),y=plot->yAxis->range();
        QWheelEvent wheel(top,plot->mapToGlobal(top),QPoint(),QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(plot,&wheel);
        QVERIFY(plot->xAxis->range().size()<x.size());
        QCOMPARE(plot->xAxis->range(),plot->xAxis2->range());QCOMPARE(plot->yAxis->range(),y);
        plot->replot();
        const auto before=plot->xAxis->range();
        const QPoint start(plot->axisRect()->rect().center().x(),plot->axisRect()->rect().top()-8);
        const QPoint end=start+QPoint(30,0);
        QTest::mousePress(plot,Qt::LeftButton,Qt::NoModifier,start);
        QMouseEvent move(QEvent::MouseMove,end,plot->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QCoreApplication::sendEvent(plot,&move);
        QTest::mouseRelease(plot,Qt::LeftButton,Qt::NoModifier,end);
        QVERIFY(plot->xAxis->range().lower<before.lower);
        QCOMPARE(plot->xAxis->range(),plot->xAxis2->range());QCOMPARE(plot->yAxis->range(),y);
    }

    void timeWarpCollectedRanges()
    {
        spectral_container dummy;
        light_curve_widget view(&dummy);
        view.resize(1100,700);view.show();
        const double nan=std::numeric_limits<double>::quiet_NaN();
        const double inf=std::numeric_limits<double>::infinity();
        auto makeCurve=[](std::initializer_list<std::array<double,3>> rows) {
            spectral_container::VelocityAverage curve{};
            curve.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;
            curve.centralVelocity=curve.lowerVelocity=curve.upperVelocity=1.2;
            for(const auto& row:rows) {
                spectral_container::VelocityAverageEpoch e{};
                e.mjd=row[0];e.flux.fill(row[1]);e.rms.fill(row[2]);
                e.observationNumber=curve.epochs.size()+1;curve.epochs.push_back(e);
            }
            return curve;
        };
        auto contains=[](rt4plot::Range range,double lo,double hi) {
            return range.lower<=lo && range.upper>=hi && range.size()>0;
        };
        view.addCurve(makeCurve({{55000,1e-12,0}}),StokesI);
        QVERIFY(contains(view.plot->xAxis->range(),55000,55000));
        QVERIFY(view.plot->xAxis->range().size()<2);
        QCOMPARE(view.plot->xAxis2->range(),view.plot->xAxis->range());
        QVERIFY(contains(view.plot->yAxis->range(),1e-12,1e-12));
        QVERIFY(view.plot->yAxis->range().size()<1e-12);
        view.clear();
        view.addCurve(makeCurve({{1,nan,1e9},{2,inf,1e9}}),StokesI);
        // First usable visible curve fits, even after an all-invalid trace.
        view.addCurve(makeCurve({{55000,1e-9,1e-13},{55001,nan,1e9},
            {55002,1e-9+2e-13,1e-13},{55050,inf,100},{nan,1e9,10}}),StokesI);
        QVERIFY(contains(view.plot->xAxis->range(),55000,55002));
        QVERIFY(view.plot->xAxis->range().size()<3);
        QVERIFY(contains(view.plot->yAxis->range(),1e-9-1e-13,1e-9+3e-13));
        QVERIFY(view.plot->yAxis->range().size()<1e-11);
        QCOMPARE(view.plot->graph(1)->data()->size(),4);
        QVERIFY(std::isnan(view.plot->graph(1)->data()->at(1)->value));
        // Expand without shrinking the manual camera, then fit only visible.
        view.plot->xAxis->setRange(55000.25,55001.25);
        view.plot->yAxis->setRange(1e-9,1e-9+1e-13);
        view.addCurve(makeCurve({{56000,2e-9,2e-10},{56003,2e-9,2e-10}}),StokesI);
        QVERIFY(contains(view.plot->xAxis->range(),55000.25,56003));
        QVERIFY(contains(view.plot->yAxis->range(),1e-9,2.2e-9));
        view.curveList->item(1)->setCheckState(Qt::Unchecked);
        view.resetZoom();
        QVERIFY(contains(view.plot->xAxis->range(),56000,56003));
        QVERIFY(view.plot->xAxis->range().size()<4);
        QVERIFY(contains(view.plot->yAxis->range(),1.8e-9,2.2e-9));
        const auto x=view.plot->xAxis->range(),y=view.plot->yAxis->range();
        view.addCurve(makeCurve({{56001,2e-9,0}}),StokesI);
        QCOMPARE(view.plot->xAxis->range(),x);QCOMPARE(view.plot->yAxis->range(),y);
        view.legend->setChecked(false);view.markers->setChecked(false);view.connected->setChecked(false);
        view.darthMode(false);view.resize(1024,600);QCoreApplication::processEvents();
        QCOMPARE(view.plot->xAxis->range(),x);QCOMPARE(view.plot->yAxis->range(),y);
        view.curveList->item(2)->setCheckState(Qt::Unchecked);
        view.resetZoom();QVERIFY(view.plot->xAxis->range().size()<2);
        QVERIFY(view.plot->yAxis->range().size()<1e-9);
    }

    void timeWarpPeriodRanges()
    {
        QTemporaryDir root;QVERIFY(root.isValid());
        copyFixture(earlyFixture,root.filePath("epoch.fits"));
        body window;window.resize(1280,800);window.show();
        auto* welcome=window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,{"epoch.fits"}));
        window.openLightCurveA->trigger();window.set_dark_mode(true);
        auto& collection=*window.lightCurveWidget;
        spectral_container::VelocityAverage curve{};
        curve.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;
        curve.intensityUnit="K";curve.lowerVelocity=curve.upperVelocity=curve.centralVelocity=1.2;
        for(int i=0;i<256;++i) {
            spectral_container::VelocityAverageEpoch e{};
            const double dt=i*1.31+.12*std::sin(i*.71);
            e.mjd=55000+dt;e.observationNumber=i+1;
            e.flux.fill(1e-9+1e-12*std::sin(2*3.141592653589793*dt/17.3));
            if(i==17)e.flux.fill(std::numeric_limits<double>::quiet_NaN());
            e.rms.fill(4e-13*(1+.1*(i%5)));curve.epochs.push_back(e);
        }
        collection.addCurve(std::move(curve),StokesI);
        auto* low=collection.openAnalysis();auto* wide=collection.openAnalysis();
        QVERIFY(low&&wide);
        low->periodMin->setText("2");low->periodMax->setText("4");low->samplesPerPeak->setText("3");
        wide->periodMin->setText("2");wide->periodMax->setText("100");wide->samplesPerPeak->setText("5");
        low->computeButton->click();wide->computeButton->click();
        // The first analysis completes while its tab is hidden.
        QTRY_VERIFY_WITH_TIMEOUT(!low->busy()&&!wide->busy(),15000);
        QVERIFY(low->currentResult()&&wide->currentResult());
        auto verifyTransform=[](TimeSeriesWidget* tab) {
            const auto& r=*tab->result();
            const auto count=r.trials.size();
            QCOMPARE(tab->periodogram->xAxis->label(),QString("Period (days)"));
            QCOMPARE(tab->spectralWindow->xAxis->label(),QString("Period (days)"));
            auto gls=tab->periodogram->graph(0)->data();auto win=tab->spectralWindow->graph(0)->data();
            QCOMPARE(gls->size(),int(count));QCOMPARE(win->size(),int(count));
            for(std::size_t i=0;i<count;++i) {
                const auto& trial=r.trials[count-1-i];
                QCOMPARE(gls->at(i)->key,1/trial.frequency);
                QCOMPARE(win->at(i)->key,gls->at(i)->key);
                QVERIFY(gls->at(i)->value==trial.power || (std::isnan(gls->at(i)->value)&&std::isnan(trial.power)));
                QCOMPARE(win->at(i)->value,tab->weightedWindow->isChecked()?trial.weightedWindow:trial.window);
                if(i)QVERIFY(gls->at(i-1)->key<gls->at(i)->key);
            }
        };
        auto verifyFit=[](TimeSeriesWidget* tab) {
            const auto& r=*tab->result();
            const auto x=tab->periodogram->xAxis->range(),y=tab->periodogram->yAxis->range(),w=tab->spectralWindow->yAxis->range();
            QVERIFY(x.lower<=1/r.grid.maximum && x.upper>=1/r.grid.minimum);
            QCOMPARE(tab->spectralWindow->xAxis->range(),x);
            double glsMin=std::numeric_limits<double>::infinity(),glsMax=-glsMin;
            double winMin=glsMin,winMax=glsMax;
            auto extend=[](double value,double& lo,double& hi) {
                if(std::isfinite(value)){lo=std::min(lo,value);hi=std::max(hi,value);}
            };
            QVERIFY(y.size()>0 && w.size()>0);
            for(const auto& trial:r.trials) {
                if(std::isfinite(trial.power))QVERIFY(y.lower<=trial.power&&y.upper>=trial.power);
                extend(trial.power,glsMin,glsMax);
                const auto value=tab->weightedWindow->isChecked()?trial.weightedWindow:trial.window;
                if(std::isfinite(value))QVERIFY(w.lower<=value&&w.upper>=value);
                extend(value,winMin,winMax);
            }
            for(double level:r.thresholds) {
                if(std::isfinite(level))QVERIFY(y.lower<=level&&y.upper>=level);
                extend(level,glsMin,glsMax);
            }
            QCOMPARE(y.lower,glsMin-0.03*(glsMax-glsMin));
            QCOMPARE(y.upper,glsMax+0.15*(glsMax-glsMin));
            QCOMPARE(w.lower,winMin-0.03*(winMax-winMin));
            QCOMPARE(w.upper,winMax+0.10*(winMax-winMin));
        };
        auto verifyPhase=[](TimeSeriesWidget* tab) {
            auto* plot=tab->phasePlot;auto range=plot->yAxis->range();
            QVERIFY(range.size()>0&&range.size()<1e-10);
            rt4plot::ErrorSeries* errors=nullptr;
            for(int i=0;i<plot->plottableCount();++i)
                if(auto* e=qobject_cast<rt4plot::ErrorSeries*>(plot->plottable(i)))errors=e;
            QVERIFY(errors);
            double lo=std::numeric_limits<double>::infinity(),hi=-lo;
            for(int graph=0;graph<plot->graphCount();++graph) {
                auto data=plot->graph(graph)->data();
                for(int i=0;i<data->size();++i) {
                    const double value=data->at(i)->value;
                    if(!std::isfinite(value))continue;
                    QVERIFY(range.lower<=value&&range.upper>=value);
                    lo=std::min(lo,value);hi=std::max(hi,value);
                    if(graph==0&&errors->visible()){
                        const auto error=errors->data()->at(i);
                        if(std::isfinite(error.errorMinus)){
                            QVERIFY(range.lower<=value-error.errorMinus);
                            lo=std::min(lo,value-error.errorMinus);
                        }
                        if(std::isfinite(error.errorPlus)){
                            QVERIFY(range.upper>=value+error.errorPlus);
                            hi=std::max(hi,value+error.errorPlus);
                        }
                    }
                }
            }
            QCOMPARE(range.lower,lo-0.05*(hi-lo));
            QCOMPARE(range.upper,hi+0.05*(hi-lo));
        };
        for(auto* tab:{low,wide}){
            verifyTransform(tab);verifyFit(tab);verifyPhase(tab);
            QCOMPARE(tab->phasePlot->xAxis->range(),rt4plot::Range(0,1));
        }
        // Non-detection in this deliberately off-signal range must not fill
        // an arbitrary 0..1 panel; visible significance levels still fit.
        QVERIFY(low->periodogram->yAxis->range().upper<.3);
        QVERIFY(low->spectralWindow->yAxis->range().upper<.2);
        QVERIFY(low->periodogram->yAxis->range()!=low->spectralWindow->yAxis->range());
        const auto firstX=low->periodogram->xAxis->range(),firstY=low->periodogram->yAxis->range();
        collection.tabs->setCurrentWidget(low);
        QTRY_COMPARE(low->periodogram->axisRect()->rect().left(),low->spectralWindow->axisRect()->rect().left());
        QTRY_COMPARE(low->periodogram->axisRect()->rect().right(),low->spectralWindow->axisRect()->rect().right());
        const auto initialFrame=window.grab(); // first exposed frame, no manual reset
        QVERIFY(!initialFrame.isNull());
        QCOMPARE(low->periodogram->viewport(),low->periodogram->rect());
        QCOMPARE(low->periodogram->xAxis->range(),firstX);QCOMPARE(low->periodogram->yAxis->range(),firstY);
        const auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()){
            QDir().mkpath(screenshots);
            // Capture on initial auto-fitted ranges, before any manual camera command.
            QVERIFY(initialFrame.save(QDir(screenshots).filePath("warp-low-initial-dark.png")));
            collection.tabs->setCurrentWidget(wide);
            QVERIFY(window.grab().save(QDir(screenshots).filePath("warp-periodic-initial-dark.png")));
            // Capture the same untouched auto-ranges in the actual light theme.
            window.set_dark_mode(false);
            collection.tabs->setCurrentWidget(low);
            QVERIFY(window.grab().save(QDir(screenshots).filePath("warp-low-initial-light.png")));
        }
        collection.tabs->setCurrentWidget(wide);
        QCoreApplication::processEvents();
        const auto& trials=wide->result()->trials;
        const double pLong=1/trials[0].frequency,pShort=1/trials[1].frequency;
        // Zoom into a pair of widely separated period trials. A click where
        // reciprocal frequency-rounding disagrees with nearest period proves
        // the click calculation really uses the displayed coordinate.
        wide->periodogram->xAxis->setRange(pShort,pLong);
        wide->periodogram->replot();
        auto* plot=wide->periodogram;
        const auto rect=plot->axisRect()->rect();
        int clickX=-1;double expected=0;
        for(int x=rect.left()+1;x<rect.right();++x){
            const double p=plot->xAxis->pixelToCoord(x);
            auto nearest=std::min_element(trials.rbegin(),trials.rend(),[&](const auto& a,const auto& b){
                return std::abs(1/a.frequency-p)<std::abs(1/b.frequency-p);
            });
            auto old=std::clamp<long long>(std::llround((1/p-wide->result()->grid.minimum)/wide->result()->grid.step),0,trials.size()-1);
            if(nearest->frequency!=trials[old].frequency){clickX=x;expected=1/nearest->frequency;break;}
        }
        QVERIFY(clickX>=0);
        const QPoint click(clickX,rect.center().y());
        QTest::mouseClick(plot,Qt::LeftButton,Qt::NoModifier,click);
        QCOMPARE(wide->selectedPeriod->text().toDouble(),expected);
        for(auto* p:{wide->periodogram,wide->spectralWindow}) {
            auto* marker=qobject_cast<rt4plot::StraightLineAnnotation*>(p->item(0));
            QVERIFY(marker&&marker->visible());
            QCOMPARE(marker->point1->key(),expected);
            QCOMPARE(marker->point2->key(),expected);
        }
        // Period is primary in table/tooltip; the selected phase is exact.
        QCOMPARE(wide->peakTable->model()->headerData(0,Qt::Horizontal).toString(),QString("P (d)"));
        QHelpEvent tip(QEvent::ToolTip,click,plot->mapToGlobal(click));
        QCoreApplication::sendEvent(plot,&tip);
        QVERIFY(QToolTip::text().contains("Period:"));QVERIFY(QToolTip::text().contains("Frequency:"));
        QToolTip::hideText();
        auto folded=time_series::fold(wide->result()->input,expected,wide->referenceMjd->text().toDouble());
        std::stable_sort(folded.begin(),folded.end(),[](auto a,auto b){return a.phase<b.phase;});
        QCOMPARE(wide->phasePlot->graph(0)->data()->at(0)->key,folded.front().phase);
        // Independent camera state, across navigation, themes and activation.
        plot->yAxis->setRange(.2,.4);
        wide->spectralWindow->yAxis->setRange(.01,.02);
        wide->phasePlot->xAxis->setRange(.1,.3);wide->phasePlot->yAxis->setRange(1e-9,1e-9+1e-13);
        const auto manualX=plot->xAxis->range(),manualY=plot->yAxis->range();
        const auto phaseX=wide->phasePlot->xAxis->range(),phaseY=wide->phasePlot->yAxis->range();
        wide->peakTable->setCurrentIndex(wide->peakTable->model()->index(0,0));
        wide->selectedPeriod->setText("17.3");
        QCOMPARE(plot->xAxis->range(),manualX);QCOMPARE(plot->yAxis->range(),manualY);
        QCOMPARE(wide->phasePlot->xAxis->range(),phaseX);QCOMPARE(wide->phasePlot->yAxis->range(),phaseY);
        QCOMPARE(wide->spectralWindow->yAxis->range(),rt4plot::Range(.01,.02));
        collection.tabs->setCurrentWidget(low);window.set_dark_mode(true);window.resize(1024,600);
        QCoreApplication::processEvents();QCOMPARE(low->periodogram->xAxis->range(),firstX);QCOMPARE(low->periodogram->yAxis->range(),firstY);
        collection.tabs->setCurrentWidget(wide);window.grab();
        QCOMPARE(plot->xAxis->range(),manualX);QCOMPARE(plot->yAxis->range(),manualY);
        QCOMPARE(wide->phasePlot->xAxis->range(),phaseX);QCOMPARE(wide->phasePlot->yAxis->range(),phaseY);
        wide->weightedWindow->setChecked(true);
        verifyTransform(wide);QCOMPARE(plot->xAxis->range(),manualX);QCOMPARE(plot->yAxis->range(),manualY);
        QVERIFY(wide->spectralWindow->yAxis->range()!=rt4plot::Range(.01,.02));
        wide->errorBars->setChecked(false);verifyPhase(wide);QCOMPARE(wide->phasePlot->xAxis->range(),phaseX);
        wide->modelOverlay->setChecked(false);verifyPhase(wide);
        wide->errorBars->setChecked(true);verifyPhase(wide);
        wide->twoCycles->setChecked(true);QCOMPARE(wide->phasePlot->xAxis->range(),rt4plot::Range(0,2));verifyPhase(wide);
        wide->resetZoom();verifyFit(wide);verifyPhase(wide);
        QCOMPARE(wide->phasePlot->xAxis->range(),rt4plot::Range(0,2));
        // Successful recomputation installs the new full fitted ranges.
        wide->periodMin->setText("3");wide->periodMax->setText("50");
        wide->computeButton->click();QTRY_VERIFY_WITH_TIMEOUT(!wide->busy(),15000);QVERIFY(wide->currentResult());
        verifyTransform(wide);verifyFit(wide);verifyPhase(wide);
        QVERIFY(wide->periodogram->xAxis->range().size()<60);
        wide->periodogram->xAxis->setRange(-5,45);
        wide->logarithmicX->setChecked(true);
        QVERIFY(wide->periodogram->xAxis->range().lower>0);
        QCOMPARE(wide->periodogram->xAxis->range(),wide->spectralWindow->xAxis->range());
        QVERIFY(!low->logarithmicX->isChecked());
        QCOMPARE(low->periodogram->xAxis->scaleType(),rt4plot::ChartAxis::Linear);
        wide->resetZoom();
        const auto logFull=plot->xAxis->range();
        plot->replot();
        const auto logRect=plot->axisRect()->rect();
        const QPoint mid=logRect.center();
        const QPoint axisPoint(mid.x(),logRect.bottom()+8);
        QWheelEvent zoom(axisPoint,plot->mapToGlobal(axisPoint),QPoint(),QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(plot,&zoom);
        QVERIFY(plot->xAxis->range().size()<logFull.size());
        const auto before=plot->xAxis->range();
        QTest::mousePress(plot,Qt::MiddleButton,Qt::NoModifier,mid);
        const QPoint end=mid+QPoint(30,0);
        QMouseEvent move(QEvent::MouseMove,end,plot->mapToGlobal(end),Qt::NoButton,Qt::MiddleButton,Qt::NoModifier);
        QCoreApplication::sendEvent(plot,&move);QTest::mouseRelease(plot,Qt::MiddleButton,Qt::NoModifier,end);
        QVERIFY(plot->xAxis->range()!=before&&plot->xAxis->range().lower>0);
        QVERIFY(std::abs(plot->xAxis->range().upper/plot->xAxis->range().lower-before.upper/before.lower)<1e-10);
        QCOMPARE(plot->xAxis->range(),wide->spectralWindow->xAxis->range());
        wide->resetZoom();plot->replot();
        const QPoint a=mid-QPoint(30,20),b=mid+QPoint(30,20);
        QTest::mousePress(plot,Qt::LeftButton,Qt::NoModifier,a);
        QMouseEvent box(QEvent::MouseMove,b,plot->mapToGlobal(b),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QCoreApplication::sendEvent(plot,&box);QTest::keyClick(plot,Qt::Key_Escape);
        QTest::mouseRelease(plot,Qt::LeftButton,Qt::NoModifier,b);
        QCOMPARE(plot->xAxis->range(),logFull);
        QTest::mousePress(plot,Qt::LeftButton,Qt::NoModifier,a);QCoreApplication::sendEvent(plot,&box);
        QTest::mouseRelease(plot,Qt::LeftButton,Qt::NoModifier,b);
        QVERIFY(plot->xAxis->range().size()<logFull.size());
        QCOMPARE(plot->xAxis->range(),wide->spectralWindow->xAxis->range());
        wide->resetZoom();
        const auto& logTrials=wide->result()->trials;
        const double longP=1/logTrials[0].frequency,shortP=1/logTrials[1].frequency;
        plot->xAxis->setRange(shortP,longP);plot->replot();
        // Between geometric and arithmetic means the linear and logarithmic
        // nearest trials differ. Compare to actual screen-pixel distance.
        int discriminating=-1;
        for(int x=plot->axisRect()->left()+1;x<plot->axisRect()->right();++x){
            const double p=plot->xAxis->pixelToCoord(x);
            if(p>std::sqrt(shortP*longP)&&p<(shortP+longP)/2){discriminating=x;break;}
        }
        QVERIFY(discriminating>=0);
        QTest::mouseClick(plot,Qt::LeftButton,Qt::NoModifier,QPoint(discriminating,plot->axisRect()->rect().center().y()));
        QCOMPARE(wide->selectedPeriod->text().toDouble(),longP);
        QCOMPARE(qobject_cast<rt4plot::StraightLineAnnotation*>(plot->item(0))->point1->key(),longP);
        wide->resetZoom();verifyFit(wide);
        QVERIFY(wide->currentResult()&&!wide->busy());
    }

    void timeWarpObservationalFirstPaint()
    {
        auto names=QDir(fixtures_).entryList({"*.fits"},QDir::Files,QDir::Name);
        if(names.size()<12)QSKIP("At least twelve actual FITS fixtures required for observational periodogram");
        QTemporaryDir root;QVERIFY(root.isValid());
        std::vector<std::string> inputs;
        for(int i=0;i<16&&i<names.size();++i) {
            copyFixture(names[i],root.filePath(names[i]));
            inputs.push_back(names[i].toStdString());
        }
        body window;window.resize(1280,800);window.show();
        auto* welcome=window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(),InputType::Files,inputs));
        auto* view=window.dynspecWidget;
        QVERIFY(view->dataTable->size()>=12);
        view->setMapPressed(0,1000);
        auto source=view->selectedLightCurve();
        auto* collection=window.lightCurveWidget;
        window.openLightCurveA->trigger();
        const auto captures=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!captures.isEmpty()) {
            QDir().mkpath(captures);
            for(bool dark:{true,false}) {
                window.set_dark_mode(dark);window.resize(1024,600);QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(captures).filePath(dark?"polish-empty-dark.png":"polish-empty-light.png")));
            }
        }
        collection->addCurve(std::move(source),StokesI);
        if(!captures.isEmpty())for(bool dark:{true,false}) {
            window.set_dark_mode(dark);window.resize(1440,900);QCoreApplication::processEvents();
            QVERIFY(window.grab().save(QDir(captures).filePath(dark?"polish-collection-dark.png":"polish-collection-light.png")));
        }
        QVERIFY(collection->plot->xAxis->range().size()>0);
        const auto screenshots=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if(!screenshots.isEmpty()) {
            QDir().mkpath(screenshots);
            QVERIFY(window.grab().save(QDir(screenshots).filePath("warp-observed-collection.png")));
        }
        auto* analysis=collection->openAnalysis();QVERIFY(analysis);
        for(bool dark:{true,false}) {
            window.set_dark_mode(dark);window.resize(dark?1280:1024,dark?800:600);
            QVERIFY(analysis->computeButton->isEnabled());
            analysis->computeButton->click();QTRY_VERIFY_WITH_TIMEOUT(!analysis->busy(),15000);QVERIFY(analysis->currentResult());
            const auto& r=*analysis->result();
            const auto range=analysis->periodogram->xAxis->range();
            QVERIFY(range.lower<=1/r.grid.maximum&&range.upper>=1/r.grid.minimum);
            for(const auto& trial:r.trials)if(std::isfinite(trial.power)){
                QVERIFY(analysis->periodogram->yAxis->range().lower<=trial.power);
                QVERIFY(analysis->periodogram->yAxis->range().upper>=trial.power);
            }
            // Immediately after successful publication, no reset or range manipulation.
            const auto frame=window.grab();
            QCOMPARE(analysis->periodogram->viewport(),analysis->periodogram->rect());
            QCOMPARE(analysis->phasePlot->xAxis->range(),rt4plot::Range(0,1));
            if(!screenshots.isEmpty()) {
                QVERIFY(frame.save(QDir(screenshots).filePath(dark?"warp-observed-initial-dark.png":"warp-observed-initial-light.png")));
                auto* controls=analysis->findChild<QTabWidget*>("analysisControlTabs");
                for(const auto size:{QSize(1024,600),QSize(1440,900),QSize(1920,1080),QSize(3440,1440)}) {
                    window.resize(size);
                    for(bool log:{false,true}) {
                        analysis->logarithmicX->setChecked(log);
                        controls->setCurrentIndex(log?1:0);QCoreApplication::processEvents();
                        QCOMPARE(window.size(),size);
                        QVERIFY(analysis->status->isVisible()&&analysis->computeButton->isVisible());
                        const auto filename=QString("polish-%1-%2-%3x%4.png").arg(dark?"dark":"light",log?"log":"linear").arg(size.width()).arg(size.height());
                        QVERIFY(window.grab().save(QDir(screenshots).filePath(filename)));
                    }
                }
                analysis->logarithmicX->setChecked(false);
            }
        }
    }

    void nativeAnalysisTabsAndResourceBound()
    {
        spectral_container dummy;rt4plot::ResourceManager manager;
        light_curve_widget collection(&dummy,&manager);collection.resize(1440,900);collection.show();
        spectral_container::VelocityAverage curve{};
        curve.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;curve.intensityUnit="K";
        for(int i=0;i<64;++i){
            spectral_container::VelocityAverageEpoch e{};e.mjd=55000+i*1.7+.15*std::sin(i*.2);
            e.observationNumber=i+1;e.flux.fill(3+std::sin(i*.2));e.rms.fill(.1);
            e.native={1,1,1,1,1,1};curve.epochs.push_back(e);
        }
        collection.addCurve(std::move(curve),StokesI);
        std::vector<TimeSeriesWidget*> tabs;
        for(int i=0;i<12;++i){
            auto* tab=collection.openAnalysis();QVERIFY(tab);tabs.push_back(tab);
            QCOMPARE(&tab->periodogram->resources(),&manager);
            QCOMPARE(tab->source().get(),tabs.front()->source().get());
            tab->periodMin->setText("1");tab->periodMax->setText("100");tab->samplesPerPeak->setText("1");
            tab->compute();
            QTRY_VERIFY_WITH_TIMEOUT(!tab->busy(),10000);QVERIFY(tab->currentResult());
        }
        QCOMPARE(collection.tabs->count(),13);
        QTest::qWait(650);QCoreApplication::processEvents();
        QVERIFY(manager.counters().peakOwnedBytes<=manager.budgets().overall);
        QVERIFY(manager.counters().cacheBytes<=manager.budgets().cache);
        const auto rawUploads=manager.counters().sampleBytes;
        for(int i=1;i<collection.tabs->count();++i){collection.tabs->setCurrentIndex(i);QCoreApplication::processEvents();}
        QCOMPARE(manager.counters().sampleBytes,rawUploads); // no spectral data in analysis tabs
        while(collection.tabs->count()>1)emit collection.tabs->tabCloseRequested(1);
        QCoreApplication::processEvents();QCOMPARE(collection.tabs->count(),1);
        QCOMPARE(collection.curveCount(),std::size_t(1));
    }

    void timeSeriesResponsiveWorkload()
    {
        spectral_container dummy;
        light_curve_widget collection(&dummy);collection.resize(1280,800);collection.show();
        spectral_container::VelocityAverage snapshot{};
        snapshot.mode=spectral_container::VelocityAverage::Mode::NearestVelocity;
        snapshot.intensityUnit="K";snapshot.centralVelocity=snapshot.lowerVelocity=snapshot.upperVelocity=1.2;
        for(int i=0;i<3600;++i){
            spectral_container::VelocityAverageEpoch e{};e.mjd=55000+i*1.71+.3*std::sin(i*.13);
            e.observationNumber=i+1;e.observationPath="epoch-"+std::to_string(i);
            e.flux.fill(2*std::sin((e.mjd-55000)*.17));e.rms.fill(.1+.02*(i%8));e.native={1,1,1,1.2,1.2,1.2};snapshot.epochs.push_back(e);
        }
        collection.addCurve(std::move(snapshot),StokesI);
        auto* first=collection.openAnalysis();auto* second=collection.openAnalysis();QVERIFY(first&&second);
        std::weak_ptr<const time_series::Snapshot> ownership=first->source();
        for(auto* tab:{first,second}) {tab->periodMin->setText(".62");tab->periodMax->setText("1000");tab->samplesPerPeak->setText("1");QVERIFY(tab->computeButton->isEnabled());}
        second->weighted->setChecked(false);
        QElapsedTimer elapsed;elapsed.start();qint64 last=0,maxGap=0;int beats=0,maxThreads=0;
        QTimer heartbeat;heartbeat.setInterval(5);
        connect(&heartbeat,&QTimer::timeout,&collection,[&] {
            qint64 now=elapsed.elapsed();maxGap=std::max(maxGap,now-last);last=now;++beats;
            maxThreads=std::max(maxThreads,int(QDir("/proc/self/task").entryList(QDir::Dirs|QDir::NoDotAndDotDot).size()));
        });
        auto rss=[](QString key){QFile f("/proc/self/status");if(!f.open(QIODevice::ReadOnly))return qint64(-1);for(auto line:f.readAll().split('\n'))if(line.startsWith(key.toLatin1()+':'))return QString::fromLatin1(line).section(':',1).simplified().section(' ',0,0).toLongLong();return qint64(-1);};
        const auto before=rss("VmRSS");heartbeat.start();first->computeButton->click();second->computeButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!first->busy()&&!second->busy(),30000);
        const auto total=elapsed.elapsed();heartbeat.stop();
        QVERIFY(first->currentResult()&&second->currentResult());QVERIFY(beats>0);
        QJsonObject metrics{{"samples",3600},{"frequency_count",int(first->result()->trials.size())},{"two_tab_wall_ms",total},
            {"heartbeat_count",beats},{"heartbeat_max_gap_ms",maxGap},{"sampled_peak_threads",maxThreads},
            {"first_plot_preparation_ms",first->property("plotPreparationMs").toDouble()},{"second_plot_preparation_ms",second->property("plotPreparationMs").toDouble()},
            {"first_scan_ms",first->result()->scanMs},{"second_scan_ms",second->result()->scanMs},{"rss_before_kib",before},{"rss_open_kib",rss("VmRSS")},{"peak_rss_kib",rss("VmHWM")}};
        collection.clear();QVERIFY(!ownership.expired());
        emit collection.tabs->tabCloseRequested(collection.tabs->indexOf(first));emit collection.tabs->tabCloseRequested(collection.tabs->indexOf(second));
        collection.cancelAnalyses();QVERIFY(ownership.expired());
        metrics["rss_after_close_kib"]=rss("VmRSS");
        const auto path=qEnvironmentVariable("RT4SVPP_TEST_TIMESERIES_METRICS");
        if(!path.isEmpty())QVERIFY(put(path,QJsonDocument(metrics).toJson()));
        qInfo().noquote()<<QJsonDocument(metrics).toJson(QJsonDocument::Compact);
    }

    void manualExportDestinations()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("epoch.fits"));
        QVERIFY(QDir(root.path()).mkdir("exports"));
        body window;
        auto* welcome = window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(), InputType::Files, {"epoch.fits"}));
        auto* data = window.dynspecWidget->dataTable;
        QVERIFY(!automaticExportDestination());
        const auto initial = QString::fromStdString(data->getAverOverVelFileName(1,1));
        bool dialogSeen = false, prefilled = false;
        onExportDialog( &window, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            dialogSeen = true;
            prefilled = dialog->selectedFiles().value(0) == initial && dialog->nameFilters().join(" ").contains("*.txt");
            dialog->reject();
        });
        window.dynspecWidget->makeLCS();
        QVERIFY(dialogSeen && prefilled);
        QVERIFY(!QFileInfo::exists(initial));
        const auto chosen = root.filePath("exports/renamed.txt");
        onExportDialog( &window, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            dialog->selectFile(chosen);
            QMetaObject::invokeMethod(dialog, "accept");
        });
        window.dynspecWidget->makeLCS();
        QVERIFY(QFileInfo::exists(chosen));
        QVERIFY(!QFileInfo::exists(initial));
        data->averageOverVelocity4Pols(1,1,data->includesIsoTime());
        QCOMPARE(contents(chosen), contents(initial));
        QVERIFY(put(chosen, "old export"));
        QTimer overwrite;
        connect(&overwrite, &QTimer::timeout, &window, [&] {
            if (auto* confirm = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                if (auto* yes = confirm->button(QMessageBox::Yes)) yes->click();
            }
        });
        overwrite.start(5);
        onExportDialog( &window, [&] {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                dialog->selectFile(chosen);
                QMetaObject::invokeMethod(dialog, "accept");
            }
        });
        window.dynspecWidget->makeLCS();
        overwrite.stop();
        QCOMPARE(contents(chosen), contents(initial));
        data->setExportFormat(spectral_container::ExportFormat::Csv, ';');
        const auto csv = QString::fromStdString(data->getAverOverVelFileName(1,1));
        bool csvFilter = false;
        QTimer::singleShot(0, &window, [&] {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                csvFilter = dialog->nameFilters().join(" ").contains("*.csv") && dialog->selectedFiles().value(0) == csv;
                dialog->reject();
            }
        });
        QVERIFY(!chooseExportPath(&window, csv.toStdString()));
        QVERIFY(csvFilter);

        QTimer::singleShot(0, &window, [&] {
            if (auto* dialog = window.findChild<QDialog*>("spectrumExportDestination")) dialog->reject();
        });
        window.ssWidget->saveAllSpectraToGnuplotSlot();
        QVERIFY(!QFileInfo::exists(QString::fromStdString(data->getFileNameForAsciiSave(1))));
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>("spectrumExportDestination");
            if (!dialog) return;
            dialog->findChild<QLineEdit*>("outputDirectory")->setText(root.filePath("exports"));
            dialog->findChild<QLineEdit*>("filenamePrefix")->setText("custom-");
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        window.ssWidget->saveAllSpectraToGnuplotSlot();
        QVERIFY(QFileInfo::exists(root.filePath("exports/custom-epoch_ascii.csv")));
        QVERIFY(!QFileInfo::exists(QString::fromStdString(data->getFileNameForAsciiSave(1))));
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>("exportSettings");
            if (!dialog) return;
            dialog->findChild<QCheckBox*>("automaticExportDestination")->setChecked(true);
            dialog->findChild<QCheckBox*>("includeVelocityInfo")->setChecked(true);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        for (auto* action : window.advancedM->actions())
            if (action->text() == "Export settings…") action->trigger();
        QVERIFY(automaticExportDestination());
        QVERIFY(data->includesVelocityInfo());
        QVERIFY(QSettings("NCU","RT4SV++").value("Export/includeVelocityInfo").toBool());
        QCOMPARE(chooseExportPath(&window, csv.toStdString()).value(), csv.toStdString());
        QTimer automatic;
        connect(&automatic, &QTimer::timeout, &window, [&] {
            if (auto* dialog = dynamic_cast<CustomMessageBox*>(QApplication::activeModalWidget()))
                dialog->accept();
        });
        automatic.start(5);
        QTimer::singleShot(0,&window,acceptFullTime);
        window.dynspecWidget->makeLCS();
        automatic.stop();
        QVERIFY(QFileInfo::exists(QString::fromStdString(data->getAverOverVelFileName(1,1))));
    }

    void individualExportCancellation()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture,root.filePath("first.fits"));
        copyFixture(nextFixture,root.filePath("second.fits"));
        body window;
        window.show();
        emit window.findChild<WelcomeWidget*>()->sessionRequested(definition(root.path(),InputType::Files,{"first.fits","second.fits"}));
        auto* data=window.dynspecWidget->dataTable;
        QTRY_COMPARE(data->size(),std::size_t(2));
        auto check=[&](const std::string& path, const std::function<void()>& action) {
            const QString expected=QString::fromStdString(path);
            QVERIFY(put(expected,"original export"));
            bool prefilled=false;
            onExportDialog(&window,[&] {
                if (auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                    prefilled=dialog->selectedFiles().value(0)==expected;
                    dialog->reject();
                }
            });
            action();
            QVERIFY(prefilled);
            QCOMPARE(contents(expected),QByteArray("original export"));
        };
        auto* dynamic=window.dynspecWidget;
        check(data->getAverOverTimeFileName(1,1),[&] { dynamic->makeSpectrum(); });
        window.openAOTSection();
        window.averOverTimeWidget->startingChannelInt->setValue(1);
        window.averOverTimeWidget->endingChannelInt->setValue(2);
        check(data->getAverOverTimeFileName(1,2),[&] { window.calculate_aver_over_time(); });

        window.openAOVSection();
        window.aovMode->setCurrentIndex(0);
        window.aovLower->setText("-1");
        window.aovUpper->setText("1");
        const auto averaged=data->averageVelocityInterval(-1,1);
        check(data->getVelocityAverageFileName(averaged),[&] { window.calculate_aver_over_velocity(); });

        window.openWDSection();
        window.exDynspWidget->startEpochSpinBox->setValue(1);
        window.exDynspWidget->endEpochSpinBox->setValue(2);
        check(data->getDynSpecFileName(1,2),[&] { window.export_file_for_dynamic_spectrum(); });
        window.closeWDSection();

        window.lcsExtractorWidget->startingChannelInt->setRange(1,2048);
        window.lcsExtractorWidget->endingChannelInt->setRange(1,2048);
        window.lcsExtractorWidget->startingChannelInt->setValue(100);
        window.lcsExtractorWidget->endingChannelInt->setValue(110);
        check(data->getExtractedFileName(100,110),[&] { window.performExtraction(); });

        window.ssWidget->addSpectrumToPlot(0,StokesV);
        window.display_single_spectrum();
        check(data->getFileNameForAsciiSave(1),[&] { window.exportSpectraFromGraphA->trigger(); });
        QVERIFY(!QFileInfo::exists(QString::fromStdString(data->getFileNameForAsciiSave(2))));

        window.open_rms_section_slot();
        auto* rms=window.rms_sec_w;
        QTRY_VERIFY(rms->displayedIntegration());
        check(data->getFileNameForExportedRms(),[&] { rms->exportRmsVsTme->click(); });
        check(data->getFileNameForExportedTsys(),[&] { rms->exportTsysVsTme->click(); });
        check(data->getIntegrationFileName(rms->displayedIntegration()->selection),[&] { rms->exportTintVsTme->click(); });
        window.openIntegrateSection();
        window.integrationExportMode->setCurrentIndex(0);
        check(data->getIntegrationFileName(spectral_container::IntegrationSelection::full()),[&] { window.intWidget->make->click(); });

        auto* curves=window.lightCurveWidget;
        curves->addCurve(data->averageVelocityInterval(-2,2),StokesI);
        const auto curvePath=data->getVelocityAverageFileName(data->averageVelocityInterval(-2,2));
        check(curvePath,[&] { curves->exportCurves(); });
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        curves->exportCurves();
        QVERIFY(contents(QString::fromStdString(curvePath))!="original export");
        QVERIFY(window.statusBar()->currentMessage().contains("Saved 1"));
        curves->addCurve(data->averageVelocityInterval(-2,2),StokesV);
        QTimer::singleShot(0,&window,[&] {
            auto* confirmation=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (confirmation) confirmation->button(QMessageBox::Yes)->click();
        });
        curves->exportCurves();
        QVERIFY(window.statusBar()->currentMessage().contains("Saved 2"));
        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",false);
        bool directory=false;
        QTimer::singleShot(0,&window,[&] {
            if (auto* choice=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                directory=choice->fileMode()==QFileDialog::Directory;
                choice->reject();
            }
        });
        const auto before=contents(QString::fromStdString(curvePath));
        curves->exportCurves();
        QVERIFY(directory);
        QCOMPARE(contents(QString::fromStdString(curvePath)),before);
    }

    void groupedExportDestinations()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture,root.filePath("first.fits"));
        copyFixture(nextFixture,root.filePath("second.fits"));
        QVERIFY(QDir(root.path()).mkdir("selected"));
        body window;
        window.show();
        emit window.findChild<WelcomeWidget*>()->sessionRequested(definition(root.path(),InputType::Files,{"first.fits","second.fits"}));
        auto* data=window.dynspecWidget->dataTable;
        QTRY_COMPARE(data->size(),std::size_t(2));
        auto* range=window.SpectralIndexWidget;
        range->startingChannelInt->setRange(1,2);
        range->endingChannelInt->setRange(1,2);
        range->startingChannelInt->setValue(1);
        range->endingChannelInt->setValue(2);
        const auto relativeError=range->relativeErrorBox->value();
        const QString sentinel=root.filePath("selected/VI.txt");
        QVERIFY(put(sentinel,"sentinel"));
        const auto automaticVI=QString::fromStdString(data->getVIFileName(1,2));
        bool seen=false;
        QTimer::singleShot(0,&window,[&] {
            auto* dialog=window.findChild<QDialog*>("groupedExportDestinations");
            if (!dialog) return;
            seen=dialog->findChild<QLineEdit*>("exportFilename0")->text()==QFileInfo(automaticVI).fileName();
            dialog->reject();
        });
        window.calculate_spectral_index();
        QVERIFY(seen);
        QCOMPARE(contents(sentinel),QByteArray("sentinel"));
        QVERIFY(!QFileInfo::exists(automaticVI));

        auto select=[&](const QString& directory, const QStringList& names) {
            onExportDialog(&window,[&,directory,names] {
                auto* dialog=window.findChild<QDialog*>("groupedExportDestinations");
                if (!dialog) return;
                dialog->findChild<QLineEdit*>("outputDirectory")->setText(directory);
                for (int i=0;i<names.size();++i)
                    dialog->findChild<QLineEdit*>(QStringLiteral("exportFilename%1").arg(i))->setText(names[i]);
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
        };
        bool gotError=false,gotOverwrite=false;
        QTimer response;
        connect(&response,&QTimer::timeout,&window,[&] {
            auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box) return;
            if (box->windowTitle()=="Invalid destinations") {
                gotError=true;
                box->accept();
                auto* dialog=window.findChild<QDialog*>("groupedExportDestinations");
                QTimer::singleShot(0,dialog,&QDialog::reject);
            } else if (box->windowTitle()=="Overwrite exports?") {
                gotOverwrite=true;
                box->button(QMessageBox::Cancel)->click();
            }
        });
        response.start(5);
        for (const auto& names : {QStringList{"VI.txt","VI.txt","chi.txt"},
                                 QStringList{"VI.txt","FI.csv","chi.txt"},
                                 QStringList{"VI.txt","../FI.txt","chi.txt"}}) {
            gotError=false;
            select(root.filePath("selected"),names);
            window.calculate_spectral_index();
            QVERIFY(gotError);
            QCOMPARE(contents(sentinel),QByteArray("sentinel"));
        }
        gotError=false;
        select(root.filePath("unknown"),{"VI.txt","FI.txt","chi.txt"});
        window.calculate_spectral_index();
        QVERIFY(gotError);
        select(root.filePath("selected"),{"VI.txt","FI.txt","chi.txt"});
        window.calculate_spectral_index();
        QVERIFY(gotOverwrite);
        response.stop();
        QCOMPARE(contents(sentinel),QByteArray("sentinel"));
        QVERIFY(!QFileInfo::exists(root.filePath("selected/FI.txt")));

        QTimer allow;
        connect(&allow,&QTimer::timeout,&window, [] {
            if (auto* message=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                if (auto* yes=message->button(QMessageBox::Yes)) yes->click();
        });
        allow.start(5);
        select(root.filePath("selected"),{"VI.txt","FI.txt","chi.txt"});
        window.calculate_spectral_index();
        allow.stop();
        QVERIFY(window.statusBar()->currentMessage().contains("Saved 3"));
        QVERIFY(!QFileInfo::exists(automaticVI));
        data->spectralIndex4Pol(1,2,relativeError);
        QCOMPARE(contents(sentinel),contents(automaticVI));
        QCOMPARE(contents(root.filePath("selected/FI.txt")),contents(QString::fromStdString(data->getFIFileName(1,2))));
        QCOMPARE(contents(root.filePath("selected/chi.txt")),contents(QString::fromStdString(data->getChi2RedFileName(1,2))));

        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",true);
        QVERIFY(put(automaticVI,"older export"));
        window.calculate_spectral_index();
        QCOMPARE(contents(automaticVI),contents(sentinel));
        QVERIFY(window.statusBar()->currentMessage().contains("Saved 3"));

        QSettings("NCU","RT4SV++").setValue("Export/automaticDestination",false);
        window.open_rms_section_slot();
        auto* rms=window.rms_sec_w;
        QTRY_VERIFY(rms->displayedIntegration());
        const auto selection=rms->displayedIntegration()->selection;
        QVERIFY(put(root.filePath("selected/RMS.txt"),"diagnostic sentinel"));
        onExportDialog(&window,[&] {
            if (auto* dialog=window.findChild<QDialog*>("groupedExportDestinations")) dialog->reject();
        });
        rms->exportAllVSTme->click();
        QCOMPARE(contents(root.filePath("selected/RMS.txt")),QByteArray("diagnostic sentinel"));
        QVERIFY(!QFileInfo::exists(QString::fromStdString(data->getFileNameForExportedRms())));
        allow.start(5);
        select(root.filePath("selected"),{"RMS.txt","Tsys.txt","integral.txt"});
        rms->exportAllVSTme->click();
        allow.stop();
        QVERIFY(window.statusBar()->currentMessage().contains("Saved 3"));
        data->exportRmsData();
        data->exportTsysData();
        data->exportIntegration(*rms->displayedIntegration(),data->includesIsoTime());
        QCOMPARE(contents(root.filePath("selected/RMS.txt")),contents(QString::fromStdString(data->getFileNameForExportedRms())));
        QCOMPARE(contents(root.filePath("selected/Tsys.txt")),contents(QString::fromStdString(data->getFileNameForExportedTsys())));
        QCOMPARE(contents(root.filePath("selected/integral.txt")),contents(QString::fromStdString(data->getIntegrationFileName(selection))));

        bool failed=false;
        QTimer failure;
        connect(&failure,&QTimer::timeout,&window,[&] {
            if (auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                failed=box->windowTitle()=="Export failed" && box->text().contains("1 of 3")
                     && box->detailedText().contains("done.txt");
                box->accept();
            }
        });
        failure.start(5);
        const auto done=root.filePath("done.txt"),missing=root.filePath("absent/fail.txt"),untouched=root.filePath("untouched.txt");
        QVERIFY(put(untouched,"untouched"));
        window.statusBar()->clearMessage();
        QVERIFY(!writeGroupedExports(&window,{done.toStdString(),missing.toStdString(),untouched.toStdString()},
            [&](std::size_t, const std::string& path) {
                if (!put(QString::fromStdString(path),"new")) throw std::runtime_error("File write failed");
            }));
        failure.stop();
        QVERIFY(failed);
        QCOMPARE(contents(done),QByteArray("new"));
        QCOMPARE(contents(untouched),QByteArray("untouched"));
        QVERIFY(window.statusBar()->currentMessage().isEmpty());
        window.statusBar()->showMessage("Amplitude unit warning");
        showExportComplete(&window,{done.toStdString()});
        showExportComplete(&window,{sentinel.toStdString()});
        auto* feedback=window.statusBar()->findChild<QTimer*>("exportFeedback");
        QVERIFY(feedback);
        QVERIFY(QMetaObject::invokeMethod(feedback,"timeout"));
        QCOMPARE(window.statusBar()->currentMessage(),QString("Amplitude unit warning"));
    }

    void nativeStrokeWidths()
    {
        using namespace rt4plot;
        auto sampleRow=[](bool descending) {
            Observation record;
            record.mjd=descending?60001.:60000.;
            std::vector<double> axis(4096), channels(4096), samples(4096);
            for (std::size_t i=0;i<axis.size();++i) {
                const double position=double(i)/4095.;
                axis[i]=descending?2.-4.*position:-2.+4.*position;
                channels[i]=double(i+1);
                samples[i]=descending?-.5:std::abs(axis[i])<.15?NAN:.25;
            }
            record.channels=std::move(channels);
            record.velocityKmPerSecond=std::move(axis);
            for (auto& row:record.flux) row=samples;
            record.rms.fill(.1);
            return record;
        };
        spectral_container dataset({sampleRow(false),sampleRow(true)});
        DatasetView view;
        view.publish(dataset);
        ResourceManager resources;
        const bool gpu=qEnvironmentVariable("RT4SVPP_G2_NATIVE_BACKEND")=="auto";
        Chart chart(nullptr,&resources,nullptr,gpu?BackendChoice::Auto:BackendChoice::Software);
        chart.resize(720,440);
        chart.xAxis->setRange(-1,1);
        chart.yAxis->setRange(-1,1);
        chart.setBackground(Qt::black);
        auto* solid=chart.addGraph();
        solid->setNative(view,0,StokesI);
        auto* dashed=chart.addGraph();
        dashed->setNative(view,1,StokesV);
        dashed->setPen(QPen(Qt::cyan,2.5,Qt::DashDotLine));
        dashed->setName("Descending · V");
        const auto captures=qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        chart.show();
        for (double width:{1.,1.5,2.5}) {
            solid->setPen(QPen(Qt::red,width));
            solid->setName("Ascending · I");
            solid->setSelection({1024});
            const auto prior=chart.host()->lastFrame().frame;
            chart.replot();
            QTRY_VERIFY(chart.host()->lastFrame().frame!=prior && chart.host()->lastFrame().complete);
            if (gpu) QVERIFY2(chart.host()->lastFrame().gpu,qPrintable(chart.host()->lastFrame().reason));
            QCOMPARE(chart.scene().traces.size(),std::size_t(2));
            QCOMPARE(chart.scene().traces.front().width,width);
            QCOMPARE(chart.scene().markers.size(),std::size_t(1));
            const auto image=chart.host()->capture();
            const auto viewport=chart.host()->viewport();
            const auto on=viewport.pixel(chart.scene().camera,{-.55,.25})*viewport.dpr;
            const auto gap=viewport.pixel(chart.scene().camera,{0.,.25})*viewport.dpr;
            bool lineDrawn=false;
            for (int dy=-3;dy<=3;++dy) {
                QColor line=image.pixelColor(qRound(on.x()),qRound(on.y())+dy);
                lineDrawn|=line.red()>100 && line.green()<80;
                const QColor missing=image.pixelColor(qRound(gap.x()),qRound(gap.y())+dy);
                QVERIFY(missing.red()<=100 || missing.green()>=80);
            }
            QVERIFY(lineDrawn);
            const auto resumed=resources.counters().sampleBytes;
            const auto frame=chart.host()->lastFrame().frame;
            chart.host()->requestFrame();
            QTRY_VERIFY(chart.host()->lastFrame().frame!=frame && chart.host()->lastFrame().complete);
            QCOMPARE(resources.counters().sampleBytes,resumed);
            if (!captures.isEmpty()) {
                QDir().mkpath(captures);
                QVERIFY(image.save(QDir(captures).filePath(QString("native-stroke-%1.png").arg(width))));
                QVERIFY(chart.renderImage(chart.size(),2.).save(QDir(captures).filePath(QString("native-stroke-%1-export.png").arg(width))));
            }
        }
        chart.host()->forceSoftware("test GPU fallback");
        QTRY_VERIFY(chart.host()->lastFrame().complete);
        QVERIFY(!chart.host()->lastFrame().gpu);
        QCOMPARE(chart.xAxis->range(),Range(-1,1));
        QCOMPARE(chart.yAxis->range(),Range(-1,1));
        QCOMPARE(solid->selection().index,1024);
        QCOMPARE(view.sample(0,1024,StokesI,false),.25);
        QVERIFY(std::isnan(view.sample(0,2048,StokesI,false)));
    }

    void initialSpectrumGeometry_data()
    {
        QTest::addColumn<QSize>("windowSize");
        QTest::addColumn<bool>("logarithmic");
        QTest::newRow("compact-linear") << QSize(1024, 600) << false;
        QTest::newRow("wide-logarithmic") << QSize(1440, 900) << true;
    }

    void initialSpectrumGeometry()
    {
        QFETCH(QSize, windowSize);
        QFETCH(bool, logarithmic);
        QSettings("NCU", "RT4SV++").setValue("DynamicSpectrum/logScale", logarithmic);
        body window;
        window.resize(windowSize);
        QCoreApplication::processEvents();

        const auto session = definition(QDir(fixtures_).absolutePath(), InputType::Files,
                                        {earlyFixture.toStdString(), nextFixture.toStdString()});
        auto* welcome = window.findChild<WelcomeWidget*>();
        auto* view = window.dynspecWidget;
        auto* map = view->heatMapPlot;
        emit welcome->sessionRequested(session);

        const auto checkViewport = [](rt4plot::Chart* plot) {
            QVERIFY(plot->isVisible());
            QCOMPARE(plot->viewport(), plot->rect());
            QCOMPARE(plot->bufferDevicePixelRatio(), plot->devicePixelRatioF());
            if (!plot->axisRect()->rect().isEmpty())
                QVERIFY2(plot->rect().contains(plot->axisRect()->rect()),
                         qPrintable(plot->xAxis->label()));
        };

        // Grab before draining queued replots to exercise the first paint.
        const auto firstMap = map->grab().toImage();
        QVERIFY(!firstMap.isNull());
        checkViewport(map);
        QVERIFY(MapProbe{*view}.dataRange().upper > MapProbe{*view}.dataRange().lower);
        QCOMPARE(view->colorMapping().logarithmic(),logarithmic);
        QCoreApplication::processEvents();
        QCOMPARE(firstMap, map->grab().toImage());
        QVERIFY(view->nativeColorScale()->isVisible());
        for (auto* plot : {view->spectrumPlot, view->lcsPlot})
            checkViewport(plot);

        const auto keyRange = map->xAxis->range();
        const auto velocityRange = map->yAxis->range();
        const auto colorRange = MapProbe{*view}.dataRange();
        window.display_single_spectrum();
        auto* single = window.ssWidget->findChild<rt4plot::Chart*>();
        QVERIFY(single);
        single->grab();
        checkViewport(single);
        window.open_rms_section_slot();
        for (auto* plot : {window.rms_sec_w->RmsVsTime, window.rms_sec_w->tsysVsTime,
                           window.rms_sec_w->intVsTime}) {
            plot->grab();
            checkViewport(plot);
        }
        window.resize(windowSize + QSize(37, 43));
        QCoreApplication::processEvents();
        window.display_dynamic_spectrum();
        const auto returnedMap = map->grab().toImage();
        QVERIFY(!returnedMap.isNull());
        checkViewport(map);
        QVERIFY(map->xAxis->range() == keyRange);
        QVERIFY(map->yAxis->range() == velocityRange);
        QVERIFY(MapProbe{*view}.dataRange() == colorRange);

        // Model a screen change between buffer preparation and the next paint.
        // The current frame must contain the map even when its buffers were invalidated.
        QCoreApplication::processEvents();
        const auto currentFrame = map->grab().toImage();
        const bool wasGpu=map->host()->lastFrame().gpu;
        map->host()->recreate(rt4plot::BackendChoice::Software);QCoreApplication::processEvents();
        const auto recovered=map->grab().toImage();
        QCOMPARE(recovered.size(),currentFrame.size());
        if(!wasGpu)QCOMPARE(recovered,currentFrame);
        else {
            // Accepted native GPU encoding permits an adjacent discrete
            // palette bin. After context/backend recovery assert exact
            // software cell coverage and scientific state, not bitwise
            // equality of two distinct paint engines.
            auto* host=map->host();const auto actual=host->capture();const auto vp=host->viewport();
            const auto expected=rt4plot::softwareMap(map->scene(),vp,colorRange);
            int checked=0;
            for(int y=expected.height()/3;y<expected.height()-5;y+=17)
                for(int x=expected.width()/3;x<expected.width()-5;x+=23){
                    const auto pixel=expected.pixel(x,y);
                    if(!qAlpha(pixel))continue;
                    QCOMPARE(actual.pixel(vp.physicalPlot.x()+x,vp.physicalPlot.y()+y),pixel);++checked;
                }
            QVERIFY(checked>0);
        }
        QCOMPARE(map->xAxis->range(),keyRange);QCOMPARE(map->yAxis->range(),velocityRange);
        QCOMPARE(view->colorMapping().range(),colorRange);
        checkViewport(map);
    }

    void singleSpectrumWorkspace()
    {
        auto record=[](std::vector<double> velocity, double mjd, const char* file, const char* unit, double offset) {
            Observation obs;
            obs.mjd=mjd;
            obs.isoTime=mjd==60000.25?"2023-02-25T06:00:00":"2023-02-26T06:00:00";
            obs.filename=file;
            obs.source="test source";
            obs.absolutePath=std::string("/fixture/")+std::to_string(int(offset))+"/"+file;
            obs.intensityUnit=unit;
            const auto count=velocity.size();
            obs.velocityKmPerSecond=std::move(velocity);
            std::vector<double> channels(count);
            for (std::size_t j=0;j<count;++j) channels[j]=j+1;
            obs.channels=std::move(channels);
            for (std::size_t p=0;p<polarizationCount;++p) {
                std::vector<double> samples(count);
                for (std::size_t j=0;j<count;++j) samples[j]=offset+p*10+j*.123456789012345;
                if (offset==1. && p==StokesI) samples[1]=NAN;
                obs.flux[p]=std::move(samples);
            }
            obs.rms.fill(.1);
            return obs;
        };
        spectral_container data({record({0,2,4,6,8},60000.25,"duplicate.fits","K",1),
                                 record({9,7,5,3,1},60000.25,"duplicate.fits","Jy",2),
                                 record({20,21,24,28,30},60001.25,"disjoint.fits","",3),
                                 record({-2,-.5,1.5,4,9,13},60001.25,"ragged.fits","K",4)});
        rt4plot::DatasetView native;
        native.publish(data);
        single_spec_widget view(&data,native);
        view.resize(1050,600);
        view.show();
        auto* traces=view.findChild<QTableView*>("singleSpectrumTraces");
        auto* remove=view.findChild<QPushButton*>("singleSpectrumRemoveSelected");
        auto* clear=view.findChild<QPushButton*>("singleSpectrumClear");
        auto* compare=view.findChild<QTableView*>("singleSpectrumComparison");
        auto* reference=view.findChild<QLineEdit*>("singleSpectrumReference");
        auto* tabs=view.findChild<QTabWidget*>("singleSpectrumTabs");
        auto* plot=view.SingleSpectrumWidget;
        QVERIFY(traces&&remove&&clear&&compare&&reference&&tabs);
        auto* tm=traces->model();
        auto* cm=compare->model();
        QCOMPARE(view.findChildren<QTableView*>().size(),2);
        QCOMPARE(tabs->count(),2);
        QCOMPARE(tm->rowCount(),0);
        for (int p=0;p<4;++p) {
            view.addSpectrumToPlot(0,Polarization(p));
            view.addSpectrumToPlot(1,Polarization(p));
            QCOMPARE(plot->graphCount(),2*(p+1));
            QCOMPARE(tm->rowCount(),2*(p+1));
        }
        QCOMPARE(plot->graph(0)->native()->trace.epoch,std::size_t(0));
        QCOMPARE(plot->graph(1)->native()->trace.epoch,std::size_t(1));
        QCOMPARE(plot->graph(4)->native()->trace.pol,Lhc);
        QCOMPARE(plot->graph(6)->native()->trace.pol,Rhc);
        QVERIFY(tm->index(0,0).data(Qt::ToolTipRole).toString().contains("/fixture/1/duplicate.fits"));
        QVERIFY(tm->index(1,0).data(Qt::ToolTipRole).toString().contains("/fixture/2/duplicate.fits"));
        QVERIFY(plot->yAxis->label().contains("mixed units"));
        view.addSpectrumToPlot(1,Rhc);
        QCOMPARE(tm->rowCount(),8);
        const auto key=tm->index(0,0).data(Qt::UserRole+2).toULongLong();
        QVERIFY(key>0);
        tm->setData(tm->index(0,0),Qt::Unchecked,Qt::CheckStateRole);
        QCOMPARE(cm->rowCount(),7);
        view.addSpectrumToPlot(0,StokesI);
        QCOMPARE(plot->graphCount(),8);
        QCOMPARE(cm->rowCount(),8);
        QCOMPARE(tm->index(0,0).data(Qt::CheckStateRole).toInt(),int(Qt::Checked));
        QCOMPARE(plot->graph(0)->pen().widthF(),2.5);
        QCOMPARE(plot->graph(1)->pen().widthF(),1.5);
        view.addSpectrumToPlot(2,StokesI);
        view.addSpectrumToPlot(3,StokesV);
        QCOMPARE(cm->rowCount(),10);
        QCOMPARE(data.observation(0).mjd,data.observation(1).mjd);

        // Independent exhaustive nearest-center oracle. Coverage is determined
        // from the two outer half widths, and midpoint ties prefer higher v.
        auto oracle=[](const Observation& obs,double v) {
            const auto& axis=obs.velocityKmPerSecond;
            const bool asc=axis.front()<axis.back();
            const auto n=axis.size();
            const auto lo=asc?0:n-1, hi=asc?n-1:0;
            const auto next=asc?1:n-2, previous=asc?n-2:1;
            if (v<axis[lo]-(axis[next]-axis[lo])/2 || v>axis[hi]+(axis[hi]-axis[previous])/2) return -1;
            std::size_t best=0;
            for (std::size_t i=1;i<n;++i) {
                const auto a=std::abs(v-axis[i]), b=std::abs(v-axis[best]);
                if (a<b || (a==b && axis[i]>axis[best])) best=i;
            }
            return int(best);
        };
        for (double v : {-1., -.75, 0., 1., 1.25, 2., 4., 7., 9., 10., 19.5, 22.5, 31., 50.}) {
            reference->setText(QString::number(v));
            QVERIFY(QMetaObject::invokeMethod(reference,"editingFinished"));
            for (int row=0;row<cm->rowCount();++row) {
                const auto index=cm->index(row,0);
                const auto& obs=data.observation(index.data(Qt::UserRole).toInt());
                const auto p=index.data(Qt::UserRole+1).toUInt();
                const int channel=oracle(obs,v);
                const auto amplitude=cm->index(row,3).data().toString();
                if (channel<0) {
                    QVERIFY(amplitude.contains("Uncovered"));
                    QCOMPARE(cm->index(row,1).data().toString(),QStringLiteral("—"));
                } else {
                    QCOMPARE(cm->index(row,2).data().toInt(),channel+1);
                    QCOMPARE(cm->index(row,1).data().toDouble(),obs.velocityKmPerSecond[channel]);
                    const auto value=obs.flux[p][channel];
                    if (std::isfinite(value))
                        QVERIFY(index.data(Qt::ToolTipRole).toString().contains(QString::number(value,'g',17)));
                    else
                        QVERIFY(amplitude.contains("Missing"));
                }
                QCOMPARE(cm->index(row,4).data().toString(),QString::fromStdString(obs.displayUnit(p)));
            }
        }
        view.setDefaultRangeSlot();
        QCoreApplication::processEvents();
        const auto target=QPoint(qRound(plot->xAxis->coordToPixel(1.)),plot->axisRect()->rect().center().y());
        QTest::mouseClick(plot->host()->canvas(),Qt::LeftButton,Qt::NoModifier,target);
        QTRY_VERIFY(std::abs(reference->text().toDouble()-1.)<.2);
        const auto camera=plot->xAxis->range();
        tabs->setCurrentWidget(traces->parentWidget());
        const auto color=plot->graph(2)->pen().color();
        traces->selectionModel()->select(QItemSelection(tm->index(0,0),tm->index(1,2)),QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        remove->click();
        QCOMPARE(plot->graphCount(),8);
        QCOMPARE(plot->graph(0)->pen().color(),color);
        QCOMPARE(plot->xAxis->range(),camera);
        view.pop();
        QCOMPARE(plot->graphCount(),7);
        clear->click();
        QCOMPARE(plot->graphCount(),0);
        QCOMPARE(cm->rowCount(),0);
        QCOMPARE(tm->rowCount(),0);
        view.reset();
        QCOMPARE(reference->text(),QString{});
        QCOMPARE(tm->rowCount(),0);
    }

    void singleSpectrumCollectedOnlyAtScale()
    {
        auto data=gpu_test::synthetic(65000,64,false,726141,2,true);
        rt4plot::DatasetView native;
        native.publish(data);
        single_spec_widget view(&data,native);
        view.resize(1050,600);
        auto* traces=view.findChild<QTableView*>("singleSpectrumTraces");
        auto* compare=view.findChild<QTableView*>("singleSpectrumComparison");
        QVERIFY(traces && compare);
        QCOMPARE(view.findChildren<QTableView*>().size(),2);
        QCOMPARE(traces->model()->rowCount(),0);
        view.show();
        QCOMPARE(traces->model()->rowCount(),0);
        view.hide();

        view.addSpectrumToPlot(64999,Lhc);
        view.addSpectrumToPlot(64999,Rhc);
        QCOMPARE(traces->model()->rowCount(),2);
        QSignalSpy insertions(traces->model(),&QAbstractItemModel::rowsInserted);
        QSignalSpy resets(traces->model(),&QAbstractItemModel::modelReset);
        for(int i=0;i<2;++i){
            view.show();
            QCoreApplication::processEvents();
            QCOMPARE(data.size(),std::size_t(65000));
            QCOMPARE(traces->model()->rowCount(),2);
            QCOMPARE(compare->model()->rowCount(),2);
            QCOMPARE(view.SingleSpectrumWidget->graphCount(),2);
            QCOMPARE(traces->model()->index(0,0).data(Qt::UserRole).toInt(),64999);
            QCOMPARE(traces->model()->index(1,0).data(Qt::UserRole+1).toUInt(),uint(Rhc));
            view.hide();
        }
        QCOMPARE(insertions.count(),0);
        QCOMPARE(resets.count(),0);
    }

    void singleSpectrumExportParity()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir directory(root.path());
        QVERIFY(directory.mkdir("a")&&directory.mkdir("b")&&directory.mkdir("exports"));
        auto make=[&](QString subdir, int count) {
            Observation obs;
            obs.absolutePath=root.filePath(subdir+"/same.fits").toStdString();
            obs.filename="same.fits";
            obs.mjd=60000.5;
            obs.isoTime="2023-02-25T12:00:00";
            obs.intensityUnit=subdir=="a"?"K":"Jy";
            std::vector<double> velocity(count),channels(count),samples(count);
            for(int i=0;i<count;++i) {
                channels[i]=i+1;
                velocity[i]=subdir=="a"?i*.2:-i*.3+1;
                samples[i]=.01*(2+i);
            }
            obs.velocityKmPerSecond=std::move(velocity);
            obs.channels=std::move(channels);
            for (auto& row:obs.flux) row=samples;
            obs.rms.fill(.05);
            return obs;
        };
        spectral_container data({make("a",80),make("b",106)});
        data.setExportFormat(spectral_container::ExportFormat::Csv,';');
        rt4plot::DatasetView native;
        native.publish(data);
        single_spec_widget view(&data,native);
        view.resize(1000,620);
        view.show();
        const auto expectedA=root.filePath("reference-a.csv");
        const auto expectedB=root.filePath("reference-b.csv");
        data.saveSpectrum(1,expectedA.toStdString());
        data.saveSpectrum(2,expectedB.toStdString());
        QVERIFY(contents(expectedA).contains("LHC")&&contents(expectedA).contains("RHC"));
        view.addSpectrumToPlot(0,StokesI);
        view.addSpectrumToPlot(0,Rhc);
        auto* list=view.findChild<QTableView*>("singleSpectrumTraces");
        auto* model=list->model();
        model->setData(model->index(0,0),Qt::Unchecked,Qt::CheckStateRole);
        model->setData(model->index(1,0),Qt::Unchecked,Qt::CheckStateRole);
        const auto one=root.filePath("exports/one.csv");
        QTimer::singleShot(0,&view,[&]{
            if (auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                dialog->selectFile(one);
                QMetaObject::invokeMethod(dialog,"accept");
            }
        });
        view.savePlotsOnSingleSpectrumSlot();
        QCOMPARE(contents(one),contents(expectedA));

        view.addSpectrumToPlot(1,Lhc);
        list->selectAll();
        QCOMPARE(list->selectionModel()->selectedRows().size(),3);
        bool seen=false;
        QTimer::singleShot(0,&view,[&]{
            if (auto* dialog=view.findChild<QDialog*>("spectrumExportDestination")) {seen=true;dialog->reject();}
        });
        view.savePlotsOnSingleSpectrumSlot();
        QVERIFY(seen);
        const auto first=root.filePath("exports/same_ascii.csv");
        const auto second=root.filePath("exports/same_ascii_2.csv");
        QVERIFY(!QFileInfo::exists(first));
        QVERIFY(put(first,"existing"));
        auto chooseBatch=[&]{
            QTimer::singleShot(0,&view,[&]{
                auto* dialog=view.findChild<QDialog*>("spectrumExportDestination");
                if (!dialog) return;
                dialog->findChild<QLineEdit*>("outputDirectory")->setText(root.filePath("exports"));
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
        };
        auto answer=QMessageBox::No;
        QTimer overwrite;
        connect(&overwrite,&QTimer::timeout,&view,[&]{
            if(auto* box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                if(auto* button=box->button(answer))button->click();
        });
        overwrite.start(5);
        chooseBatch();
        view.savePlotsOnSingleSpectrumSlot();
        QCOMPARE(contents(first),QByteArray("existing"));
        QVERIFY(!QFileInfo::exists(second));
        answer=QMessageBox::Yes;
        chooseBatch();
        view.savePlotsOnSingleSpectrumSlot();
        overwrite.stop();
        QCOMPARE(contents(first),contents(expectedA));
        QCOMPARE(contents(second),contents(expectedB));

        QSettings settings("NCU","RT4SV++");
        settings.setValue("Export/automaticDestination",true);
        const auto restore=qScopeGuard([&]{settings.setValue("Export/automaticDestination",false);});
        QTimer::singleShot(0,&view,[&]{
            if(auto* message=qobject_cast<QDialog*>(QApplication::activeModalWidget()))message->accept();
        });
        view.savePlotsOnSingleSpectrumSlot();
        QCOMPARE(contents(QString::fromStdString(data.getFileNameForAsciiSave(1))),contents(expectedA));
        QCOMPARE(contents(QString::fromStdString(data.getFileNameForAsciiSave(2))),contents(expectedB));
    }

    void observationMetadataPanel()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("historical.fits"));
        copyFixture(nextFixture, root.filePath("metadata.fits"));
        copyFixture(lateFixture, root.filePath("invalid.fits"));
        auto edit = [&](const char* name, bool invalid) {
            fitsfile* file = nullptr;
            int status = 0;
            const auto path = QFile::encodeName(root.filePath(name));
            fits_open_diskfile(&file, path.constData(), READWRITE, &status);
            fits_movabs_hdu(file, 2, nullptr, &status);
            if (invalid) {
                fits_update_key_null(file, "DATE-OBS", nullptr, &status);
            } else {
                double azimuth = 0., coefficient = 1.234567890123456;
                LONGLONG hardware = 9007199254740993LL;
                fits_update_key(file, TDOUBLE, "AZ", &azimuth, nullptr, &status);
                fits_update_key(file, TDOUBLE, "CALCOEF1", &coefficient, nullptr, &status);
                fits_update_key(file, TLONGLONG, "BBCID1", &hardware, nullptr, &status);
                fits_update_key_null(file, "CALCOEF2", nullptr, &status);
                fits_update_key_null(file, "TSYS2", nullptr, &status);
                fits_update_key_null(file, "DOPP_VOB", nullptr, &status);
            }
            int closeStatus = 0;
            if (file) fits_close_file(file, &closeStatus);
            QCOMPARE(status, 0);
            QCOMPARE(closeStatus, 0);
        };
        edit("metadata.fits", false);
        edit("invalid.fits", true);

        body window;
        window.resize(1024, 600);
        window.show();
        auto* welcome = window.findChild<WelcomeWidget*>();
        auto* map = window.dynspecWidget;
        auto* panel = map->cv;
        auto* table = panel->findChild<QTableWidget*>("observationTable");
        QVERIFY(table);
        auto load = [&](std::vector<std::string> files) {
            emit welcome->sessionRequested(definition(root.path(), InputType::Files, std::move(files)));
        };
        load({"historical.fits", "metadata.fits"});
        QCOMPARE(map->dataTable->size(), std::size_t(2));
        QCOMPARE(table->rowCount(), 0); // Closed properties defer formatting.
        map->setMapPressed(1, 1000);
        panel->show();
        panel->activateWindow();
        table->setFocus();
        QTRY_VERIFY(panel->isVisible());
        const auto row = [&](const QString& name) {
            for (int i = 0; i < table->rowCount(); ++i)
                if (table->item(i, 0)->text() == name) return i;
            return -1;
        };
        const auto value = [&](const QString& name) -> QString {
            const int index = row(name);
            return index < 0 || !table->item(index, 1) ? QString() : table->item(index, 1)->text();
        };
        QCOMPARE(value("Filename"), QString("metadata.fits"));
        QCOMPARE(value("Absolute path"), root.filePath("metadata.fits"));
        QCOMPARE(value("Azimuth"), QString::fromUtf8("0 °"));
        QCOMPARE(value("Observer Doppler term"), QString("Unavailable (undefined)"));
        QCOMPARE(value("RHC Tsys"), QString("Unavailable (undefined)"));
        QCOMPARE(value("System temperature"), QString("Unavailable (missing)"));
        QCOMPARE(value("LHC BBC hardware ID"), QString("9007199254740993"));
        QVERIFY(row("Polarization and calibration") >= 0);
        QCOMPARE(table->editTriggers(), QAbstractItemView::NoEditTriggers);
        const int coefficientRow = row("LHC calibration factor");
        QVERIFY(coefficientRow >= 0);
        auto* coefficient = table->item(coefficientRow, 1);
        QVERIFY(coefficient->toolTip().contains("CALCOEF1"));
        QVERIFY(coefficient->toolTip().contains("HDU 1"));
        const auto exact = coefficient->data(Qt::UserRole).toString();
        QVERIFY(exact.size() > coefficient->text().size());
        table->setCurrentCell(coefficientRow, 1);
        QTest::keySequence(table, QKeySequence(QKeySequence::Copy));
        QTRY_COMPARE(QApplication::clipboard()->text(), exact);
        table->setRangeSelected(QTableWidgetSelectionRange(coefficientRow, 0, coefficientRow, 1), true);
        QTimer::singleShot(0, table, [] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                menu->setActiveAction(menu->actions().front());
                QTest::keyClick(menu, Qt::Key_Return);
            }
        });
        emit table->customContextMenuRequested(table->visualItemRect(coefficient).center());
        QCOMPARE(QApplication::clipboard()->text(), "LHC calibration factor\t" + exact);

        const auto screenshots = qEnvironmentVariable("RT4SVPP_E3_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            const QSize desktop[] = {{1024,600},{1440,900},{2560,840}};
            const QSize popup[] = {{550,444},{650,492},{760,620}};
            const QString names[] = {"compact", "standard", "ultrawide"};
            for (bool dark : {true, false}) {
                window.set_dark_mode(dark);
                for (int layout = 0; layout < 3; ++layout) {
                    window.resize(desktop[layout]);
                    panel->resize(popup[layout]);
                    table->clearSelection();
                    table->scrollToTop();
                    QCoreApplication::processEvents();
                    const auto name = names[layout] + (dark ? "-dark" : "-light");
                    const auto frame = panel->grab();
                    QCOMPARE(frame.devicePixelRatio(), panel->devicePixelRatioF());
                    QVERIFY(frame.save(QDir(screenshots).filePath(name + "-overview.png")));
                    table->scrollToItem(table->item(row("Polarization and calibration"), 0),
                                        QAbstractItemView::PositionAtTop);
                    QCoreApplication::processEvents();
                    QVERIFY(panel->grab().save(QDir(screenshots).filePath(name + "-polarization.png")));
                }
            }
        }

        map->setMapPressed(0, 1000);
        QCOMPARE(value("Filename"), QString("historical.fits"));
        QCOMPARE(value("LHC BBC hardware ID"), QString());
        map->setMapPressed(1, 1000);
        QCOMPARE(value("Filename"), QString("metadata.fits"));
        const auto generation = map->nativeView().generation();
        {
            AcknowledgeMessages errors;
            load({"invalid.fits"});
            QVERIFY(errors.lastError.contains("DATE-OBS"));
        }
        QCOMPARE(map->nativeView().generation(), generation);
        QCOMPARE(value("Filename"), QString("metadata.fits"));
        window.open_rms_section_slot();
        auto* rms = window.rms_sec_w;
        rms->fillWithData();
        auto* temperatures = rms->tsysVsTime->graph(0)->data();
        QCOMPARE(temperatures->size(), 2);
        QCOMPARE(temperatures->at(1).key, map->dataTable->observation(1).mjd);
        QVERIFY(std::isfinite(temperatures->at(0).value));
        QVERIFY(std::isnan(temperatures->at(1).value));
    }

    void singleSpectrumContextAndScreenshots()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture,root.filePath("early.fits"));
        copyFixture(nextFixture,root.filePath("next.fits"));
        copyFixture(lateFixture,root.filePath("late.fits"));
        body window;
        window.resize(1440,900);
        window.show();
        emit window.findChild<WelcomeWidget*>()->sessionRequested(
            definition(root.path(),InputType::Files,{"early.fits","next.fits","late.fits"}));
        auto* map=window.dynspecWidget;
        auto* host=map->heatMapPlot->host();
        QTRY_VERIFY(map->isVisible() && host->lastFrame().usable);
        auto* single=window.ssWidget;
        auto* plot=single->SingleSpectrumWidget;
        map->setMapPressed(0,1000);
        map->choosePolLHC();
        auto openContext=[&]{
            QCoreApplication::processEvents();
            QTimer::singleShot(0,&window,[]{
                if (auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                    menu->setActiveAction(menu->actions().front());
                    QTest::keyClick(menu,Qt::Key_Return);
                }
            });
            auto* chart=map->heatMapPlot;
            const auto click=chart->axisRect()->rect().center();
            QContextMenuEvent event(QContextMenuEvent::Mouse,click,chart->mapToGlobal(click));
            QCoreApplication::sendEvent(chart,&event);
        };
        openContext();
        QCOMPARE(plot->graphCount(),1);
        QCOMPARE(plot->graph(0)->native()->trace.epoch,std::size_t(0));
        QCOMPARE(plot->graph(0)->native()->trace.pol,Lhc);
        QVERIFY(map->isVisible());
        window.display_single_spectrum();
        plot->xAxis->setRange(-20.,15.);
        const auto camera=plot->xAxis->range();
        window.display_dynamic_spectrum();
        map->choosePolRHC();
        map->setMapPressed(2,1000);
        openContext();
        QCOMPARE(plot->graphCount(),2);
        QCOMPARE(plot->graph(0)->native()->trace.pol,Lhc);
        QCOMPARE(plot->graph(1)->native()->trace.epoch,std::size_t(2));
        QCOMPARE(plot->graph(1)->native()->trace.pol,Rhc);
        window.display_single_spectrum();
        QCOMPARE(plot->xAxis->range(),camera);
        auto* reference=single->findChild<QLineEdit*>("singleSpectrumReference");
        reference->setText("-5");
        QVERIFY(QMetaObject::invokeMethod(reference,"editingFinished"));
        QTRY_VERIFY(plot->host()->lastFrame().usable && plot->host()->lastFrame().complete);
        if (qEnvironmentVariable("RT4SVPP_G2_NATIVE_BACKEND")=="auto")
            QVERIFY2(plot->host()->lastFrame().gpu,qPrintable(plot->host()->lastFrame().reason));

        const auto images=qEnvironmentVariable("RT4SVPP_E2_SCREENSHOTS");
        if (images.isEmpty()) return;
        QVERIFY(QDir().mkpath(images));
        single->addSpectrumToPlot(0,StokesI);
        single->addSpectrumToPlot(1,StokesV);
        auto* tabs=single->findChild<QTabWidget*>("singleSpectrumTabs");
        auto* list=single->findChild<QTableView*>("singleSpectrumTraces");
        for (const auto& size : {QSize(1024,600),QSize(1440,900),QSize(2560,840)}) {
            window.resize(size);
            for (const bool dark : {true,false}) {
                window.set_dark_mode(dark);
                for (int page=0;page<tabs->count();++page) {
                    tabs->setCurrentIndex(page);
                    if (page==0) list->selectRow(2);
                    QTest::qWait(35);
                    QVERIFY(plot->host()->lastFrame().usable);
                    const auto name=QString("%1x%2-%3-%4.png").arg(size.width()).arg(size.height())
                        .arg(dark?"dark":"light").arg(QStringList{"traces","compare"}.at(page));
                    QVERIFY(window.grab().save(QDir(images).filePath(name)));
                }
            }
        }
    }

    void singleSpectrumActivation_data()
    {
        QTest::addColumn<QSize>("windowSize");
        QTest::newRow("compact") << QSize(1024, 600);
        QTest::newRow("wide") << QSize(1440, 900);
    }

    void singleSpectrumActivation()
    {
        QFETCH(QSize, windowSize);
        body window;
        window.resize(windowSize);
        QCoreApplication::processEvents();

        const auto session = definition(QDir(fixtures_).absolutePath(), InputType::Files,
                                        {earlyFixture.toStdString(), nextFixture.toStdString()});
        emit window.findChild<WelcomeWidget*>()->sessionRequested(session);

        auto* view = window.ssWidget;
        auto* plot = view->SingleSpectrumWidget;
        QSignalSpy replots(plot, &rt4plot::Chart::afterReplot);
        emit window.dynspecWidget->addSpectrumRequested(0, Lhc);
        emit window.dynspecWidget->addSpectrumRequested(1, Rhc);
        QCoreApplication::processEvents();
        QVERIFY(!view->isVisible());
        QCOMPARE(replots.count(), 0);

        window.display_single_spectrum();
        QVERIFY(view->isVisible());
        QTRY_VERIFY(replots.count()>=1);
        QCOMPARE(plot->viewport(), plot->rect());
        QVERIFY(plot->rect().contains(plot->axisRect()->rect()));
        QCOMPARE(plot->bufferDevicePixelRatio(), plot->devicePixelRatioF());
        QCOMPARE(plot->graphCount(), 2);
        QCOMPARE(plot->graph(0)->dataCount(), 2048);
        QVERIFY(plot->graph(0)->name().endsWith("LHC"));
        QVERIFY(plot->graph(1)->name().endsWith("RHC"));
        auto* traceList = view->findChild<QTableView*>("singleSpectrumTraces");
        QVERIFY(traceList);
        QCOMPARE(traceList->model()->rowCount(),2);
        const auto firstFrame = plot->grab().toImage();
        QCoreApplication::processEvents();
        QVERIFY(replots.count()>=1);
        QCOMPARE(plot->grab().toImage(), firstFrame);

        const rt4plot::Range selectedVelocity(-10, 10);
        const rt4plot::Range selectedFlux(-1, 100);
        plot->xAxis->setRange(selectedVelocity);
        plot->yAxis->setRange(selectedFlux);
        emit window.dynspecWidget->addSpectrumRequested(0,StokesI);
        emit window.dynspecWidget->addSpectrumRequested(0,StokesI);
        QVERIFY(replots.count()>=1);
        QCoreApplication::processEvents();
        QVERIFY(replots.count()>=2);
        QCOMPARE(plot->graphCount(), 3);
        QCOMPARE(plot->graph(2)->pen().widthF(), 2.5);
        QCOMPARE(plot->xAxis->range(), selectedVelocity);
        QCOMPARE(plot->yAxis->range(), selectedFlux);

        const auto resident=plot->host()->resourceCounters().sampleBytes;
        window.display_dynamic_spectrum();
        window.display_single_spectrum();
        QCoreApplication::processEvents();
        QCOMPARE(plot->host()->resourceCounters().sampleBytes,resident);
        QVERIFY(replots.count()>=2);
        QCOMPARE(plot->xAxis->range(), selectedVelocity);
        QCOMPARE(plot->yAxis->range(), selectedFlux);
        QCOMPARE(traceList->selectionModel()->selectedRows().front().row(),2);

        window.display_dynamic_spectrum();
        window.resize(windowSize + QSize(37, 43));
        QCoreApplication::processEvents();
        QVERIFY(replots.count()>=2);
        window.display_single_spectrum();
        QTRY_VERIFY(replots.count()>=3);
        QCOMPARE(plot->viewport(), plot->rect());
        QVERIFY(plot->rect().contains(plot->axisRect()->rect()));
        QCOMPARE(plot->xAxis->range(), selectedVelocity);
        QCOMPARE(plot->yAxis->range(), selectedFlux);
        QCoreApplication::processEvents();
        QTRY_VERIFY(replots.count()>=3);
    }

    void themesAndScreenshots()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir directory(root.path());
        QVERIFY(directory.mkdir("Cepheus A"));
        copyFixture(earlyFixture, root.filePath("Cepheus A/obs-01.fits"));
        copyFixture(nextFixture, root.filePath("Cepheus A/obs-02.fits"));
        copyFixture(lateFixture, root.filePath("Cepheus A/obs-03.fits"));
        QVERIFY(put(root.filePath("Cepheus A/observations.list"), "obs-01.fits\nobs-03.fits\n"));
        spectral_container data;
        auto fixed = definition(root.path(), InputType::Files, {"Cepheus A/obs-02.fits"});
        fixed.load(data);
        fixed.name = "Cepheus A — selected epoch";
        session_history::record(fixed);
        auto list = definition(root.path(), InputType::List, {"Cepheus A/observations.list"});
        list.load(data);
        list.name = "Cepheus A — observing list";
        session_history::record(list);
        auto dynamic = definition(root.path(), InputType::Pattern, {"Cepheus A/obs-*.fits"});
        dynamic.load(data);
        dynamic.name = "Cepheus A — full survey";
        session_history::record(dynamic);

        for (const bool dark : {true, false}) {
            QSettings("NCU", "RT4SV++").setValue("Appearance/darkMode", dark);
            body window;
            auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
            QVERIFY(welcome->isVisible());
            QCOMPARE(welcome->findChild<QTreeWidget*>()->topLevelItemCount(), 3);
            QCOMPARE(window.darthModeA->isChecked(), dark);
            const QColor neutral(dark ? "#F5EFF3" : "#34252D");
            const QColor accent(dark ? "#C2185B" : "#8E3D61");
            const auto verifyIcon = [](const QIcon& icon, const QColor& color,
                                       QIcon::Mode mode = QIcon::Normal,
                                       QIcon::State state = QIcon::Off) {
                for (const qreal scale : {1.0, 2.0}) {
                    const auto image = icon.pixmap(QSize(24, 24), scale, mode, state).toImage();
                    QCOMPARE(image.size(), QSize(24, 24) * scale);
                    int exactColorPixels = 0;
                    for (int y = 0; y < image.height(); ++y) {
                        for (int x = 0; x < image.width(); ++x) {
                            if (image.pixel(x, y) == color.rgb())
                                ++exactColorPixels;
                        }
                    }
                    QVERIFY(exactColorPixels > 0);
                }
            };
            int welcomeIcons = 0;
            for (const auto* button : welcome->findChildren<QPushButton*>()) {
                if (button->text().startsWith("Open ")) {
                    verifyIcon(button->icon(), neutral);
                    ++welcomeIcons;
                }
            }
            QCOMPARE(welcomeIcons, 3);

            const auto screenshotDirectory = qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
            const auto capture = [&](const QString& name) {
                const auto theme = dark ? "dark" : "light";
                QVERIFY(QDir().mkpath(screenshotDirectory));
                QCoreApplication::processEvents();
                const auto filename = QStringLiteral("%1-%2.png").arg(name, theme);
                QVERIFY(window.grab().save(QDir(screenshotDirectory).filePath(filename)));
            };
            window.resize(1120, 620);
            if (!screenshotDirectory.isEmpty())
                capture("welcome");

            emit welcome->sessionRequested(dynamic);
            QVERIFY(window.dynspecWidget->isVisible());
            auto* tabs = window.left_hand_list->findChild<QTabBar*>("viewTabs");
            QVERIFY(tabs);
            const QStringList expectedOrder = {"Dynamic spectrum", "Single spectrum", "Light curve",
                                               "3D Spectrum", "RMS section"};
            QStringList visibleOrder;
            for (int index = 0; index < tabs->count(); ++index) {
                if (tabs->isTabVisible(index))
                    visibleOrder.append(tabs->accessibleTabName(index));
            }
            QCOMPARE(visibleOrder, expectedOrder);
            const auto tabContainsColor = [tabs](int index, const QColor& color) {
                QRect iconRect(QPoint(), tabs->iconSize());
                iconRect.moveCenter(tabs->tabRect(index).center());
                const auto image = tabs->grab(iconRect).toImage();
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        if (image.pixel(x, y) == color.rgb())
                            return true;
                    }
                }
                return false;
            };
            for (int index = vbox_mainw::DynamicSpectrum; index < vbox_mainw::NoView; ++index) {
                verifyIcon(tabs->tabIcon(index), neutral);
                verifyIcon(tabs->tabIcon(index), accent, QIcon::Selected, QIcon::On);
                window.left_hand_list->setActiveView(static_cast<vbox_mainw::View>(index));
                QVERIFY(tabContainsColor(index, accent));
                const int inactive = index == vbox_mainw::DynamicSpectrum
                    ? vbox_mainw::SingleSpectrum : vbox_mainw::DynamicSpectrum;
                QVERIFY(tabContainsColor(inactive, neutral));
                QVERIFY(!tabContainsColor(inactive, accent));
            }
            window.left_hand_list->setActiveView(vbox_mainw::DynamicSpectrum);
            const auto* plot = window.dynspecWidget;
            for (const auto* action : {plot->flag, plot->rotate, plot->rotate_minus,
                                       plot->xDownBorder, plot->xUpBorder, plot->yDownBorder, plot->yUpBorder,
                                       plot->saveEdition, plot->makeLcsButton, plot->makeSpectrumButton,
                                       plot->recreateIButton})
                verifyIcon(action->icon(), neutral);
            if (!screenshotDirectory.isEmpty()) {
                capture("dynamic-spectrum");
                window.display_single_spectrum();
                window.ssWidget->addSpectrumToPlot(0, StokesI);
                window.ssWidget->addSpectrumToPlot(1, Lhc);
                window.ssWidget->setDefaultRangeSlot();
                capture("single-spectrum");
                window.open_rms_section_slot();
                capture("rms");
            }
        }
        session_history::clear();
        body empty;
        QVERIFY(empty.findChild<WelcomeWidget*>()->isVisible());
        QCOMPARE(empty.findChild<QTreeWidget*>("recentSessions")->topLevelItemCount(), 0);
    }

private:
    void copyFixture(const QString& name, const QString& destination)
    {
        QVERIFY(QFile::copy(QDir(fixtures_).filePath(name), destination));
    }

    static void activateFirst(QTreeWidget* tree)
    {
        auto* item = tree->topLevelItem(0);
        QVERIFY(item);
        tree->setCurrentItem(item);
        QTest::keyClick(tree, Qt::Key_Return);
    }

    const QString launchDirectory_ = QDir::currentPath();
    std::unique_ptr<QTemporaryDir> settings_;
    QString fixtures_;
};

QTEST_MAIN(SessionTests)
#include "test_sessions.moc"
