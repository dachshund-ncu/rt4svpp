#include "sidelobe_analysis_widget.h"
#include "UI/export_destination.h"
#include "UI/plot/chart.h"
#include "UI/plot_backend_choice.h"
#include "UI/scientific_stroke.h"
#include "data/observation_io.h"
#include "data/spectral_container.h"
#include "data/velocity_grid.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDesktopServices>
#include <QUrl>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleValidator>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

using namespace sidelobe;
namespace {
constexpr auto catalogueSettingsKey="SidelobeAnalysis/catalogue";

QString numeric(std::optional<double> v,int precision=8)
{
    if(!v)return {};
    return QString::number(*v,'g',precision);
}
QLineEdit* field(QWidget* parent,double lo,double hi,const QString& initial={})
{
    auto* edit=new QLineEdit(initial,parent);
    auto* validator=new QDoubleValidator(lo,hi,16,edit);
    validator->setLocale(QLocale::c());
    edit->setValidator(validator);
    edit->setMinimumWidth(84);
    return edit;
}
double read(QLineEdit* edit)
{
    bool valid=false;
    const double n=edit->text().toDouble(&valid);
    return valid && edit->hasAcceptableInput()?n:std::numeric_limits<double>::quiet_NaN();
}
QLabel* label(const QString& value,QWidget* parent)
{
    auto* out=new QLabel(value,parent);
    out->setTextFormat(Qt::PlainText);
    out->setWordWrap(true);
    out->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return out;
}
QTableWidget* table(const QStringList& headers,QWidget* parent)
{
    auto* out=new QTableWidget(0,headers.size(),parent);
    out->setProperty("spectrumWorkspaceTable",true);
    out->setHorizontalHeaderLabels(headers);
    out->setSelectionBehavior(QAbstractItemView::SelectRows);
    out->setSelectionMode(QAbstractItemView::SingleSelection);
    out->setEditTriggers(QAbstractItemView::NoEditTriggers);
    out->setAlternatingRowColors(true);
    out->setShowGrid(false);
    out->verticalHeader()->hide();
    out->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    out->horizontalHeader()->setStretchLastSection(true);
    return out;
}
QTableWidgetItem* item(QTableWidget* table,int row,int column,const QVariant& value)
{
    auto* entry=new QTableWidgetItem;
    entry->setData(Qt::DisplayRole,value);
    table->setItem(row,column,entry);
    return entry;
}
QVariant cell(std::optional<double> value)
{
    return value?QVariant(*value):QVariant{};
}
void plotStyle(rt4plot::Chart* plot,bool dark)
{
    const QColor ink(dark?"#E2E2E2":"#292329");
    plot->setBackground(QColor(dark?"#191919":"#FFFEFF"));
    for(auto* axis:{plot->xAxis,plot->yAxis}){
        axis->setBasePen(QPen(ink));axis->setTickPen(QPen(ink));axis->setSubTickPen(QPen(ink));
        axis->setTickLabelColor(ink);axis->setLabelColor(ink);
        axis->grid()->setPen(QPen(QColor(dark?"#474247":"#E6DFE6")));
    }
}
rt4plot::Series* line(rt4plot::Chart* chart,const QColor& color,bool dashed=false)
{
    auto* graph=chart->addGraph();
    graph->setPen(scientific_stroke::trace(color));
    if(dashed){auto pen=graph->pen();pen.setStyle(Qt::DashLine);graph->setPen(pen);}
    return graph;
}
rt4plot::Series* dots(rt4plot::Chart* chart,const QColor& color,double size)
{
    auto* graph=chart->addGraph();
    graph->setLineStyle(rt4plot::Series::Disconnected);
    graph->setScatterStyle({rt4plot::MarkerStyle::Disc,color,size});
    return graph;
}
QString skyVelocity(const Measurement& m)
{
    if(!m.velocity && !m.velocityLow && !m.velocityHigh)return "Unavailable";
    const auto range=m.velocityLow && m.velocityHigh
        ? QString(" [%1, %2]").arg(numeric(m.velocityLow),numeric(m.velocityHigh)):QString{};
    return (m.velocity?numeric(m.velocity):QString{})+range+
        (m.velocityFrame.isEmpty()?QString{}:" · "+m.velocityFrame)+
        (m.velocityConvention.isEmpty()?QString{}:" · "+m.velocityConvention);
}
}

