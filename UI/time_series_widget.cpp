#include "scientific_stroke.h"
#include "UI/plot_backend_choice.h"
#include "time_series_widget.h"
#include "heat_map_widget.h"
#include "light_curve_plot.h"
#include "export_destination.h"
#include "custom_ui_elements.h"
#include "action_icon.h"
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QSplitter>
#include <QHeaderView>
#include <QAbstractTableModel>
#include <QFileInfo>
#include <QFileDialog>
#include <QMessageBox>
#include <QToolTip>
#include <QHelpEvent>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>
#include <QElapsedTimer>
#include <cmath>
#include <numeric>

namespace ts=time_series;
namespace {
QString num(double v,int digits=12){return std::isfinite(v)?QString::number(v,'g',digits):QStringLiteral("Unavailable");}
double read(QLineEdit* input)
{
    bool ok=false;double value=QLocale::c().toDouble(input->text(),&ok);
    if(!ok||!std::isfinite(value))throw std::invalid_argument("Enter finite numerical parameters.");
    return value;
}
QLineEdit* numberEdit(QWidget* parent,double value,const char* name)
{
    auto* edit=new QLineEdit(QString::number(value,'g',17),parent);edit->setObjectName(name);return edit;
}
void setupPlot(rt4plot::Chart* plot,const QString& x,const QString& y)
{
    plot->setMinimumHeight(100);plot->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    plot->setBackground(Qt::transparent);
    plot->xAxis->setLabel(x);plot->yAxis->setLabel(y);
    plot->setCursor(Qt::CrossCursor);plot->setFocusPolicy(Qt::StrongFocus);
    plot->axisRect()->setMinimumMargins(QMargins(55,8,12,32));
    plot->addGraph();
}
}
class TimeSeriesWidget::Peaks : public QAbstractTableModel
{
public:
    using QAbstractTableModel::QAbstractTableModel;
    const ts::Result* data_=nullptr;
    void publish(const ts::Result* result){beginResetModel();data_=result;endResetModel();}
    int rowCount(const QModelIndex& parent={}) const override {return parent.isValid()||!data_?0:int(data_->peaks.size());}
    int columnCount(const QModelIndex& parent={}) const override{return parent.isValid()?0:4;}
    QVariant headerData(int section,Qt::Orientation orientation,int role) const override {
        if(role!=Qt::DisplayRole||orientation!=Qt::Horizontal)return {};
        return QStringList{"P (d)","f (d⁻¹)","Power","FAP"}.value(section);
    }
    QVariant data(const QModelIndex& index,int role) const override {
        if(role==Qt::TextAlignmentRole)return int(Qt::AlignRight|Qt::AlignVCenter);
        if((role!=Qt::DisplayRole&&role!=Qt::ToolTipRole)||!index.isValid()||!data_)return {};
        const auto& trial=data_->trials[data_->peaks[index.row()]];
        double values[]={1/trial.frequency,trial.frequency,trial.power,trial.fap};
        const double value=values[index.column()];
        if(role==Qt::ToolTipRole)return num(value,17);
        // Scientific notation keeps tiny FAPs readable in compact columns.
        if(std::isfinite(value)&&value!=0&&std::abs(value)<1e-4)
            return QString::number(value,'e',2);
        return num(value,4);
    }
};

