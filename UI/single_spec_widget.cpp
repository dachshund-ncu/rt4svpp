#include "UI/plot_backend_choice.h"
#include "export_destination.h"
#include "single_spec_widget.h"

#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <array>

namespace {
QString observationLabel(int epoch, const Observation& observation)
{
    return QStringLiteral("[%1] %2").arg(epoch).arg(QString::fromStdString(observation.isoTime));
}
}

single_spec_widget::single_spec_widget(spectral_container * dataTable,rt4plot::ResourceManager* resources,const rt4plot::DatasetView* native)
    : dataTable(dataTable), SingleSpectrumWidget(new rt4plot::Chart(this,resources,nullptr,applicationPlotBackend())),native_(native?native:&localView_)
{
    SingleSpectrumWidget->setRetainHiddenSurface(true);
    SingleSpectrumWidget->host()->setDiagnosticName(tr("Single Spectrum"));
    setAttribute(Qt::WA_StyledBackground);
    setProperty("appSurface", "view");
    this->setVisible(false);
    setUpButtons();
    placeEverythingTogether();
    connectEv();
    setUpGraphs();
}

single_spec_widget::~single_spec_widget(){delete SingleSpectrumWidget;}

void single_spec_widget::setUpButtons()
{
    // -- rozmiary --
    savePlotsOnSingleSpectrum->setMinimumSize(0,0);
    displayPlotOnSingleSpectrum->setMinimumSize(0,0);
    setDefaultRangeButton->setMinimumSize(0,0);
    eraseLastGraph->setMinimumSize(0,0);
    saveAllSpectraToGnuplot->setMinimumSize(0,0);
    savePlotsOnSingleSpectrum->setMaximumSize(10000,10000);
    displayPlotOnSingleSpectrum->setMaximumSize(10000,10000);
    setDefaultRangeButton->setMaximumSize(10000,10000);
    eraseLastGraph->setMaximumSize(10000,10000);
    saveAllSpectraToGnuplot->setMaximumSize(10000,10000);
    // -- teksty --
    savePlotsOnSingleSpectrum->setText("Save plots from single spectrum");
    displayPlotOnSingleSpectrum->setText("Display plot on single spectrum");
    setDefaultRangeButton->setText("Set default range");
    eraseLastGraph->setText("Erase last graph");
    saveAllSpectraToGnuplot->setText(tr("Export all spectra"));
    showLegend->setChecked(true);
    showLegend->setEnabled(false);
}

void single_spec_widget::placeEverythingTogether()
{
    singleSpectrumWidget__layout->addWidget(SingleSpectrumWidget);
    // -- dodajemy widgety do grida --
    grid->addWidget(singleSpectrumWidget_w, 0,0,18,4);
    auto* controls = new customWidget(this);
    auto* controlsLayout = new QVBoxLayout(controls);
    controlsLayout->setContentsMargins(8, 8, 8, 8);
    controlsLayout->addWidget(savePlotsOnSingleSpectrum);
    controlsLayout->addWidget(displayPlotOnSingleSpectrum);
    controlsLayout->addWidget(setDefaultRangeButton);
    controlsLayout->addWidget(eraseLastGraph);
    controlsLayout->addWidget(saveAllSpectraToGnuplot);
    controlsLayout->addWidget(showLegend);
    controlsLayout->addWidget(listOfObservations, 1);
    grid->addWidget(controls, 0, 4, 18, 1);
    // -- usztywniamy szerokość kolumny --
    grid->setColumnStretch(0,2);
    grid->setColumnStretch(1,2);
    grid->setColumnStretch(2,2);
    grid->setColumnStretch(3,2);
    grid->setSpacing(10);
}

void single_spec_widget::fillListWithObservations()
{
    listOfObservations->clear();
    for (std::size_t epoch = 0; epoch < dataTable->size(); ++epoch)
        listOfObservations->addItem(observationLabel(epoch, dataTable->observation(epoch)));
}

void single_spec_widget::updateObservationHighlight(int epoch)
{
    auto* item = listOfObservations->item(epoch);
    if (!item)
        return;

    const bool plotted = std::find(epochsPlotted.begin(), epochsPlotted.end(), epoch) != epochsPlotted.end();
    QFont font = listOfObservations->font();
    font.setBold(plotted);
    item->setFont(font);
    const QColor highlight = darkMode ? QColor("#243953") : QColor("#F3DFE7");
    item->setBackground(plotted ? QBrush(highlight) : QBrush());
}

void single_spec_widget::updateLegendVisibility()
{
    auto diagnostic = plottedUnits.empty() ? dataTable->unitDiagnostic() : AmplitudeUnitSummary{};
    for (const auto& unit : plottedUnits) diagnostic.merge(unit);
    SingleSpectrumWidget->yAxis->setLabel(tr("Amplitude (%1)").arg(QString::fromStdString(diagnostic.display())));
    showLegend->setEnabled(!epochsPlotted.empty());
    SingleSpectrumWidget->legend->setVisible(showLegend->isChecked() && !epochsPlotted.empty());
    queuePlotRefresh();
}