SidelobeAnalysisWidget::SidelobeAnalysisWidget(const spectral_container& data,rt4plot::ResourceManager& resources,QWidget* parent)
    : QWidget(parent),data_(data)
{
    setObjectName("sidelobeAnalysis");
    setAttribute(Qt::WA_StyledBackground);
    auto* root=new QVBoxLayout(this);
    auto* top=new QWidget(this);
    top->setProperty("appSurface","panel");
    auto* topLayout=new QVBoxLayout(top);
    root->addWidget(top);
    setProperty("appSurface","view");
    auto* actions=new QHBoxLayout;
    auto* title=label(tr("Sidelobe Analysis"),top);
    title->setProperty("textRole","title");
    actions->addWidget(title,1);
    import_=new QPushButton(tr("Change catalogue…"),top);
    import_->setObjectName("sidelobeChangeCatalogue");
    reload_=new QPushButton(tr("Reload catalogue"),top);
    reload_->setObjectName("sidelobeReloadCatalogue");
    reload_->setToolTip(tr("Restore the validated catalogue from the saved CSV paths. To adopt changed files, use Change catalogue."));
    reload_->setEnabled(false);
    auto* catalogueInfo=new QPushButton(tr("Catalogue details…"),top);
    auto* setup=new QPushButton(tr("Beam and pointing…"),top);
    setup->setObjectName("sidelobeBeamScenario");
    export_=new QPushButton(tr("Export diagnostics…"),top);
    for(auto* button:{reload_,import_,catalogueInfo,setup,export_})actions->addWidget(button);
    topLayout->addLayout(actions);
    targetText_=label({},top);targetText_->setObjectName("sidelobeTarget");
    catalogueText_=label({},top);catalogueText_->setObjectName("sidelobeCatalogue");
    topLayout->addWidget(targetText_);
    topLayout->addWidget(catalogueText_);
    catalogueMessage_=label({},top);catalogueMessage_->setObjectName("sidelobeCatalogueMessage");
    catalogueMessage_->hide();
    topLayout->addWidget(catalogueMessage_);

    auto* controls=new QGridLayout;
    epochBox_=new QSpinBox(top);epochBox_->setObjectName("sidelobeEpoch");
    transition_=new QComboBox(top);transition_->setObjectName("sidelobeTransition");
    transition_->addItem(tr("Select transition"),QString{});
    for(const auto& t:transitions())transition_->addItem(text(t.label),text(t.id));
    ra_=field(top,0.,360.);ra_->setObjectName("sidelobeRa");
    dec_=field(top,-90.,90.);dec_->setObjectName("sidelobeDec");
    frame_=new QComboBox(top);frame_->setObjectName("sidelobeFrame");
    for(auto f:{Frame::Unknown,Frame::CatalogueJ2000,Frame::Icrs,Frame::Fk5J2000})
        frame_->addItem(frameName(f),int(f));
    frequency_=field(top,1.,1000000.);frequency_->setObjectName("sidelobeFrequency");
    radius_=field(top,.000001,180.*60.,"8");radius_->setObjectName("sidelobeRadius");
    const auto control=[&](int row,int column,const QString& name,QWidget* widget){
        auto* caption=new QLabel(name,top);
        caption->setBuddy(widget);
        controls->addWidget(caption,row,2*column);
        controls->addWidget(widget,row,2*column+1);
    };
    control(0,0,tr("Epoch"),epochBox_);
    control(0,1,tr("Transition"),transition_);
    control(0,2,tr("Frequency (MHz)"),frequency_);
    control(0,3,tr("Radius (′)"),radius_);
    control(1,0,tr("RA (°)"),ra_);
    control(1,1,tr("Dec (°)"),dec_);
    control(1,2,tr("Frame"),frame_);
    topLayout->addLayout(controls);
    frameText_=label({},top);frameText_->setObjectName("sidelobeFrameProvenance");
    topLayout->addWidget(frameText_);
    frameHint_=label(tr("Select a compatible coordinate frame to display nearby maser sources."),top);
    frameHint_->setObjectName("sidelobeFrameHint");
    frameHint_->setProperty("textRole","section");
    frameHint_->hide();
    topLayout->addWidget(frameHint_);
    status_=label({},this);status_->setObjectName("sidelobeStatus");
    root->addWidget(status_);

    auto* split=new QSplitter(Qt::Vertical,this);
    root->addWidget(split,1);
    auto* tabs=new QTabWidget(split);
    tabs->setObjectName("sidelobeTabs");
    auto* images=new QWidget(tabs);
    auto* imagesLayout=new QVBoxLayout(images);
    auto* plotControls=new QHBoxLayout;
    db_=new QCheckBox(tr("dB (display floor −80 dB)"),images);
    db_->setChecked(true);
    beamText_=label({},images);beamText_->setObjectName("sidelobeBeamInfo");
    plotControls->addWidget(beamText_,1);
    plotControls->addWidget(db_);
    imagesLayout->addLayout(plotControls);
    const auto chart=[&](QWidget* parent,const char* name){
        auto* plot=new rt4plot::Chart(parent,&resources,nullptr,applicationPlotBackend());
        plot->setObjectName(name);
        plot->host()->setDiagnosticName(QString::fromLatin1(name));
        plot->setMinimumSize(220,150);
        plot->setInteractions(rt4plot::Chart::Zoom|rt4plot::Chart::Drag|rt4plot::Chart::Select);
        return plot;
    };
    auto* chartSplit=new QSplitter(images);
    profile_=chart(chartSplit,"sidelobeProfile");
    sky_=chart(chartSplit,"sidelobeSky");
    imagesLayout->addWidget(chartSplit,1);
    tabs->addTab(images,tr("Beam and sky"));

    auto* measurements=new QWidget(tabs);
    auto* measurementLayout=new QVBoxLayout(measurements);
    historyText_=label({},measurements);
    measurementLayout->addWidget(historyText_);
    history_=table({tr("Designation"),tr("Date / epoch"),tr("Status"),tr("Peak"),tr("Unit"),tr("Telescope"),
        tr("Type"),tr("Resolution (″)"),tr("Velocity (km/s)"),tr("Reference"),
        tr("RA (°)"),tr("Dec (°)"),tr("Frame"),tr("Accuracy (″)")},measurements);
    history_->setObjectName("sidelobeMeasurements");
    measurementLayout->addWidget(history_,1);
    auto* referencesLayout=new QHBoxLayout;
    reference_=new QPushButton(tr("Use selected measurement"),measurements);
    reference_->setObjectName("sidelobeUseReference");
    clearReference_=new QPushButton(tr("Clear reference"),measurements);
    referencesLayout->addWidget(reference_);referencesLayout->addWidget(clearReference_);
    auto* bibliography=new QPushButton(tr("MaserDB bibliography"),measurements);
    referencesLayout->addWidget(bibliography);referencesLayout->addStretch();
    connect(bibliography,&QPushButton::clicked,this,[]{
        QDesktopServices::openUrl(QUrl("https://maserdb.net/list.pl"));
    });
    measurementLayout->addLayout(referencesLayout);
    tabs->addTab(measurements,tr("Catalogue measurements"));

    auto* spectra=new QWidget(tabs);
    auto* spectraLayout=new QVBoxLayout(spectra);
    auto* spectrumActions=new QHBoxLayout;
    loadSpectrum_=new QPushButton(tr("Open local candidate spectrum…"),spectra);
    spectrumActions->addWidget(loadSpectrum_);
    pol_=new QComboBox(spectra);pol_->addItems({"Stokes I","Stokes V","LHC","RHC"});
    spectrumActions->addWidget(pol_);spectrumActions->addStretch();
    spectraLayout->addLayout(spectrumActions);
    spectrumText_=label({},spectra);
    spectraLayout->addWidget(spectrumText_);
    auto* nativeSplit=new QSplitter(spectra);
    targetPlot_=chart(nativeSplit,"sidelobeTargetSpectrum");
    comparisonPlot_=chart(nativeSplit,"sidelobeCandidateSpectrum");
    spectraLayout->addWidget(nativeSplit,1);
    tabs->addTab(spectra,tr("Native spectra"));

    candidates_=table({tr("Source"),tr("Transition"),tr("Offset (′)"),tr("PA (°)"),tr("Beam power"),tr("dB"),
        tr("Peak Jy"),tr("Apparent Jy"),tr("Ref. epoch"),tr("Cat. km/s"),tr("Velocity assessment"),
        tr("Region"),tr("Publication"),tr("Offset power"),tr("Bound min"),tr("Bound max"),tr("OFF power"),
        tr("ON − OFF (Jy)")},split);
    candidates_->setObjectName("sidelobeCandidates");
    candidates_->horizontalHeader()->setDefaultSectionSize(104);
    candidates_->setColumnWidth(0,148);candidates_->setColumnWidth(3,78);candidates_->setColumnWidth(5,75);
    candidates_->setColumnWidth(10,196);
    candidates_->setMinimumHeight(114);
    split->setStretchFactor(0,4);split->setStretchFactor(1,2);
    timer_=new QTimer(this);timer_->setSingleShot(true);timer_->setInterval(85);
    connect(timer_,&QTimer::timeout,this,&SidelobeAnalysisWidget::prepare);
    connect(epochBox_,qOverload<int>(&QSpinBox::valueChanged),this,[this](int value){selectTarget(value-1);});
    for(auto* input:{ra_,dec_,frequency_,radius_})connect(input,&QLineEdit::textChanged,this,&SidelobeAnalysisWidget::changeRequest);
    connect(transition_,&QComboBox::currentIndexChanged,this,&SidelobeAnalysisWidget::changeRequest);
    const auto selectFrame=[this]{
        frameSource_=FrameSource::Selected;
        updateFrameText();
        changeRequest();
    };
    connect(frame_,&QComboBox::currentIndexChanged,this,selectFrame);
    connect(frame_,&QComboBox::activated,this,[this,selectFrame]{
        // Activating the already selected convention can explicitly confirm it.
        if(frameSource_!=FrameSource::Selected)selectFrame();
    });
    connect(db_,&QCheckBox::toggled,this,[this]{updatePlots(true);});
    connect(candidates_,&QTableWidget::currentCellChanged,this,&SidelobeAnalysisWidget::selectCandidate);
    connect(history_,&QTableWidget::currentCellChanged,this,[this]{
        reference_->setEnabled(history_->currentRow()>=0 && diagnostic_ && !pending_ && !timer_->isActive());
    });
    connect(reference_,&QPushButton::clicked,this,[this]{useReference(true);});
    connect(clearReference_,&QPushButton::clicked,this,[this]{useReference(false);});
    connect(setup,&QPushButton::clicked,this,&SidelobeAnalysisWidget::showScenario);
    connect(import_,&QPushButton::clicked,this,&SidelobeAnalysisWidget::chooseCatalogue);
    connect(reload_,&QPushButton::clicked,this,&SidelobeAnalysisWidget::reloadCatalogue);
    connect(catalogueInfo,&QPushButton::clicked,this,[this]{
        QMessageBox detail(QMessageBox::Information,tr("Local catalogue"),
            catalogueText_->text(),QMessageBox::Close,this);
        detail.setTextFormat(Qt::PlainText);
        const auto provenance=catalogue_?QString::fromUtf8(QJsonDocument(catalogue_->provenance()).toJson()):QString{};
        detail.setDetailedText(tr("Snapshot: %1\nOriginal files:\n%2\n\n%3")
            .arg(cataloguePath_,catalogueFiles_.join(u'\n'),provenance));
        detail.setInformativeText(tr("MaserDB observation CSVs contain the historical detections and non-detections. "
                                     "The local snapshot opens offline."));
        detail.exec();
    });
    connect(export_,&QPushButton::clicked,this,&SidelobeAnalysisWidget::chooseExports);
    connect(loadSpectrum_,&QPushButton::clicked,this,&SidelobeAnalysisWidget::selectSpectrum);
    connect(pol_,&QComboBox::currentIndexChanged,this,&SidelobeAnalysisWidget::updateSpectra);
    for(auto* chart:{profile_,sky_})connect(chart,&rt4plot::Chart::plotClicked,this,[this,chart](QPointF p){
        if(!diagnostic_ || timer_->isActive() || pending_)return;
        double best=12.;
        const QRect area=chart->axisRect()->rect();
        const double sx=area.width()/chart->xAxis->range().size();
        const double sy=area.height()/chart->yAxis->range().size();
        int choice=-1;
        for(int row=0;row<candidates_->rowCount();++row){
            const auto& c=diagnostic_->candidates.at(candidates_->item(row,0)->data(Qt::UserRole).toUInt());
            const double arc=c.geometry.separation*arcminutes;
            double distance=0.;
            if(chart==profile_){
                if(!c.power)continue;
                const double y=db_->isChecked()?std::max(-80.,relativeDb(*c.power)):*c.power;
                distance=std::hypot(sx*(p.x()-arc),sy*(p.y()-y));
            }else{
                if(!c.geometry.positionAngle && arc>0.)continue;
                const double pa=c.geometry.positionAngle.value_or(0.);
                distance=std::hypot(sx*(p.x()-arc*std::sin(pa)),sy*(p.y()-arc*std::cos(pa)));
            }
            if(distance<best){best=distance;choice=row;}
        }
        if(choice>=0)candidates_->selectRow(choice);
    });
    const auto directory=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const auto saved=QSettings("NCU","RT4SV++").value(catalogueSettingsKey).toMap();
    cataloguePath_=saved.value("snapshot",QDir(directory).filePath("maser-catalogue-v1.json")).toString();
    catalogueHash_=saved.value("sha256").toString();
    catalogueFiles_=saved.value("files").toStringList();
    catalogueDate_=saved.value("retrievedDate").toString();
    catalogueVersion_=saved.value("version").toString();
    reload_->setEnabled(!catalogueHash_.isEmpty());
    updateCatalogueText();
    setDarkMode(true);
}