TimeSeriesWidget::TimeSeriesWidget(std::shared_ptr<const ts::Snapshot> source,
        QString label,QString sourceLabel,spectral_container* dataset,QThreadPool* pool,unsigned number,QWidget* parent,rt4plot::ResourceManager* resources)
    : QWidget(parent), source_(std::move(source)),label_(std::move(label)),sourceLabel_(std::move(sourceLabel)),dataset_(dataset),pool_(pool),number_(number)
{
    setObjectName("timeSeriesAnalysis");
    auto* outer=new QVBoxLayout(this);outer->setContentsMargins(4,4,4,4);outer->setSpacing(4);
    analysisTitle=new QLabel(label_+tr(" · Unit: ")+QString::fromStdString(source_->unit()),this);
    if (source_->amplitudeUnits().mixed()) analysisTitle->setText(analysisTitle->text()+QStringLiteral(" — ")+QString::fromStdString(source_->amplitudeUnits().warning()));
    analysisTitle->setToolTip(sourceLabel_);
    analysisTitle->setProperty("textRole","title");analysisTitle->setWordWrap(true);outer->addWidget(analysisTitle);
    auto* split=new QSplitter(Qt::Horizontal,this);split->setObjectName("analysisSplitter");outer->addWidget(split,1);
    auto* controlTabs=new QTabWidget(split);controlTabs->setObjectName("analysisControlTabs");
    auto* scroll=new QScrollArea(controlTabs);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);
    scroll->setObjectName("analysisScroll");scroll->viewport()->setObjectName("analysisViewport");
    controlTabs->addTab(scroll,tr("Search"));
    auto* controls=new QWidget(scroll);controls->setObjectName("analysisControls");controls->setAttribute(Qt::WA_StyledBackground);auto* left=new QVBoxLayout(controls);left->setContentsMargins(6,4,6,4);left->setSpacing(5);scroll->setWidget(controls);
    controlTabs->setMinimumWidth(300);controlTabs->setMaximumWidth(420);
    auto heading=[](QVBoxLayout* layout,const QString& text){auto* l=new QLabel(text);l->setProperty("textRole","section");layout->addWidget(l);};
    heading(left,tr("Search parameters"));
    auto* form=new QFormLayout;form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);form->setSpacing(4);left->addLayout(form);
    double lo=std::numeric_limits<double>::infinity(),hi=-lo;
    for (std::size_t i=0; i<source_->size(); ++i) {
        const double mjd=source_->sample(i).mjd;
        if (std::isfinite(mjd)) {lo=std::min(lo,mjd);hi=std::max(hi,mjd);}
    }
    if(!std::isfinite(lo))lo=hi=0;
    epochMin=numberEdit(controls,lo,"epochMin");epochMax=numberEdit(controls,hi,"epochMax");
    periodMin=numberEdit(controls,1,"minimumPeriod");periodMax=numberEdit(controls,100,"maximumPeriod");samplesPerPeak=numberEdit(controls,5,"samplesPerPeak");
    weighted=new QCheckBox(tr("Weighted (inverse variance)"),controls);weighted->setChecked(true);weighted->setObjectName("weightedAnalysis");
    calibration=new QCheckBox(tr("Include relative calibration uncertainty"),controls);calibration->setObjectName("relativeCalibration");
    calibrationPercent=numberEdit(controls,10,"calibrationPercent");calibrationPercent->setEnabled(false);
    for(auto pair:{std::pair<QString,QWidget*>{tr("Epoch min (MJD)"),epochMin},{tr("Epoch max (MJD)"),epochMax},
            {tr("Min period (d)"),periodMin},{tr("Max period (d)"),periodMax},{tr("Samples / peak"),samplesPerPeak}})
        form->addRow(pair.first,pair.second);
    form->addRow(weighted);form->addRow(calibration);form->addRow(tr("Calibration (%)"),calibrationPercent);
    if (!source_->hasUncertainty()) {
        auto* reason = new QLabel(tr("Measurement uncertainties are unavailable for this observable. Unweighted analysis is used."),controls);
        reason->setWordWrap(true);
        reason->setProperty("textRole","secondary");
        form->addRow(reason);
        weighted->setChecked(false);
        for (QWidget* field : {static_cast<QWidget*>(weighted),static_cast<QWidget*>(calibration),static_cast<QWidget*>(calibrationPercent)}) {
            field->setEnabled(false);
            field->setToolTip(reason->text());
        }
    }
    try{auto bounds=ts::suggestedPeriods(ts::prepare(source_,selection()));periodMin->setText(num(bounds.first,17));periodMax->setText(num(bounds.second,17));}catch(const std::exception&){}
    heading(left,tr("Sampling and grid"));
    sampleStatistics=new QLabel(controls);sampleStatistics->setObjectName("sampleStatistics");sampleStatistics->setWordWrap(true);left->addWidget(sampleStatistics);
    gridInfo=new QLabel(controls);gridInfo->setWordWrap(true);left->addWidget(gridInfo);
    auto* buttons=new QHBoxLayout;buttons->setSpacing(5);computeButton=new QPushButton(tr("Compute"),this);computeButton->setObjectName("computePeriodogram");computeButton->setProperty("buttonRole","primary");
    cancelButton=new QPushButton(tr("Cancel"),this);cancelButton->setObjectName("cancelPeriodogram");buttons->addWidget(computeButton);buttons->addWidget(cancelButton);
    progressBar=new QProgressBar(this);progressBar->setRange(0,100);progressBar->setValue(0);progressBar->setFixedWidth(96);
    buttons->addWidget(progressBar);
    buttons->addStretch();
    status=new QLabel(tr("Ready to compute"),this);status->setWordWrap(true);status->setObjectName("analysisStatus");status->setProperty("textRole","section");
    outer->insertLayout(1,buttons);outer->insertWidget(2,status);
    auto* method=new QLabel(tr("Baluev FAP: independent Gaussian noise, 0–fmax. Not proof of astrophysical periodicity."),controls);
    method->setProperty("textRole","secondary");method->setWordWrap(true);left->addWidget(method);left->addStretch();
    auto* detailScroll=new QScrollArea(controlTabs);detailScroll->setWidgetResizable(true);detailScroll->setFrameShape(QFrame::NoFrame);
    detailScroll->setObjectName("analysisScroll");detailScroll->viewport()->setObjectName("analysisViewport");
    auto* details=new QWidget(detailScroll);details->setObjectName("analysisControls");details->setAttribute(Qt::WA_StyledBackground);
    detailScroll->setWidget(details);controlTabs->addTab(detailScroll,tr("Peaks / fold"));
    auto* detailLayout=new QVBoxLayout(details);detailLayout->setContentsMargins(6,4,6,4);detailLayout->setSpacing(5);
    heading(detailLayout,tr("Detected peaks"));
    peakTable=new QTableView(details);peakTable->setObjectName("periodogramPeaks");peakModel_=new Peaks(peakTable);peakTable->setModel(peakModel_);
    peakTable->setSelectionBehavior(QAbstractItemView::SelectRows);peakTable->setSelectionMode(QAbstractItemView::SingleSelection);
    peakTable->setShowGrid(false);peakTable->setAlternatingRowColors(true);peakTable->verticalHeader()->setDefaultSectionSize(24);peakTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);peakTable->verticalHeader()->setVisible(false);peakTable->setMinimumHeight(95);peakTable->setMaximumHeight(165);detailLayout->addWidget(peakTable);
    heading(detailLayout,tr("Phase folding"));
    auto* foldForm=new QFormLayout;foldForm->setSpacing(4);selectedPeriod=numberEdit(details,1,"selectedPeriod");referenceMjd=numberEdit(details,lo,"referenceMjd");
    foldForm->addRow(tr("Selected P (d)"),selectedPeriod);foldForm->addRow(tr("Reference MJD"),referenceMjd);detailLayout->addLayout(foldForm);
    referenceAnchor_=lo;
    auto* offsetRow=new QHBoxLayout;
    phaseOffset=new QSlider(Qt::Horizontal,details);phaseOffset->setObjectName("phaseOffset");
    phaseOffset->setRange(0,1000);phaseOffset->setSingleStep(1);phaseOffset->setPageStep(50);
    phaseOffset->setAccessibleName(tr("Phase offset (cycles)"));
    phaseOffsetLabel=new QLabel(tr("0.000"),details);phaseOffsetLabel->setObjectName("phaseOffsetValue");
    resetPhaseOffset=new QPushButton(tr("Reset"),details);resetPhaseOffset->setObjectName("resetPhaseOffset");
    resetPhaseOffset->setToolTip(tr("Restore the reference MJD anchor (zero phase offset)"));
    offsetRow->addWidget(phaseOffset,1);offsetRow->addWidget(phaseOffsetLabel);offsetRow->addWidget(resetPhaseOffset);
    foldForm->addRow(tr("Phase offset"),offsetRow);
    phaseOffset->setToolTip(tr("Shift reference MJD from the anchor by up to one selected period. Editing Reference MJD sets a new anchor."));
    peakInfo=new QLabel(details);peakInfo->setWordWrap(true);
    weightedWindow=new QCheckBox(tr("Weighted spectral window"),details);
    twoCycles=new QCheckBox(tr("Two phase cycles"),details);
    normalizeEachCycle=new QCheckBox(tr("Normalize each cycle (min–max)"),details);
    normalizeEachCycle->setObjectName("normalizeEachCycle");
    normalizeEachCycle->setToolTip(tr("Use observed extrema in each cycle before phase offset. Errors treat the extrema as fixed."));
    cycleSummary=new QLabel(details);
    cycleSummary->setWordWrap(true);
    cycleSummary->hide();
    markers=new QCheckBox(tr("Markers"),details);markers->setChecked(true);
    errorBars=new QCheckBox(tr("Error bars"),details);errorBars->setChecked(source_->hasUncertainty());errorBars->setEnabled(source_->hasUncertainty());
    modelOverlay=new QCheckBox(tr("Fitted GLS model"),details);modelOverlay->setChecked(true);
    detailLayout->addWidget(twoCycles);
    detailLayout->addWidget(normalizeEachCycle);
    detailLayout->addWidget(cycleSummary);
    detailLayout->addWidget(peakInfo);
    detailLayout->addWidget(weightedWindow);
    auto* checkRow=new QHBoxLayout;checkRow->addWidget(markers);checkRow->addWidget(errorBars);detailLayout->addLayout(checkRow);detailLayout->addWidget(modelOverlay);
    heading(detailLayout,tr("Export"));
    auto addExport=[&](QString text,auto fn){auto* button=new QPushButton(text,details);button->setProperty("analysisIcon","file-output");connect(button,&QPushButton::clicked,this,fn);detailLayout->addWidget(button);exports_.push_back(button);};
    addExport(tr("Periodogram table"),&TimeSeriesWidget::exportPeriodogram);addExport(tr("Spectral window table"),&TimeSeriesWidget::exportWindow);addExport(tr("Phase-folded data table"),&TimeSeriesWidget::exportFolded);
    auto* zoom=new QToolButton(this);zoom->setText(tr("Reset zoom"));zoom->setToolTip(tr("Reset zoom"));zoom->setAccessibleName(tr("Reset zoom"));zoom->setProperty("analysisIcon","maximize");connect(zoom,&QToolButton::clicked,this,&TimeSeriesWidget::resetZoom);buttons->addWidget(zoom);
    logarithmicX=new QCheckBox(tr("Logarithmic X scale"),this);logarithmicX->setObjectName("logarithmicXScale");buttons->addWidget(logarithmicX);
    connect(logarithmicX,&QCheckBox::toggled,this,&TimeSeriesWidget::setLogarithmicX);
    auto* png=new QPushButton(tr("Export plots as PNG"),details);png->setObjectName("exportAnalysisPng");png->setProperty("analysisIcon","save");detailLayout->addWidget(png);
    connect(png,&QPushButton::clicked,this,[this]{
        auto path=chooseExportPath(this,exportPath("plots.png").toStdString());
        if(!path)return;
        const auto size=periodogram->parentWidget()->size();
        const double dpr=std::max(2.,devicePixelRatioF());
        QImage image(QSize(qRound(size.width()*dpr),qRound(size.height()*dpr)),QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);image.setDotsPerMeterX(qRound(96*dpr/.0254));image.setDotsPerMeterY(image.dotsPerMeterX());
        image.fill(dark_?QColor("#1a1a1a"):QColor("#fffdfd"));
        QPainter painter(&image);
        for(auto* chart:{periodogram,spectralWindow,phasePlot}){
            painter.save();painter.translate(chart->pos());chart->renderToPainter(painter,chart->size(),dpr);painter.restore();
        }
        painter.end();
        if (!image.save(QString::fromStdString(*path)))
            QMessageBox::warning(this, tr("Export error"), tr("Could not save PNG."));
        else if (automaticExportDestination())
            showExportComplete(this, {*path});
    });
    detailLayout->addStretch();split->addWidget(controlTabs);
    auto* plots=new QSplitter(Qt::Vertical,split);plots->setObjectName("analysisSplitter");split->addWidget(plots);split->setStretchFactor(1,1);split->setSizes({320,900});
    periodogram=new LightCurvePlot(plots,resources,nullptr,applicationPlotBackend());spectralWindow=new LightCurvePlot(plots,resources,nullptr,applicationPlotBackend());phasePlot=new LightCurvePlot(plots,resources,nullptr,applicationPlotBackend());
    periodogram->host()->setDiagnosticName(tr("Periodogram (analysis %1)").arg(number));spectralWindow->host()->setDiagnosticName(tr("Spectral window (analysis %1)").arg(number));phasePlot->host()->setDiagnosticName(tr("Phase-folded light curve (analysis %1)").arg(number));
    setupPlot(periodogram,tr("Period (days)"),tr("GLS power"));
    periodogram->setAccessibleName(tr("Periodogram — standard GLS power"));
    setupPlot(spectralWindow,tr("Period (days)"),tr("Window"));
    spectralWindow->setAccessibleName(tr("Spectral sampling window"));
    setupPlot(phasePlot,tr("Phase"),tr("%1 (%2)").arg(QString::fromUtf8(source_->observable().title)).arg(QString::fromStdString(source_->unit())));
    phasePlot->setAccessibleName(tr("Phase-folded light curve — %1").arg(QString::fromStdString(source_->unit())));
    for(auto* p:{periodogram,spectralWindow,phasePlot}){p->installEventFilter(this);p->setMouseTracking(true);}
    plots->setContentsMargins(4,2,4,2);
    plots->setHandleWidth(6);
    for(auto* plot:{periodogram,spectralWindow,phasePlot})plot->axisRect()->setMinimumMargins(QMargins(55,10,14,36));
    rt4plot::Chart::shareHorizontalMargins({periodogram,spectralWindow,phasePlot});
    plots->setSizes({260,200,260});
    periodMarker_=new rt4plot::StraightLineAnnotation(periodogram);windowMarker_=new rt4plot::StraightLineAnnotation(spectralWindow);
    for(auto* item:{periodMarker_,windowMarker_})item->setVisible(false);
    for(auto& level:levels_){level=new rt4plot::StraightLineAnnotation(periodogram);level->setVisible(false);}
    phasePlot->graph(0)->setLineStyle(rt4plot::Series::Disconnected);phasePlot->addGraph();
    errors_=new rt4plot::ErrorSeries(phasePlot);errors_->setDataPlottable(phasePlot->graph(0));errors_->setWhiskerWidth(3);
    auto sync=[this](rt4plot::ChartAxis* target,rt4plot::Chart* p,const rt4plot::Range& range){if(syncing_)return;syncing_=true;target->setRange(range);p->replot(rt4plot::Chart::Queued);syncing_=false;};
    connect(periodogram->xAxis,qOverload<const rt4plot::Range&>(&rt4plot::ChartAxis::rangeChanged),this,[=](const rt4plot::Range& range){sync(spectralWindow->xAxis,spectralWindow,range);});
    connect(spectralWindow->xAxis,qOverload<const rt4plot::Range&>(&rt4plot::ChartAxis::rangeChanged),this,[=](const rt4plot::Range& range){sync(periodogram->xAxis,periodogram,range);});
    for(auto* edit:{epochMin,epochMax,periodMin,periodMax,samplesPerPeak,calibrationPercent})connect(edit,&QLineEdit::textChanged,this,&TimeSeriesWidget::parametersChanged);
    connect(weighted,&QCheckBox::toggled,this,&TimeSeriesWidget::parametersChanged);
    connect(calibration,&QCheckBox::toggled,this,[this](bool on){calibrationPercent->setEnabled(on);parametersChanged();});
    connect(computeButton,&QPushButton::clicked,this,&TimeSeriesWidget::compute);connect(cancelButton,&QPushButton::clicked,this,&TimeSeriesWidget::cancelWork);
    connect(&poll_,&QTimer::timeout,this,&TimeSeriesWidget::pollJob);poll_.setInterval(25);
    connect(peakTable->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this](const QModelIndex& index){if(currentResult()&&index.isValid())selectFrequency(result_->trials[result_->peaks[index.row()]].frequency);});
    connect(selectedPeriod,&QLineEdit::textChanged,this,[this]{syncPhaseReference();updateFold();});
    connect(referenceMjd,&QLineEdit::textChanged,this,&TimeSeriesWidget::manualPhaseReference);
    connect(phaseOffset,&QSlider::valueChanged,this,[this]{syncPhaseReference();updateFold();});
    connect(resetPhaseOffset,&QPushButton::clicked,this,[this]{if (phaseOffset->value()) phaseOffset->setValue(0); else {syncPhaseReference();updateFold();}});
    for(auto* check:{twoCycles,markers})connect(check,&QCheckBox::toggled,this,&TimeSeriesWidget::updateFold);
    connect(normalizeEachCycle,&QCheckBox::toggled,this,[this](bool normalized){
        modelOverlay->setEnabled(!normalized);
        cycleSummary->setVisible(normalized);
        forcePhaseYFit_=true;
        updateFold();
    });
    for(auto* check:{errorBars,modelOverlay})connect(check,&QCheckBox::toggled,this,[this]{
        forcePhaseYFit_=true;
        updateFold();
    });
    connect(weightedWindow,&QCheckBox::toggled,this,&TimeSeriesWidget::updateWindow);
    darthMode(true);parametersChanged();
}
TimeSeriesWidget::~TimeSeriesWidget(){cancelGesture();cancelWork();for(auto* plot:{periodogram,spectralWindow,phasePlot}){plot->removeEventFilter(this);delete plot;}}
ts::Selection TimeSeriesWidget::selection() const {
    ts::Selection result{read(epochMin),read(epochMax),weighted->isChecked(),calibration->isChecked(),
                         calibration->isChecked()?read(calibrationPercent)/100.:.1};
    return result;
}
void TimeSeriesWidget::parametersChanged()
{
    stale_=true;foldValid_=false;if(job_){job_->superseded=true;job_->cancel=true;}
    bool valid=false;
    try {
        auto input=ts::prepare(source_,selection());const auto& s=input.statistics;
        sampleStatistics->setText(tr("Source: %1 · In interval: %2\nInvalid/missing: %3 (%4 invalid time)\nDuplicate MJD excluded: %5\nUnique valid: %6 · Baseline: %7 d")
            .arg(s.source).arg(s.interval).arg(s.invalid).arg(s.invalidTime).arg(s.duplicates).arg(s.unique).arg(num(s.baseline)));
        auto grid=ts::makeGrid(input,read(periodMin),read(periodMax),read(samplesPerPeak));
        gridInfo->setText(tr("Period range: %1–%2 d\n%3 frequencies · %4–%5 day⁻¹\nFrequency step: %6 day⁻¹").arg(num(1/grid.maximum),num(1/grid.minimum)).arg(grid.count).arg(num(grid.minimum),num(grid.maximum),num(grid.step)));
        valid=true;
        status->setText(job_?tr("Cancelling superseded computation…"):result_?tr("Previous result (stale) — Compute to apply settings"):tr("Ready to compute"));
    }catch(const std::exception& error){gridInfo->setText(QString::fromUtf8(error.what()));status->setText(result_?tr("Previous result (stale)"):tr("Invalid or insufficient input"));}
    computeButton->setEnabled(valid&&!job_);updateButtons();
}
void TimeSeriesWidget::updateButtons()
{
    cancelButton->setEnabled(bool(job_));
    for(auto* b:exports_)b->setEnabled(currentResult());
    if(exports_.size()==3)exports_[2]->setEnabled(currentResult()&&foldValid_);
    peakTable->setEnabled(currentResult());
    normalizeEachCycle->setEnabled(currentResult());
    phaseOffset->setEnabled(currentResult());resetPhaseOffset->setEnabled(currentResult());
    weightedWindow->setEnabled(currentResult()&&result_->input.selection.weighted);
}
void TimeSeriesWidget::compute()
{
    if(job_)return;
    try {
        auto input=ts::prepare(source_,selection());auto grid=ts::makeGrid(input,read(periodMin),read(periodMax),read(samplesPerPeak));
        job_=std::make_shared<Job>();job_->count=grid.count;auto state=job_;
        stale_=true;foldValid_=false;computeButton->setEnabled(false);status->setText(result_?tr("Computing — previous result shown"):tr("Queued / computing…"));progressBar->setValue(0);updateButtons();
        setProperty("glsScanRequests", property("glsScanRequests").toULongLong()+1);
        pool_->start([state,input=std::move(input),grid]() mutable {
            try {state->result=ts::scan(std::move(input),grid,0,[state]{return state->cancel.load();},[state](std::size_t done,std::size_t){state->progress=done;});}
            catch(const std::exception& e){state->error=e.what();}
            catch(...){state->error="Unknown analysis failure.";}
            state->done.store(true,std::memory_order_release);
        });
        poll_.start();
    }catch(const std::exception& e){status->setText(QString::fromUtf8(e.what()));}
}
void TimeSeriesWidget::cancelWork(){if(job_){job_->cancel=true;status->setText(tr("Cancelling…"));}}
void TimeSeriesWidget::pollJob()
{
    if(!job_)return;
    progressBar->setValue(int(100*job_->progress.load()/job_->count));
    if(!job_->done.load(std::memory_order_acquire))return;
    auto state=std::move(job_);poll_.stop();
    if(state->result&&!state->cancel&&!state->superseded){
        peakModel_->publish(nullptr);result_=std::move(state->result);stale_=false;publish();
        status->setText(tr("Computed %1 frequencies using %2 worker(s)").arg(result_->trials.size()).arg(result_->workers));progressBar->setValue(100);computeButton->setEnabled(true);
    }else{
        bool superseded=state->superseded;parametersChanged();
        status->setText(superseded?tr("Superseded — Compute to apply settings"):state->cancel?tr("Cancelled — previous result, if any, is stale"):QString::fromStdString(state->error));
    }
    updateButtons();
}
void TimeSeriesWidget::publish()
{
    QElapsedTimer timer;timer.start();
    const auto& r=*result_;
    periodogram->graph(0)->setStableSource(r.trials.size(),[this](std::size_t i){
        const auto& t=result_->trials[result_->trials.size()-1-i];return rt4plot::Point{1/t.frequency,t.power};});
    for(std::size_t i=0;i<levels_.size();++i){auto* level=levels_[i];level->setVisible(std::isfinite(r.thresholds[i]));if(level->visible()){level->point1->setCoords(1/r.grid.maximum,r.thresholds[i]);level->point2->setCoords(1/r.grid.minimum,r.thresholds[i]);}}
    peakModel_->publish(&r);
    const auto resultUnit=QString::fromStdString(r.input.unit.empty()?"undeclared":r.input.unit);
    analysisTitle->setText(label_+tr(" · Unit: %1").arg(resultUnit));
    analysisTitle->setToolTip((sourceLabel_+"\n"+QString::fromStdString(r.input.unitDiagnostic.warning())).trimmed());
    if (r.input.unitDiagnostic.mixed())
        analysisTitle->setText(analysisTitle->text()+QStringLiteral(" — ")+QString::fromStdString(r.input.unitDiagnostic.warning()));
    normalized_.reset();
    modelPeriod_=0.;
    if(!referenceEdited_)referenceAnchor_=r.input.origin;
    weightedWindow->setChecked(false);updateWindow();
    selectFrequency(r.trials[r.peaks.front()].frequency);peakTable->selectRow(0);
    resetZoom();
    setProperty("plotPreparationMs",timer.nsecsElapsed()/1e6);
}
void TimeSeriesWidget::updateWindow()
{
    if(!currentResult())return;const auto& r=*result_;
    const bool weightedMode=r.input.selection.weighted&&weightedWindow->isChecked();
    spectralWindow->graph(0)->setStableSource(r.trials.size(),[this,weightedMode](std::size_t i){
        const auto& t=result_->trials[result_->trials.size()-1-i];return rt4plot::Point{1/t.frequency,weightedMode?t.weightedWindow:t.window};});
    spectralWindow->yAxis->setLabel(weightedMode?tr("Wtd. window"):tr("Window"));
    fitWindowY();
    spectralWindow->replot(rt4plot::Chart::Queued);
}
void TimeSeriesWidget::selectFrequency(double frequency)
{
    if(!(frequency>0)||!currentResult())return;
    QSignalBlocker block(selectedPeriod);selectedPeriod->setText(num(1/frequency,17));syncPhaseReference();updateFold();
}
void TimeSeriesWidget::syncPhaseReference()
{
    const double offset=phaseOffset->value()/1000.;
    phaseOffsetLabel->setText(QString::number(offset,'f',3));
    try {
        const double period=read(selectedPeriod);
        if (!(period>0)) return;
        const double ref=referenceAnchor_+offset*period;
        if (!std::isfinite(ref)) return;
        QSignalBlocker block(referenceMjd);
        referenceMjd->setText(num(ref,17));
    } catch (const std::exception&) {}
}

