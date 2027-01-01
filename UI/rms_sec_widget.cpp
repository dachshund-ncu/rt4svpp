#include "scientific_stroke.h"
#include <QElapsedTimer>
#include <QSignalBlocker>
#include <QLocale>
#include <QScopeGuard>
#include <QShowEvent>
#include <QHideEvent>
#include <QInputDialog>
#include "UI/plot_backend_choice.h"
#include "decimal_year_axis.h"
#include "export_destination.h"
#include "rms_sec_widget.h"
#include "integrate_widget.h"

Rms_sec_widget::Rms_sec_widget(spectral_container * dataTable,rt4plot::ResourceManager* resources,
                               const rt4plot::DatasetView* native, std::function<rt4plot::Range()> velocityViewport)
               : dataTable(dataTable),native_(native?native:&localView_),velocityViewport_(std::move(velocityViewport))
{
    RmsVsTime=new rt4plot::Chart(RmsVsTime_w,resources,nullptr,applicationPlotBackend());tsysVsTime=new rt4plot::Chart(tsysVsTime_w,resources,nullptr,applicationPlotBackend());intVsTime=new rt4plot::Chart(intVsTime_w,resources,nullptr,applicationPlotBackend());
    spectrumOnPopupWindow=new rt4plot::Chart(spectrumOnPopupWindow_w,resources,nullptr,applicationPlotBackend());
    for(auto* chart:{RmsVsTime,tsysVsTime,intVsTime})chart->setRetainHiddenSurface(true);
    RmsVsTime->host()->setDiagnosticName(tr("RMS"));tsysVsTime->host()->setDiagnosticName(tr("Tsys"));intVsTime->host()->setDiagnosticName(tr("Integrated flux"));spectrumOnPopupWindow->host()->setDiagnosticName(tr("Diagnostic spectrum"));
    RmsXAxisLine=new rt4plot::LineAnnotation(RmsVsTime);RmsYAxisLine=new rt4plot::LineAnnotation(RmsVsTime);rmsCshLabel=new rt4plot::TextAnnotationItem(RmsVsTime);
    tsysXAxisLine=new rt4plot::LineAnnotation(tsysVsTime);tsysYAxisLine=new rt4plot::LineAnnotation(tsysVsTime);tsysCshLabel=new rt4plot::TextAnnotationItem(tsysVsTime);
    tintXAxisLine=new rt4plot::LineAnnotation(intVsTime);tintYAxisLine=new rt4plot::LineAnnotation(intVsTime);tintCshLabel=new rt4plot::TextAnnotationItem(intVsTime);
    setAttribute(Qt::WA_StyledBackground);
    setProperty("appSurface", "view");
    this->setVisible(false);
    // -- procesujemy odpowiednie rzeczy --
setUpButtons();
setUpLabels();
setUpPlottables();
placeOnGrid();
connectElementsToSlots();
setUpPopupWindow();
    integrationTimer_.setInterval(5);
    connect(&integrationTimer_,&QTimer::timeout,this,&Rms_sec_widget::pollIntegration);
    connect(integrationMode,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{
        if (integrationMode->currentIndex() == ViewportSnapshot) {
            if (!capturedViewport_) {
                captureIntegrationViewport();
                return;
            }
            showCapturedBounds();
        }
        integrationControlsChanged();
        if(isVisible())startIntegration(true);
    });
    connect(captureViewport_, &QPushButton::clicked, this, &Rms_sec_widget::captureIntegrationViewport);
    for(auto* edit:{integrationLower,integrationUpper}){
        connect(edit,&QLineEdit::textChanged,this,[this]{integrationControlsChanged();});
        connect(edit,&QLineEdit::returnPressed,this,[this]{startIntegration(true);});
    }
    integrationControlsChanged();
}

Rms_sec_widget::~Rms_sec_widget(){stopIntegration();delete RmsVsTime;delete tsysVsTime;delete intVsTime;delete spectrumOnPopupWindow;}
void Rms_sec_widget::clearData(){
    capturedViewport_.reset();
    collectIntegration->setEnabled(false);
    stopIntegration();preparedRevision_.reset();requestedRevision_.reset();displayedIntegration_.reset();integrationFailed_=false;
    selected_.reset();
    observationRows_.clear();
    if(native_==&localView_)localView_.clear();
    closePopupWindowSlot();
    indexOfTheSpectrum=0;
    updateObservationHighlights();
    for(auto* plot:{RmsVsTime,tsysVsTime,intVsTime,spectrumOnPopupWindow}){
        for(auto* graph:plot->graphs())graph->data()->clear();
        plot->collectObsolete();plot->replot();
    }
}
void Rms_sec_widget::setUpButtons()
{
    // -- rozmiary --
    recalculateIntegration->setMaximumSize(10000,10000);
    exportRmsVsTme->setMaximumSize(10000,10000);
    exportTintVsTme->setMaximumSize(10000,10000);
    exportTsysVsTme->setMaximumSize(10000,10000);
    exportAllVSTme->setMaximumSize(10000,10000);
    showSelectedSpectrum->setMaximumSize(10000,10000);
    autoscaleGraphs->setMaximumSize(10000,10000);
    recalculateIntegration->setMinimumSize(0,0);
    exportRmsVsTme->setMinimumSize(0,0);
    exportTintVsTme->setMinimumSize(0,0);
    exportTsysVsTme->setMinimumSize(0,0);
    exportAllVSTme->setMinimumSize(0,0);
    showSelectedSpectrum->setMinimumSize(0,0);
    autoscaleGraphs->setMinimumSize(0,0);
    // -- teksty --
    recalculateIntegration->setText("Recalculate integration");
    exportRmsVsTme->setText("Export rms vs time");
    exportTintVsTme->setText(tr("Export…"));
    exportTintVsTme->setAccessibleName(tr("Export integrated flux"));
    exportTintVsTme->setToolTip(tr("Export integrated flux for the displayed domain."));
    exportTsysVsTme->setText("Export Tsys vs time");
    exportAllVSTme->setText("Export all of the above");
    showSelectedSpectrum->setText("Show selected spectrum");
    closePopupWIndow->setText("Close");
    flagOnPopupWindow->setText("Flag");
    autoscaleGraphs->setText("Rescale");
    // -- text edity --
    integrationMode->addItems({tr("Full native velocity range"),tr("Manual velocity bounds")});
    if (velocityViewport_) integrationMode->addItem(tr("Captured Dynamic Spectrum viewport"));
    captureViewport_->setText(tr("Use current viewport"));
    captureViewport_->setObjectName("diagnosticUseViewport");
    captureViewport_->setToolTip(tr("Capture the Dynamic Spectrum velocity bounds for all observation times."));
    captureViewport_->setVisible(bool(velocityViewport_));
    integrationMode->setObjectName("diagnosticIntegrationMode");
    integrationLower->setObjectName("diagnosticIntegrationLower");
    integrationUpper->setObjectName("diagnosticIntegrationUpper");
    for(auto* edit:{integrationLower,integrationUpper})edit->setMinimumWidth(95);
    activeIntegration->setObjectName("activeIntegrationInterval");
    activeIntegration->setProperty("textRole","secondary");
    activeIntegration->setAlignment(Qt::AlignCenter);
    activeIntegration->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    // -- checkboxy --
    IOnRms->setChecked(true);
    VOnRms->setChecked(false);
    LHCOnRms->setChecked(false);
    RHCOnRms->setChecked(false);
    rectZoom->setChecked(true);
    showPoints->setChecked(true);
    showCross->setChecked(true);
}

void Rms_sec_widget::setUpLabels()
{
    // -- czcionka --
QFont f( "Arial", 10, QFont::Bold);
    // -- teksty labeli --
    stokesParams->setText("Stokes");
    intParamsLabel->setText("Integration parameters");
    //exportingSecLabel->setText("Exporting");
    graphParamsLabel->setText("Plot properties");
    startIntegrateLabel->setText(tr("Lower (km/s)"));
    endIntegrateLabel->setText(tr("Upper (km/s)"));
    // -- fonty --
    stokesParams->setFont(f);
    intParamsLabel->setFont(f);
    //exportingSecLabel->setFont(f);
    graphParamsLabel->setFont(f);
}

