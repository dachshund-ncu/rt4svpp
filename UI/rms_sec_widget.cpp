#include <QElapsedTimer>
#include <QScopeGuard>
#include <QShowEvent>
#include <QHideEvent>
#include "UI/plot_backend_choice.h"
#include "decimal_year_axis.h"
#include "export_destination.h"
#include "rms_sec_widget.h"

Rms_sec_widget::Rms_sec_widget(spectral_container * dataTable,rt4plot::ResourceManager* resources,const rt4plot::DatasetView* native)
               : dataTable(dataTable),native_(native?native:&localView_)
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
    for(auto* spin:{RmsIntStart,RmsIntEnd})connect(spin,qOverload<int>(&QSpinBox::valueChanged),this,[this]{
        if(integrationBusy())stopIntegration();
        requestedRevision_.reset();integrationFailed_=false;
    });
}

Rms_sec_widget::~Rms_sec_widget(){stopIntegration();delete RmsVsTime;delete tsysVsTime;delete intVsTime;delete spectrumOnPopupWindow;}
void Rms_sec_widget::clearData(){
    stopIntegration();preparedRevision_.reset();requestedRevision_.reset();displayedIntegration_.reset();integrationFailed_=false;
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
    exportTintVsTme->setText("Export Tsys vs time");
    exportTsysVsTme->setText("Export Integrated flux vs time");
    exportAllVSTme->setText("Export all of the above");
    showSelectedSpectrum->setText("Show selected spectrum");
    closePopupWIndow->setText("Close");
    flagOnPopupWindow->setText("Flag");
    autoscaleGraphs->setText("Rescale");
    // -- text edity --
    RmsIntStart->setMaximumSize(100,40);
    RmsIntEnd->setMaximumSize(100,40);
    RmsIntStart->setMaximum(9999999);
    RmsIntEnd->setMaximum(9999999);
    RmsIntStart->setValue(500);
    RmsIntEnd->setValue(1500);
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
    startIntegrateLabel->setText("Integration start channel");
    endIntegrateLabel->setText("Integration end channel");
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
        RmsVsTime->graph(i)->setPen(pensForGraphs[i]);
        intVsTime->graph(i)->setPen(pensForGraphs[i]);
        spectrumOnPopupWindow->graph(i)->setPen(pensForGraphs[i]);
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
        RmsVsTime->graph(i)->setSelectable(true);
        intVsTime->graph(i)->setSelectable(true);
        spectrumOnPopupWindow->graph(i)->setSelectable(true);
    }
    // -- setup tsys vs time --
    tsysVsTime->addGraph();
    tsysVsTime->graph(0)->setLineStyle(rt4plot::Series::Disconnected);
    tsysVsTime->graph(0)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 4));
    tsysVsTime->graph(0)->setPen(pensForGraphs[0]);
    tsysVsTime->graph(0)->setSelectable(true);
    connect(RmsVsTime, SIGNAL( selectionChangedByUser() ), this, SLOT(setSelectionOnRms() ) );
    connect(tsysVsTime, SIGNAL( selectionChangedByUser() ), this, SLOT(setSelectionOnTsys() ) );
    connect(intVsTime, SIGNAL( selectionChangedByUser() ), this, SLOT(setSelectionOnInt() ) );
}

