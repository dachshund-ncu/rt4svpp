#include "single_spec_widget.h"
#include "heat_map_widget.h"
#include "UI/custom_ui_elements.h"
#include "UI/plot_backend_choice.h"
#include "export_destination.h"
#include "scientific_stroke.h"

#include <QCheckBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QTabWidget>
#include <QTableView>
#include <QToolButton>
#include <unordered_set>

namespace {
QTableView* workspaceTable(QWidget* parent, QAbstractItemModel* model, const char* name)
{
    auto* table = new QTableView(parent);
    table->setObjectName(name);
    table->setProperty("spectrumWorkspaceTable", true);
    table->setModel(model);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setWordWrap(false);
    table->setShowGrid(false);
    table->verticalHeader()->hide();
    table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 10);
    table->horizontalHeader()->setMinimumSectionSize(38);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    return table;
}

QWidget* tabPage(QTabWidget* tabs, const QString& title, QVBoxLayout*& layout)
{
    auto* page = new QWidget(tabs);
    layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    tabs->addTab(page, title);
    return page;
}

void configureColumns(QTableView* table, int stretch, std::initializer_list<int> widths)
{
    int column = 0;
    for (int width : widths) table->setColumnWidth(column++, width);
    table->horizontalHeader()->setSectionResizeMode(stretch, QHeaderView::Stretch);
}

std::vector<int> selectedRows(QTableView* table)
{
    std::vector<int> rows;
    for (const auto& index : table->selectionModel()->selectedRows()) rows.push_back(index.row());
    return rows;
}
}

single_spec_widget::single_spec_widget(spectral_container* data, const rt4plot::DatasetView& native,
                                       rt4plot::ResourceManager* resources)
    : SingleSpectrumWidget(new rt4plot::Chart(this,resources,nullptr,applicationPlotBackend())),
      dataTable(data), native_(native),
      traces_(new SpectrumTraceModel(*data,this)),
      comparison_(new SpectrumComparisonModel(*data,this))
{
    setAttribute(Qt::WA_StyledBackground);
    setProperty("appSurface", "view");
    hide();
    buildWorkspace();
    configurePlot();
    repaint_.setSingleShot(true);
    connect(&repaint_, &QTimer::timeout, this, [this] {
        if (!isVisible() || !refreshPending_) return;
        refreshPending_ = false;
        SingleSpectrumWidget->replot();
    });
    darthMode(true);
    updateTraceActions();
}

single_spec_widget::~single_spec_widget() { delete SingleSpectrumWidget; }