void Rms_sec_widget::setUpPlottables()
{
    // Keep crosshair painting separate from expensive graph rendering.
    // These items already exist (they are initialized in rms_sec_widget.h).
    const auto setupCrosshair = [](rt4plot::LineAnnotation* xLine,
                                   rt4plot::LineAnnotation* yLine,
                                   rt4plot::TextAnnotationItem* label) {
        xLine->setVisible(false);
        yLine->setVisible(false);
        label->setVisible(false);
    };
    setupCrosshair( RmsXAxisLine, RmsYAxisLine, rmsCshLabel);
    setupCrosshair( tsysXAxisLine, tsysYAxisLine, tsysCshLabel);
    setupCrosshair( tintXAxisLine, tintYAxisLine, tintCshLabel);
    // -- clearujemy wszystko --
    //RmsVsTime->clearItems();
    //intVsTime->clearItems();
    //tsysVsTime->clearItems();
    // -- robimy setup --
    // -- interakcje --
    RmsVsTime->setInteractions(rt4plot::Chart::Zoom | rt4plot::Chart::Select);
    RmsVsTime->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    RmsVsTime->axisRect()->setRangeZoom(Qt::Horizontal| Qt::Vertical);
    RmsVsTime->setSelectionRectMode(rt4plot::Chart::BoxZoom);
    RmsVsTime->setCursor(QCursor(Qt::CrossCursor));
    intVsTime->setInteractions(rt4plot::Chart::Zoom| rt4plot::Chart::Select);
    intVsTime->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    intVsTime->axisRect()->setRangeZoom(Qt::Horizontal| Qt::Vertical);
    intVsTime->setSelectionRectMode(rt4plot::Chart::BoxZoom);
    intVsTime->setCursor(QCursor(Qt::CrossCursor));
    tsysVsTime->setInteractions(rt4plot::Chart::Zoom| rt4plot::Chart::Select);
    tsysVsTime->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    tsysVsTime->axisRect()->setRangeZoom(Qt::Horizontal| Qt::Vertical);
    tsysVsTime->setSelectionRectMode(rt4plot::Chart::BoxZoom);
    tsysVsTime->setCursor(QCursor(Qt::CrossCursor));
    spectrumOnPopupWindow->setInteractions(rt4plot::Chart::Zoom| rt4plot::Chart::Select);
    spectrumOnPopupWindow->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    spectrumOnPopupWindow->axisRect()->setRangeZoom(Qt::Horizontal| Qt::Vertical);
    spectrumOnPopupWindow->setSelectionRectMode(rt4plot::Chart::BoxZoom);
    spectrumOnPopupWindow->setCursor(QCursor(Qt::CrossCursor));
    // -- labele --
    RmsVsTime->xAxis->setLabel("MJD");
    RmsVsTime->yAxis->setLabel("RMS");
    intVsTime->xAxis->setLabel("MJD");
    intVsTime->yAxis->setLabel("Integrated amplitude");
    tsysVsTime->xAxis->setLabel("MJD");
    tsysVsTime->yAxis->setLabel("Tsys (K)");
    spectrumOnPopupWindow->xAxis->setLabel("Velocity");
    // -- xaxis2 i yaxis2 --
    RmsVsTime->xAxis2->setVisible(true);
    RmsVsTime->yAxis2->setVisible(true);
    RmsVsTime->xAxis2->setTickLabels(false);
    RmsVsTime->yAxis2->setTickLabels(false);
    intVsTime->xAxis2->setVisible(true);
    intVsTime->yAxis2->setVisible(true);
    intVsTime->xAxis2->setTickLabels(false);
    intVsTime->yAxis2->setTickLabels(false);
    tsysVsTime->xAxis2->setVisible(true);
    tsysVsTime->yAxis2->setVisible(true);
    tsysVsTime->xAxis2->setTickLabels(false);
    tsysVsTime->yAxis2->setTickLabels(false);
    spectrumOnPopupWindow->xAxis2->setVisible(true);
    spectrumOnPopupWindow->yAxis2->setVisible(true);
    spectrumOnPopupWindow->xAxis2->setTickLabels(false);
    spectrumOnPopupWindow->yAxis2->setTickLabels(false);
    // -- legenda --
    QFont f( "Arial", 10, QFont::Bold);
    RmsVsTime->legend->setVisible(true);
    RmsVsTime->legend->setFont(f);
    RmsVsTime->legend->setTextColor(Qt::white);
    intVsTime->legend->setTextColor(Qt::white);
    RmsVsTime->legend->setBrush(QColor(255, 255, 255, 50));
    RmsVsTime->legend->setBorderPen(QPen(Qt::transparent));
    intVsTime->legend->setVisible(true);
    intVsTime->legend->setFont(f);
    intVsTime->legend->setBrush(QColor(255, 255, 255, 50));
    intVsTime->legend->setBorderPen(QPen(Qt::transparent));
    // -- connecting the axis --
    decimal_year_axis::install(RmsVsTime);
    connect(RmsVsTime->yAxis, SIGNAL(rangeChanged(rt4plot::Range)), RmsVsTime->yAxis2, SLOT(setRange(rt4plot::Range)) );
    decimal_year_axis::install(tsysVsTime);
    connect(tsysVsTime->yAxis, SIGNAL(rangeChanged(rt4plot::Range)), tsysVsTime->yAxis2, SLOT(setRange(rt4plot::Range)) );
    decimal_year_axis::install(intVsTime);
    connect(intVsTime->yAxis, SIGNAL(rangeChanged(rt4plot::Range)), intVsTime->yAxis2, SLOT(setRange(rt4plot::Range)) );
    connect(spectrumOnPopupWindow->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), spectrumOnPopupWindow->xAxis2, SLOT(setRange(rt4plot::Range)) );
    connect(spectrumOnPopupWindow->yAxis, SIGNAL(rangeChanged(rt4plot::Range)), spectrumOnPopupWindow->yAxis2, SLOT(setRange(rt4plot::Range)) );
    // -- connecting axes between each other --
    connect(RmsVsTime->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), tsysVsTime->xAxis, SLOT(setRange(rt4plot::Range)) );
    connect(RmsVsTime->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), intVsTime->xAxis, SLOT(setRange(rt4plot::Range)) );
    connect(tsysVsTime->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), RmsVsTime->xAxis, SLOT(setRange(rt4plot::Range)) );
    connect(tsysVsTime->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), intVsTime->xAxis, SLOT(setRange(rt4plot::Range)) );
    connect(intVsTime->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), RmsVsTime->xAxis, SLOT(setRange(rt4plot::Range)) );
    connect(intVsTime->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), tsysVsTime->xAxis, SLOT(setRange(rt4plot::Range)) );

    const auto syncReplot = [this](const rt4plot::Range&) {
        if(syncReplotPending_)return;
        syncReplotPending_=true;
        QTimer::singleShot(0,this,[this]{
            syncReplotPending_=false;
            for(auto* plot:{RmsVsTime,tsysVsTime,intVsTime})plot->replot(rt4plot::Chart::Queued);
        });
    };

    const auto rangeChangedSignal =
        QOverload<const rt4plot::Range&>::of(&rt4plot::ChartAxis::rangeChanged);

    connect(RmsVsTime->xAxis, rangeChangedSignal, this, syncReplot);
    connect(tsysVsTime->xAxis, rangeChangedSignal, this, syncReplot);
    connect(intVsTime->xAxis, rangeChangedSignal, this, syncReplot);


    // -- connecting crosshairs --
    QObject::connect(RmsVsTime, SIGNAL(mouseMoveSignal(QMouseEvent*)), this, SLOT(crossHairRmsVsTime(QMouseEvent*)));
    QObject::connect(tsysVsTime, SIGNAL(mouseMoveSignal(QMouseEvent*)), this, SLOT(crossHairTsysVsTime(QMouseEvent*)));
    QObject::connect(intVsTime, SIGNAL(mouseMoveSignal(QMouseEvent*)), this, SLOT(crossHairTintVsTime(QMouseEvent*)));
        // --- pens ---
    QPen penLHC(Qt::red);
    QPen penRHC(Qt::green);
    QPen penV (Qt::black); // Qt::white used in case of dark mode
    QPen penI (QColor(0,0,255)); // QColor(135,206,250)) used in case of dark mode
    QPen pensForGraphs[4] = {penI, penV, penLHC, penRHC};
    std::string names[4] = {"I", "V", "LHC", "RHC"};
    // -- selection decorator --
    // -- dodajemy graphy z polaryzacjami --
    for(int i = 0; i < 4; i++)
    {
        // -- adding graphs --
        RmsVsTime->addGraph();
        intVsTime->addGraph();
        integralErrors_[i] = new rt4plot::ErrorSeries(intVsTime);
        integralErrors_[i]->setDataPlottable(intVsTime->graph(i));
        integralErrors_[i]->setPen(QPen(pensForGraphs[i].color()));
        integralErrors_[i]->setVisible(i == 0);
        spectrumOnPopupWindow->addGraph();
        // -- setting properties --
        RmsVsTime->graph(i)->setLineStyle(rt4plot::Series::Disconnected);
        RmsVsTime->graph(i)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 4));
        intVsTime->graph(i)->setLineStyle(rt4plot::Series::Disconnected);
        intVsTime->graph(i)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 4));
        spectrumOnPopupWindow->graph(i)->setLineStyle(rt4plot::Series::Disconnected);
        spectrumOnPopupWindow->graph(i)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 4));
        // -- selected pens --
        // -- setting pens --
        RmsVsTime->graph(i)->setPen(scientific_stroke::trace(pensForGraphs[i].color()));
        intVsTime->graph(i)->setPen(scientific_stroke::trace(pensForGraphs[i].color()));
        spectrumOnPopupWindow->graph(i)->setPen(scientific_stroke::trace(pensForGraphs[i].color()));
        // -- setting visibilities --
        if (i != 0)
        {
            RmsVsTime->graph(i)->setVisible(false);
            intVsTime->graph(i)->setVisible(false);
            spectrumOnPopupWindow->graph(i)->setVisible(false);
        }
        // -- setting names --
        RmsVsTime->graph(i)->setName(names[i].c_str());
        intVsTime->graph(i)->setName(names[i].c_str());
        spectrumOnPopupWindow->graph(i)->setName(names[i].c_str());
        // ---------------------------
        // -- selection --
        spectrumOnPopupWindow->graph(i)->setSelectable(true);
    }
    // -- setup tsys vs time --
    tsysVsTime->addGraph();
    tsysVsTime->graph(0)->setLineStyle(rt4plot::Series::Disconnected);
    tsysVsTime->graph(0)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 4));
    tsysVsTime->graph(0)->setPen(scientific_stroke::trace(pensForGraphs[0].color()));
    const std::array<rt4plot::Chart*,3> plots{RmsVsTime,tsysVsTime,intVsTime};
    for(std::size_t i=0;i<plots.size();++i){
        auto* plot=plots[i];
        plot->setPointSelectionHandler([this,plot](QPointF pixel){pickObservation(*plot,pixel);});
        auto* line=new rt4plot::StraightLineAnnotation(plot);
        line->setVisible(false);
        line->setPen(scientific_stroke::trace(selectionColor_));
        selectionLines_[i]=line;
        for(auto* graph:plot->graphs()){
            graph->selectionPen=scientific_stroke::trace(selectionColor_);
            graph->selectionRadius=4.5;
        }
    }
}