SidelobeAnalysisWidget::~SidelobeAnalysisWidget()
{
    ++revision_;
    if(worker_)worker_->wait();
}

void SidelobeAnalysisWidget::run(Task job,QLabel* errorLabel)
{
    if(worker_)return;
    import_->setEnabled(false);reload_->setEnabled(false);loadSpectrum_->setEnabled(false);
    auto completion=std::make_shared<std::function<void()>>();
    worker_=QThread::create([errors=errorLabel?errorLabel:status_,completion,job=std::move(job)]{
        try{*completion=job();}
        catch(const std::exception& e){
            const QString error=QString::fromUtf8(e.what());
            *completion=[errors,error]{errors->setText(error);errors->show();};
        }
    });
    worker_->setParent(this);
    connect(worker_,&QThread::finished,this,[this,completion]{
        auto* done=worker_;worker_=nullptr;done->deleteLater();
        import_->setEnabled(true);loadSpectrum_->setEnabled(candidate()!=nullptr);
        if(*completion)(*completion)();
        reload_->setEnabled(catalogue_ || !catalogueHash_.isEmpty());
        if(pending_ && !timer_->isActive())prepare();
    });
    worker_->start();
}
void SidelobeAnalysisWidget::activate(int epoch,unsigned polarization,QString workingDirectory)
{
    directory_=std::move(workingDirectory);
    pol_->setCurrentIndex(int(polarization));
    if(epoch==epoch_)updateSpectra();
    else selectTarget(epoch);
    if(!openedCatalogue_){openedCatalogue_=true;openCatalogue();}
    if(pending_)timer_->start();
}
const Observation* SidelobeAnalysisWidget::target() const
{
    return epoch_>=0 && std::size_t(epoch_)<data_.size()?&data_.observation(std::size_t(epoch_)):nullptr;
}
void SidelobeAnalysisWidget::clearDataset()
{
    ++revision_;
    timer_->stop(); pending_=false;
    epoch_=-1;diagnostic_.reset();references_.clear();
    candidates_->setRowCount(0);history_->setRowCount(0);
    comparison_.reset();comparisonObject_.clear();scenario_={};
    targetText_->clear();frameText_->clear();frameHint_->hide();status_->clear();export_->setEnabled(false);
    updatePlots(true);updateSpectra();
}
void SidelobeAnalysisWidget::selectTarget(int epoch)
{
    if(epoch==epoch_ || epoch<0 || std::size_t(epoch)>=data_.size())return;
    epoch_=epoch;
    const auto t=targetMetadata(*target());
    const QSignalBlocker e(epochBox_), a(ra_), d(dec_), f(frame_), n(frequency_), trn(transition_);
    epochBox_->setRange(1,int(data_.size()));epochBox_->setValue(epoch+1);
    ra_->setText(numeric(t.raDeg,16));dec_->setText(numeric(t.decDeg,16));
    QStringList declarations;
    for(const auto& item:t.frameDeclarations)
        declarations.append(tr("FITS HDU %1 %2 = %3").arg(item.hdu+1).arg(item.keyword,item.value));
    if(declarations.isEmpty() && t.declaredFrame && t.equinox)
        declarations.append(tr("equinox %1").arg(numeric(t.equinox)));
    frameDeclaration_=declarations.join(tr(" · "));
    frameSource_=t.declaredFrame?FrameSource::Observation:FrameSource::Assumed;
    const auto initial=t.declaredFrame.value_or(Frame::CatalogueJ2000);
    frame_->setItemText(0,t.declaredFrame==Frame::Unknown?tr("Unsupported declaration"):frameName(Frame::Unknown));
    frame_->setCurrentIndex(frame_->findData(int(initial)));
    updateFrameText();
    frequency_->setText(numeric(t.modelMHz,16));
    const auto* match=t.restMHz && !t.conflictingRest?transitionAt(*t.restMHz):nullptr;
    transition_->setCurrentIndex(match?transition_->findData(text(match->id)):0);
    references_.clear();scenario_={};
    targetText_->setText(tr("%1 · %2   |   Source coordinates %3 %4 · equinox %5   |   %6")
        .arg(t.name,t.epoch,t.originalRa,t.originalDec,t.equinox?numeric(t.equinox):tr("unavailable"),
             t.frequencyProvenance.isEmpty()?tr("Observing frequency unavailable"):t.frequencyProvenance));
    targetText_->setToolTip(tr("%1 | Native rest %2 MHz | FITS RESTFRQ %3 MHz | Recorded frequency coverage %4 to %5 MHz")
        .arg(t.coordinateProvenance,numeric(t.restMHz),numeric(t.fitsRestMHz),numeric(t.frequencyLow),numeric(t.frequencyHigh)));
    updateSpectra();
    changeRequest();
}
void SidelobeAnalysisWidget::updateFrameText()
{
    const auto current=Frame(frame_->currentData().toInt());
    const auto chosen=frameName(current);
    if(frameSource_==FrameSource::Assumed){
        frameText_->setText(tr("Assumed coordinate convention: %1. The observation does not declare a frame.").arg(chosen));
    }else if(frameSource_==FrameSource::Observation){
        frameText_->setText(tr("Observation coordinate declaration: %1").arg(frameDeclaration_));
    }else{
        frameText_->setText(frameDeclaration_.isEmpty()
            ? tr("Selected coordinate convention: %1").arg(chosen)
            : tr("Selected coordinate convention: %1 · Observation declaration: %2").arg(chosen,frameDeclaration_));
    }
}