void Rms_sec_widget::placeOnGrid()
{
    RmsVsTime_layout->addWidget(RmsVsTime);
    tsysVsTime_layout->addWidget(tsysVsTime);
    intVsTime_layout->addWidget(intVsTime);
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
    // -- data export --
    exportVbox->addWidget(exportRmsVsTme);
    exportVbox->addWidget(exportTsysVsTme);
    exportVbox->addWidget(exportTintVsTme);
    exportVbox->addWidget(exportAllVSTme);
    dataExportGrid->addLayout(exportVbox, 0,0);
    // ---- row stretche ---
    for(int i = 0; i < plotSettingsGrid->rowCount(); i++)
        plotSettingsGrid->setRowStretch(i,1);
    for(int i = 0; i < plotSettingsGrid->columnCount(); i++)
        plotSettingsGrid->setColumnStretch(i,1);
    // -- integration parameters --
    otherToolsGrid->addWidget(intParamsLabel,         0,0,1,4);
    otherToolsGrid->addWidget(startIntegrateLabel,    1,0,1,3);
    otherToolsGrid->addWidget(RmsIntStart,            1,3,1,1);
    otherToolsGrid->addWidget(endIntegrateLabel,      2,0,1,3);
    otherToolsGrid->addWidget(RmsIntEnd,              2,3,1,1);
    otherToolsGrid->addWidget(recalculateIntegration, 3,0,1,4);
//
//    grid->addWidget(stokesParams, 8,8, 1,4);
//    grid->addWidget(IOnRms, 9,8,1,1);
//    grid->addWidget(VOnRms, 9,9,1,1);
//    grid->addWidget(LHCOnRms, 9,10,1,1);
//    grid->addWidget(RHCOnRms, 9,11,1,1);
//    // -- integration parameters --
//    grid->addWidget(intParamsLabel, 10,8,1,4);
//    grid->addWidget(RmsIntStart, 11,11,1,1);
//    grid->addWidget(RmsIntEnd, 12,11,1,1);
//    grid->addWidget(startIntegrateLabel, 11,8,1,3);
//    grid->addWidget(endIntegrateLabel, 12,8,1,3);
//    grid->addWidget(recalculateIntegration, 13,8,1,4);
//    // -- exporting --
//    grid->addWidget(exportingSecLabel,      8,12,1,4);
//    // ---- export vbox ----
//    exportVbox->addWidget(exportRmsVsTme);
//    exportVbox->addWidget(exportTsysVsTme);
//    exportVbox->addWidget(exportTintVsTme);
//    exportVbox->addWidget(exportAllVSTme);
//    grid->addLayout(exportVbox, 9,12,4,4);
//    // -- plot properties --
//    grid->addWidget(graphParamsLabel,     13,12,1,4);
//    grid->addWidget(showPoints,           14,12,1,1);
//    grid->addWidget(showLines,            14,14,1,1);
//    grid->addWidget(rectZoom,             15,12,1,1);
//    grid->addWidget(showSelectedSpectrum, 14,8,2,2);
//    grid->addWidget(autoscaleGraphs,      14,10,2,2);
    tabTools->setObjectName("rmsTools");
    tabTools->addTab(plotSettings, "Plot settings");
    tabTools->addTab(dataExport, "Data export");
    tabTools->addTab(otherTools, "Others");
    grid->addWidget(tabTools, 8,8,8,8);
    // ---- row stretche ---
    for(int i = 0; i < grid->rowCount(); i++)
        grid->setRowStretch(i,1);
    for(int i = 0; i < grid->columnCount(); i++)
        grid->setColumnStretch(i,1);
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
        clearGraphSelections();indexOfTheSpectrum=0;
        if(popupWindowOpened)closePopupWindowSlot();
        if(native_==&localView_)localView_.publish(*dataTable);
        const auto unit=QString::fromStdString(dataTable->intensityUnit());
        RmsVsTime->yAxis->setLabel(unit.isEmpty()?tr("RMS (undeclared)"):tr("RMS (%1)").arg(unit));
        integralLabel_=unit.isEmpty()?tr("Integral (undeclared × km/s)"):tr("Integral (%1 km/s)").arg(unit);
        spectrumOnPopupWindow->yAxis->setLabel(unit.isEmpty()?tr("Amplitude (undeclared)"):tr("Amplitude (%1)").arg(unit));
        const auto channels=static_cast<int>(dataTable->commonChannelCount());
        RmsIntStart->setMaximum(channels);RmsIntEnd->setMaximum(channels);
        RmsIntStart->setMinimum(1);RmsIntEnd->setMinimum(1);
        tsysVsTime->graph(0)->setStableSource(dataTable->size(),[this](std::size_t i){
            if(i>=dataTable->size())return rt4plot::Point{NAN,NAN};
            const auto& o=dataTable->observation(i);return rt4plot::Point{o.mjd,o.systemTemperature};});
        fitY(tsysVsTime);tsysVsTime->replot();
    }
    if(rmsChanged){
        for(int pol=0;pol<4;++pol)RmsVsTime->graph(pol)->setStableSource(dataTable->size(),[this,pol](std::size_t i){
            if(i>=dataTable->size())return rt4plot::Point{NAN,NAN};
            const auto& o=dataTable->observation(i);return rt4plot::Point{o.mjd,o.rms[pol]};});
        fitY(RmsVsTime);RmsVsTime->replot();
    }
    if(fresh)autoscaleTimeAxes();
    preparedRevision_=revision;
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
void Rms_sec_widget::stopIntegration()
{
    if(integrationTimer_.isActive()){
        integrationTimer_.stop();
        // Harvest already-computed results for reuse without displaying a
        // hidden plot. A still-running job is cancelled and joined.
        try{dataTable->cachedIntegration(requestedFirst_,requestedLast_);}catch(...){}
        dataTable->cancelIntegration();
    }
    setProperty("integrationBusy",false);
    exportTintVsTme->setEnabled(true);exportAllVSTme->setEnabled(true);
}
void Rms_sec_widget::integrationError(const QString& reason)
{
    integrationTimer_.stop();integrationFailed_=true;displayedIntegration_.reset();
    for(int pol=0;pol<4;++pol)intVsTime->graph(pol)->data()->clear();
    intVsTime->yAxis->setLabel(tr("Integral unavailable (grids/bounds)"));
    intVsTime->setToolTip(reason);intVsTime->replot();
    exportTintVsTme->setEnabled(true);exportAllVSTme->setEnabled(true);
    updateIntegrationMetrics();qWarning()<<reason;
}
void Rms_sec_widget::startIntegration(bool retry)
{
    setProperty("integrationComputeMs",0.);setProperty("dashboardPublicationMs",0.);
    setProperty("integrationFluxMs",0.);setProperty("integrationNoiseMs",0.);setProperty("integrationGridMs",0.);
    if(dataTable->empty()||!isVisible())return;
    const auto revision=dataTable->dataRevision();
    const int first=RmsIntStart->value(),last=RmsIntEnd->value();
    if(displayedIntegration_&&displayedIntegration_->revision==revision&&displayedIntegration_->first==first&&displayedIntegration_->last==last)return;
    if(requestedRevision_&&*requestedRevision_==revision&&requestedFirst_==first&&requestedLast_==last&&(integrationBusy()||(integrationFailed_&&!retry)))return;
    stopIntegration();requestedRevision_=revision;requestedFirst_=first;requestedLast_=last;integrationFailed_=false;
    try{
        dataTable->requestIntegration(first,last);
        if(auto result=dataTable->pollIntegration(first,last)){publishIntegration(std::move(result));return;}
        // Never label stale previously computed values with new bounds.
        // If only noise changed the old flux is still scientifically valid.
        if(!displayedIntegration_||displayedIntegration_->revision.dataset!=revision.dataset||displayedIntegration_->revision.flux!=revision.flux||displayedIntegration_->first!=first||displayedIntegration_->last!=last){
            displayedIntegration_.reset();for(int pol=0;pol<4;++pol)intVsTime->graph(pol)->data()->clear();
            intVsTime->yAxis->setLabel(tr("Integral (computing…)"));intVsTime->replot();
        }
        exportTintVsTme->setEnabled(false);exportAllVSTme->setEnabled(false);
        integrationTimer_.start();updateIntegrationMetrics();
    }catch(const std::exception& e){integrationError(QString::fromUtf8(e.what()));}
}
void Rms_sec_widget::pollIntegration()
{
    if(!isVisible()||!requestedRevision_||requestedFirst_!=RmsIntStart->value()||requestedLast_!=RmsIntEnd->value()){
        stopIntegration();return;
    }
    if(*requestedRevision_!=dataTable->dataRevision()){stopIntegration();fillWithData();return;}
    try{
        if(auto result=dataTable->pollIntegration(requestedFirst_,requestedLast_))publishIntegration(std::move(result));
        else if(!dataTable->integrationPending(requestedFirst_,requestedLast_)){stopIntegration();startIntegration();}
    }
    catch(const std::exception& e){integrationError(QString::fromUtf8(e.what()));}
}
void Rms_sec_widget::publishIntegration(std::shared_ptr<const IntegrationResult> result)
{
    QElapsedTimer publication;publication.start();const auto done=qScopeGuard([&]{setProperty("dashboardPublicationMs",publication.nsecsElapsed()/1e6);});
    integrationTimer_.stop();
    if(!isVisible()||result->revision!=dataTable->dataRevision()||result->first!=RmsIntStart->value()||result->last!=RmsIntEnd->value()){updateIntegrationMetrics();return;}
    const bool fluxChanged=!displayedIntegration_||displayedIntegration_->flux!=result->flux;
    displayedIntegration_=std::move(result);
    if(fluxChanged){
        intVsTime->yAxis->setLabel(integralLabel_);
        intVsTime->setToolTip({});
        const auto values=displayedIntegration_->flux;
        for(int pol=0;pol<4;++pol)intVsTime->graph(pol)->setStableSource((*values)[pol].size(),[this,values,pol](std::size_t i){
            if(i>=dataTable->size())return rt4plot::Point{NAN,NAN};
            return rt4plot::Point{dataTable->observation(i).mjd,(*values)[pol][i]};});
        fitY(intVsTime);intVsTime->replot();
    }
    exportTintVsTme->setEnabled(true);exportAllVSTme->setEnabled(true);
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

int Rms_sec_widget::getChannel(QSpinBox * pole)
{
    return pole->value();
}

void Rms_sec_widget::setDarkMode()
{
    // -- wykresy, tła --
QPen spinesPen(Qt::white);
QPen background(Qt::transparent);
colorCanvas(background, spinesPen);
    // -- dane --
QPen dataPen(QColor(135,206,250));
    RmsVsTime->graph(0)->setPen(dataPen);
    RmsVsTime->graph(1)->setPen(QPen(Qt::white));
    intVsTime->graph(0)->setPen(dataPen);
    intVsTime->graph(1)->setPen(QPen(Qt::white));
    tsysVsTime->graph(0)->setPen(dataPen);
    spectrumOnPopupWindow->graph(0)->setPen(dataPen);
    spectrumOnPopupWindow->graph(1)->setPen(QPen(Qt::white));
    for (auto* plot : {RmsVsTime, intVsTime, spectrumOnPopupWindow}) {
        plot->graph(2)->setPen(QPen(Qt::red));
        plot->graph(3)->setPen(QPen(Qt::green));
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
            plot->graph(index)->setPen(polarizationPens[index]);
    }
    tsysVsTime->graph(0)->setPen(polarizationPens[0]);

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
    int min = getChannel(RmsIntStart);
    int max = getChannel(RmsIntEnd);
    const auto destination = chooseExportPath(this, dataTable->getIntegrationFileName(min, max));
    if (!destination) return;
    try {
        if(displayedIntegration_&&displayedIntegration_->revision==dataTable->dataRevision()&&displayedIntegration_->first==min&&displayedIntegration_->last==max)
            dataTable->exportIntegration(*displayedIntegration_,dataTable->includesIsoTime(),*destination);
        else dataTable->integrate4Pols(min,max,dataTable->includesIsoTime(),*destination);
    } catch (const std::exception& error) {
        CustomMessageBox message("Integration error", QString::fromUtf8(error.what()), this);
        message.exec();
        return;
    }
    // --- wiadomość końcowa ---
std::string message = "";
    message = "Integrated over channels " + std::to_string(min) + " -> " + std::to_string(max) + "\n" + "Saved to " + *destination;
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
exportRmsVsTimeSlot();
exportTsysVsTimeSlot();
exportTintVsTimeSlot();
}

void Rms_sec_widget::recalculateIntegrationSlot()
{
    startIntegration(true);
}

void Rms_sec_widget::setSelectionOnRms()
{
  // -- gdy klinkie się tak, żeby selection się wyzerowało --
  if(RmsVsTime->selectedGraphs().size() == 0)
  {
rt4plot::SelectedPoint selection;
      for(int i = 0; i < 4; i++)
          {
              RmsVsTime->graph(i)->setSelection(selection);
              intVsTime->graph(i)->setSelection(selection);
          }
          tsysVsTime->graph(0)->setSelection(selection);
replotGraphs();
      return;
  }
setSelectionForPlot(RmsVsTime, tsysVsTime, intVsTime);
replotGraphs();
}

void Rms_sec_widget::setSelectionOnTsys()
{
    // -- gdy klinkie się tak, żeby selection się wyzerowało --
    if(tsysVsTime->selectedGraphs().size() == 0)
    {
rt4plot::SelectedPoint selection;
        for(int i = 0; i < 4; i++)
            {
                RmsVsTime->graph(i)->setSelection(selection);
                intVsTime->graph(i)->setSelection(selection);
            }
            tsysVsTime->graph(0)->setSelection(selection);
replotGraphs();
        return;
    }
setSelectionForPlot(tsysVsTime, RmsVsTime, intVsTime);
replotGraphs();
}

void Rms_sec_widget::setSelectionOnInt()
{
    // -- gdy klinkie się tak, żeby selection się wyzerowało --
    if(intVsTime->selectedGraphs().size() == 0)
    {
rt4plot::SelectedPoint selection;
        for(int i = 0; i < 4; i++)
            {
                RmsVsTime->graph(i)->setSelection(selection);
                intVsTime->graph(i)->setSelection(selection);
            }
            tsysVsTime->graph(0)->setSelection(selection);
replotGraphs();
        return;
    }
setSelectionForPlot(intVsTime, RmsVsTime, tsysVsTime);
replotGraphs();
}

void Rms_sec_widget::setSelectionForPlot(rt4plot::Chart *plotSelection, rt4plot::Chart *plot1, rt4plot::Chart *plot2)
{
    // -- bierzemy selection --
rt4plot::SelectedPoint selection = plotSelection->selectedGraphs().constFirst()->selection();
    // -- zaznaczamy selection na graphah --
    for(int i = 0; i < plotSelection->graphCount(); i++)
plotSelection->graph(i)->setSelection(selection);
    for(int i = 0; i < plot1->graphCount(); i++)
plot1->graph(i)->setSelection(selection);
    for(int i = 0; i < plot2->graphCount(); i++)
plot2->graph(i)->setSelection(selection);
}

void Rms_sec_widget::showPopupWindowSlot()
{
    // -- zabezpieczenie --
    if(RmsVsTime->selectedGraphs().size() == 0)
        return;
    // wyciągamy indeks (xD ile tego)
    int index = RmsVsTime->selectedGraphs().constFirst()->selection().index;
    if (index > (int) dataTable->size()-1)
        return;
    // zapełniamy popup window danymi
fillPopupWindowWithData(index);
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
    label_to_popup_window += "Tsys (K): " + std::to_string(dataTable->observation(index).systemTemperature) +"\n\n";
    const auto unit = dataTable->observation(index).unitSummary();
    spectrumOnPopupWindow->yAxis->setLabel(tr("Amplitude (%1)").arg(QString::fromStdString(unit.empty()?"undeclared":unit)));
    label_to_popup_window += "RMS unit: " + (unit.empty() ? "undeclared" : unit) + "\n";
    label_to_popup_window += "RMS (I): " + std::to_string(dataTable->observation(index).rms[StokesI]) + " " + dataTable->observation(index).displayUnit(StokesI) +"\n";
    label_to_popup_window += "RMS (V): " + std::to_string(dataTable->observation(index).rms[StokesV]) + " " + dataTable->observation(index).displayUnit(StokesV) +"\n";
    label_to_popup_window += "RMS (LHC): " + std::to_string(dataTable->observation(index).rms[Lhc]) + " " + dataTable->observation(index).displayUnit(Lhc) +"\n";
    label_to_popup_window += "RMS (RHC): " + std::to_string(dataTable->observation(index).rms[Rhc]) + " " + dataTable->observation(index).displayUnit(Rhc) +"\n\n";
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

void Rms_sec_widget::clearGraphSelections()
{
    for(auto &i: RmsVsTime->selectedGraphs())
        i->selection().clear();
    for(auto &i: tsysVsTime->selectedGraphs())
        i->selection().clear();
    for(auto &i: intVsTime->selectedGraphs())
        i->selection().clear();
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