void Rms_sec_widget::placeOnGrid()
{
    RmsVsTime_layout->addWidget(RmsVsTime);
    tsysVsTime_layout->addWidget(tsysVsTime);
    intVsTime_layout->addWidget(intVsTime,1);
    auto* integrationStatus = new QHBoxLayout;
    integrationStatus->addWidget(activeIntegration,1);
    collectIntegration->setText(tr("Add to Light Curve…"));
    collectIntegration->setObjectName("collectDisplayedIntegration");
    collectIntegration->setEnabled(false);
    integrationStatus->addWidget(collectIntegration);
    integrationStatus->addWidget(exportTintVsTme);
    intVsTime_layout->addLayout(integrationStatus);
    // -- grid ma szerokość 16x16 --
    // -- dodajemy trzy ploty --
    grid->addWidget(RmsVsTime_w, 0, 0, 8, 8);
    grid->addWidget(tsysVsTime_w, 8, 0, 8, 8);
    grid->addWidget(intVsTime_w, 0, 8, 8, 8);
    grid->setSpacing(10);
    // -- stokes params --
    plotSettingsGrid->addWidget(stokesParams, 0,0);
    plotSettingsGrid->addWidget(IOnRms,       1,0,1,1);
    plotSettingsGrid->addWidget(VOnRms,       1,1,1,1);
    plotSettingsGrid->addWidget(LHCOnRms,     1,2,1,1);
    plotSettingsGrid->addWidget(RHCOnRms,     1,3,1,1);
    plotSettingsGrid->addWidget(graphParamsLabel,     2,0,1,4);
    plotSettingsGrid->addWidget(showPoints,           3,0,1,1);
    plotSettingsGrid->addWidget(showLines,            3,1,1,1);
    plotSettingsGrid->addWidget(rectZoom,             3,2,1,1);
    plotSettingsGrid->addWidget(showCross,             3,3,1,1);
    plotSettingsGrid->addWidget(showSelectedSpectrum, 4,0,1,2);
    plotSettingsGrid->addWidget(autoscaleGraphs,      4,2,1,2);
    chooseObservation_->setObjectName("diagnosticChooseObservation");
    chooseObservation_->setText(tr("Choose observation…"));
    goToObservation_->setObjectName("diagnosticGoToObservation");
    goToObservation_->setText(tr("Go to selected observation"));
    plotSettingsGrid->addWidget(chooseObservation_,5,0,1,2);
    plotSettingsGrid->addWidget(goToObservation_,5,2,1,2);
    connect(chooseObservation_,&QPushButton::clicked,this,&Rms_sec_widget::chooseObservation);
    connect(goToObservation_,&QPushButton::clicked,this,&Rms_sec_widget::goToSelectedObservation);
    // -- data export --
    exportVbox->addWidget(exportRmsVsTme);
    exportVbox->addWidget(exportTsysVsTme);
    exportVbox->addWidget(exportAllVSTme);
    dataExportGrid->addLayout(exportVbox, 0,0);
    // ---- row stretche ---
    for(int i = 0; i < plotSettingsGrid->rowCount(); i++)
        plotSettingsGrid->setRowStretch(i,1);
    for(int i = 0; i < plotSettingsGrid->columnCount(); i++)
        plotSettingsGrid->setColumnStretch(i,1);
    // -- integration parameters --
    otherToolsGrid->addWidget(intParamsLabel, 0,0,1,4);
    otherToolsGrid->addWidget(integrationMode,1,0,1,4);
    otherToolsGrid->addWidget(startIntegrateLabel,2,0,1,2);
    otherToolsGrid->addWidget(integrationLower,2,2,1,2);
    otherToolsGrid->addWidget(endIntegrateLabel,3,0,1,2);
    otherToolsGrid->addWidget(integrationUpper,3,2,1,2);
    otherToolsGrid->addWidget(recalculateIntegration,4,0,1,4);
    otherToolsGrid->addWidget(captureViewport_,5,0,1,4);
    otherToolsGrid->setRowStretch(6,1);
    tabTools->setObjectName("rmsTools");
    tabTools->addTab(plotSettings,tr("Plot settings"));
    tabTools->addTab(dataExport,tr("Data export"));
    tabTools->addTab(otherTools,tr("Integration"));
    grid->addWidget(tabTools,8,8,8,8);
    for(int i=0;i<grid->rowCount();++i)grid->setRowStretch(i,1);
    for(int i=0;i<grid->columnCount();++i)grid->setColumnStretch(i,1);
}

void Rms_sec_widget::connectElementsToSlots()
{
QObject::connect(rectZoom, SIGNAL(clicked()), this, SLOT(changeInteractions()));
QObject::connect(IOnRms, SIGNAL(clicked()), this, SLOT(showIVLR()));
QObject::connect(VOnRms, SIGNAL(clicked()), this, SLOT(showIVLR()));
QObject::connect(LHCOnRms, SIGNAL(clicked()), this, SLOT(showIVLR()));
QObject::connect(RHCOnRms, SIGNAL(clicked()), this, SLOT(showIVLR()));
QObject::connect(showPoints, SIGNAL(clicked()), this, SLOT(showPointsSlot()));
QObject::connect(showLines, SIGNAL(clicked()), this, SLOT(showLinesSlot()));
QObject::connect(exportRmsVsTme, SIGNAL(clicked()), this, SLOT(exportRmsVsTimeSlot()));
QObject::connect(exportTintVsTme, SIGNAL(clicked()), this, SLOT(exportTintVsTimeSlot()));
QObject::connect(exportTsysVsTme, SIGNAL(clicked()), this, SLOT(exportTsysVsTimeSlot()));
QObject::connect(exportAllVSTme, SIGNAL(clicked()), this, SLOT(exportAllAboveSlot()));
QObject::connect(recalculateIntegration, SIGNAL(clicked()), this, SLOT(recalculateIntegrationSlot()) );
QObject::connect(showSelectedSpectrum, SIGNAL(clicked()), this, SLOT(showPopupWindowSlot()) );
QObject::connect(closePopupWIndow, SIGNAL(clicked()), this, SLOT(closePopupWindowSlot()));
QObject::connect(autoscaleGraphs, SIGNAL(clicked()), this, SLOT(rescaleGraphs()));
QObject::connect(flagOnPopupWindow, SIGNAL(clicked()), this, SLOT(flagActualEpoch()));
QObject::connect(showCross, SIGNAL(clicked()), this, SLOT(showCrosshairSlot()));
}

void Rms_sec_widget::setUpPopupWindow()
{
    popupWindow->setWindowFlag(Qt::Window);
    popupWindow->setVisible(false);
    popupWindow->setGeometry(300, 300, 1320, 720);
    spectrumOnPopupWindow_layout->addWidget(spectrumOnPopupWindow);
    // -- dodajemy plot do gridu --
    gridOfPopupWindow->addWidget(spectrumOnPopupWindow_w, 0, 0, 6,6);
    gridOfPopupWindow->addWidget(flagOnPopupWindow, 6, 0, 1, 3);
    gridOfPopupWindow->addWidget(closePopupWIndow, 6, 3, 1,3);
    gridOfPopupWindow->addWidget(labelOnPopupWindow, 0, 6, 6, 3);
}

void Rms_sec_widget::changeInteractions()
{
    if(rectZoom->isChecked())
    {
        RmsVsTime->setInteractions(rt4plot::Chart::Zoom | rt4plot::Chart::Select);
        RmsVsTime->setSelectionRectMode(rt4plot::Chart::BoxZoom);
        RmsVsTime->setCursor(QCursor(Qt::CrossCursor));
        tsysVsTime->setInteractions(rt4plot::Chart::Zoom| rt4plot::Chart::Select);
        tsysVsTime->setSelectionRectMode(rt4plot::Chart::BoxZoom);
        tsysVsTime->setCursor(QCursor(Qt::CrossCursor));
        intVsTime->setInteractions(rt4plot::Chart::Zoom| rt4plot::Chart::Select);
        intVsTime->setSelectionRectMode(rt4plot::Chart::BoxZoom);
        intVsTime->setCursor(QCursor(Qt::CrossCursor));
        spectrumOnPopupWindow->setInteractions(rt4plot::Chart::Zoom| rt4plot::Chart::Select);
        spectrumOnPopupWindow->setSelectionRectMode(rt4plot::Chart::BoxZoom);
        spectrumOnPopupWindow->setCursor(QCursor(Qt::CrossCursor));
    }
    else
    {
        RmsVsTime->setInteractions(rt4plot::Chart::Drag | rt4plot::Chart::Zoom| rt4plot::Chart::Select);
        RmsVsTime->setSelectionRectMode(rt4plot::Chart::NoBox);
        RmsVsTime->setCursor(QCursor(Qt::ArrowCursor));
        tsysVsTime->setInteractions(rt4plot::Chart::Drag | rt4plot::Chart::Zoom| rt4plot::Chart::Select);
        tsysVsTime->setSelectionRectMode(rt4plot::Chart::NoBox);
        tsysVsTime->setCursor(QCursor(Qt::ArrowCursor));
        intVsTime->setInteractions(rt4plot::Chart::Drag | rt4plot::Chart::Zoom| rt4plot::Chart::Select);
        intVsTime->setSelectionRectMode(rt4plot::Chart::NoBox);
        intVsTime->setCursor(QCursor(Qt::ArrowCursor));
        spectrumOnPopupWindow->setInteractions(rt4plot::Chart::Drag | rt4plot::Chart::Zoom| rt4plot::Chart::Select);
        spectrumOnPopupWindow->setSelectionRectMode(rt4plot::Chart::NoBox);
        spectrumOnPopupWindow->setCursor(QCursor(Qt::ArrowCursor));
    }
}