void TimeSeriesWidget::manualPhaseReference()
{
    try {
        referenceAnchor_=read(referenceMjd);
        referenceEdited_=true;
        QSignalBlocker block(phaseOffset);
        phaseOffset->setValue(0);
        phaseOffsetLabel->setText(QStringLiteral("0.000"));
    } catch (const std::exception&) {}
    updateFold();
}

void TimeSeriesWidget::bindSelection(heat_map_widget* map)
{
    map_ = map;
    connect(map, &heat_map_widget::observationSelectionChanged, this, &TimeSeriesWidget::updateSelection);
    const auto& native = map->nativeView();
    phasePlot->graph(0)->observationAt = [this,&native,generation=native.generation()](std::size_t i) {
        const auto sample = plotted_[i % plotted_.size()].sampleIndex;
        return light_curve_plot::identity(native, generation, source_->sample(result_->input.samples[sample].sourceIndex));
    };
}

void TimeSeriesWidget::updateSelection()
{
    if (!map_) return;
    const auto selected = map_->selectedObservation();
    auto* graph = phasePlot->graph(0);
    int index = selected ? phaseIndex_.value(selected->epoch,-1) : -1;
    if (index >= graph->dataCount() || (index >= 0 && graph->observationAt(index) != selected)) index = -1;
    // Highlight the repeated copy when only the second cycle is in view.
    if (index >= 0 && graph->dataCount() > int(plotted_.size()) &&
        graph->data()->at(index).key < phasePlot->xAxis->range().lower)
        index += int(plotted_.size());
    if (index != graph->selection().index) {
        graph->setSelection({index});
        phasePlot->replot();
    }
}