void SidelobeAnalysisWidget::openCatalogue()
{
    // A previous E.7 snapshot can be present without settings for its original CSVs.
    if(catalogueHash_.isEmpty() && !QFile::exists(cataloguePath_))return;
    catalogueMessage_->setText(tr("Opening the local catalogue snapshot…"));
    catalogueMessage_->show();
    run([this,path=cataloguePath_,hash=catalogueHash_]{
        QElapsedTimer clock;clock.start();
        if(!QFile::exists(path))
            throw std::runtime_error(tr("The local catalogue snapshot is unavailable at %1. Use Reload catalogue or Change catalogue.").arg(path).toStdString());
        auto snapshot=Catalogue::open(path);
        if(!hash.isEmpty() && snapshot->hash()!=hash)
            throw std::runtime_error(tr("The local snapshot differs from the saved catalogue. Use Reload catalogue or Change catalogue.").toStdString());
        const double ms=clock.nsecsElapsed()/1.e6;
        return [this,snapshot=std::move(snapshot),ms]{
            catalogue_=snapshot;
            catalogueMessage_->hide();
            if(catalogueHash_.isEmpty())saveCatalogueConfiguration();
            catalogueText_->setToolTip(tr("Opened offline in %1 ms").arg(ms));
            updateCatalogueText();changeRequest();
        };
    },catalogueMessage_);
}

void SidelobeAnalysisWidget::reloadCatalogue()
{
    if(worker_)return;
    if(catalogueFiles_.isEmpty()){
        openCatalogue();
        return;
    }
    readCatalogueFiles(catalogueFiles_,catalogueDate_,catalogueVersion_,catalogueHash_);
}

void SidelobeAnalysisWidget::saveCatalogueConfiguration()
{
    catalogueHash_=catalogue_->hash();
    QSettings settings("NCU","RT4SV++");
    settings.setValue(catalogueSettingsKey,QVariantMap{
        {"files",catalogueFiles_},{"snapshot",cataloguePath_},{"sha256",catalogueHash_},
        {"retrievedDate",catalogueDate_},{"version",catalogueVersion_}});
    settings.sync();
    if(settings.status()!=QSettings::NoError){
        catalogueMessage_->setText(tr("The catalogue is available for this session. Its configuration could not be saved."));
        catalogueMessage_->show();
    }
}
void SidelobeAnalysisWidget::chooseCatalogue()
{
    QMessageBox intro(QMessageBox::Information,tr("Local MaserDB catalogue"),
        tr("Download the MET2 and H2O observation CSVs from MaserDB’s Download page. Grouped object CSVs are optional. "
           "Select the complete set of files for the replacement snapshot, including any supplementary CSVs."),QMessageBox::Ok|QMessageBox::Cancel,this);
    intro.setInformativeText("https://maserdb.net/download.pl");
    if(intro.exec()!=QMessageBox::Ok)return;
    const auto start=catalogueFiles_.isEmpty()?directory_:QFileInfo(catalogueFiles_.front()).absolutePath();
    const auto paths=QFileDialog::getOpenFileNames(this,tr("Import local catalogue CSVs"),start,tr("CSV files (*.csv);;All files (*)"));
    if(paths.isEmpty())return;
    QDialog details(this);details.setWindowTitle(tr("Catalogue provenance"));
    auto* layout=new QFormLayout(&details);
    auto* date=new QLineEdit(&details);date->setPlaceholderText(tr("YYYY-MM-DD if known"));
    auto* version=new QLineEdit(&details);version->setPlaceholderText(tr("Published release if known"));
    layout->addRow(tr("Retrieval date"),date);layout->addRow(tr("Source version"),version);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&details);
    layout->addRow(buttons);connect(buttons,&QDialogButtonBox::accepted,&details,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&details,&QDialog::reject);
    if(details.exec()==QDialog::Accepted)importFiles(paths,date->text().trimmed(),version->text().trimmed());
}
void SidelobeAnalysisWidget::importFiles(const QStringList& paths,const QString& retrievedDate,const QString& version)
{
    if(paths.isEmpty() || worker_)return;
    QStringList absolutePaths;
    for(const auto& path:paths)absolutePaths.append(QFileInfo(path).absoluteFilePath());
    readCatalogueFiles(std::move(absolutePaths),retrievedDate,version,{});
}