void single_spec_widget::buildWorkspace()
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);
    auto* toolbar = new QHBoxLayout;
    auto* resetRange = new QPushButton(tr("Reset range"),this);
    showLegend_ = new QCheckBox(tr("Show legend"),this);
    showLegend_->setChecked(true);
    auto* exportButton = new QToolButton(this);
    exportButton->setText(tr("Export"));
    exportButton->setPopupMode(QToolButton::InstantPopup);
    auto* exports = new QMenu(exportButton);
    exportPlotted_ = exports->addAction(tr("Export plotted observations…"),this,&single_spec_widget::savePlotsOnSingleSpectrumSlot);
    exportPlotted_->setToolTip(tr("Export full native observations once each, including hidden traces and all polarizations."));
    exports->setToolTipsVisible(true);
    exports->addAction(tr("Export all observations…"),this,&single_spec_widget::saveAllSpectraToGnuplotSlot);
    exportButton->setMenu(exports);
    auto* sidebar = new QPushButton(tr("Side panel"),this);
    sidebar->setCheckable(true);
    sidebar->setChecked(true);
    sidebar->setObjectName("singleSpectrumSidebar");
    toolbar->addWidget(resetRange);
    toolbar->addWidget(showLegend_);
    toolbar->addStretch();
    toolbar->addWidget(exportButton);
    toolbar->addWidget(sidebar);
    layout->addLayout(toolbar);

    auto* splitter = new QSplitter(Qt::Horizontal,this);
    splitter->setObjectName("singleSpectrumSplitter");
    splitter->setChildrenCollapsible(false);
    auto* panel = new customWidget(splitter);
    panel->setMinimumWidth(264);
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(4,4,4,4);
    auto* tabs = new QTabWidget(panel);
    tabs->setObjectName("singleSpectrumTabs");
    tabs->setDocumentMode(true);
    panelLayout->addWidget(tabs);
    splitter->addWidget(SingleSpectrumWidget);
    splitter->addWidget(panel);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setSizes({820, 380});
    layout->addWidget(splitter,1);

    QVBoxLayout* controls = nullptr;
    auto* page = tabPage(tabs,tr("Traces"),controls);
    traceList_ = workspaceTable(page,traces_,"singleSpectrumTraces");
    traceList_->setAccessibleName(tr("Plotted traces"));
    traceList_->setIconSize(QSize(28,12));
    configureColumns(traceList_,0,{180,49,82});
    controls->addWidget(traceList_,1);
    auto* removeBar = new QHBoxLayout;
    removeButton_ = new QPushButton(tr("Remove selected"),page);
    removeButton_->setObjectName("singleSpectrumRemoveSelected");
    removeLast_ = new QPushButton(tr("Remove last"),page);
    clearButton_ = new QPushButton(tr("Clear"),page);
    clearButton_->setObjectName("singleSpectrumClear");
    removeBar->addWidget(removeButton_,1);
    removeBar->addWidget(removeLast_);
    removeBar->addWidget(clearButton_);
    controls->addLayout(removeBar);

    page = tabPage(tabs,tr("Compare"),controls);
    auto* referenceBar = new QHBoxLayout;
    auto* referenceLabel = new QLabel(tr("Reference (km/s)"),page);
    reference_ = new QLineEdit(page);
    reference_->setObjectName("singleSpectrumReference");
    reference_->setPlaceholderText(tr("Enter a value or click plot"));
    reference_->setClearButtonEnabled(true);
    referenceLabel->setBuddy(reference_);
    referenceBar->addWidget(referenceLabel);
    referenceBar->addWidget(reference_,1);
    controls->addLayout(referenceBar);
    comparisonWarning_ = new QLabel(page);
    comparisonWarning_->setWordWrap(true);
    comparisonWarning_->hide();
    controls->addWidget(comparisonWarning_);
    auto* comparisonTable = workspaceTable(page,comparison_,"singleSpectrumComparison");
    comparisonTable->setAccessibleName(tr("Native samples from visible spectra"));
    configureColumns(comparisonTable,0,{110,78,40,78,79});
    controls->addWidget(comparisonTable,1);

    connect(sidebar,&QPushButton::toggled,panel,&QWidget::setVisible);
    connect(resetRange,&QPushButton::clicked,this,&single_spec_widget::setDefaultRangeSlot);
    connect(showLegend_,&QCheckBox::toggled,this,&single_spec_widget::updatePlotLabels);
    connect(removeButton_,&QPushButton::clicked,this,&single_spec_widget::removeSelected);
    connect(removeLast_,&QPushButton::clicked,this,&single_spec_widget::pop);
    connect(clearButton_,&QPushButton::clicked,this,&single_spec_widget::clearTraces);
    auto* removeShortcut = new QShortcut(QKeySequence(Qt::Key_Delete),traceList_);
    removeShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(removeShortcut,&QShortcut::activated,this,&single_spec_widget::removeSelected);
    connect(traceList_->selectionModel(),&QItemSelectionModel::selectionChanged,this,&single_spec_widget::updateTraceActions);
    connect(traceList_->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this](const QModelIndex& current) {
        if (!updatingTraceSelection_ && current.isValid() && current.row() < traces_->rowCount())
            emphasize(traces_->traces()[current.row()].graph);
    });
    connect(traceList_,&QTableView::clicked,this,[this](const QModelIndex& index) {
        if (index.isValid()) emphasize(traces_->traces()[index.row()].graph);
    });
    connect(traces_,&SpectrumTraceModel::dataChanged,this,[this](const QModelIndex&,const QModelIndex&,const QList<int>& roles) {
        if (!roles.contains(Qt::CheckStateRole)) return;
        updateComparison();
        updatePlotLabels();
    });
    connect(reference_,&QLineEdit::editingFinished,this,&single_spec_widget::readReference);
}