void TimeSeriesWidget::updateFold()
{
    if(!currentResult())return;
    const int cycles=twoCycles->isChecked()?2:1;
    const bool cyclesChanged=cycles!=fittedCycles_;
    if(cyclesChanged) {
        phasePlot->xAxis->setRange(0,cycles);
        fittedCycles_=cycles;
    }
    try{
        auto period=read(selectedPeriod),reference=read(referenceMjd);const auto& r=*result_;
        auto points=ts::fold(r.input,period,reference);
        const bool normalized=normalizeEachCycle->isChecked();
        if (normalized) {
            if (!normalized_ || normalized_->period!=period || normalized_->anchor!=referenceAnchor_)
                normalized_=ts::normalizeCycles(r.input,period,referenceAnchor_);
            const auto& n=*normalized_;
            const auto skipped=n.singletons+n.constants;
            const auto summary=tr("%1 cycles · %2 normalized · %3 unavailable (%4 singleton, %5 constant)\n"
                                  "%6 observations normalized · %7 unavailable. Incomplete sampling may distort the profile.")
                .arg(n.cycles.size()).arg(n.cycles.size()-skipped).arg(skipped).arg(n.singletons).arg(n.constants)
                .arg(n.available).arg(n.rows.size()-n.available);
            cycleSummary->setText(n.available ? summary : tr("No cycle has two distinct measurements.\n")+summary);
            points.erase(std::remove_if(points.begin(),points.end(),[&](const auto& point){
                return !std::isfinite(n.rows[point.sampleIndex].value);
            }),points.end());
        }
        const auto title=normalized ? tr("Normalized value [0–1]") :
            tr("%1 (%2)").arg(QString::fromUtf8(source_->observable().title),
                             QString::fromStdString(r.input.unit.empty()?"undeclared":r.input.unit));
        phasePlot->yAxis->setLabel(title);
        phasePlot->setAccessibleName(tr("Phase-folded light curve — %1").arg(title));
        // A phase shift changes only the coordinate transform. Reuse the
        // selected-period fit and significance until the period/result changes.
        const double f=1/period;
        const bool periodChanged=modelPeriod_!=period;
        if (periodChanged) {
            setProperty("selectedPeriodFits", property("selectedPeriodFits").toULongLong()+1);
            foldModel_=ts::fit(r.input,f);
            foldSignificance_=f>=r.grid.minimum&&f<=r.grid.maximum?ts::fap(r.input,foldModel_.power,r.grid.maximum):ts::missing;
            modelPeriod_=period;
        }
        const auto& model=foldModel_;
        std::stable_sort(points.begin(),points.end(),[](auto a,auto b){return a.phase<b.phase;});
        plotted_=std::move(points);
        const auto count=plotted_.size()*cycles;
        phasePlot->graph(0)->setStableSource(count,[this,normalized](std::size_t i){
            const auto& p=plotted_[i%plotted_.size()];
            const double y=normalized ? normalized_->rows[p.sampleIndex].value : result_->input.samples[p.sampleIndex].amplitude;
            return rt4plot::Point{p.phase+double(i/plotted_.size()),y};});
        phasePlot->graph(0)->setScatterStyle(markers->isChecked()?rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc,4):rt4plot::MarkerStyle());
        errors_->setStableSource(count,[this,normalized](std::size_t i){
            const auto index=plotted_[i%plotted_.size()].sampleIndex;
            const double e=normalized ? normalized_->rows[index].effective : result_->input.samples[index].effective;
            return rt4plot::ErrorPoint{e,e};});
        errors_->setVisible(errorBars->isChecked());
        phasePlot->graph(1)->setStableSource(!normalized&&modelOverlay->isChecked()&&std::isfinite(model.power)?cycles*256+1:0,[this,reference](std::size_t i){
            const double x=i/256.;return rt4plot::Point{x,foldModel_.evaluatePhase(x,reference)};});
        phaseIndex_.clear();
        if (map_) {
            for (std::size_t i=0; i<plotted_.size(); ++i)
                if (const auto id=phasePlot->graph(0)->observationAt(i)) phaseIndex_.insert(id->epoch,int(i));
            updateSelection();
        }
        fitPhaseY(cyclesChanged || forcePhaseYFit_);
        forcePhaseYFit_=false;
        phasePlot->replot(rt4plot::Chart::Queued);
        if (periodChanged || !periodMarker_->visible()) {
            for(auto* item:{periodMarker_,windowMarker_}){item->setVisible(true);item->point1->setCoords(period,0);item->point2->setCoords(period,1);}
            periodogram->replot(rt4plot::Chart::Queued);spectralWindow->replot(rt4plot::Chart::Queued);
        }
        const auto significance=foldSignificance_;
        peakInfo->setText(tr("Period: %1 days · Power: %2\nf: %3 day⁻¹ · Baluev FAP: %4\n10/1/0.1% powers: %5 / %6 / %7")
            .arg(num(period),num(model.power),num(f),num(significance),num(r.thresholds[0],5),num(r.thresholds[1],5),num(r.thresholds[2],5)));
        foldValid_=true;
    }catch(const std::exception& e){
        cycleSummary->clear();
        foldValid_=false;peakInfo->setText(QString::fromUtf8(e.what()));
        phasePlot->graph(0)->data()->clear();phasePlot->graph(1)->data()->clear();errors_->data()->clear();
        periodMarker_->setVisible(false);windowMarker_->setVisible(false);
        for(auto* plot:{periodogram,spectralWindow,phasePlot})plot->replot(rt4plot::Chart::Queued);
    }
    updateButtons();
}
void TimeSeriesWidget::fitPeriodogramY()
{
    light_curve_plot::Bounds bounds;
    bounds.add(periodogram->graph(0));
    for(const auto* level:levels_)
        if(level->visible()) bounds.y.add(level->point1->value());
    light_curve_plot::apply(periodogram->yAxis,bounds.y,false,light_curve_plot::Domain::Power,0,0.03,0.15);
}