void SidelobeAnalysisWidget::readCatalogueFiles(QStringList paths,QString retrievedDate,QString version,QString expectedHash)
{
    catalogueMessage_->setText(expectedHash.isEmpty()?tr("Importing local catalogue…"):tr("Reloading local catalogue…"));
    catalogueMessage_->show();
    run([this,paths=std::move(paths),retrievedDate,version,expectedHash,destination=cataloguePath_]{
        QElapsedTimer clock;clock.start();
        std::vector<CatalogueInput> files;
        if(paths.size()>16)throw std::runtime_error("Select at most 16 files.");
        qint64 remaining=32*1024*1024;
        for(const auto& path:paths){
            QFile file(path);
            if(!file.open(QIODevice::ReadOnly))
                throw std::runtime_error(tr("Catalogue file unavailable: %1. Use Change catalogue to locate it.").arg(path).toStdString());
            if(file.size()>remaining)throw std::runtime_error("Catalogue inputs exceed 32 MiB.");
            auto bytes=file.read(remaining+1);
            remaining-=bytes.size();
            if(file.error()!=QFile::NoError || remaining<0)throw std::runtime_error("Incomplete or oversized catalogue input.");
            files.push_back({QFileInfo(path).fileName(),{},retrievedDate,version,std::move(bytes)});
        }
        if(!QDir().mkpath(QFileInfo(destination).absolutePath()))throw std::runtime_error("Could not create the local catalogue directory.");
        auto snapshot=Catalogue::import(std::move(files),destination,expectedHash);
        const double ms=clock.nsecsElapsed()/1.e6;
        return [this,snapshot=std::move(snapshot),paths,retrievedDate,version,expectedHash,ms]{
            catalogue_=snapshot;
            catalogueFiles_=paths;
            catalogueDate_=retrievedDate;
            catalogueVersion_=version;
            catalogueMessage_->hide();
            saveCatalogueConfiguration();
            if(expectedHash.isEmpty())references_.clear();
            catalogueText_->setToolTip(tr("Imported and committed in %1 ms").arg(ms));
            updateCatalogueText();changeRequest();
        };
    },catalogueMessage_);
}
void SidelobeAnalysisWidget::updateCatalogueText()
{
    if(!catalogue_){catalogueText_->setText(tr("Local catalogue uninitialized · MaserDB CSV import"));return;}
    const auto& s=catalogue_->stats();
    QString details;
    for(const auto& entry:catalogue_->provenance()){
        const auto src=entry.toObject();
        details+=src.value("file").toString()+" "+src.value("version").toString()+" "+src.value("retrieved_date").toString()+"\n";
    }
    catalogueText_->setText(tr("Catalogue %1 · %2 measurements · %3 rejected · %4 duplicate rows")
        .arg(catalogue_->hash().left(16)).arg(catalogue_->size()).arg(s.rejected).arg(s.duplicates));
    catalogueText_->setToolTip(catalogueText_->toolTip()+"\n"+catalogue_->hash()+"\n"+details);
}
Request SidelobeAnalysisWidget::request() const
{
    Request r;
    if(const auto* o=target())r.target=targetMetadata(*o);
    r.center={read(ra_),read(dec_),Frame(frame_->currentData().toInt())};
    r.frameSource=frameSource_;
    r.transition=transition_->currentData().toString();
    r.modelMHz=read(frequency_);r.radiusArcmin=read(radius_);r.parameters=beam_;r.scenario=scenario_;
    r.editedCoordinates=ra_->text()!=numeric(r.target.raDeg,16) || dec_->text()!=numeric(r.target.decDeg,16);
    r.editedFrequency=frequency_->text()!=numeric(r.target.modelMHz,16);
    r.references=references_;
    return r;
}
void SidelobeAnalysisWidget::changeRequest()
{
    ++revision_;
    if(!target())return;
    frameHint_->setVisible(Frame(frame_->currentData().toInt())==Frame::Unknown);
    status_->setText(tr("Preparing beam and catalogue query…"));
    export_->setEnabled(false);reference_->setEnabled(false);clearReference_->setEnabled(false);
    if(!pending_){
        candidates_->setEnabled(false);
        history_->setEnabled(false);
    }
    pending_=true;
    timer_->start();
}
void SidelobeAnalysisWidget::prepare()
{
    if(worker_ || !pending_ || !target())return;
    pending_=false;
    const auto r=request();
    if(!std::isfinite(r.radiusArcmin)){
        publish(Diagnostic{});
        status_->setText(tr("Enter a valid search radius in arcminutes."));
        return;
    }
    const auto token=revision_.load();
    run([this,r,catalogue=catalogue_,token]{
        auto result=evaluate(r,catalogue,[this,token]{return revision_.load()!=token;});
        return [this,token,result=std::move(result)]() mutable {
            if(revision_.load()==token)publish(std::move(result));
        };
    });
}
void SidelobeAnalysisWidget::publish(Diagnostic result)
{
    const auto* previous=candidate();
    const auto selected=previous?previous->objectId:QString{};
    diagnostic_=std::make_shared<const Diagnostic>(std::move(result));
    {
        const QSignalBlocker blocker(candidates_);
        candidates_->setSortingEnabled(false);
        candidates_->clearContents();
        candidates_->setRowCount(int(diagnostic_->candidates.size()));
        for(int i=0;i<candidates_->rowCount();++i){
            const auto& c=diagnostic_->candidates[std::size_t(i)];
            const auto& m=diagnostic_->catalogue->measurement(c.positionRow);
            auto* identity=item(candidates_,i,0,c.name);
            identity->setData(Qt::UserRole,i);
            const auto object=diagnostic_->catalogue->object(c.objectId);
            identity->setToolTip(c.objectId+"\n"+object.aliases.join(", "));
            const QList<QVariant> cells{diagnostic_->request.transition,c.geometry.separation*arcminutes,
                cell(c.geometry.positionAngle?std::optional<double>(*c.geometry.positionAngle/radians):std::nullopt),
                cell(c.power),cell(c.power?std::optional<double>(relativeDb(*c.power)):std::nullopt),
                c.reference?cell(m.peakJy):QVariant{},cell(c.apparentJy),c.reference?m.epochText:QString{},
                skyVelocity(m),c.velocityStatus,c.region,m.reference,cell(c.offsetPower),
                c.pointingRange?cell(c.pointingRange->minimum):QVariant{},
                c.pointingRange?cell(c.pointingRange->maximum):QVariant{},cell(c.offPower),cell(c.differentialJy)};
            for(int j=0;j<cells.size();++j){
                auto* cell=item(candidates_,i,j+1,cells[j]);
                cell->setToolTip(cells[j].toString());
            }
        }
        candidates_->sortItems(references_.isEmpty()?2:7,references_.isEmpty()?Qt::AscendingOrder:Qt::DescendingOrder);
        candidates_->setSortingEnabled(true);
        for(int i=0;i<candidates_->rowCount();++i){
            const auto n=candidates_->item(i,0)->data(Qt::UserRole).toUInt();
            if(diagnostic_->candidates.at(n).objectId==selected){candidates_->selectRow(i);break;}
        }
    }
    const auto& d=*diagnostic_;
    frameHint_->setVisible(d.incompatibleFrame);
    candidates_->setEnabled(true);history_->setEnabled(true);
    export_->setEnabled(!d.profileX.isEmpty());
    QString info=tr("%1 candidates · theoretical point-source coupling").arg(d.candidates.size());
    if(!d.status.isEmpty())info+=" · "+d.status;
    if(d.request.scenario.mode==Scenario::SalsaFold)
        info+=tr(" · SALSA fold scenario, throw %1 MHz. A feature in the other phase may appear with opposite sign; target channel mapping is unverified.")
            .arg(d.request.scenario.switchThrowMHz);
    if(d.request.scenario.mode==Scenario::OnMinusOff)
        info+=tr(" · User-confirmed linear ON minus OFF");
    if(d.request.radiusArcmin>d.maxArcmin && d.maxArcmin>0.)
        info+=tr(" · Beam power unavailable beyond %1′").arg(d.maxArcmin,0,'g',5);
    status_->setText(info);
    status_->setToolTip(tr("Beam and profile %1 ms · spatial query %2 ms · coupling and pointing %3 ms")
        .arg(d.beamMs).arg(d.queryMs).arg(d.candidateMs));
    updatePlots(true);selectCandidate();
}
const Candidate* SidelobeAnalysisWidget::candidate() const
{
    const int row=candidates_->currentRow();
    const auto* item=row>=0?candidates_->item(row,0):nullptr;
    if(!diagnostic_ || !item)return nullptr;
    const auto n=item->data(Qt::UserRole).toUInt();
    return n<diagnostic_->candidates.size()?&diagnostic_->candidates[n]:nullptr;
}
void SidelobeAnalysisWidget::selectCandidate()
{
    loadSpectrum_->setEnabled(!worker_ && candidate());
    showHistory();
    if(profile_->graphCount() && sky_->graphCount()){
        const auto* c=candidate();
        auto* profileMark=profile_->graph(profile_->graphCount()-1);
        auto* skyMark=sky_->graph(sky_->graphCount()-1);
        QVector<double> px,py,sx,sy;
        if(c){
            const double arc=c->geometry.separation*arcminutes;
            if(c->power){px.append(arc);py.append(db_->isChecked()?std::max(-80.,relativeDb(*c->power)):*c->power);}
            if(c->geometry.positionAngle || arc==0.){
                const double pa=c->geometry.positionAngle.value_or(0.);
                sx.append(arc*std::sin(pa));sy.append(arc*std::cos(pa));
            }
        }
        profileMark->setData(px,py);
        skyMark->setData(sx,sy);
        profile_->replot();sky_->replot();
    }
    updateSpectra();
}
void SidelobeAnalysisWidget::showHistory()
{
    const QSignalBlocker blocker(history_);
    history_->setRowCount(0);reference_->setEnabled(false);clearReference_->setEnabled(false);
    const auto* c=candidate();
    if(!c){historyText_->setText(tr("Select a candidate to inspect historical detections and non-detections."));return;}
    const auto& catalogue=*diagnostic_->catalogue;
    const auto& ids=catalogue.history(diagnostic_->request.transition,c->objectId);
    history_->setRowCount(int(ids.size()));
    const Measurement* latest=nullptr;
    const auto* referenceRow=c->reference?&catalogue.measurement(*c->reference):nullptr;
    std::optional<double> min,max;
    int position=0;
    for(const auto i:ids){
        const auto& m=catalogue.measurement(i);
        const auto ref=catalogue.reference(m.reference);
        auto* entry=item(history_,position,0,m.source);
        entry->setData(Qt::UserRole,qulonglong(i));
        entry->setToolTip(m.id+"\n"+QString::fromStdString(std::to_string(m.sourceRows.front())));
        const QString when=m.date.isValid()?m.date.toString(Qt::ISODate):m.epochText;
        const QString flag=m.thermal?tr("Thermal"):m.detected?tr("Detection"):tr("Non-detection");
        const QString instrument=m.type==MeasurementType::SingleDish?tr("Single dish"):
            m.type==MeasurementType::Interferometric?tr("Interferometric"):tr("Undeclared");
        const QList<QVariant> cells{when,flag,m.rawPeak,m.unit,m.telescope,instrument,cell(m.beamArcsec),
            skyVelocity(m),ref.bibcode.isEmpty()?m.reference:ref.bibcode,
            m.direction?cell(m.direction->raDeg):QVariant{},m.direction?cell(m.direction->decDeg):QVariant{},
            m.frameText,cell(m.accuracyArcsec)};
        for(int j=0;j<cells.size();++j)item(history_,position,j+1,cells[j]);
        history_->item(position,9)->setToolTip(ref.title.isEmpty()?tr("MaserDB reference code %1 · maserdb.net/list.pl").arg(m.reference):ref.title);
        if(m.detected && !m.thermal && m.date.isValid() && (!latest || latest->date<m.date))latest=&m;
        if(referenceRow && m.peakJy && !m.telescope.trimmed().isEmpty() && m.beamArcsec &&
           referenceRow->telescope==m.telescope && m.beamArcsec==referenceRow->beamArcsec){
            min=min?std::min(*min,*m.peakJy):m.peakJy;
            max=max?std::max(*max,*m.peakJy):m.peakJy;
        }
        ++position;
    }
    QString detail=tr("%1 · %2 catalogue measurements").arg(c->name).arg(ids.size());
    if(latest)detail+=tr(" · Most recent dated detection %1 (%2)").arg(latest->date.toString(Qt::ISODate),latest->reference);
    if(min && max)detail+=tr(" · Comparable detected peak range %1–%2 Jy · historical maximum %2 Jy").arg(numeric(min),numeric(max));
    detail+=referenceRow?tr(" · Reference %1 (%2)").arg(referenceRow->epochText,referenceRow->reference):
             tr(" · Choose a compatible single-dish peak to estimate apparent flux.");
    historyText_->setText(detail);
    clearReference_->setEnabled(references_.contains(c->objectId));
}
void SidelobeAnalysisWidget::useReference(bool enabled)
{
    const auto* c=candidate();
    if(!c || pending_ || timer_->isActive())return;
    if(enabled){
        const auto* entry=history_->item(history_->currentRow(),0);
        if(!entry)return;
        const auto& m=diagnostic_->catalogue->measurement(entry->data(Qt::UserRole).toULongLong());
        const auto& r=diagnostic_->request;
        const auto g=m.direction?sidelobe::geometry(r.center,*m.direction):std::nullopt;
        if(!m.peakJy || !g || g->separation*arcminutes>r.radiusArcmin){
            QMessageBox::information(this,tr("Reference measurement unavailable"),
                tr("Choose a positive single-dish Jy or mJy peak detection with a compatible position inside the search radius."));
            return;
        }
        references_.insert(c->objectId,m.id);
    }else references_.remove(c->objectId);
    changeRequest();
}
void SidelobeAnalysisWidget::setDarkMode(bool dark)
{
    dark_=dark;
    for(auto* plot:{profile_,sky_,targetPlot_,comparisonPlot_})plotStyle(plot,dark_);
    for(auto* table:{candidates_,history_}){
        auto colors=table->palette();
        colors.setColor(QPalette::Base,QColor(dark_?"#1C1C1C":"#FFF8FA"));
        colors.setColor(QPalette::AlternateBase,QColor(dark_?"#252525":"#FBF0F3"));
        colors.setColor(QPalette::Text,QColor(dark_?"#E2E2E2":"#34252D"));
        colors.setColor(QPalette::Highlight,QColor(dark_?"#A62056":"#F3DFE7"));
        colors.setColor(QPalette::HighlightedText,QColor(dark_?"#FFFFFF":"#34252D"));
        table->setPalette(colors);
    }
    updatePlots(false);updateSpectra();
}
void SidelobeAnalysisWidget::updatePlots(bool reset)
{
    profile_->clearGraphs();sky_->clearGraphs();
    profile_->xAxis->setLabel(tr("Angular separation (arcmin)"));
    profile_->yAxis->setLabel(db_->isChecked()?tr("Normalized response (dB)"):tr("Normalized power"));
    sky_->xAxis->setLabel(tr("East offset (arcmin)"));sky_->yAxis->setLabel(tr("North offset (arcmin)"));
    if(!diagnostic_){beamText_->clear();profile_->replot();sky_->replot();return;}
    const auto& d=*diagnostic_;
    const QColor primary(dark_?"#BEB4FF":"#584996"),secondary(dark_?"#8CCCF2":"#1E698D"),
        highlight(dark_?"#FFC46B":"#9A4100"),quiet(dark_?"#8F848F":"#897B8F");
    auto* curve=line(profile_,primary);
    auto display=[&](double power){return db_->isChecked()?std::max(-80.,relativeDb(power)):power;};
    QVector<double> y; y.reserve(d.profileY.size());for(double p:d.profileY)y.append(display(p));
    curve->setData(d.profileX,y,true);
    const double extent=d.profileX.isEmpty()?1.:std::max(.000001,d.profileX.back());
    const double range=std::max(.000001,std::isfinite(d.request.radiusArcmin)?d.request.radiusArcmin:1.);
    const auto ring=[&](double radius,const QColor& color,bool dashed){
        if(radius>1.45*range)return;
        // Preserve the parametric vertex order for the closed sky-plane curve.
        line(sky_,color,dashed)->setStableSource(121,[radius](std::size_t i){
            const double t=2.*pi*i/120.;
            return rt4plot::Point{radius*std::sin(t),radius*std::cos(t)};
        },false);
    };
    if(d.features.fwhm){
        const double diameter=*d.features.fwhm*arcminutes;
        beamText_->setText(tr("FWHM %1′ · tapered annular aperture · shared theoretical illumination").arg(diameter,0,'g',6));
        const double half=diameter/2.;
        line(profile_,quiet,true)->setData({half,half},{display(0.),display(.5)},true);
        ring(half,primary,false);
    }else beamText_->clear();
    QVector<double> nx,ny,px,py;
    for(double n:d.features.nulls)if(n*arcminutes<=extent){
        nx.append(n*arcminutes);ny.append(display(0.));
    }
    for(const auto peak:d.features.peaks){
        const double radius=peak.theta*arcminutes;
        if(radius<=extent){px.append(radius);py.append(display(peak.power) );}
        ring(radius,quiet,true);
    }
    dots(profile_,quiet,5)->setData(nx,ny);
    dots(profile_,primary,6)->setData(px,py);
    QVector<double> radialX,radialY,skyX,skyY;
    for(const auto& c:d.candidates){
        const double arc=c.geometry.separation*arcminutes;
        if(c.power){radialX.append(arc);radialY.append(display(*c.power));}
        if(c.geometry.positionAngle || arc==0.){
            const double pa=c.geometry.positionAngle.value_or(0.);
            skyX.append(arc*std::sin(pa));skyY.append(arc*std::cos(pa));
        }
    }
    dots(profile_,secondary,7)->setData(radialX,radialY);
    dots(sky_,secondary,7)->setData(skyX,skyY);
    dots(sky_,primary,10)->setData({0.},{0.});
    if(d.displaced){
        const auto& s=d.request.scenario;
        const double pa=s.positionAngleDeg*radians;
        line(sky_,highlight,true)->setData({0.,s.offsetArcmin*std::sin(pa)},{0.,s.offsetArcmin*std::cos(pa)});
    }
    if(d.request.scenario.errorEnabled && d.request.scenario.errorArcmin>0.)
        ring(d.request.scenario.errorArcmin,highlight,true);
    if(d.request.scenario.off)if(const auto g=sidelobe::geometry(d.request.center,*d.request.scenario.off);g && g->positionAngle){
        const double arc=g->separation*arcminutes;
        dots(sky_,highlight,9)->setData({arc*std::sin(*g->positionAngle)},{arc*std::cos(*g->positionAngle)});
    }
    dots(profile_,highlight,11);dots(sky_,highlight,12);
    if(reset){
        profile_->xAxis->setRange(0.,extent);
        profile_->yAxis->setRange(db_->isChecked()?-83.:-.025,db_->isChecked()?3.:1.05);
        const QRect area=sky_->axisRect()->rect();
        const double aspect=area.width()>0 && area.height()>0
            ? double(area.width())/area.height():1.;
        const double x=range*1.07*std::max(1.,aspect);
        const double y=range*1.07*std::max(1.,1./aspect);
        sky_->xAxis->setRange(-x,x);
        sky_->yAxis->setRange(-y,y);
    }
    profile_->replot();sky_->replot();
    if(candidate()){
        // Restore the selection overlay after changing display units or palette.
        const auto* c=candidate();
        const double arc=c->geometry.separation*arcminutes;
        if(c->power)profile_->graph(profile_->graphCount()-1)->setData({arc},{display(*c->power)});
        if(c->geometry.positionAngle || arc==0.){
            const double pa=c->geometry.positionAngle.value_or(0.);
            sky_->graph(sky_->graphCount()-1)->setData({arc*std::sin(pa)},{arc*std::cos(pa)});
        }
    }
}
void SidelobeAnalysisWidget::showScenario()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Theoretical beam and pointing scenarios"));
    auto* form=new QFormLayout(&dialog);
    auto* accuracy=label(tr("The 32 m / 3.2 m aperture and quadratic taper are a shared theoretical model. "
        "Source coordinates show nominal geometry. Enter only documented OFF coordinates and switching metadata."),&dialog);
    form->addRow(accuracy);
    const auto add=[&](const QString& name,double minimum,double maximum,double value){
        auto* input=field(&dialog,minimum,maximum,numeric(value,16));form->addRow(name,input);return input;
    };
    auto* diameter=add(tr("Primary diameter (m)"),.1,1000.,beam_.diameterM);
    auto* obstruction=add(tr("Obstruction diameter (m)"),0.,999.,beam_.obstructionRatio*beam_.diameterM);
    auto* taper=add(tr("Quadratic field taper β"),0.,1.,beam_.taper);
    auto* offsetRadius=add(tr("Directional offset (arcmin)"),0.,10800.,scenario_.offsetArcmin);
    offsetRadius->setObjectName("sidelobeOffset");
    auto* offsetAngle=add(tr("Offset PA east of north (°)"),-360.,360.,scenario_.positionAngleDeg);
    auto* bound=new QCheckBox(tr("Evaluate user-supplied radial pointing bounds"),&dialog);
    bound->setObjectName("sidelobeBoundEnabled");
    bound->setChecked(scenario_.errorEnabled);form->addRow(bound);
    auto* uncertainty=add(tr("Radial bound (arcmin)"),0.,10800.,scenario_.errorArcmin);
    uncertainty->setObjectName("sidelobeBound");
    auto* mode=new QComboBox(&dialog);
    mode->setObjectName("sidelobeObservingMode");
    mode->addItems({tr("Unverified"),tr("Confirmed linear ON minus OFF"),tr("Confirmed SALSA frequency-switch fold")});
    mode->setCurrentIndex(int(scenario_.mode));form->addRow(tr("Observing scenario"),mode);
    auto* offRa=field(&dialog,0.,360.,scenario_.off?numeric(scenario_.off->raDeg,16):QString{});
    auto* offDec=field(&dialog,-90.,90.,scenario_.off?numeric(scenario_.off->decDeg,16):QString{});
    offRa->setObjectName("sidelobeOffRa");offDec->setObjectName("sidelobeOffDec");
    auto* offFrame=new QComboBox(&dialog);
    offFrame->setObjectName("sidelobeOffFrame");
    for(auto f:{Frame::Unknown,Frame::CatalogueJ2000,Frame::Icrs,Frame::Fk5J2000})offFrame->addItem(frameName(f),int(f));
    if(scenario_.off)offFrame->setCurrentIndex(offFrame->findData(int(scenario_.off->frame)));
    form->addRow(tr("OFF RA (°)"),offRa);form->addRow(tr("OFF Dec (°)"),offDec);form->addRow(tr("OFF frame"),offFrame);
    auto* throwMHz=add(tr("Documented phase separation (MHz)"),0.,100000.,scenario_.switchThrowMHz);
    throwMHz->setObjectName("sidelobePhaseSeparation");
    const auto enableMode=[&]{
        const bool onOff=mode->currentIndex()==1;
        offRa->setEnabled(onOff);offDec->setEnabled(onOff);offFrame->setEnabled(onOff);
        throwMHz->setEnabled(mode->currentIndex()==2);
    };
    enableMode();connect(mode,&QComboBox::currentIndexChanged,&dialog,enableMode);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
    form->addRow(buttons);connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        const double primary=read(diameter), secondary=read(obstruction), taperValue=read(taper);
        Scenario s;
        s.offsetArcmin=read(offsetRadius);s.positionAngleDeg=read(offsetAngle);s.errorEnabled=bound->isChecked();
        s.errorArcmin=read(uncertainty);s.mode=Scenario::Mode(mode->currentIndex());
        s.switchThrowMHz=s.mode==Scenario::SalsaFold?read(throwMHz):0.;
        if(s.mode==Scenario::OnMinusOff)s.off=Direction{read(offRa),read(offDec),Frame(offFrame->currentData().toInt())};
        if(!(primary>secondary) || !std::isfinite(taperValue) || !std::isfinite(s.offsetArcmin) ||
           !std::isfinite(s.positionAngleDeg) || !std::isfinite(s.errorArcmin) ||
           (s.offsetArcmin>0. && std::abs(read(dec_))==90.) ||
           (s.mode==Scenario::SalsaFold && !(s.switchThrowMHz>0.)) ||
           (s.off && (!s.off->valid() || s.off->frame==Frame::Unknown || s.off->frame!=Frame(frame_->currentData().toInt())))){
            QMessageBox::warning(&dialog,tr("Incomplete scenario"),
                tr("Check the aperture dimensions, pointing parameters and observing scenario. OFF coordinates must use the same documented frame as the target."));
            return;
        }
        beam_={primary,secondary/primary,taperValue};scenario_=s;dialog.accept();
    });
    if(dialog.exec()==QDialog::Accepted)changeRequest();
}
void SidelobeAnalysisWidget::selectSpectrum()
{
    if(!candidate() || pending_)return;
    const auto path=QFileDialog::getOpenFileName(this,tr("Open spectrum associated with selected candidate"),directory_,
        tr("Spectral observations (*.fits *.fit *.avr);;All files (*)"));
    if(!path.isEmpty())loadLocalSpectrum(path);
}
void SidelobeAnalysisWidget::loadLocalSpectrum(const QString& path)
{
    const auto* c=candidate();
    if(worker_ || !c || pending_ || timer_->isActive() || path.isEmpty())return;
    const auto id=c->objectId;
    const auto token=revision_.load();
    const auto readSpectrum=[this,path,id,token]{
        auto spectrum=std::make_shared<Observation>(observation_io::read(std::filesystem::u8path(path.toStdString())));
        return [this,id,spectrum,token]{
            if(token!=revision_.load())return;
            comparisonObject_=id;comparison_=std::make_unique<Observation>(std::move(*spectrum));
            updateSpectra();
        };
    };
    if(observation_io::supportsParallelReads())run(readSpectrum);
    else {
        try{readSpectrum()();}
        catch(const std::exception& e){status_->setText(QString::fromUtf8(e.what()));}
    }
}
void SidelobeAnalysisWidget::updateSpectra()
{
    const auto* o=target();
    const auto* c=candidate();
    const auto* b=c && c->objectId==comparisonObject_?comparison_.get():nullptr;
    const auto pol=std::size_t(std::max(0,pol_->currentIndex()));
    const auto draw=[&](rt4plot::Chart* plot,const Observation* observation,const QString& role){
        plot->clearGraphs();
        plot->xAxis->setLabel(role+tr(" native velocity (km/s)"));
        plot->yAxis->setLabel(observation?QString::fromStdString(observation->displayUnit(pol)):QString{});
        if(observation){
            const auto velocity=observation->velocityKmPerSecond;
            const auto samples=observation->flux[pol];
            const bool ascending=VelocityGrid(velocity).ascending();
            auto* graph=line(plot,QColor(dark_?"#BEB4FF":"#594794"));
            graph->setStableSource(velocity.size(),[velocity,samples,ascending](std::size_t row){
                const auto index=ascending?row:velocity.size()-row-1;
                return rt4plot::Point{velocity[index],samples[index]};
            });
            plot->rescaleAxes();
        }
        plot->replot();
    };
    draw(targetPlot_,o,tr("Target"));draw(comparisonPlot_,b,tr("Candidate"));
    QString info=o?tr("Target %1 · %2").arg(QString::fromStdString(o->source),QString::fromStdString(o->isoTime)):QString{};
    if(o && b){
        info+=tr("    |    User-associated %1 · %2 · %3 d from target")
            .arg(QString::fromStdString(b->source),QString::fromStdString(b->isoTime),numeric(b->mjd-o->mjd));
        if(transitionAt(b->restFrequencyMHz)!=transitionAt(o->restFrequencyMHz))
            info+=tr(" · Declared transitions differ");
        info+=tr(" · Native axes are independent; Doppler alignment is unverified.");
    }else if(o)info+=tr(" · Select a candidate and open a local spectrum to compare independent native grids.");
    spectrumText_->setText(info);
}
void SidelobeAnalysisWidget::chooseExports()
{
    if(!diagnostic_ || !export_->isEnabled())return;
    const auto path=[&](const char* name){return QDir(directory_).filePath(name).toStdString();};
    const auto paths=chooseGroupedExportPaths(this,tr("Export Sidelobe Analysis"),
        {{tr("Candidates (CSV)"),path("sidelobe-candidates.csv")},{tr("Diagnostic (JSON)"),path("sidelobe-diagnostic.json")},
         {tr("Beam profile (PNG)"),path("sidelobe-beam.png")},{tr("Sky plane (PNG)"),path("sidelobe-sky.png")}});
    if(!paths)return;
    QStringList names;for(const auto& p:*paths)names.append(QString::fromStdString(p));
    if(writeDiagnostic(names))showExportComplete(this,*paths);
}
bool SidelobeAnalysisWidget::writeDiagnostic(const QStringList& paths)
{
    if(paths.size()!=4 || !diagnostic_ || !export_->isEnabled())return false;
    const auto snapshot=diagnostic_;
    auto document=report(*snapshot);
    if(const auto* chosen=candidate();chosen && comparison_ && chosen->objectId==comparisonObject_){
        const auto& o=*comparison_;
        const auto t=targetMetadata(o);
        document.insert("local_comparison",QJsonObject{{"associated_catalogue_object",comparisonObject_},
            {"identity_authority","user-selected local file"},{"designation",t.name},{"path",t.path},{"utc",t.epoch},
            {"mjd",t.mjd},{"candidate_minus_target_days",t.mjd-snapshot->request.target.mjd},
            {"rest_mhz",o.restFrequencyMHz},{"polarization_index",pol_->currentIndex()},
            {"intensity_unit",QString::fromStdString(o.displayUnit(std::size_t(pol_->currentIndex())))},
            {"velocity_alignment","independent native grids; direction-dependent alignment unverified"}});
    }
    std::vector<std::string> files;
    for(const auto& path:paths)files.push_back(path.toStdString());
    return writeGroupedExports(this,files,[&](std::size_t i,const std::string& path){
        const auto destination=std::filesystem::u8path(path);
        const auto protectedInput=[&](const std::string& input){
            if(input.empty())return false;
            std::error_code ec;
            return std::filesystem::equivalent(destination,std::filesystem::u8path(input),ec);
        };
        if(protectedInput(cataloguePath_.toStdString()) || (comparison_ && protectedInput(comparison_->absolutePath)) ||
           std::any_of(data_.observations().begin(),data_.observations().end(),[&](const auto& o){return protectedInput(o.absolutePath);}))
            throw std::runtime_error("Choose a destination outside the active inputs and catalogue.");
        QSaveFile out(QString::fromStdString(path));
        if(!out.open(QIODevice::WriteOnly))throw std::runtime_error(out.errorString().toStdString());
        if(i<2){
            const auto content=i==0?candidateCsv(*snapshot,data_.getCsvSeparator()):QJsonDocument(document).toJson();
            if(out.write(content)!=content.size())throw std::runtime_error(out.errorString().toStdString());
        }else{
            auto* plot=i==2?profile_:sky_;
            const auto dimensions=plot->size().expandedTo(QSize(560,380));
            if(!plot->renderImage(dimensions,plot->devicePixelRatioF()).save(&out,"PNG"))
                throw std::runtime_error("Could not encode the plot PNG.");
        }
        if(!out.commit())throw std::runtime_error(out.errorString().toStdString());
    });
}