void Rms_sec_widget::showPointsSlot()
{
rt4plot::MarkerStyle style;
    if(!showPoints->isChecked())
    {
        style.setShape(rt4plot::MarkerStyle::None);
    }
    else
    {
        style.setShape(rt4plot::MarkerStyle::Disc);
        style.setSize(4);
    }
    for(int i =0; i < 4; i++)
    {
        RmsVsTime->graph(i)->setScatterStyle(style);
        intVsTime->graph(i)->setScatterStyle(style);
        spectrumOnPopupWindow->graph(i)->setScatterStyle(style);
    }
    tsysVsTime->graph(0)->setScatterStyle(style);
replotGraphs();
}

void Rms_sec_widget::showLinesSlot()
{
    if (!showLines->isChecked())
    {
        for(int i =0; i < 4; i++)
        {
            RmsVsTime->graph(i)->setLineStyle(rt4plot::Series::Disconnected);
            intVsTime->graph(i)->setLineStyle(rt4plot::Series::Disconnected);
            spectrumOnPopupWindow->graph(i)->setLineStyle(rt4plot::Series::Disconnected);
        }
        tsysVsTime->graph(0)->setLineStyle(rt4plot::Series::Disconnected);
    }
    else
    {
        for(int i =0; i < 4; i++)
        {
            RmsVsTime->graph(i)->setLineStyle(rt4plot::Series::Connected);
            intVsTime->graph(i)->setLineStyle(rt4plot::Series::Connected);
            spectrumOnPopupWindow->graph(i)->setLineStyle(rt4plot::Series::Connected);
        }
        tsysVsTime->graph(0)->setLineStyle(rt4plot::Series::Connected);
    }
replotGraphs();
}

void Rms_sec_widget::showIVLR()
{
    bool vis[4] = {false, false, false, false};
    if(IOnRms->isChecked())
        vis[0] = true;
    if(VOnRms->isChecked())
        vis[1] = true;
    if(LHCOnRms->isChecked())
        vis[2] = true;
    if(RHCOnRms->isChecked())
        vis[3] = true;
    for(int i = 0; i < 4; i++)
    {
        RmsVsTime->graph(i)->setVisible(vis[i]);
        intVsTime->graph(i)->setVisible(vis[i]);
        integralErrors_[i]->setVisible(vis[i]);
        spectrumOnPopupWindow->graph(i)->setVisible(vis[i]);
    }
replotGraphs();
}

void Rms_sec_widget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    fillWithData();
}
void Rms_sec_widget::hideEvent(QHideEvent* event)
{
    stopIntegration();
    if(popupWindowOpened)closePopupWindowSlot();
    QWidget::hideEvent(event);
}
void Rms_sec_widget::fillWithData()
{
    QElapsedTimer prep;prep.start();
    const auto finished=qScopeGuard([&]{setProperty("dashboardPreparationMs",prep.nsecsElapsed()/1e6);});
    if(dataTable->empty()||!isVisible())return;
    const auto revision=dataTable->dataRevision();
    const bool fresh=!preparedRevision_||preparedRevision_->dataset!=revision.dataset;
    const bool rmsChanged=fresh||preparedRevision_->rms!=revision.rms;
    if(fresh){
        indexOfTheSpectrum=0;
        if(popupWindowOpened)closePopupWindowSlot();
        if(native_==&localView_)localView_.publish(*dataTable);
        const auto unit=QString::fromStdString(dataTable->intensityUnit());
        integralLabel_=unit.isEmpty()?tr("Integral (undeclared × km/s)"):tr("Integral (%1 km/s)").arg(unit);
        spectrumOnPopupWindow->yAxis->setLabel(unit.isEmpty()?tr("Amplitude (undeclared)"):tr("Amplitude (%1)").arg(unit));
        // New datasets default to full coverage, not the map camera.
        const QSignalBlocker m(integrationMode),l(integrationLower),u(integrationUpper);
        double low=INFINITY,high=-INFINITY;
        for(const auto& epoch:dataTable->observations()){
            const auto& axis=epoch.velocityKmPerSecond;
            low=std::min(low,std::min(axis.front(),axis.back()));
            high=std::max(high,std::max(axis.front(),axis.back()));
        }
        integrationMode->setCurrentIndex(FullNative);
        capturedViewport_.reset();
        integrationLower->setText(QString::number(low,'g',17));
        integrationUpper->setText(QString::number(high,'g',17));
        integrationControlsChanged();
        setObservationSeries(*tsysVsTime->graph(0),[this](std::size_t i){return dataTable->observation(i).systemTemperature;});
        fitY(tsysVsTime);tsysVsTime->replot();
    }
    if(rmsChanged){
        const auto unit = QString::fromStdString(dataTable->intensityUnit());
        const auto label = QString::fromLatin1(noiseEstimatorLabel(dataTable->noiseEstimator()));
        RmsVsTime->yAxis->setLabel(unit.isEmpty() ? label : tr("%1 (%2)").arg(label, unit));
        for(int pol=0;pol<4;++pol)
            setObservationSeries(*RmsVsTime->graph(pol),[this,pol](std::size_t i){return dataTable->observation(i).rms[pol];});
        fitY(RmsVsTime);RmsVsTime->replot();
    }
    if(fresh)autoscaleTimeAxes();
    preparedRevision_=revision;
    updateObservationHighlights();
    startIntegration();
}
void Rms_sec_widget::fitY(rt4plot::Chart* plot)
{
    // Same finite/constant-range and 5% margin rules as autoscaleGraph,
    // without resetting the synchronized X camera on data publication.
    double lo=INFINITY,hi=-INFINITY;
    for(auto* graph:plot->graphs())if(graph->visible())for(auto pt:*graph->data()){
        if(std::isfinite(pt.key)&&std::isfinite(pt.value)){lo=std::min(lo,pt.value);hi=std::max(hi,pt.value);}
    }
    if(!std::isfinite(lo)||!std::isfinite(hi))return;
    if(lo==hi){double d=std::max(.5,std::abs(lo)*.05);lo-=d;hi+=d;}
    const double margin=(hi-lo)*.05;
    plot->yAxis->setRange(lo-margin,hi+margin);
}
void Rms_sec_widget::updateIntegrationMetrics()
{
    const auto m=dataTable->integrationMetrics();
    setProperty("integrationComputations",QVariant::fromValue<qulonglong>(m.completed));
    setProperty("integrationFluxComputations",QVariant::fromValue<qulonglong>(m.fluxComputations));
    setProperty("integrationNoiseComputations",QVariant::fromValue<qulonglong>(m.noiseComputations));
    setProperty("integrationComputeMs",m.lastMs);
    setProperty("integrationFluxMs",m.fluxMs);
    setProperty("integrationNoiseMs",m.noiseMs);
    setProperty("integrationGridMs",m.gridMs);
    setProperty("integrationBusy",integrationBusy());
}
std::shared_ptr<const spectral_container::IntegrationResult> Rms_sec_widget::collectionResult() const
{
    if (!isVisible() || integrationBusy() || integrationSuspended_ || !collectIntegration->isEnabled() ||
        !displayedIntegration_ || displayedIntegration_->revision!=dataTable->dataRevision()) return {};
    try {
        if (displayedIntegration_->selection==selectedIntegration()) return displayedIntegration_;
    } catch (const std::invalid_argument&) {}
    return {};
}