void TimeSeriesWidget::fitWindowY()
{
    light_curve_plot::Bounds bounds;
    bounds.add(spectralWindow->graph(0));
    light_curve_plot::apply(spectralWindow->yAxis,bounds.y,false,light_curve_plot::Domain::Power,0,0.03,0.10);
}

void TimeSeriesWidget::fitPhaseY(bool force)
{
    light_curve_plot::Bounds bounds;
    bounds.add(phasePlot->graph(0),errors_);
    bounds.add(phasePlot->graph(1));
    if (normalizeEachCycle->isChecked()) { bounds.y.add(0); bounds.y.add(1); }
    // Follow the new envelope if the camera was automatically fitted.
    // Moving the selected period/reference shouldn't erase a manual zoom.
    const bool automatic = !phaseAutoY_ || phasePlot->yAxis->range()==*phaseAutoY_;
    if(auto range=light_curve_plot::fitted(bounds.y)) {
        if(force || automatic) phasePlot->yAxis->setRange(*range);
        phaseAutoY_=range;
    }
}

void TimeSeriesWidget::setLogarithmicX(bool enabled)
{
    cancelGesture();
    auto range=periodogram->xAxis->range();
    if(enabled && (!std::isfinite(range.lower)||!std::isfinite(range.upper)||range.lower<=0)) {
        if(result_ && !result_->trials.empty()) {
            const rt4plot::Range available(1/result_->trials.back().frequency,1/result_->trials.front().frequency);
            const double lo=std::max(available.lower,range.lower),hi=std::min(available.upper,range.upper);
            range=lo<hi && rt4plot::Range::validRange(lo,hi)?rt4plot::Range(lo,hi):available;
        } else {
            bool ok1=false,ok2=false;
            const double lo=periodMin->text().toDouble(&ok1),hi=periodMax->text().toDouble(&ok2);
            if(ok1&&ok2&&lo>0&&hi>lo&&rt4plot::Range::validRange(lo,hi))range=rt4plot::Range(lo,hi);
        }
        if(range.lower<=0||!rt4plot::Range::validRange(range)) {
            const QSignalBlocker block(logarithmicX);
            logarithmicX->setChecked(false);
            return;
        }
    }
    // Disable range forwarding during the scale transition: an axis may sanitize
    // its previous range when entering log mode. Both get the exact same range.
    syncing_=true;
    for(auto* plot:{periodogram,spectralWindow}) {
        auto* axis=plot->xAxis;
        axis->setRange(range);
        axis->setScaleType(enabled?rt4plot::ChartAxis::Logarithmic:rt4plot::ChartAxis::Linear);
        axis->setTicker(enabled?QSharedPointer<rt4plot::TickPolicy>(new rt4plot::LogTickPolicy):
                                QSharedPointer<rt4plot::TickPolicy>::create());
        axis->setRange(range);
        plot->replot(rt4plot::Chart::Queued);
    }
    syncing_=false;
}