void single_spec_widget::configurePlot()
{
    auto* plot = SingleSpectrumWidget;
    plot->setRetainHiddenSurface(true);
    plot->host()->setDiagnosticName(tr("Single Spectrum"));
    plot->xAxis->setLabel(tr("Velocity (km/s)"));
    plot->yAxis->setLabel(tr("Amplitude"));
    plot->xAxis2->setVisible(true);
    plot->yAxis2->setVisible(true);
    plot->xAxis2->setTickLabels(false);
    plot->yAxis2->setTickLabels(false);
    plot->setInteractions(rt4plot::Chart::Zoom | rt4plot::Chart::Select);
    plot->axisRect()->setRangeZoom(Qt::Horizontal | Qt::Vertical);
    plot->setSelectionRectMode(rt4plot::Chart::BoxZoom);
    plot->setCursor(Qt::CrossCursor);
    plot->legend->setMargins(QMargins(8,4,8,4));
    velocityLine_ = new rt4plot::StraightLineAnnotation(plot);
    velocityLine_->setPen(QPen(QColor("#009e90"),1,Qt::DashLine));
    velocityLine_->setVisible(false);
    referenceLine_ = new rt4plot::StraightLineAnnotation(plot);
    referenceLine_->setVisible(false);
    connect(plot->xAxis,&rt4plot::ChartAxis::rangeChanged,this,[plot](const auto& range){plot->xAxis2->setRange(range);});
    connect(plot->yAxis,&rt4plot::ChartAxis::rangeChanged,this,[plot](const auto& range){plot->yAxis2->setRange(range);});
    connect(plot,&rt4plot::Chart::plotClicked,this,&single_spec_widget::plotClicked);
}

void single_spec_widget::bindSelection(heat_map_widget* map)
{
    map_ = map;
    // The plots borrow native rows. Refresh derived comparisons in place
    // without disturbing the chosen reference velocity or camera.
    connect(map, &heat_map_widget::nativeSpectraChanged, this, [this] {
        if (isVisible()) updateComparison();
        queuePlotRefresh();
    });
    connect(map, &heat_map_widget::nativeSelectionChanged, this, [this] {
        const double velocity = map_->requestedVelocity();
        velocityLine_->start->setCoords(velocity,0);
        velocityLine_->end->setCoords(velocity,1);
        velocityLine_->setVisible(true);
        selectionPending_ = true;
        if (isVisible()) showSelection();
    });
}

void single_spec_widget::showSelection()
{
    selectionPending_ = false;
    const auto selected = map_->selectedObservation();
    if (!selected) return;
    const auto id = *selected;
    const auto pol = map_->selectedPolarization();
    // This preview is transient. Collected traces retain their order,
    // visibility, comparison rows and export membership.
    if (traces_->find(id.generation,int(id.epoch),pol) >= 0) {
        if (current_) SingleSpectrumWidget->removeGraph(current_);
        current_ = nullptr;
    } else if (!current_ || current_->native()->trace.epoch != id.epoch || current_->native()->trace.pol != pol) {
        if (!current_) {
            current_ = SingleSpectrumWidget->addGraph();
            if (!traces_->rowCount()) fitPending_ = true;
        }
        current_->setNative(native_,id.epoch,pol);
        current_->setPen(scientific_stroke::trace(QColor("#009e90")));
        current_->setName(tr("Current [%1] · %2").arg(id.epoch+1).arg(spectrumPolarization(pol)));
    }
    if (isVisible() && fitPending_) {
        rescaleGraph();
        fitPending_ = false;
    }
    updatePlotLabels();
}