void Rms_sec_widget::suspendIntegrationForExport(bool suspended)
{
    integrationSuspended_=suspended;
    if(suspended)integrationTimer_.stop(); // let the shared job be reused
    else if(isVisible())startIntegration();
    setProperty("integrationBusy",integrationBusy());
}
void Rms_sec_widget::stopIntegration()
{
    if(integrationTimer_.isActive()){
        integrationTimer_.stop();
        // Harvest already-computed results for reuse without displaying a
        // hidden plot. A still-running job is cancelled and joined.
        try{dataTable->cachedIntegration(requestedSelection_);}catch(...){}
        dataTable->cancelIntegration();
    }
    setProperty("integrationBusy",false);
    collectIntegration->setEnabled(false);exportTintVsTme->setEnabled(true);exportAllVSTme->setEnabled(true);
}
void Rms_sec_widget::integrationError(const QString& reason)
{
    integrationTimer_.stop();integrationFailed_=true;displayedIntegration_.reset();
    for(int pol=0;pol<4;++pol)intVsTime->graph(pol)->data()->clear();
    intVsTime->yAxis->setLabel(tr("Integral unavailable"));
    activeIntegration->setText(tr("Invalid integration selection"));
    activeIntegration->setToolTip(reason);
    intVsTime->setToolTip(reason);intVsTime->replot();
    collectIntegration->setEnabled(false);exportTintVsTme->setEnabled(false);exportAllVSTme->setEnabled(false);
    updateIntegrationMetrics();qWarning()<<reason;
}
void Rms_sec_widget::startIntegration(bool retry)
{
    setProperty("integrationComputeMs",0.);setProperty("dashboardPublicationMs",0.);
    setProperty("integrationFluxMs",0.);setProperty("integrationNoiseMs",0.);setProperty("integrationGridMs",0.);
    if(dataTable->empty()||!isVisible()||integrationSuspended_)return;
    const auto revision=dataTable->dataRevision();
    Selection selection;
    try{selection=selectedIntegration();}catch(const std::exception& e){stopIntegration();integrationError(QString::fromUtf8(e.what()));return;}
    if(displayedIntegration_&&displayedIntegration_->revision==revision&&displayedIntegration_->selection==selection){
        const auto description=selection.mode==Selection::Mode::FullNative?tr("Full native velocity range"):
            tr("%1 to %2 km/s (native centers)").arg(selection.lower,0,'g',12).arg(selection.upper,0,'g',12);
        if(activeIntegration->text()!=description){activeIntegration->setText(description);activeIntegration->setToolTip(description);}
        collectIntegration->setEnabled(true);exportTintVsTme->setEnabled(true);exportAllVSTme->setEnabled(true);return;
    }
    if(requestedRevision_&&*requestedRevision_==revision&&requestedSelection_==selection&&(integrationBusy()||(integrationFailed_&&!retry)))return;
    stopIntegration();requestedRevision_=revision;requestedSelection_=selection;integrationFailed_=false;
    try{
        dataTable->requestIntegration(selection);
        if(auto result=dataTable->pollIntegration(selection)){publishIntegration(std::move(result));return;}
        // Never label stale previously computed values with new bounds.
        // If only noise changed the old flux is still scientifically valid.
        if(!displayedIntegration_||displayedIntegration_->revision.dataset!=revision.dataset||displayedIntegration_->revision.flux!=revision.flux||displayedIntegration_->selection!=selection){
            displayedIntegration_.reset();for(int pol=0;pol<4;++pol)intVsTime->graph(pol)->data()->clear();
            intVsTime->yAxis->setLabel(tr("Integral (computing…)"));intVsTime->replot();
        }
        const auto description=selection.mode==Selection::Mode::FullNative?tr("Full native velocity range"):
            tr("%1 to %2 km/s").arg(selection.lower,0,'g',12).arg(selection.upper,0,'g',12);
        activeIntegration->setText(tr("Computing: %1").arg(description));
        activeIntegration->setToolTip(description);
        collectIntegration->setEnabled(false);exportTintVsTme->setEnabled(false);exportAllVSTme->setEnabled(false);
        integrationTimer_.start();updateIntegrationMetrics();
    }catch(const std::exception& e){integrationError(QString::fromUtf8(e.what()));}
}
void Rms_sec_widget::pollIntegration()
{
    if(!isVisible()||!requestedRevision_){
        stopIntegration();return;
    }
    if(*requestedRevision_!=dataTable->dataRevision()){stopIntegration();fillWithData();return;}
    try{
        if(auto result=dataTable->pollIntegration(requestedSelection_))publishIntegration(std::move(result));
        else if(!dataTable->integrationPending(requestedSelection_)){stopIntegration();startIntegration();}
    }
    catch(const std::exception& e){integrationError(QString::fromUtf8(e.what()));}
}
void Rms_sec_widget::publishIntegration(std::shared_ptr<const IntegrationResult> result)
{
    QElapsedTimer publication;publication.start();const auto done=qScopeGuard([&]{setProperty("dashboardPublicationMs",publication.nsecsElapsed()/1e6);});
    integrationTimer_.stop();
    if(!isVisible()||result->revision!=dataTable->dataRevision()||result->selection!=requestedSelection_){updateIntegrationMetrics();return;}
    const auto selection=result->selection;
    const auto description=selection.mode==Selection::Mode::FullNative?tr("Full native velocity range"):
        tr("%1 to %2 km/s (native centers)").arg(selection.lower,0,'g',12).arg(selection.upper,0,'g',12);
    int corrected = 0, fallback = 0, assumed = 0;
    for (const auto& obs : dataTable->observations()) {
        const auto choice = chooseIntegral(dataTable->integralModel(),obs.smoothing);
        corrected += choice.effective == IntegralModel::Hanning;
        assumed += std::string_view(choice.reason) == "explicit_assumption";
        fallback += choice.effective == IntegralModel::Independent && dataTable->integralModel()!=IntegralModel::Independent;
    }
    activeIntegration->setText(description + (fallback ? tr(" · Independent fallback %1").arg(fallback) :
        assumed ? tr(" · Assumed Hanning") : corrected ? tr(" · Hanning") : tr(" · Independent")));
    activeIntegration->setToolTip(tr("%1 · Hanning %2 (%3 assumed) · Independent %4. Fallback means absent or incompatible history.")
        .arg(description).arg(corrected).arg(assumed).arg(dataTable->size()-corrected));
    const bool fluxChanged=!displayedIntegration_||displayedIntegration_->flux!=result->flux;
    displayedIntegration_=std::move(result);
    for (int pol=0; pol<4; ++pol) {
        const auto errors = displayedIntegration_->errors;
        integralErrors_[pol]->setStableSource(dataTable->size(),[errors,pol](std::size_t i) {
            const double e = (*errors)[pol][i];
            return rt4plot::ErrorPoint{e,e};
        });
    }
    if (!fluxChanged) intVsTime->replot();
    if(fluxChanged){
        intVsTime->yAxis->setLabel(integralLabel_);
        const auto warning = dataTable->unitDiagnostic().warning();
        intVsTime->setToolTip(QString::fromStdString(warning));
        const auto values=displayedIntegration_->flux;
        for(int pol=0;pol<4;++pol)
            setObservationSeries(*intVsTime->graph(pol),[values,pol](std::size_t i){return (*values)[pol][i];});
        updateObservationHighlights();
        fitY(intVsTime);intVsTime->replot();
    }
    collectIntegration->setEnabled(true);exportTintVsTme->setEnabled(true);exportAllVSTme->setEnabled(true);
    updateIntegrationMetrics();
}

void Rms_sec_widget::replotGraphs()
{
    RmsVsTime->replot();
    tsysVsTime->replot();
    intVsTime->replot();
    spectrumOnPopupWindow->replot();
}

void Rms_sec_widget::autoscaleGraph(rt4plot::Chart * plot)
{
plot->rescaleAxes();
    double max_x, min_x, max_y, min_y;
    max_x = plot->xAxis->range().upper;
    min_x = plot->xAxis->range().lower;
    max_y = plot->yAxis->range().upper;
    min_y = plot->yAxis->range().lower;
    double diffrence_x = max_x - min_x;
    double diffrence_y = max_y - min_y;
plot->xAxis->setRange(min_x - (0.05 * diffrence_x), max_x + (0.05 * diffrence_x));
plot->yAxis->setRange(min_y - (0.05 * diffrence_y), max_y + (0.05 * diffrence_y));
}

Rms_sec_widget::Selection Rms_sec_widget::selectedIntegration() const
{
    if(integrationMode->currentIndex()==FullNative)return Selection::full();
    if (integrationMode->currentIndex() == ViewportSnapshot) {
        if (!capturedViewport_) throw std::invalid_argument("Capture a Dynamic Spectrum velocity viewport.");
        return Selection::velocity(capturedViewport_->lower, capturedViewport_->upper);
    }
    bool a=false,b=false;
    const auto lo=QLocale::c().toDouble(integrationLower->text(),&a);
    const auto hi=QLocale::c().toDouble(integrationUpper->text(),&b);
    if(!a||!b||!std::isfinite(lo)||!std::isfinite(hi)||lo>hi)
        throw std::invalid_argument("Enter finite, ordered velocity bounds (lower <= upper).");
    return Selection::velocity(lo,hi);
}
void Rms_sec_widget::showCapturedBounds()
{
    const QSignalBlocker lower(integrationLower), upper(integrationUpper);
    integrationLower->setText(QString::number(capturedViewport_->lower,'g',17));
    integrationUpper->setText(QString::number(capturedViewport_->upper,'g',17));
}

void Rms_sec_widget::captureIntegrationViewport()
{
    if (!velocityViewport_ || dataTable->empty()) return;
    const auto range = velocityViewport_();
    if (!range.valid()) return;
    capturedViewport_ = range;
    const QSignalBlocker mode(integrationMode);
    integrationMode->setCurrentIndex(ViewportSnapshot);
    showCapturedBounds();
    integrationControlsChanged();
    startIntegration();
}

void Rms_sec_widget::integrationControlsChanged()
{
    const bool explicitRange=integrationMode->currentIndex()!=FullNative;
    const bool snapshot = integrationMode->currentIndex() == ViewportSnapshot;
    integrationLower->setReadOnly(snapshot);
    integrationUpper->setReadOnly(snapshot);
    recalculateIntegration->setVisible(!snapshot);
    for(auto* field:{static_cast<QWidget*>(integrationLower),static_cast<QWidget*>(integrationUpper),static_cast<QWidget*>(startIntegrateLabel),static_cast<QWidget*>(endIntegrateLabel)})field->setVisible(explicitRange);
    stopIntegration();requestedRevision_.reset();integrationFailed_=false;
    // The plot continues to identify the last applied interval, not drafts.
    if(displayedIntegration_){
        const auto old=displayedIntegration_->selection;
        const auto description=old.mode==Selection::Mode::FullNative?tr("Full native velocity range"):
            tr("%1 to %2 km/s (native centers)").arg(old.lower,0,'g',12).arg(old.upper,0,'g',12);
        activeIntegration->setText(description+tr(" · unapplied changes"));
        activeIntegration->setToolTip(description+tr("\nApply changed bounds to update."));
    }
    else activeIntegration->setText(tr("Full native velocity range"));
    collectIntegration->setEnabled(false);exportTintVsTme->setEnabled(false);exportAllVSTme->setEnabled(false);
}