void TimeSeriesWidget::resetZoom()
{
    if(!result_)return;
    light_curve_plot::Extent periods;
    // Include the complete frequency grid even if endpoint powers are NaN.
    periods.add(1/result_->trials.back().frequency);
    periods.add(1/result_->trials.front().frequency);
    light_curve_plot::apply(periodogram->xAxis,periods,false,light_curve_plot::Domain::Positive);
    fitPeriodogramY();
    fitWindowY();
    fittedCycles_=twoCycles->isChecked()?2:1;
    phasePlot->xAxis->setRange(0,fittedCycles_);
    fitPhaseY(true);
    for(auto* plot:{periodogram,spectralWindow,phasePlot})plot->replot(rt4plot::Chart::Queued);
}

const ts::Trial* TimeSeriesWidget::nearestPeriodTrial(double period) const
{
    if(!result_ || result_->trials.empty() || !std::isfinite(period))return nullptr;
    const auto& trials=result_->trials;
    // Search in ascending period space, not uniform frequency index space.
    const auto it=std::lower_bound(trials.rbegin(),trials.rend(),period,
        [](const ts::Trial& trial,double value){return 1/trial.frequency<value;});
    if(it==trials.rbegin())return &*it;
    if(it==trials.rend())return &trials.front();
    const auto previous=std::prev(it);
    if(logarithmicX->isChecked()) {
        const double left=std::log(period)-std::log(1/previous->frequency);
        const double right=std::log(1/it->frequency)-std::log(period);
        return left<=right?&*previous:&*it;
    }
    return period-1/previous->frequency<=1/it->frequency-period ? &*previous : &*it;
}
QString TimeSeriesWidget::exportPath(const QString& suffix) const
{
    QFileInfo base(QString::fromStdString(source_->fileName(*dataset_)));
    return base.absolutePath()+"/"+base.completeBaseName()+QString("_analysis_%1_").arg(number_)+suffix;
}
void TimeSeriesWidget::exportData(ts::ExportKind kind)
{
    if(!currentResult()||(kind==ts::ExportKind::Folded&&!foldValid_))return;
    const auto csv=dataset_->getExportFormat()==spectral_container::ExportFormat::Csv;
    const auto name=kind==ts::ExportKind::Periodogram?"periodogram":kind==ts::ExportKind::Window?"window":"folded";
    auto path=chooseExportPath(this,exportPath(QString(name)+(csv?".csv":".txt")).toStdString());if(!path)return;
    if (runDataAction(this, tr("Analysis export error"), [&] {
        ts::exportResult(*result_, kind, foldValid_ ? read(selectedPeriod) : ts::missing,
                         foldValid_ ? read(referenceMjd) : ts::missing, weightedWindow->isChecked(),
                         sourceLabel_.toStdString(), *path, csv ? dataset_->getCsvSeparator() : '\0',
                         dataset_->includesVelocityInfo(), normalizeEachCycle->isChecked() ?
                            std::optional<ts::CycleExport>{{referenceAnchor_,phaseOffset->value()/1000.}} : std::nullopt);
    }) && automaticExportDestination()) showExportComplete(this, {*path});
}
void TimeSeriesWidget::exportPeriodogram(){exportData(ts::ExportKind::Periodogram);}
void TimeSeriesWidget::exportWindow(){exportData(ts::ExportKind::Window);}
void TimeSeriesWidget::exportFolded(){exportData(ts::ExportKind::Folded);}
void TimeSeriesWidget::darthMode(bool dark)
{
    dark_=dark;
    for(auto* button:findChildren<QAbstractButton*>())if(button->property("analysisIcon").isValid())button->setIcon(actionIcon(button->property("analysisIcon").toString().toLatin1().constData(),dark));
    const QColor ink=dark?Qt::white:QColor("#514349"),line=dark?QColor("#68AFFF"):QColor("#1764B7");
    for(auto* plot:{periodogram,spectralWindow,phasePlot}){
        for(auto* axis:{plot->xAxis,plot->yAxis}){axis->setBasePen(QPen(ink));axis->setTickPen(QPen(ink));axis->setSubTickPen(QPen(ink));axis->setTickLabelColor(ink);axis->setLabelColor(ink);axis->grid()->setPen(QPen(dark?QColor("#454545"):QColor("#DDDDDD")));}
        plot->setBackground(dark?QColor("#1a1a1a"):QColor("#fffdfd"));plot->graph(0)->setPen(scientific_stroke::trace(line));
    }
    phasePlot->graph(1)->setPen(scientific_stroke::trace(dark?QColor("#FFD27E"):QColor("#A34C00"),scientific_stroke::fittedModel));
    errors_->setPen(QPen(dark?QColor("#999999"):QColor("#82737A"),scientific_stroke::errorBar));
    for(auto* marker:{periodMarker_,windowMarker_})marker->setPen(QPen(dark?QColor("#FFD27E"):QColor("#A34C00"),1,Qt::DashLine));
    const QColor palette[]={QColor("#808080"),QColor("#D18341"),QColor("#C24C72")};
    for(std::size_t i=0;i<levels_.size();++i)levels_[i]->setPen(QPen(palette[i],1,Qt::DashLine));
    for(auto* plot:{periodogram,spectralWindow,phasePlot})plot->replot();
}
void TimeSeriesWidget::cancelGesture(){if(rubber_){delete rubber_;rubber_=nullptr;}if(gesture_)gesture_->setCursor(Qt::CrossCursor);gesture_=nullptr;panning_=false;}
bool TimeSeriesWidget::eventFilter(QObject* watched,QEvent* event)
{
    auto* plot=qobject_cast<rt4plot::Chart*>(watched);if(!plot)return QWidget::eventFilter(watched,event);
    if(event->type()==QEvent::Resize) {
        // A short splitter pane may have only a few dozen pixels of
        // vertical plotting space. Keep tick labels separated without
        // changing the data or either camera.
        const auto size=static_cast<QResizeEvent*>(event)->size();
        plot->yAxis->ticker()->setTickCount(std::clamp((size.height()-48)/28,2,6));
    }
    const QRect rect=plot->axisRect()->rect();
    if(event->type()==QEvent::Wheel){
        auto* e=static_cast<QWheelEvent*>(event);const auto pos=e->position();double factor=std::pow(.85,e->angleDelta().y()/120.);
        if(rect.contains(pos.toPoint())||pos.y()>rect.bottom())plot->xAxis->scaleRange(factor,plot->xAxis->pixelToCoord(pos.x()));
        if(rect.contains(pos.toPoint())||pos.x()<rect.left())plot->yAxis->scaleRange(factor,plot->yAxis->pixelToCoord(pos.y()));
        plot->replot(rt4plot::Chart::Queued);return true;
    }
    if(event->type()==QEvent::MouseButtonPress){
        auto* e=static_cast<QMouseEvent*>(event);
        if(rect.contains(e->position().toPoint())&&(e->button()==Qt::MiddleButton||e->button()==Qt::LeftButton)){
            cancelGesture();gesture_=plot;gestureStart_=lastPan_=e->position();panning_=e->button()==Qt::MiddleButton;plot->setFocus();
            if(panning_)plot->setCursor(Qt::ClosedHandCursor);return true;
        }
    }
    if(gesture_==plot&&event->type()==QEvent::MouseMove){
        auto pos=static_cast<QMouseEvent*>(event)->position();
        if(panning_){
            auto* axis=plot->xAxis;
            const double before=axis->pixelToCoord(lastPan_.x()),after=axis->pixelToCoord(pos.x());
            const auto range=axis->range();
            if(axis->scaleType()==rt4plot::ChartAxis::Logarithmic) {
                const double factor=before/after;
                const rt4plot::Range moved(range.lower*factor,range.upper*factor);
                if(moved.lower>0&&rt4plot::Range::validRange(moved))axis->setRange(moved);
            } else axis->moveRange(before-after);
            plot->yAxis->moveRange(plot->yAxis->pixelToCoord(lastPan_.y())-plot->yAxis->pixelToCoord(pos.y()));lastPan_=pos;plot->replot(rt4plot::Chart::Queued);}
        else if(rubber_||(pos-gestureStart_).manhattanLength()>=8){if(!rubber_)rubber_=new QRubberBand(QRubberBand::Rectangle,plot);rubber_->setGeometry(QRect(gestureStart_.toPoint(),pos.toPoint()).normalized().intersected(rect));rubber_->show();}
        return true;
    }
    if(gesture_==plot&&event->type()==QEvent::MouseButtonRelease){
        auto pos=static_cast<QMouseEvent*>(event)->position();
        if(rubber_&&rubber_->width()>=10&&rubber_->height()>=10){auto box=rubber_->geometry();plot->xAxis->setRange(plot->xAxis->pixelToCoord(box.left()),plot->xAxis->pixelToCoord(box.right()));plot->yAxis->setRange(plot->yAxis->pixelToCoord(box.bottom()),plot->yAxis->pixelToCoord(box.top()));plot->replot(rt4plot::Chart::Queued);}
        else if (plot==phasePlot && map_ && !rubber_ && !panning_ && currentResult() && foldValid_ &&
                 static_cast<QMouseEvent*>(event)->button()==Qt::LeftButton &&
                 static_cast<QMouseEvent*>(event)->modifiers()==Qt::NoModifier &&
                 (pos-gestureStart_).manhattanLength()<8) {
            if (auto id=light_curve_plot::pick(*plot,pos))
                map_->selectObservation(*id);
        }
        else if(!rubber_&&!panning_&&currentResult()&&(plot==periodogram||plot==spectralWindow)){
            if(const auto* trial=nearestPeriodTrial(plot->xAxis->pixelToCoord(pos.x())))
                selectFrequency(trial->frequency);
        }
        cancelGesture();return true;
    }
    if(event->type()==QEvent::Hide||event->type()==QEvent::UngrabMouse){cancelGesture();return false;}
    if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){cancelGesture();return true;}
    if((plot==periodogram||plot==spectralWindow)&&event->type()==QEvent::ToolTip&&currentResult()){
        auto* help=static_cast<QHelpEvent*>(event);
        const auto pos=help->pos();
        if(rect.contains(pos)) {
            if(const auto* trial=nearestPeriodTrial(plot->xAxis->pixelToCoord(pos.x()))) {
                const bool weightedMode=result_->input.selection.weighted&&weightedWindow->isChecked();
                QToolTip::showText(help->globalPos(),
                    tr("Period: %1 days\nFrequency: %2 day⁻¹\nGLS power: %3 · Baluev FAP: %4\n%5: %6")
                    .arg(num(1/trial->frequency,17),num(trial->frequency,17),num(trial->power),num(trial->fap),
                         weightedMode?tr("Weighted window"):tr("Sampling window"),
                         num(weightedMode?trial->weightedWindow:trial->window)),plot);
                return true;
            }
        }
        QToolTip::hideText();return true;
    }
    if(plot==phasePlot&&event->type()==QEvent::ToolTip&&currentResult()&&foldValid_&&!plotted_.empty()){
        auto* help=static_cast<QHelpEvent*>(event);const auto pos=help->pos();double best=64;int index=-1;
        for(int i=0;i<phasePlot->graph(0)->data()->size();++i){auto p=phasePlot->graph(0)->data()->at(i);double dx=plot->xAxis->coordToPixel(p.key)-pos.x(),dy=plot->yAxis->coordToPixel(p.value)-pos.y();if(dx*dx+dy*dy<best){best=dx*dx+dy*dy;index=i;}}
        if (index>=0) {
            const auto& point=plotted_[index%plotted_.size()];
            const auto& s=result_->input.samples[point.sampleIndex];
            const auto e=source_->sample(s.sourceIndex);
            auto text=tr("Observation %1 · MJD %2\nPhase %3 · %4 %5 %6")
                .arg(e.observationNumber).arg(num(s.mjd,17),num(point.phase+double(index/plotted_.size())),QString::fromUtf8(source_->observable().title),
                    num(s.amplitude),QString::fromStdString(source_->unit(source_->amplitudeUnits(s.sourceIndex))));
            if (source_->hasUncertainty()) text+=tr("\nUncertainty %1 · Effective %2").arg(num(s.rms),num(s.effective));
            else text+=tr("\nMeasurement uncertainty unavailable");
            if (normalizeEachCycle->isChecked()) {
                const auto& row=normalized_->rows[point.sampleIndex];
                const auto& cycle=normalized_->cycles[row.cycle];
                text+=tr("\nCycle %1 · %2 accepted · min %3 · max %4\nNormalized value %5")
                    .arg(cycle.index).arg(cycle.count).arg(num(cycle.minimum),num(cycle.maximum),num(row.value));
                if (source_->hasUncertainty())
                    text+=tr("\nNormalized uncertainty %1 · Effective %2").arg(num(row.stored),num(row.effective));
            }
            if (source_->profile) {
                const auto& sel=source_->profile->selection;
                text+=sel.mode==light_curve::Selection::Mode::FullNative ? tr("\nFull native range") :
                    tr("\nRequested %1–%2 km/s").arg(num(sel.lower),num(sel.upper));
            } else text+=tr("\nRequested %1–%2 km/s").arg(num(source_->amplitude->lowerVelocity),num(source_->amplitude->upperVelocity));
            text+=tr(" · Sampled %1–%2 km/s").arg(num(e.native.minimum),num(e.native.maximum));
            QToolTip::showText(help->globalPos(),text,plot);
        }
        else QToolTip::hideText();return true;
    }
    return QWidget::eventFilter(watched,event);
}