void single_spec_widget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (selectionPending_) showSelection();
    if (fitPending_) { rescaleGraph(); fitPending_ = false; }
    if (comparisonRevision_ != native_.revisions()->payload) updateComparison();
    if (refreshPending_) {
        refreshPending_ = false;
        SingleSpectrumWidget->replot();
    }
}

void single_spec_widget::queuePlotRefresh()
{
    refreshPending_ = true;
    if (isVisible() && !repaint_.isActive()) repaint_.start(0);
}

void single_spec_widget::rescaleGraph()
{
    SingleSpectrumWidget->rescaleAxes();
    for (auto* axis : {SingleSpectrumWidget->xAxis,SingleSpectrumWidget->yAxis}) {
        const auto range = axis->range();
        axis->setRange(range.lower-0.05*range.span(), range.upper+0.05*range.span());
    }
}

void single_spec_widget::styleSpectrum(const SpectrumTrace& trace) const
{
    // Keep each trace's hue and dash assignment through removals and theme changes.
    static constexpr std::array<QRgb, 8> light = {
        0xFF1764B7, 0xFFBC4B00, 0xFF137B65, 0xFF9B378B,
        0xFF967000, 0xFF306D86, 0xFFB23548, 0xFF5849AC
    };
    static constexpr std::array<QRgb, 8> dark = {
        0xFF68AFFF, 0xFFFFAD65, 0xFF55D4AE, 0xFFE292CF,
        0xFFE4C453, 0xFF72C7E6, 0xFFFF8294, 0xFFAA9AF8
    };
    static constexpr std::array styles{Qt::SolidLine,Qt::DashLine,Qt::DashDotLine};
    const auto color = QColor::fromRgb((darkMode_ ? dark : light)[trace.style % light.size()]);
    const auto style = styles[(trace.style / light.size()) % styles.size()];
    trace.graph->setPen(scientific_stroke::trace(color,trace.graph==emphasized_ ?
                        scientific_stroke::emphasized : scientific_stroke::ordinary,style));
    trace.graph->selectionPen = scientific_stroke::trace(color,scientific_stroke::selectionMarker,style);
    trace.graph->setSelectable(true);
}

void single_spec_widget::addSpectrumToPlot(int epoch, Polarization pol)
{
    if (epoch < 0 || std::size_t(epoch) >= native_.size() || std::size_t(pol) >= polarizationCount)
        return;

    selectionPending_ = false;
    if (current_) {
        SingleSpectrumWidget->removeGraph(current_);
        current_ = nullptr;
        updatePlotLabels();
    }
    const auto generation = native_.generation();
    const int row = traces_->find(generation,epoch,pol);
    if (row >= 0) {
        traces_->setData(traces_->index(row,0),Qt::Checked,Qt::CheckStateRole);
        selectTrace(row);
        return;
    }

    const bool first = traces_->rowCount() == 0;
    const auto& observation = native_.record(epoch);
    auto* graph = SingleSpectrumWidget->addGraph();
    graph->setNative(native_,epoch,pol);
    auto name = QStringLiteral("[%1]").arg(epoch + 1);
    if (!observation.isoTime.empty()) name += QLatin1Char(' ') + QString::fromStdString(observation.isoTime);
    name += QStringLiteral(" · ") + spectrumPolarization(pol);
    graph->setName(name);
    const SpectrumTrace trace{generation,epoch,pol,nextStyle_++,graph};
    styleSpectrum(trace);
    traces_->append(trace);
    updateComparison();
    updatePlotLabels();
    if (first) {
        if (isVisible()) rescaleGraph();
        else fitPending_ = true;
    }
    updateTraceActions();
}