void single_spec_widget::queuePlotRefresh()
{
    if (SingleSpectrumWidget->isVisible())
        SingleSpectrumWidget->replot(rt4plot::Chart::Queued);
    else
        refreshPending = true;
}

void single_spec_widget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if(listPending_){fillListWithObservations();listPending_=false;for(int epoch:epochsPlotted)updateObservationHighlight(epoch);updateLegendVisibility();}
    if (fitPending) {
        rescaleGraph(SingleSpectrumWidget);
        fitPending = false;
    }
    if(refreshPending){refreshPending=false;SingleSpectrumWidget->replot();}
}

void single_spec_widget::styleSpectrum(rt4plot::Series* graph, std::size_t index) const
{
    // Each pair keeps the same hue across themes and contrasts with the plot background.
    static constexpr std::array<QRgb, 8> light = {
        0xFF1764B7, 0xFFBC4B00, 0xFF137B65, 0xFF9B378B,
        0xFF967000, 0xFF306D86, 0xFFB23548, 0xFF5849AC
    };
    static constexpr std::array<QRgb, 8> dark = {
        0xFF68AFFF, 0xFFFFAD65, 0xFF55D4AE, 0xFFE292CF,
        0xFFE4C453, 0xFF72C7E6, 0xFFFF8294, 0xFFAA9AF8
    };
    static constexpr std::array styles = {Qt::SolidLine, Qt::DashLine, Qt::DashDotLine};
    QPen pen(QColor::fromRgb((darkMode ? dark : light)[index % light.size()]));
    // rt4plot::Chart can draw a one-pixel stroke through Qt's fast cosmetic pen path.
    pen.setWidthF(1.0);
    pen.setStyle(styles[(index / light.size()) % styles.size()]);
    graph->setPen(pen);
    pen.setWidthF(2.5);
    graph->selectionPen=pen;
    graph->setSelectable(true);
}

void single_spec_widget::connectEv()
{
    //

    // -- przyciski --
    connect(displayPlotOnSingleSpectrum, SIGNAL(clicked()), this, SLOT(add() ));
    connect(savePlotsOnSingleSpectrum, SIGNAL(clicked()), this, SLOT(savePlotsOnSingleSpectrumSlot() ));
    connect(setDefaultRangeButton, SIGNAL(clicked()), this, SLOT(setDefaultRangeSlot() ));
    connect(eraseLastGraph, SIGNAL(clicked()), this, SLOT(pop() ));
    connect(saveAllSpectraToGnuplot, SIGNAL(clicked()), this, SLOT(saveAllSpectraToGnuplotSlot() ));
    connect(showLegend, &QCheckBox::toggled, this, &single_spec_widget::updateLegendVisibility);

    // -- akcje na widmie single spectrum --
    connect(SingleSpectrumWidget->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), SingleSpectrumWidget->xAxis2, SLOT(setRange(rt4plot::Range)));
    connect(SingleSpectrumWidget->yAxis, SIGNAL(rangeChanged(rt4plot::Range)), SingleSpectrumWidget->yAxis2, SLOT(setRange(rt4plot::Range)));
}

void single_spec_widget::setUpGraphs()
{
    // -- podpis osi x --
    SingleSpectrumWidget->xAxis->setLabel("Velocity (km/s)");
    // -- ticki na górnej i prawej osi --
    SingleSpectrumWidget->yAxis2->setVisible(true);
    SingleSpectrumWidget->xAxis2->setVisible(true);
    SingleSpectrumWidget->xAxis2->setTickLabels(false);
    SingleSpectrumWidget->yAxis2->setTickLabels(false);
    // -- interakcje --
    SingleSpectrumWidget->setInteractions(rt4plot::Chart::Zoom | rt4plot::Chart::Select);
    SingleSpectrumWidget->axisRect()->setRangeZoom(Qt::Horizontal| Qt::Vertical);
    SingleSpectrumWidget->setSelectionRectMode(rt4plot::Chart::BoxZoom);
    // -- krzyżyk --
    SingleSpectrumWidget->setCursor(QCursor(Qt::CrossCursor));
    SingleSpectrumWidget->legend->setMargins(QMargins(8, 4, 8, 4));
}

void single_spec_widget::rescaleGraph(rt4plot::Chart * plot)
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

void single_spec_widget::addSpectrumToPlot(int epochNo, Polarization polarization)
{
    if (epochNo < 0 || static_cast<std::size_t>(epochNo) >= dataTable->size())
        return;
    const auto& observation = dataTable->observation(epochNo);
    auto* graph = SingleSpectrumWidget->addGraph();
    if(native_==&localView_ && localView_.data()!=dataTable)localView_.publish(*dataTable);
    graph->setNative(*native_,epochNo,polarization);
    static constexpr std::array polarizationNames = {"I", "V", "LHC", "RHC"};
    graph->setName(QStringLiteral("%1 · %2").arg(observationLabel(epochNo, observation),
                                                QLatin1String(polarizationNames[polarization])));
    if(dataTable->mixedUnits()) graph->setName(graph->name()+QStringLiteral(" (%1)").arg(QString::fromStdString(observation.displayUnit(polarization))));
    plottedUnits.push_back(observation.unitDiagnostic(polarization));
    styleSpectrum(graph, epochsPlotted.size());
    epochsPlotted.push_back(epochNo);
    if (epochsPlotted.size() == 1){
        if(isVisible())rescaleGraph(SingleSpectrumWidget);else fitPending=true;
    }
    updateObservationHighlight(epochNo);
    updateLegendVisibility();
}