void Rms_sec_widget::setDarkMode()
{
    // -- wykresy, tła --
QPen spinesPen(Qt::white);
QPen background(Qt::transparent);
colorCanvas(background, spinesPen);
    // -- dane --
const auto dataPen=scientific_stroke::trace(QColor(135,206,250));
    RmsVsTime->graph(0)->setPen(dataPen);
    RmsVsTime->graph(1)->setPen(scientific_stroke::trace(Qt::white));
    intVsTime->graph(0)->setPen(dataPen);
    intVsTime->graph(1)->setPen(scientific_stroke::trace(Qt::white));
    tsysVsTime->graph(0)->setPen(dataPen);
    spectrumOnPopupWindow->graph(0)->setPen(dataPen);
    spectrumOnPopupWindow->graph(1)->setPen(scientific_stroke::trace(Qt::white));
    for (auto* plot : {RmsVsTime, intVsTime, spectrumOnPopupWindow}) {
        plot->graph(2)->setPen(scientific_stroke::trace(Qt::red));
        plot->graph(3)->setPen(scientific_stroke::trace(Qt::green));
    }
    // -- crosshair --
QPen crossPen(Qt::white);
    crossPen.setStyle(Qt::DashLine);
setCrosshairPen(crossPen);
    rmsCshLabel->setColor(Qt::white);
    tsysCshLabel->setColor(Qt::white);
    tintCshLabel->setColor(Qt::white);
    // --------------
    RmsVsTime->legend->setTextColor(Qt::white);
    intVsTime->legend->setTextColor(Qt::white);
    RmsVsTime->legend->setBrush(QColor(255, 255, 255, 50));
    intVsTime->legend->setBrush(QColor(255, 255, 255, 50));
    // replotujemy
replotGraphs();
}

void Rms_sec_widget::setLightMode()
{
    const QColor foreground("#514349");
    colorCanvas(QPen(Qt::transparent), QPen(foreground));

    const QPen polarizationPens[] = {QPen(QColor("#355E9B")), QPen(QColor("#21191D")),
                                     QPen(QColor("#9C3D53")), QPen(QColor("#286B55"))};
    for (auto* plot : {RmsVsTime, intVsTime, spectrumOnPopupWindow}) {
        for (int index = 0; index < 4; ++index)
            plot->graph(index)->setPen(scientific_stroke::trace(polarizationPens[index].color()));
    }
    tsysVsTime->graph(0)->setPen(scientific_stroke::trace(polarizationPens[0].color()));

    QPen crossPen(foreground);
    crossPen.setStyle(Qt::DashLine);
    setCrosshairPen(crossPen);
    rmsCshLabel->setColor(foreground);
    tsysCshLabel->setColor(foreground);
    tintCshLabel->setColor(foreground);
    RmsVsTime->legend->setTextColor(foreground);
    intVsTime->legend->setTextColor(foreground);
    RmsVsTime->legend->setBrush(QColor("#FBF0F3"));
    intVsTime->legend->setBrush(QColor("#FBF0F3"));
    replotGraphs();
}

void Rms_sec_widget::colorCanvas(QPen, QPen spines)
{
    // -- tło --
    RmsVsTime->setBackground(spines.color()==Qt::white?QColor("#252525"):QColor("#FBF0F3"));
    // -- spines --
colorSpines(RmsVsTime, spines);
    // ---------------------------------
    // -- tło --
    tsysVsTime->setBackground(spines.color()==Qt::white?QColor("#252525"):QColor("#FBF0F3"));
    // -- spines --
colorSpines(tsysVsTime, spines);
    // ---------------------------------
    // -- tło --
    intVsTime->setBackground(spines.color()==Qt::white?QColor("#252525"):QColor("#FBF0F3"));
    // -- spines --
colorSpines(intVsTime, spines);
    // ---------------------------------
    // -- tło --
    spectrumOnPopupWindow->setBackground(spines.color()==Qt::white?QColor("#252525"):QColor("#FBF0F3"));
    // -- spines --
colorSpines(spectrumOnPopupWindow, spines);
}

void Rms_sec_widget::colorSpines(rt4plot::Chart *plot, QPen pendulum)
{
plot->axisRect()->axis(rt4plot::ChartAxis::Top)->setBasePen(pendulum);
plot->axisRect()->axis(rt4plot::ChartAxis::Left)->setBasePen(pendulum);
plot->axisRect()->axis(rt4plot::ChartAxis::Bottom)->setBasePen(pendulum);
plot->axisRect()->axis(rt4plot::ChartAxis::Right)->setBasePen(pendulum);
    // - zmiana kolorów czcionki -
    // ticklabele
plot->xAxis->setTickLabelColor(pendulum.color());
plot->xAxis2->setTickLabelColor(pendulum.color());
plot->yAxis->setTickLabelColor(pendulum.color());
plot->yAxis2->setTickLabelColor(pendulum.color());
    // subtick
plot->xAxis->setSubTickPen(pendulum);
plot->xAxis2->setSubTickPen(pendulum);
plot->yAxis->setSubTickPen(pendulum);
plot->yAxis2->setSubTickPen(pendulum);
    // tick
plot->xAxis->setTickPen(pendulum);
plot->xAxis2->setTickPen(pendulum);
plot->yAxis->setTickPen(pendulum);
plot->yAxis2->setTickPen(pendulum);
    // label
plot->xAxis->setLabelColor(pendulum.color());
plot->xAxis2->setLabelColor(pendulum.color());
plot->yAxis->setLabelColor(pendulum.color());
plot->yAxis2->setLabelColor(pendulum.color());
}

void Rms_sec_widget::darthMode(bool darthModeEnabled)
{
    selectionColor_=darthModeEnabled?QColor("#FF78AA"):QColor("#9C2052");
    for(auto* line:selectionLines_)line->setPen(scientific_stroke::trace(selectionColor_));
    for(auto* plot:{RmsVsTime,tsysVsTime,intVsTime})
        for(auto* graph:plot->graphs())graph->selectionPen=scientific_stroke::trace(selectionColor_);
    if(darthModeEnabled)
setDarkMode();
    else
setLightMode();
}

void Rms_sec_widget::crossHairRmsVsTime(QMouseEvent* event)
{
    const bool wasVisible_tsysVsTime = tsysXAxisLine->visible() || tsysCshLabel->visible();
    const bool wasVisible_intVsTime = tintXAxisLine->visible() || tintCshLabel->visible();
    // setting visibilities
    RmsXAxisLine->setVisible(showCross->isChecked());
    RmsYAxisLine->setVisible(showCross->isChecked());
    tsysXAxisLine->setVisible(false);
    tsysYAxisLine->setVisible(false);
    tintXAxisLine->setVisible(false);
    tintYAxisLine->setVisible(false);
    // ----
    rmsCshLabel->setVisible(showCross->isChecked());
    tsysCshLabel->setVisible(false);
    tintCshLabel->setVisible(false);
    // ----
    // -- pozycja --
    double x,y;
    x = RmsVsTime->xAxis->pixelToCoord(event->pos().x());
    y = RmsVsTime->yAxis->pixelToCoord(event->pos().y());
    RmsXAxisLine->start->setCoords(x, -rt4plot::Range::maxRange);
    RmsXAxisLine->end->setCoords(x, rt4plot::Range::maxRange);
    RmsYAxisLine->start->setCoords(-rt4plot::Range::maxRange,y);
    RmsYAxisLine->end->setCoords(rt4plot::Range::maxRange,y);
    // -- label --
    rmsCshLabel->position->setCoords(x,y);
    rmsCshLabel->setPositionAlignment(Qt::AlignTop|Qt::AlignLeft);
std::string tekst;
    tekst = "X: " + std::to_string(x) + "\n" + "Y: " + std::to_string(y) + "\n\n";
    rmsCshLabel->setText(tekst.c_str());
    // -- reploty --
    if (wasVisible_tsysVsTime)
        tsysVsTime->replot();
    if (wasVisible_intVsTime)
        intVsTime->replot();
    RmsVsTime->replot();
}

void Rms_sec_widget::crossHairTsysVsTime(QMouseEvent* event)
{
    const bool wasVisible_RmsVsTime = RmsXAxisLine->visible() || rmsCshLabel->visible();
    const bool wasVisible_intVsTime = tintXAxisLine->visible() || tintCshLabel->visible();
    // setting visibilities
    RmsXAxisLine->setVisible(false);
    RmsYAxisLine->setVisible(false);
    tsysXAxisLine->setVisible(showCross->isChecked());
    tsysYAxisLine->setVisible(showCross->isChecked());
    tintXAxisLine->setVisible(false);
    tintYAxisLine->setVisible(false);
    // ----
    rmsCshLabel->setVisible(false);
    tsysCshLabel->setVisible(showCross->isChecked());
    tintCshLabel->setVisible(false);
    // ----
    // -- pozycja --
    double x,y;
    x = tsysVsTime->xAxis->pixelToCoord(event->pos().x());
    y = tsysVsTime->yAxis->pixelToCoord(event->pos().y());
    tsysXAxisLine->start->setCoords(x, -rt4plot::Range::maxRange);
    tsysXAxisLine->end->setCoords(x, rt4plot::Range::maxRange);
    tsysYAxisLine->start->setCoords(-rt4plot::Range::maxRange,y);
    tsysYAxisLine->end->setCoords(rt4plot::Range::maxRange,y);
    // -- label --
    tsysCshLabel->position->setCoords(x,y);
    tsysCshLabel->setPositionAlignment(Qt::AlignTop|Qt::AlignLeft);
std::string tekst;
    tekst = "X: " + std::to_string(x) + "\n" + "Y: " + std::to_string(y) + "\n\n";
    tsysCshLabel->setText(tekst.c_str());
    // -- reploty --
    if (wasVisible_RmsVsTime)
        RmsVsTime->replot();
    if (wasVisible_intVsTime)
        intVsTime->replot();
    tsysVsTime->replot();
}