void single_spec_widget::selectTrace(int row)
{
    const auto index = traces_->index(row,0);
    {
        const QScopedValueRollback<bool> selecting(updatingTraceSelection_,true);
        traceList_->selectionModel()->setCurrentIndex(index,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
    }
    traceList_->scrollTo(index,QAbstractItemView::EnsureVisible);
    emphasize(traces_->traces()[row].graph);
}

void single_spec_widget::emphasize(rt4plot::Series* graph)
{
    if (graph == emphasized_) return;
    if (emphasized_) {
        auto pen = emphasized_->pen();
        pen.setWidthF(scientific_stroke::ordinary);
        emphasized_->setPen(pen);
        emphasized_->selection().clear();
    }
    emphasized_ = graph;
    if (graph) {
        auto pen = graph->pen();
        pen.setWidthF(scientific_stroke::emphasized);
        graph->setPen(pen);
    }
    queuePlotRefresh();
}

void single_spec_widget::pop()
{
    if (traces_->rowCount()) removeRows({traces_->rowCount()-1});
}

void single_spec_widget::removeSelected() { removeRows(selectedRows(traceList_)); }

void single_spec_widget::removeRows(std::vector<int> rows)
{
    if (rows.empty()) return;
    if (rows.size() == std::size_t(traces_->rowCount())) { clearTraces(); return; }
    std::sort(rows.begin(),rows.end());
    {
        const QScopedValueRollback<bool> selecting(updatingTraceSelection_,true);
        for (auto last = rows.size(); last;) {
            auto first = last-1;
            while (first && rows[first-1]+1 == rows[first]) --first;
            for (auto i = last; i > first; --i) {
                const auto& trace = traces_->traces()[rows[i-1]];
                if (trace.graph == emphasized_) emphasized_ = nullptr;
            }
            traces_->remove(rows[first],rows[last-1]);
            for (auto i = last; i > first; --i) SingleSpectrumWidget->removeGraph(rows[i-1]);
            last = first;
        }
    }
    traces_->rebuildLookup();
    nextStyle_ = traces_->traces().back().style + 1;
    updateComparison();
    updatePlotLabels();
    updateTraceActions();
}

void single_spec_widget::clearTraces()
{
    emphasized_ = nullptr;
    {
        const QScopedValueRollback<bool> selecting(updatingTraceSelection_,true);
        traces_->clear();
    }
    current_ = nullptr;
    while (SingleSpectrumWidget->graphCount())
        SingleSpectrumWidget->removeGraph(SingleSpectrumWidget->graphCount()-1);
    fitPending_ = false;
    nextStyle_ = 0;
    updateComparison();
    updatePlotLabels();
    updateTraceActions();
}

void single_spec_widget::updateTraceActions()
{
    removeButton_->setEnabled(traceList_->selectionModel()->hasSelection());
    const bool any = traces_->rowCount() != 0;
    removeLast_->setEnabled(any);
    clearButton_->setEnabled(any);
    exportPlotted_->setEnabled(any);
}

void single_spec_widget::updatePlotLabels()
{
    AmplitudeUnitSummary units;
    bool visible = current_ != nullptr;
    if (current_) {
        const auto& trace = current_->native()->trace;
        units.merge(dataTable->observation(trace.epoch).unitDiagnostic(trace.pol));
    }
    for (const auto& trace : traces_->traces())
        if (trace.graph->visible()) {
            units.merge(dataTable->observation(trace.epoch).unitDiagnostic(trace.pol));
            visible = true;
        }
    SingleSpectrumWidget->yAxis->setLabel(visible ? tr("Amplitude (%1)").arg(QString::fromStdString(units.display()))
                                                  : tr("Amplitude"));
    showLegend_->setEnabled(visible);
    SingleSpectrumWidget->legend->setVisible(showLegend_->isChecked() && visible);
    comparisonWarning_->setText(QString::fromStdString(visible ? units.warning() : std::string{}));
    comparisonWarning_->setVisible(!comparisonWarning_->text().isEmpty());
    queuePlotRefresh();
}

void single_spec_widget::updateComparison()
{
    comparisonRevision_ = native_.revisions()->payload;
    comparison_->update(traces_->traces(),referenceVelocity_);
}

void single_spec_widget::setReference(std::optional<double> velocity)
{
    if (referenceVelocity_ == velocity) return;
    referenceVelocity_ = velocity;
    referenceLine_->setVisible(bool(velocity));
    if (velocity) {
        referenceLine_->start->setCoords(*velocity,0.);
        referenceLine_->end->setCoords(*velocity,1.);
        comparison_->setReference(*velocity);
        comparisonRevision_ = native_.revisions()->payload;
    } else updateComparison();
    queuePlotRefresh();
}

void single_spec_widget::readReference()
{
    const auto text = reference_->text().trimmed();
    if (text.isEmpty()) { setReference({}); return; }
    bool ok = false;
    const double velocity = text.toDouble(&ok);
    if (ok && std::isfinite(velocity)) setReference(velocity);
    else reference_->setText(referenceVelocity_ ? QString::number(*referenceVelocity_,'g',17) : QString{});
}

void single_spec_widget::plotClicked(QPointF coordinate)
{
    const auto selected = SingleSpectrumWidget->selectedGraphs();
    if (!selected.isEmpty()) {
        const auto& native = selected.first()->native();
        if (native) {
            const auto& trace = native->trace;
            const int row = traces_->find(trace.generation,int(trace.epoch),trace.pol);
            if (row >= 0) {
                const auto point = selected.first()->selection();
                selectTrace(row);
                selected.first()->setSelection(point);
            }
        }
    }
    if (!std::isfinite(coordinate.x())) return;
    reference_->setText(QString::number(coordinate.x(),'g',17));
    setReference(coordinate.x());
    if (map_) map_->selectVelocity(coordinate.x());
    // Chart publishes the combined selection and annotation immediately after the click.
    refreshPending_ = false;
}

void single_spec_widget::setDefaultRangeSlot()
{
    if (isVisible()) rescaleGraph();
    else fitPending_ = true;
    queuePlotRefresh();
}

void single_spec_widget::savePlotsOnSingleSpectrumSlot()
{
    if (!traces_->rowCount()) return;
    std::vector<int> epochs;
    std::unordered_set<int> represented;
    // The historical plotted export includes every represented observation,
    // regardless of the visibility, selection or polarization of its traces.
    for (const auto& trace : traces_->traces())
        if (represented.insert(trace.epoch).second) epochs.push_back(trace.epoch + 1);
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
    darkMode_ = enabled;
    auto* plot = SingleSpectrumWidget;
    const QPen foreground(enabled ? QColor(Qt::white) : QColor("#514349"));
    plot->setBackground(enabled ? QColor("#252525") : QColor("#FBF0F3"));
    for (auto* axis : {plot->xAxis,plot->xAxis2,plot->yAxis,plot->yAxis2}) {
        axis->setBasePen(foreground);
        axis->setTickLabelColor(foreground.color());
        axis->setSubTickPen(foreground);
        axis->setTickPen(foreground);
        axis->setLabelColor(foreground.color());
    }
    plot->legend->setTextColor(foreground.color());
    plot->legend->setBrush(enabled ? QColor("#E6222222") : QColor("#FBF0F3"));
    plot->legend->setBorderPen(QPen(enabled ? QColor("#505050") : QColor("#D6C4CC")));
    referenceLine_->setPen(QPen(enabled ? QColor("#9BB5C9") : QColor("#626D86"),1.,Qt::DashLine));
    auto palette = reference_->palette();
    palette.setColor(QPalette::PlaceholderText,enabled ? QColor("#BDBDBD") : QColor("#6F5E65"));
    reference_->setPalette(palette);
    for (const auto& trace : traces_->traces()) styleSpectrum(trace);
    traces_->stylesChanged();
    queuePlotRefresh();
}

void single_spec_widget::reset()
{
    selectionPending_ = false;
    velocityLine_->setVisible(false);
    referenceVelocity_.reset();
    reference_->clear();
    referenceLine_->setVisible(false);
    clearTraces();
    SingleSpectrumWidget->collectObsolete();
}