void single_spec_widget::add()
{
    if (listOfObservations->currentRow() == -1)
        return;
    addSpectrumToPlot(listOfObservations->currentRow());
}

void single_spec_widget::pop()
{
    if (epochsPlotted.empty())
        return;
    const int epoch = epochsPlotted.back();
    epochsPlotted.pop_back();
    plottedUnits.pop_back();
    SingleSpectrumWidget->removeGraph(epochsPlotted.size());
    updateObservationHighlight(epoch);
    updateLegendVisibility();
}
void single_spec_widget::setDefaultRangeSlot()
{
    if (isVisible())
        rescaleGraph(SingleSpectrumWidget);
    else
        fitPending = true;
    queuePlotRefresh();
}
void single_spec_widget::savePlotsOnSingleSpectrumSlot()
{
    if (epochsPlotted.empty()) return;
    std::vector<int> epochs;
    for (int epoch : epochsPlotted)
        if (std::find(epochs.begin(), epochs.end(), epoch + 1) == epochs.end())
            epochs.push_back(epoch + 1);
    std::optional<std::vector<std::string>> paths;
    if (epochs.size() == 1) {
        const auto path = chooseExportPath(this, dataTable->getFileNameForAsciiSave(epochs.front()));
        if (path) paths = std::vector<std::string>{*path};
    } else {
        paths = chooseSpectrumDestinations(this, *dataTable, epochs);
    }
    if (!paths) return;
    std::string message = "Saved to: ";
    if (!runDataAction(this, "Spectrum export error", [&] {
        for (std::size_t i = 0; i < epochs.size(); ++i) {
            dataTable->saveSpectrum(epochs[i], (*paths)[i]);
            message += (*paths)[i] + "\n";
        }
    })) return;
    if (automaticExportDestination()) {
        CustomMessageBox dialog("Message to you", QString::fromStdString(message), this);
        dialog.exec();
    }
}

void single_spec_widget::saveAllSpectraToGnuplotSlot()
{
    std::vector<int> epochs;
    for (std::size_t i = 0; i < dataTable->size(); ++i)
        epochs.push_back(i + 1);
    const auto paths = chooseSpectrumDestinations(this, *dataTable, epochs);
    if (!paths) return;
    if (!runDataAction(this, "Spectrum export error", [&] {
        for (std::size_t i = 0; i < epochs.size(); ++i)
            dataTable->saveSpectrum(epochs[i], (*paths)[i]);
    })) return;
    if (automaticExportDestination()) {
        CustomMessageBox dialog("Message to you", tr("Saved all spectra successfully!"), this);
        dialog.exec();
    }
}

void single_spec_widget::darthMode(bool enabled)
{
    darkMode = enabled;
    const QColor foreground = enabled ? QColor(Qt::white) : QColor("#514349");
    SingleSpectrumWidget->setBackground(enabled?QColor("#252525"):QColor("#FBF0F3"));
    colorSpines(SingleSpectrumWidget, QPen(foreground));
    auto* legend = SingleSpectrumWidget->legend;
    legend->setTextColor(foreground);
    legend->setBrush(enabled ? QColor("#E6222222") : QColor("#FBF0F3"));
    legend->setBorderPen(QPen(enabled ? QColor("#505050") : QColor("#D6C4CC")));
    for (std::size_t index = 0; index < epochsPlotted.size(); ++index) {
        styleSpectrum(SingleSpectrumWidget->graph(index), index);
        updateObservationHighlight(epochsPlotted[index]);
    }
    queuePlotRefresh();
}

void single_spec_widget::colorSpines(rt4plot::Chart *plot, QPen pendulum)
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

void single_spec_widget::reset()
{
    const auto unit=dataTable->intensityUnit();
    SingleSpectrumWidget->yAxis->setLabel(unit.empty()?tr("Amplitude (undeclared)"):tr("Amplitude (%1)").arg(QString::fromStdString(unit)));
    SingleSpectrumWidget->clearGraphs();
    if(native_==&localView_)localView_.publish(*dataTable);
    SingleSpectrumWidget->collectObsolete();
    epochsPlotted.clear();
    plottedUnits.clear();
    fitPending = false;
    listOfObservations->clear();listPending_=!dataTable->empty();
    if(isVisible()){fillListWithObservations();listPending_=false;updateLegendVisibility();}
    else{showLegend->setEnabled(false);SingleSpectrumWidget->legend->setVisible(false);refreshPending=true;}
}