void Rms_sec_widget::crossHairTintVsTime(QMouseEvent* event)
{
    const bool wasVisible_RmsVsTime = RmsXAxisLine->visible() || rmsCshLabel->visible();
    const bool wasVisible_tsysVsTime = tsysXAxisLine->visible() || tsysCshLabel->visible();
    // setting visibilities
    RmsXAxisLine->setVisible(false);
    RmsYAxisLine->setVisible(false);
    tsysXAxisLine->setVisible(false);
    tsysYAxisLine->setVisible(false);
    tintXAxisLine->setVisible(showCross->isChecked());
    tintYAxisLine->setVisible(showCross->isChecked());
    // ----
    rmsCshLabel->setVisible(false);
    tsysCshLabel->setVisible(false);
    tintCshLabel->setVisible(showCross->isChecked());
    // ----
    // -- pozycja --
    double x,y;
    x = intVsTime->xAxis->pixelToCoord(event->pos().x());
    y = intVsTime->yAxis->pixelToCoord(event->pos().y());
    tintXAxisLine->start->setCoords(x, -rt4plot::Range::maxRange);
    tintXAxisLine->end->setCoords(x, rt4plot::Range::maxRange);
    tintYAxisLine->start->setCoords(-rt4plot::Range::maxRange,y);
    tintYAxisLine->end->setCoords(rt4plot::Range::maxRange,y);
    // -- label --
    tintCshLabel->position->setCoords(x,y);
    tintCshLabel->setPositionAlignment(Qt::AlignTop|Qt::AlignLeft);
std::string tekst;
    tekst = "X: " + std::to_string(x) + "\n" + "Y: " + std::to_string(y) + "\n\n";
    if (displayedIntegration_ && displayedIntegration_->revision == dataTable->dataRevision() && dataTable->size()) {
        const auto& obs = dataTable->observations();
        auto nearest = std::lower_bound(obs.begin(),obs.end(),x,[](const auto& row, double key){
            return row.mjd < key;
        });
        if (nearest == obs.end() || (nearest != obs.begin() && x-(nearest-1)->mjd <= nearest->mjd-x))
            --nearest;
        const auto i = std::size_t(nearest-obs.begin());
        tekst += chooseIntegral(dataTable->integralModel(),nearest->smoothing).reason;
        for (int p=0; p<4; ++p) if (intVsTime->graph(p)->visible()) {
            const auto v = (*displayedIntegration_->flux)[p][i], e = (*displayedIntegration_->errors)[p][i];
            tekst += "\n" + std::to_string(v) + " ± " + std::to_string(e);
            if (e>0 && std::isfinite(v)) tekst += " S/N " + std::to_string(v/e);
        }
    }
    tintCshLabel->setText(tekst.c_str());
    // -- reploty --
    if (wasVisible_RmsVsTime)
        RmsVsTime->replot();
    if (wasVisible_tsysVsTime)
        tsysVsTime->replot();
    intVsTime->replot();
}

void Rms_sec_widget::setCrosshairPen(QPen pen)
{
    // -- axis linesy --
    RmsXAxisLine->setPen(pen);
    RmsYAxisLine->setPen(pen);
    tsysXAxisLine->setPen(pen);
    tsysYAxisLine->setPen(pen);
    tintXAxisLine->setPen(pen);
    tintYAxisLine->setPen(pen);
}

void Rms_sec_widget::exportRmsVsTimeSlot()
{
    const auto destination = chooseExportPath(this, dataTable->getFileNameForExportedRms());
    if (!destination) return;
    if (!runDataAction(this, "RMS export error", [&] { dataTable->exportRmsData(*destination); }))
        return;
std::string message = "Saved Rms vs Time to\n" + *destination;
CustomMessageBox ee(
        "Message to you",
QString::fromStdString(message));
    if (automaticExportDestination()) ee.exec();
}

void Rms_sec_widget::exportTintVsTimeSlot()
{
    if(!displayedIntegration_||displayedIntegration_->revision!=dataTable->dataRevision())return;
    const auto result=displayedIntegration_;
    const auto epochs = timeSource ? CurveTimeRange::choose(timeSource,this,tr("Export integrated flux"))
                                   : std::optional{dataTable->epochsFor({})};
    if (!epochs) return;
    const auto destination=chooseExportPath(this,dataTable->epochPath(dataTable->getIntegrationFileName(result->selection),*epochs));
    if(!destination)return;
    try{dataTable->exportIntegration(*result,dataTable->includesIsoTime(),*destination,false,{},epochs);}
    catch(const std::exception& error){
        CustomMessageBox message("Integration error",QString::fromUtf8(error.what()),this);message.exec();return;
    }
    const std::string message="Saved integrated flux to "+*destination;
CustomMessageBox ee(
        "Message to you",
QString::fromStdString(message));
    if (automaticExportDestination()) ee.exec();
}

void Rms_sec_widget::exportTsysVsTimeSlot()
{
    const auto destination = chooseExportPath(this, dataTable->getFileNameForExportedTsys());
    if (!destination) return;
    if (!runDataAction(this, "Tsys export error", [&] { dataTable->exportTsysData(*destination); }))
        return;
std::string message = "Saved Tsys vs Time to\n" + *destination;
    // QMessageBox::information(this, tr("Message to you"), QString::fromStdString(message));
CustomMessageBox ee(
        "Message to you",
QString::fromStdString(message));
    if (automaticExportDestination()) ee.exec();
}

void Rms_sec_widget::exportAllAboveSlot()
{
    const auto result = displayedIntegration_;
    if (!result || result->revision != dataTable->dataRevision()) return;
    const auto epochs = timeSource ? CurveTimeRange::choose(timeSource,this,tr("Integrated flux range (RMS and Tsys use all epochs)"))
                                   : std::optional{dataTable->epochsFor({})};
    if (!epochs) return;
    const auto paths = chooseGroupedExportPaths(this, tr("Export RMS diagnostics"), {
        {tr("RMS"), dataTable->getFileNameForExportedRms()},
        {tr("System temperature"), dataTable->getFileNameForExportedTsys()},
        {tr("Integrated flux"), dataTable->epochPath(dataTable->getIntegrationFileName(result->selection),*epochs)}
    });
    if (!paths || result->revision != dataTable->dataRevision()) return;

    writeGroupedExports(this, *paths, [&](std::size_t index, const std::string& path) {
        switch (index) {
        case 0: dataTable->exportRmsData(path); break;
        case 1: dataTable->exportTsysData(path); break;
        case 2: dataTable->exportIntegration(*result, dataTable->includesIsoTime(), path,false,{},epochs); break;
        }
    });
}

void Rms_sec_widget::recalculateIntegrationSlot()
{
    startIntegration(true);
}

void Rms_sec_widget::bindObservationSelection(std::function<void(ObservationIdentity)> request)
{
    requestObservation_=std::move(request);
}

std::optional<Rms_sec_widget::ObservationIdentity> Rms_sec_widget::selectedObservation() const
{
    return selected_ && selected_->validFor(*native_)?selected_:std::nullopt;
}

void Rms_sec_widget::showObservationSelection(std::optional<ObservationIdentity> selection)
{
    if(selection && !selection->validFor(*native_))return;
    if(selected_==selection)return;
    selected_=selection;
    if(isVisible())updateObservationHighlights();
}

std::optional<std::size_t> Rms_sec_widget::ObservationRows::point(std::size_t epoch) const
{
    if(!epochs)return epoch;
    const auto found=std::lower_bound(epochs->begin(),epochs->end(),epoch);
    if(found==epochs->end() || *found!=epoch)return {};
    return std::size_t(found-epochs->begin());
}

void Rms_sec_widget::setObservationSeries(rt4plot::Series& series,std::function<double(std::size_t)> value,
                                          std::shared_ptr<const ObservationIndices> epochs)
{
    const auto generation=native_->generation();
    const auto count=epochs?epochs->size():dataTable->size();
    series.setStableSource(count,[this,generation,epochs,value=std::move(value)](std::size_t point){
        const auto epoch=epochs?(*epochs)[point]:point;
        if(generation!=native_->generation() || epoch>=dataTable->size())return rt4plot::Point{NAN,NAN};
        return rt4plot::Point{dataTable->observation(epoch).mjd,value(epoch)};
    });
    observationRows_.insert(&series,{generation,series.data()->revision(),std::move(epochs)});
}

const Rms_sec_widget::ObservationRows* Rms_sec_widget::rows(const rt4plot::Series& series) const
{
    const auto found=observationRows_.constFind(&series);
    if(found==observationRows_.cend() || found->generation!=native_->generation() ||
       found->revision!=series.data()->revision())return nullptr;
    return &*found;
}

void Rms_sec_widget::pickObservation(rt4plot::Chart& plot,QPointF pixel)
{
    QElapsedTimer clock;
    clock.start();
    constexpr double radius=8.;
    double distance=radius*radius;
    const auto current=selectedObservation();
    std::optional<ObservationIdentity> hit;
    const double low=plot.xAxis->pixelToCoord(pixel.x()-radius),high=plot.xAxis->pixelToCoord(pixel.x()+radius);
    const auto viewport=QRectF(plot.axisRect()->rect());
    for(const auto* graph:plot.graphs()){
        if(!graph->visible() || (graph->lineStyle()==rt4plot::Series::Disconnected &&
           graph->scatterStyle().shape()==rt4plot::MarkerStyle::None))continue;
        const auto* mapping=rows(*graph);
        if(!mapping)continue;
        const auto* data=graph->data();
        const auto end=data->findEnd(high);
        for(auto point=data->findBegin(low);point!=end;++point){
            const auto sample=*point;
            if(!std::isfinite(sample.key) || !std::isfinite(sample.value))continue;
            const QPointF screen(plot.xAxis->coordToPixel(sample.key),plot.yAxis->coordToPixel(sample.value));
            if(!viewport.contains(screen))continue;
            const auto delta=screen-pixel;
            const double squared=delta.x()*delta.x()+delta.y()*delta.y();
            const auto epoch=mapping->epoch(std::size_t(point-data->begin()));
            const ObservationIdentity identity{mapping->generation,epoch};
            // For a tie, keep the current observation if present. Otherwise use dataset order.
            if(squared<distance || (squared==distance && (!hit || identity==current ||
                (*hit!=current && epoch<hit->epoch)))){
                hit=identity;
                distance=squared;
            }
        }
    }
    selectionTiming_={clock.nsecsElapsed()/1e6,0.,0.};
    if(hit)requestObservation(*hit);
}

void Rms_sec_widget::requestObservation(ObservationIdentity identity)
{
    if(!identity.validFor(*native_) || selectedObservation()==identity)return;
    QElapsedTimer clock;clock.start();
    selectionTiming_.highlightMs=0.;
    if(requestObservation_)requestObservation_(identity);
    else showObservationSelection(identity);
    selectionTiming_.propagationMs=std::max(0.,clock.nsecsElapsed()/1e6-selectionTiming_.highlightMs);
}

void Rms_sec_widget::updateObservationHighlights()
{
    QElapsedTimer clock;clock.start();
    const auto selection=selectedObservation();
    chooseObservation_->setEnabled(native_->size()>0);
    goToObservation_->setEnabled(bool(selection));
    showSelectedSpectrum->setEnabled(bool(selection));
    const std::array<rt4plot::Chart*,3> plots{RmsVsTime,tsysVsTime,intVsTime};
    for(std::size_t i=0;i<plots.size();++i){
        auto* plot=plots[i];
        auto* line=selectionLines_[i];
        line->setVisible(bool(selection));
        if(selection){
            const auto time=native_->record(selection->epoch).mjd;
            line->start->setCoords(time,0.);
            line->end->setCoords(time,1.);
        }
        for(auto* graph:plot->graphs()){
            graph->selection().clear();
            const auto* mapping=rows(*graph);
            if(!selection || !mapping)continue;
            if(const auto point=mapping->point(selection->epoch);point && *point<std::size_t(graph->dataCount())){
                const auto sample=graph->data()->at(*point);
                if(std::isfinite(sample.key) && std::isfinite(sample.value))graph->setSelection({int(*point)});
            }
        }
        if(isVisible())plot->replot();
    }
    selectionTiming_.highlightMs=clock.nsecsElapsed()/1e6;
}

void Rms_sec_widget::selectObservationNumber(int ordinal)
{
    if(ordinal>0)requestObservation({native_->generation(),std::size_t(ordinal-1)});
}

void Rms_sec_widget::chooseObservation()
{
    if(!native_->size())return;
    const auto generation=native_->generation();
    const auto current=selectedObservation();
    bool accepted=false;
    const int ordinal=QInputDialog::getInt(this,tr("Choose observation"),
        tr("Observation number in the session, including duplicate epochs"),
        current?int(current->epoch)+1:1,1,int(native_->size()),1,&accepted);
    if(accepted && generation==native_->generation())selectObservationNumber(ordinal);
}

void Rms_sec_widget::goToSelectedObservation()
{
    if(const auto selection=selectedObservation()){
        auto* time=RmsVsTime->xAxis;
        const double mjd=native_->record(selection->epoch).mjd;
        const auto range=time->range();
        if(!range.contains(mjd))time->moveRange(mjd-range.center());
    }
}

void Rms_sec_widget::showPopupWindowSlot()
{
    const auto selection=selectedObservation();
    if(!selection)return;
    fillPopupWindowWithData(int(selection->epoch));
    popupWindow->setVisible(true);
    popupWindowOpened = true;
}

void Rms_sec_widget::closePopupWindowSlot()
{
    popupWindow->setVisible(false);
    popupWindowOpened = false;
}

void Rms_sec_widget::fillPopupWindowWithData(int index)
{
    // -- gdy nie załadowano danych --
    if (dataTable->empty())
        return;
    if (index < 0 || static_cast<std::size_t>(index) >= dataTable->size())
        return;
    indexOfTheSpectrum = index;
    for(int pol=0;pol<4;++pol)
        spectrumOnPopupWindow->graph(pol)->setNative(*native_,index,static_cast<Polarization>(pol));
    // - label na popup window -
setLabelOnPopupWindow(index);
    // - skalowanie wykresów -
autoscaleGraph(spectrumOnPopupWindow);
    spectrumOnPopupWindow->replot();
}

void Rms_sec_widget::setLabelOnPopupWindow(int index)
{
    std::string label_to_popup_window;
    label_to_popup_window = "Filename: " + dataTable->observation(index).filename + "\n";
    label_to_popup_window += "MJD: " + std::to_string(dataTable->observation(index).mjd) + "\n";
    label_to_popup_window += "Date (YYYY MM DD): " + dataTable->observation(index).isoTime +  "\n\n";
    const double temperature = dataTable->observation(index).systemTemperature;
    label_to_popup_window += "Tsys (K): " +
        (std::isfinite(temperature) ? std::to_string(temperature) : tr("Unavailable").toStdString()) + "\n\n";
    const auto unit = dataTable->observation(index).unitSummary();
    spectrumOnPopupWindow->yAxis->setLabel(tr("Amplitude (%1)").arg(QString::fromStdString(unit.empty()?"undeclared":unit)));
    const auto& observation = dataTable->observation(index);
    auto windows = dataTable->rmsWindows();
    if (dataTable->noiseEstimator() == NoiseEstimator::Clipped) {
        const auto& c = observation.clipping[0];
        windows = {c[0].first, c[0].last, c[1].first, c[1].last};
        if (!windows[0]) {
            labelOnPopupWindow->setText(QString::fromStdString(label_to_popup_window) +
                tr("RMS unavailable. Select two disjoint noise windows."));
            return;
        }
        label_to_popup_window += "Channels " + std::to_string(windows[0]) + "-" + std::to_string(windows[1]) +
            ", " + std::to_string(windows[2]) + "-" + std::to_string(windows[3]) + "\n";
    }
    label_to_popup_window += std::string(noiseEstimatorLabel(dataTable->noiseEstimator())) + "\n";
    const char* names[] = {"I", "V", "LHC", "RHC"};
    for (std::size_t p = 0; p < polarizationCount; ++p) {
        const auto polarization = static_cast<Polarization>(p);
        const auto left = spectral_analysis::mean(observation.flux[p], windows[0], windows[1]);
        const auto right = spectral_analysis::mean(observation.flux[p], windows[2], windows[3]);
        label_to_popup_window += std::string(names[p]) + ": " + std::to_string(observation.rms[p]) +
            " " + observation.displayUnit(polarization) + ", means " + std::to_string(left) + ", " +
            std::to_string(right) + ", difference (right − left) " + std::to_string(right - left) + "\n";
    }
    labelOnPopupWindow->setText(QString::fromStdString(label_to_popup_window));
}

void Rms_sec_widget::rescaleGraphs()
{
    autoscaleGraph(RmsVsTime);
    autoscaleGraph(tsysVsTime);
    autoscaleGraph(intVsTime);
    autoscaleGraph(spectrumOnPopupWindow);
    autoscaleTimeAxes();
    replotGraphs();
}

void Rms_sec_widget::flagActualEpoch()
{
    runDataAction(this, "Flagging error", [&] { dataTable->flag(indexOfTheSpectrum + 1); });
}

void Rms_sec_widget::showCrosshairSlot()
{
    if (!showCross->isChecked())
    {
        RmsXAxisLine->setVisible(false);
        RmsYAxisLine->setVisible(false);
        tsysXAxisLine->setVisible(false);
        tsysYAxisLine->setVisible(false);
        tintXAxisLine->setVisible(false);
        tintYAxisLine->setVisible(false);
        rmsCshLabel->setVisible(false);
        tsysCshLabel->setVisible(false);
        tintCshLabel->setVisible(false);
        // -- replotting ==
        RmsVsTime->replot();
        tsysVsTime->replot();
        intVsTime->replot();
    }
}

void Rms_sec_widget::autoscaleTimeAxes()
{
    if (dataTable->empty())
        return;

    const double minX = dataTable->observations().front().mjd;
    const double maxX = dataTable->observations().back().mjd;
    const double margin = maxX > minX ? (maxX - minX) * 0.05 : 0.5;

    RmsVsTime->xAxis->setRange(minX - margin, maxX + margin);
}
