#include "heat_map_widget.h"
#include "action_icon.h"
#include <iomanip>
#include <sstream>
#include <QMenu>
#include <QMessageBox>
#include <QStyle>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
class SpectrumToolLayout final : public QLayout
{
public:
    explicit SpectrumToolLayout(QWidget* parent) : QLayout(parent)
    {
        setContentsMargins(6, 6, 6, 6);
        setSpacing(6);
    }

    ~SpectrumToolLayout() override
    {
        while (!groups.isEmpty())
            delete groups.takeLast();
    }

    void addItem(QLayoutItem* item) override { groups.append(item); }
    int count() const override { return groups.size(); }
    QLayoutItem* itemAt(int index) const override { return groups.value(index); }
    QLayoutItem* takeAt(int index) override
    {
        return index >= 0 && index < groups.size() ? groups.takeAt(index) : nullptr;
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override
    {
        const auto margins = contentsMargins();
        const int innerWidth = qMax(0, width - margins.left() - margins.right());
        return arrange(QRect(0, 0, innerWidth, 0), false) + margins.top() + margins.bottom();
    }

    QSize sizeHint() const override
    {
        QSize size(0, 0);
        for (const auto* group : groups) {
            const QSize groupSize = group->sizeHint();
            size.rwidth() += groupSize.width();
            size.rheight() = qMax(size.height(), groupSize.height());
        }
        size.rwidth() += qMax(0, count() - 1) * spacing();
        const auto margins = contentsMargins();
        return size + QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
    }

    QSize minimumSize() const override
    {
        QSize size(0, 0);
        for (const auto* group : groups)
            size = size.expandedTo(group->sizeHint());
        const auto margins = contentsMargins();
        return size + QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
    }

    void setGeometry(const QRect& rect) override
    {
        QLayout::setGeometry(rect);
        arrange(contentsRect(), true);
    }

private:
    int arrange(const QRect& rect, bool setPositions) const
    {
        const int left = rect.x();
        const int end = left + rect.width();
        int x = left;
        int y = rect.y();
        int rowHeight = 0;
        for (auto* group : groups) {
            const QSize size = group->sizeHint();
            if (x > left && x + size.width() > end) {
                x = left;
                y += rowHeight + spacing();
                rowHeight = 0;
            }
            if (setPositions)
                group->setGeometry(QRect(QPoint(x, y), size));
            x += size.width() + spacing();
            rowHeight = qMax(rowHeight, size.height());
        }
        return y + rowHeight - rect.y();
    }

    QList<QLayoutItem*> groups;
};

QCPRange visibleColorRange(QCPColorMapData& data, const QCPRange& keys,
                           const QCPRange& values, const spectral_container& dataset,
                           std::size_t firstEpoch, Polarization polarization, bool normalized,
                           bool logarithmic)
{
    const auto fallback = logarithmic ? QCPRange(0.1, 1.0) : QCPRange(0.0, 1.0);
    const auto keyRange = data.keyRange();
    const auto valueRange = data.valueRange();
    const double halfKey = data.keySize() > 1 ? keyRange.size() / (2.0 * (data.keySize() - 1)) : 0.0;
    const double halfValue = data.valueSize() > 1 ? valueRange.size() / (2.0 * (data.valueSize() - 1)) : 0.0;
    if (keys.upper < keyRange.lower - halfKey || keys.lower > keyRange.upper + halfKey ||
        values.upper < valueRange.lower - halfValue || values.lower > valueRange.upper + halfValue)
        return fallback;

    int firstKey, lastKey, firstValue, lastValue;
    data.coordToCell(std::clamp(keys.lower, keyRange.lower, keyRange.upper),
                     std::clamp(values.lower, valueRange.lower, valueRange.upper), &firstKey, &firstValue);
    data.coordToCell(std::clamp(keys.upper, keyRange.lower, keyRange.upper),
                     std::clamp(values.upper, valueRange.lower, valueRange.upper), &lastKey, &lastValue);
    long double sumRms = 0.0;
    std::size_t rmsCount = 0;
    for (int column = firstKey; column <= lastKey; ++column) {
        const auto& epoch = dataset.observation(firstEpoch + column);
        const double divisor = normalized ? std::abs(epoch.normalization[polarization]) : 1.0;
        if (divisor > 0.0 && std::isfinite(divisor)) {
            sumRms += static_cast<long double>(epoch.rms[polarization]) / divisor;
            ++rmsCount;
        }
    }
    double lower = rmsCount ? static_cast<double>(2.0L * sumRms / rmsCount) : 0.0;

    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(lastKey - firstKey + 1) * (lastValue - firstValue + 1));
    for (int row = firstValue; row <= lastValue; ++row) {
        for (int column = firstKey; column <= lastKey; ++column) {
            const double flux = data.cell(column, row);
            if (std::isfinite(flux))
                samples.push_back(flux);
        }
    }
    if (samples.empty())
        return fallback;

    // Nearest-rank 99.9th percentile: ceil(0.999 * N) - 1.
    const auto percentile = samples.end() - 1 - samples.size() / 1000;
    std::nth_element(samples.begin(), percentile, samples.end());
    double upper = *percentile;

    // A log axis requires a positive floor, even for observations with zero RMS.
    if (logarithmic && lower == 0.0)
        lower = upper > 0.0 ? std::max(upper * 1e-3, QCPRange::minRange) : fallback.lower;

    // Keep the noise floor when the upper percentile is at or below it.
    if (upper <= lower)
        upper = lower + std::max(lower * 0.1, 1e-12);

    return QCPRange::validRange(lower, upper) ? QCPRange(lower, upper) : fallback;
}

} // namespace

// -- konstruktor widgetu --
// -- od razu ustala wskaźnik na kontener z danymi --
heat_map_widget::heat_map_widget(spectral_container* dataTable) : dataTable(dataTable)
{
    setAttribute(Qt::WA_StyledBackground);
    setProperty("appSurface", "view");
    this->setVisible(false);
    setButtonsProperties();
    setToolbarIcons(true);
    processTextEdits();
    placeWidgets();
    managePlottables();
    setLabelTexts();
    connectForAxis();
    setDownPolButtons();
}

void heat_map_widget::setToolbarIcons(bool darkMode)
{
    recreateIButton->setIcon(actionIcon("refresh-cw", darkMode));
    saveEdition->setIcon(actionIcon("save", darkMode));
    makeLcsButton->setIcon(actionIcon("chart-no-axes-combined", darkMode));
    makeSpectrumButton->setIcon(actionIcon("file-output", darkMode));
    yDownBorder->setIcon(actionIcon("arrow-down-to-line", darkMode));
    yUpBorder->setIcon(actionIcon("arrow-up-to-line", darkMode));
    xDownBorder->setIcon(actionIcon("arrow-left-to-line", darkMode));
    xUpBorder->setIcon(actionIcon("arrow-right-to-line", darkMode));
    resetZoomAction->setIcon(actionIcon("maximize", darkMode));
    flag->setIcon(actionIcon("flag", darkMode));
    rotate->setIcon(actionIcon("rotate-ccw", darkMode));
    rotate_minus->setIcon(actionIcon("rotate-cw", darkMode));
}

void heat_map_widget::setButtonsProperties()
{
    // -------------------------
    // -- teksty --
    flag->setText("Flag");
    makeLcsButton->setText(tr("Export light curve"));
    makeSpectrumButton->setText(tr("Export spectrum"));
    recreateIButton->setText(tr("Recalculate Stokes I and V"));
    saveEdition->setText(tr("Save edited spectra"));
    // -------------------------
    // -- action icons --

    yDownBorder->setText(tr("Set lower velocity limit"));
    yUpBorder->setText(tr("Set upper velocity limit"));
    xDownBorder->setText(tr("Set first epoch"));
    xUpBorder->setText(tr("Set last epoch"));
    resetZoomAction->setText(tr("Reset zoom"));
    resetZoomAction->setToolTip(tr("Reset zoom to the configured epoch and velocity bounds"));
    rotate->setText(tr("Rotate selected spectrum"));
    rotate_minus->setText(tr("Rotate selected spectrum in the opposite direction"));

    yDownBorder->setToolTip("Set actually selected channel's velocity as MINIMUM on heat map");
    yUpBorder->setToolTip("Set actually selected channel's velocity as MAXIMUM on heat map");
    xDownBorder->setToolTip("Set actually selected epoch as MINIMUM on heat map");
    xUpBorder->setToolTip("Set actually selected epoch as MAXIMUM on heat map");
    // --
    Ibut->setText("I");
    Vbut->setText("V");
    LHCbut->setText("LHC");
    RHCbut->setText("RHC");
    Ibut->setToolTip("Show STOKES I");
    Vbut->setToolTip("Show STOKES V");
    LHCbut->setToolTip("Show STOKES LHC");
    RHCbut->setToolTip("Show STOKES RHC");
    // --
    flag->setToolTip("Flag selected epoch. You need to RELOAD for the flagging to take effect");
    rotate->setToolTip("Rotate selected spectrum");
    rotate_minus->setToolTip("Rotate selected spectrum, but in different direction");
    // -- checkboxy --
    rotateAllPols->setChecked(true);
    setLogScale->setVisible(false);
    rotateAllPols->setVisible(false);
    // -- button --
    Ibut->setCheckable(true);
    Vbut->setCheckable(true);
    LHCbut->setCheckable(true);
    RHCbut->setCheckable(true);
    Ibut->setChecked(true);
}


void heat_map_widget::processTextEdits()
{
    numberOfRotatedChannelsSpinBox->setRange(
        1, std::numeric_limits<int>::max()
    );

    numberOfRotatedChannelsSpinBox->setValue(1);
    numberOfRotatedChannelsSpinBox->setMaximumWidth(80);
    numberOfRotatedChannelsSpinBox->setToolTip(
        "Number of channels to rotate"
    );
}


void heat_map_widget::placeWidgets()
{
    spectrumTools->setObjectName("spectrumTools");

    auto* toolsLayout = new SpectrumToolLayout(spectrumTools);
    const int iconSize = spectrumTools->style()->pixelMetric(QStyle::PM_ToolBarIconSize);
    const auto addToolGroup = [&](const QList<QAction*>& actions, QWidget* input = nullptr,
                                  Qt::ToolButtonStyle style = Qt::ToolButtonIconOnly) {
        auto* group = new QWidget(spectrumTools);
        auto* groupLayout = new QHBoxLayout(group);
        groupLayout->setContentsMargins(0, 0, 0, 0);
        groupLayout->setSpacing(3);
        if (input)
            groupLayout->addWidget(input);
        for (auto* action : actions) {
            auto* button = new QToolButton(group);
            button->setDefaultAction(action);
            button->setToolButtonStyle(style);
            button->setIconSize(QSize(iconSize, iconSize));
            button->setFocusPolicy(Qt::TabFocus);
            groupLayout->addWidget(button);
        }
        toolsLayout->addWidget(group);
    };
    addToolGroup({Ibut, Vbut, LHCbut, RHCbut}, nullptr, Qt::ToolButtonTextOnly);
    addToolGroup({yDownBorder, yUpBorder, xDownBorder, xUpBorder, resetZoomAction});
    addToolGroup({rotate, rotate_minus}, numberOfRotatedChannelsSpinBox);
    addToolGroup({recreateIButton, flag});
    addToolGroup({saveEdition, makeLcsButton, makeSpectrumButton});
    // --
    heatMapLayout->addWidget(heatMapPlot);
    colorbarLayout->addWidget(colorbarWidget);
    spectrumLayout->addWidget(spectrumPlot);
    lcsLayout->addWidget(lcsPlot);
    // -- dodajemy do gridu --
    // -- umierszczamy ploty na gridzie --
    grid->addWidget(heatMapWidget_w, 1,0,7,6);
    grid->addWidget(spectrum_w, 0,6,4,4);
    grid->addWidget(lcs_w, 4,6,4,4);
    grid->addWidget(colorbarWidget_w, 0, 0, 1, 6);
    // -- przyciski --
    grid->addWidget(spectrumTools, 8, 0, 1, 6, Qt::AlignTop);
    auto* readouts = new QWidget(this);
    auto* readoutLayout = new QHBoxLayout(readouts);
    readoutLayout->setContentsMargins(8, 6, 8, 6);
    readoutLayout->addWidget(leftLabel, 1, Qt::AlignTop);
    readoutLayout->addWidget(rightLabel, 1, Qt::AlignTop);
    grid->addWidget(readouts, 8, 6, 1, 4, Qt::AlignTop);
    // -- ustalamy column stretch --
    for(int i = 0; i < grid->columnCount(); i++)
        grid->setColumnStretch(i, 1);
    for(int i = 0; i < 8; i++)
        grid->setRowStretch(i, 1);
    grid->setSpacing(10);
}

void heat_map_widget::managePlottables()
{
    // -- dodajemy potrzebne graphy --
    addGraphs();
    // --- colorbar --
    // -- widget --
    colorbarWidget->clearPlottables();
    colorbarWidget->plotLayout()->clear();
    colorbarWidget->plotLayout()->addElement(0,0,colorbar);
    colorbarWidget->setMaximumSize(9999999,70);
    colorbarWidget->resize(1,1);
    // -- bar --
    colorbar->setType(QCPAxis::atTop);
    colorbar->setDataRange(heatMap->dataRange());
    colorbar->setMinimumMargins(QMargins(6, 0, 6, 0));
    // ---------------
    QCPMarginGroup * grupa_marginesowa = new QCPMarginGroup(heatMapPlot);
    heatMapPlot->axisRect()->setMarginGroup(QCP::msLeft|QCP::msRight, grupa_marginesowa);
    colorbar->setMarginGroup(QCP::msLeft|QCP::msRight, grupa_marginesowa);
    colorbarWidget->setInteractions(QCP::iRangeDrag|QCP::iRangeZoom);
    heatMap->setColorScale(colorbar);
    // ---------------
    heatMapPlot->addLayer("spectrumMap");
    heatMapPlot->addLayer("crosshair");
    heatMapPlot->layer("crosshair")->setMode(QCPLayer::lmBuffered);
    heatMap->setLayer("spectrumMap");
    x_axis_line->setLayer("crosshair");
    y_axis_line->setLayer("crosshair");
    rectangle->setLayer("crosshair");

    heatMapPlot->axisRect()->setupFullAxesBox(true);
    heatMapPlot->setInteractions(QCP::iRangeZoom);
    heatMapPlot->axisRect()->setRangeZoom(Qt::Horizontal | Qt::Vertical);
    heatMapPlot->setContextMenuPolicy(Qt::CustomContextMenu);
    heatMapPlot->xAxis->setLabel("Observation number");
    heatMapPlot->yAxis->setLabel("Vel");
    heatMap->setInterpolate(false);
    heatMap->setTightBoundary(false);
    heatMapPlot->setCursor(QCursor(Qt::CrossCursor));
    heatMapPlot->installEventFilter(this);
    setColorGradient(QCPColorGradient::gpJet);
    // ----------------

    // dane
    QPen pendane;
    pendane.setColor(QColor(0,0,255));

    QPen penkropka;
    penkropka.setColor(QColor(182,26,26));

    QPen penerrory;
    penerrory.setColor(QColor(105,105,105));

    // teraz widmo singlowe
    // -- dodajemy podpis --
    spectrumPlot->xAxis->setLabel("Velocity (km/s)");
    // -- pokazujemy ticki po prawej stronie i na górnej osi --
    spectrumPlot->xAxis2->setVisible(true);
    spectrumPlot->yAxis2->setVisible(true);
    spectrumPlot->xAxis2->setTickLabels(false);
    spectrumPlot->yAxis2->setTickLabels(false);
    // -- setujemy interakcje --
    spectrumPlot->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom | QCP::iSelectPlottables);
    // -- kolory --
    spectrumPlot->graph(0)->setPen(pendane);
    //spectrumPlot->graph(0)->setLineStyle(QCPGraph::lsNone);
    //spectrumPlot->graph(0)->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssDisc, 4));
    spectrumPlot->graph(1)->setPen(penkropka);
    spectrumPlot->graph(1)->setLineStyle(QCPGraph::lsNone);
    spectrumPlot->graph(1)->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssDisc, 9));
    lcsVline->setPen(penkropka);
    // ------------------

    // teraz krzywa blasku
    // -- dodajemy podpis --
    lcsPlot->xAxis->setLabel("MJD");
    // -- pokazujemy ticki po prawej stronie i na górnej osi --
    lcsPlot->xAxis2->setVisible(true);
    lcsPlot->yAxis2->setVisible(true);
    lcsPlot->xAxis2->setTickLabels(false);
    lcsPlot->yAxis2->setTickLabels(false);
    // -- setujemy interakcje --
    lcsPlot->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom | QCP::iSelectPlottables);
    // -- kolory --
    lcsPlot->graph(0)->setPen(pendane);
    lcsPlot->graph(0)->setLineStyle(QCPGraph::lsNone);
    lcsPlot->graph(0)->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssDisc, 4));
    lcsPlot->graph(1)->setPen(penkropka);
    lcsPlot->graph(1)->setLineStyle(QCPGraph::lsNone);
    lcsPlot->graph(1)->setScatterStyle(QCPScatterStyle(QCPScatterStyle::ssDisc, 9));
    errorBars->setPen(penerrory);
    spectrumVline->setPen(penkropka);

    // -- crosshair --
    QPen pen;
    pen.setColor(QColor(255,255,255));
    x_axis_line->setPen(pen);
    y_axis_line->setPen(pen);
    rectangle->setPen(pen);
    // ---------------

    // -- optimalizations --
    heatMapPlot->setNoAntialiasingOnDrag(true);
    heatMapPlot->setNotAntialiasedElement(QCP::aeAll);
    heatMapPlot->setPlottingHints(QCP::phFastPolylines);

    spectrumPlot->setNoAntialiasingOnDrag(true);
    spectrumPlot->setNotAntialiasedElement(QCP::aeAll);
    spectrumPlot->setPlottingHints(QCP::phFastPolylines);

    lcsPlot->setNoAntialiasingOnDrag(true);
    lcsPlot->setNotAntialiasedElement(QCP::aeAll);
    lcsPlot->setPlottingHints(QCP::phFastPolylines);

    colorbarWidget->setNoAntialiasingOnDrag(true);
    colorbarWidget->setNotAntialiasedElement(QCP::aeAll);
    colorbarWidget->setPlottingHints(QCP::phFastPolylines);
}

void heat_map_widget::setLabelTexts()
{
    QFont f( "Arial", 11, QFont::Bold);
    leftLabel->setFont(f);
    rightLabel->setFont(f);
    leftLabel->setText("MJD = \nChannel = \nVel = ");
    rightLabel->setText("Date: \nValue: \nNumber: ");
}

void heat_map_widget::firstPlotOnDynamicSpectrum()
{
    // -- pierwsze zabezpieczenie --
    if (dataTable->empty())
        return;
    // -----------------------------

    firstPlotDone = true;
    resetHeatMap();
}

void heat_map_widget::connectForAxis()
{
    // single
    connect(spectrumPlot->xAxis, SIGNAL(rangeChanged(QCPRange)), spectrumPlot->xAxis2, SLOT(setRange(QCPRange)));
    connect(spectrumPlot->yAxis, SIGNAL(rangeChanged(QCPRange)), spectrumPlot->yAxis2, SLOT(setRange(QCPRange)));
    // lcs
    connect(lcsPlot->xAxis, SIGNAL(rangeChanged(QCPRange)), lcsPlot->xAxis2, SLOT(setRange(QCPRange)));
    connect(lcsPlot->yAxis, SIGNAL(rangeChanged(QCPRange)), lcsPlot->yAxis2, SLOT(setRange(QCPRange)));
    auto markColorRangeDirty = [this](const QCPRange&) { colorRangeDirty = true; };
    connect(heatMapPlot->xAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged), this, markColorRangeDirty);
    connect(heatMapPlot->yAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged), this, markColorRangeDirty);
    connect(heatMapPlot, &QCustomPlot::beforeReplot, this, &heat_map_widget::updateVisibleColorRange);
    connect(colorbar, &QCPColorScale::dataRangeChanged, this, [this] {
        if (!colorRangeDirty)
            heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
    });
    connect(heatMapPlot, &QCustomPlot::mousePress, this, &heat_map_widget::pressMap);
    connect(heatMapPlot, &QWidget::customContextMenuRequested, this, &heat_map_widget::showSpectrumMenu);
    connect(resetZoomAction, &QAction::triggered, this, &heat_map_widget::resetZoom);

    // -- zasięgi --
    // skróty
    yDownBorder_shrt->setKey(QKeySequence("d"));
    yUpBorder_shrt->setKey(QKeySequence("g"));
    xDownBorder_shrt->setKey(QKeySequence("l"));
    xUpBorder_shrt->setKey(QKeySequence("p"));
    heatMapReset->setKey(QKeySequence("b"));
    nextEpochKey->setKey(QKeySequence(Qt::Key_Right));
    prevEpochKey->setKey(QKeySequence(Qt::Key_Left));
    nextChanKey->setKey(QKeySequence(Qt::Key_Up));
    prevChanKey->setKey(QKeySequence(Qt::Key_Down));
    // -
    QObject::connect(yDownBorder, SIGNAL(triggered()), this, SLOT(setMinVelOnHeatMap()));
    QObject::connect(yUpBorder, SIGNAL(triggered()), this, SLOT(setMaxVelOnHeatMap()));
    QObject::connect(xDownBorder, SIGNAL(triggered()), this, SLOT(setMinEpochOnHeatMap()));
    QObject::connect(xUpBorder, SIGNAL(triggered()), this, SLOT(setMaxEpochOnHeatMap()));
    //-
    QObject::connect(yDownBorder_shrt, SIGNAL(activated()), this, SLOT(setMinVelOnHeatMap()));
    QObject::connect(yUpBorder_shrt, SIGNAL(activated()), this, SLOT(setMaxVelOnHeatMap()));
    QObject::connect(xDownBorder_shrt, SIGNAL(activated()), this, SLOT(setMinEpochOnHeatMap()));
    QObject::connect(xUpBorder_shrt, SIGNAL(activated()), this, SLOT(setMaxEpochOnHeatMap()));
    QObject::connect(heatMapReset, SIGNAL(activated()), this, SLOT(resetHeatMap()));
    // - polaryzacje -

    // - rotacja -
    QObject::connect(rotate, SIGNAL(triggered()), this, SLOT(rotatePlus()));
    QObject::connect(rotate_minus, SIGNAL(triggered()), this, SLOT(rotateMinus()));
    QObject::connect(saveEdition, SIGNAL(triggered()), this, SLOT(saveEditedSpectra()));
    QObject::connect(recreateIButton, SIGNAL(triggered()), this, SLOT(recal()));
    // - krzywa blasku -
    QObject::connect(makeLcsButton, SIGNAL(triggered()), this, SLOT(makeLCS()));
    QObject::connect(makeSpectrumButton, SIGNAL(triggered()), this, SLOT(makeSpectrum()));
    // - widmo dynamiczne -
    // - flagowanie -
    QObject::connect(flag, SIGNAL(triggered()), this, SLOT(flagActualEpoch()));
    // - klikanie -
    QObject::connect(nextEpochKey, SIGNAL(activated()), this, SLOT(nextEpoch()));
    QObject::connect(prevEpochKey, SIGNAL(activated()), this, SLOT(prevEpoch()));
    QObject::connect(nextChanKey, SIGNAL(activated()), this, SLOT(nextChan()));
    QObject::connect(prevChanKey, SIGNAL(activated()), this, SLOT(prevChan()));
}

bool heat_map_widget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != heatMapPlot)
        return QWidget::eventFilter(watched, event);

    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::MiddleButton && firstPlotDone &&
            QRectF(heatMapPlot->axisRect()->rect()).contains(mouse->position())) {
            lastPanPosition = mouse->position();
            panning = true;
            heatMapPlot->setCursor(Qt::ClosedHandCursor);
            return true;
        }
        break;
    }
    case QEvent::MouseMove:
        if (panning) {
            const auto position = static_cast<QMouseEvent*>(event)->position();
            auto* xAxis = heatMapPlot->xAxis;
            auto* yAxis = heatMapPlot->yAxis;
            xAxis->moveRange(xAxis->pixelToCoord(lastPanPosition.x()) - xAxis->pixelToCoord(position.x()));
            yAxis->moveRange(yAxis->pixelToCoord(lastPanPosition.y()) - yAxis->pixelToCoord(position.y()));
            lastPanPosition = position;
            heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
            return true;
        }
        break;
    case QEvent::MouseButtonRelease:
        if (panning && static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton) {
            panning = false;
            heatMapPlot->setCursor(Qt::CrossCursor);
            return true;
        }
        break;
    case QEvent::Hide:
    case QEvent::UngrabMouse:
        if (panning) {
            panning = false;
            heatMapPlot->setCursor(Qt::CrossCursor);
        }
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void heat_map_widget::pressMap(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || dataTable->empty() ||
        !heatMapPlot->axisRect()->rect().contains(event->position().toPoint()))
        return;

    setMapPressed(searchForClickedX(heatMapPlot->xAxis->pixelToCoord(event->position().x())),
                  searchForClickedY(heatMapPlot->yAxis->pixelToCoord(event->position().y())));
}

void heat_map_widget::showSpectrumMenu(const QPoint& position)
{
    if (dataTable->empty() || !heatMapPlot->axisRect()->rect().contains(position))
        return;

    const auto epoch = xIndex;
    const auto polarization = selectedPolarization();
    QMenu menu(this);
    auto* addSpectrum = menu.addAction(tr("Add to Single Spectrum View"));
    if (menu.exec(heatMapPlot->mapToGlobal(position)) == addSpectrum)
        emit addSpectrumRequested(static_cast<int>(epoch), polarization);
}

void heat_map_widget::setMapPressed(unsigned long x, unsigned long y)
{
    if (!dataTable->empty()) {
        refreshSelection(std::clamp(x, minObsNumber, maxObsNumber),
                         std::clamp(y, minRangeVelIndex, maxRangeVelIndex), false);
        heatMapPlot->layer("crosshair")->replot();
    }
}

void heat_map_widget::refreshSelection(unsigned long x, unsigned long y, bool refreshData)
{
    const bool epochChanged = refreshData || x != xIndex;
    const bool channelChanged = refreshData || y != yIndex;
    if (!epochChanged && !channelChanged)
        return;

    setCrosshair(x, y);
    plotSingleSpectrum(x, y, epochChanged);
    plotLCS(x, y, channelChanged);
    setLabelClicked(x, y);
    xIndex = x;
    yIndex = y;
    if (epochChanged) {
        const auto& observation = dataTable->observation(x);
        cv->setContent(observation.properties(), observation.absolutePath);
    }
    spectrumPlot->replot(QCustomPlot::rpQueuedReplot);
    lcsPlot->replot(QCustomPlot::rpQueuedReplot);
}

// metody pomocnicze do klikałke
unsigned long int  heat_map_widget::searchForClickedX(double x)
{
    return static_cast<unsigned long>(std::round(std::clamp(x, double(minObsNumber), double(maxObsNumber))));
}

unsigned long heat_map_widget::searchForClickedY(double velocity)
{
    const auto& axis = dataTable->observation(minObsNumber).velocityKmPerSecond;
    const auto first = axis.begin() + minRangeVelIndex;
    const auto last = axis.begin() + maxRangeVelIndex + 1;
    const auto nearest = std::lower_bound(first, last, velocity, [this](double channel, double target) {
        return velocityAscending ? channel < target : channel > target;
    });
    if (nearest == first)
        return minRangeVelIndex;
    if (nearest == last)
        return maxRangeVelIndex;
    return (std::abs(velocity - *std::prev(nearest)) < std::abs(*nearest - velocity)
            ? std::prev(nearest) : nearest) - axis.begin();
}

std::size_t heat_map_widget::mapRow(unsigned long channel) const
{
    return velocityAscending ? channel - minRangeVelIndex : maxRangeVelIndex - channel;
}

void heat_map_widget::addGraphs()
{
    // --- single spectrum ---
    spectrumPlot->addGraph(); // linie widma
    spectrumPlot->addGraph(); // kropka
    // --- LCS ---
    lcsPlot->addGraph(); // krzywa blasku
    lcsPlot->addGraph(); // kropka
    errorBars->setDataPlottable(lcsPlot->graph(0));
}

void heat_map_widget::setCrosshair(unsigned long x, unsigned long y)
{
    // pionowa
    x_axis_line->start->setCoords(x, -QCPRange::maxRange);
    x_axis_line->end->setCoords(x, QCPRange::maxRange);
    const auto& axis = dataTable->observation(minObsNumber).velocityKmPerSecond;
    const double velocity = axis[y];
    const double halfChannel = std::abs(axis[1] - axis[0]) / 2.;
    y_axis_line->start->setCoords(-QCPRange::maxRange, velocity);
    y_axis_line->end->setCoords(QCPRange::maxRange, velocity);
    rectangle->topLeft->setCoords(double(x) - 0.5, velocity + halfChannel);
    rectangle->bottomRight->setCoords(double(x) + 0.5, velocity - halfChannel);
}

void heat_map_widget::plotSingleSpectrum(unsigned long x, unsigned long y, bool refreshData)
{
    const auto& velocity = dataTable->observation(x).velocityKmPerSecond;
    auto* cells = heatMap->data();
    const auto column = x - minObsNumber;
    if (refreshData) {
        QVector<double> velocities(rozmiarY), fluxes(rozmiarY);
        for (unsigned long i = 0; i < rozmiarY; ++i) {
            velocities[i] = velocity[minRangeVelIndex + i];
            fluxes[i] = cells->cell(column, mapRow(minRangeVelIndex + i));
        }
        spectrumPlot->graph(0)->setData(velocities, fluxes, velocity.front() < velocity.back());
    }
    spectrumPlot->graph(1)->setData({velocity[y]}, {cells->cell(column, mapRow(y))}, true);
    spectrumVline->start->setCoords(velocity[y], -QCPRange::maxRange);
    spectrumVline->end->setCoords(velocity[y], QCPRange::maxRange);
    if (refreshData)
        rescaleGraph(spectrumPlot);
}

void heat_map_widget::plotLCS(unsigned long x, unsigned long y, bool refreshData)
{
    auto* cells = heatMap->data();
    const auto row = mapRow(y);
    if (refreshData) {
        QVector<double> epochs(rozmiarX), fluxes(rozmiarX), errors(rozmiarX);
        const auto polarization = selectedPolarization();
        for (unsigned long i = 0; i < rozmiarX; ++i) {
            const auto& epoch = dataTable->observation(minObsNumber + i);
            epochs[i] = epoch.mjd;
            fluxes[i] = cells->cell(i, row);
            errors[i] = epoch.rms[polarization];
        }
        lcsPlot->graph(0)->setData(epochs, fluxes, true);
        errorBars->setData(errors);
        errorBars->setVisible(!normalizationB);
    }
    const double mjd = dataTable->observation(x).mjd;
    lcsPlot->graph(1)->setData({mjd}, {cells->cell(x - minObsNumber, row)}, true);
    lcsVline->start->setCoords(mjd, -QCPRange::maxRange);
    lcsVline->end->setCoords(mjd, QCPRange::maxRange);
    if (refreshData)
        rescaleGraph(lcsPlot);
}

void heat_map_widget::setLabelClicked(unsigned long x, unsigned long y)
{
    // -- setujemy tekst do displayowania informacji --
    // --------------
    // Lewy
    std::string text_mjdlabel = "";
    text_mjdlabel.append(std::string("MJD = "));
    text_mjdlabel.append(std::to_string(int(dataTable->observation(x).mjd)));
    text_mjdlabel.append(std::string("\nChannel: "));
    text_mjdlabel.append(std::to_string((int) dataTable->observation(x).channels[y]));
    text_mjdlabel.append(std::string("\nVel: "));
    // Tworzymy ostringstream
    std::ostringstream streamObjvel;
    // ustalamy notację o stałej liczbie po przecinku
    streamObjvel << std::fixed;
    streamObjvel << std::setprecision(3);
    // zapisujemy double do ostringstreama
    streamObjvel << dataTable->observation(x).velocityKmPerSecond[y];
    // wyłuskujemy to jako stringi
    std::string strObjvel = streamObjvel.str();
    text_mjdlabel.append(strObjvel);

    // --------------
    // ---------------
    // Prawy
    std::string cocochanel_txt = "";
    cocochanel_txt.append(std::string("Date: "));
    cocochanel_txt.append(std::to_string(int(dataTable->observation(x).dateTime[0])));
    cocochanel_txt.append(std::string(" "));
    if (int(dataTable->observation(x).dateTime[1]) < 10)
        cocochanel_txt.append("0" + std::to_string(int(dataTable->observation(x).dateTime[1])));
    else
        cocochanel_txt.append(std::to_string(int(dataTable->observation(x).dateTime[1])));
    cocochanel_txt.append(std::string(" "));
    if (int(dataTable->observation(x).dateTime[2]) < 10)
        cocochanel_txt.append("0" + std::to_string(int(dataTable->observation(x).dateTime[2])));
    else
        cocochanel_txt.append(std::to_string(int(dataTable->observation(x).dateTime[2])));
    cocochanel_txt.append(std::string("\n"));
    cocochanel_txt.append(std::string("Value: "));

    //value
    std::ostringstream streamObj3;
    streamObj3 << std::fixed;
    streamObj3 << std::setprecision(3);
    const double value = heatMap->data()->cell(x - minObsNumber, mapRow(y));
    if (std::isfinite(value)) {
        if (value > 1e6)
            streamObj3 << std::scientific;
        streamObj3 << value;
        cocochanel_txt.append(streamObj3.str());
    } else {
        cocochanel_txt.append("Unavailable");
    }
    cocochanel_txt.append("\n");
    cocochanel_txt.append(std::string("Number: "));
    cocochanel_txt.append(std::to_string(x+1));

    leftLabel->setText(QString::fromStdString(text_mjdlabel));
    rightLabel->setText(QString::fromStdString(cocochanel_txt));
}

void heat_map_widget::rescaleGraph(QCustomPlot * plot)
{
    plot->rescaleAxes(true); // <-- TRUE is for only visible plottables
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

void heat_map_widget::updateHeatMap()
{
    if (firstPlotDone)
        rebuildHeatMap(false);
}

void heat_map_widget::rebuildHeatMap(bool resetAxes)
{
    if (!firstPlotDone)
        return;

    auto* cells = heatMap->data();
    cells->setSize(rozmiarX, rozmiarY);
    const auto& axis = dataTable->observation(minObsNumber).velocityKmPerSecond;
    velocityAscending = axis.front() < axis.back();
    const double halfChannel = std::abs(axis[1] - axis[0]) / 2.0;
    const QCPRange velocityRange = rozmiarY == 1
        ? QCPRange(axis[minRangeVelIndex] - halfChannel, axis[maxRangeVelIndex] + halfChannel)
        : QCPRange(axis[minRangeVelIndex], axis[maxRangeVelIndex]);
    const QCPRange epochRange = rozmiarX == 1 ? QCPRange(minObsNumber - 0.5, minObsNumber + 0.5)
                                            : QCPRange(minObsNumber, maxObsNumber);
    cells->setRange(epochRange, velocityRange);
    fillHeatMapCells(0, rozmiarX);

    if (resetAxes)
        heatMap->rescaleAxes();
    refreshSelection(xIndex, yIndex, true);
    setDownPolButtons();
    colorRangeDirty = true;
    heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
}

void heat_map_widget::fillHeatMapCells(std::size_t firstEpoch, std::size_t endEpoch)
{
    const auto polarization = selectedPolarization();
    auto* cells = heatMap->data();
    const double missing = std::numeric_limits<double>::quiet_NaN();
    struct EpochSamples {
        const double* flux;
        double divisor;
    };
    std::vector<EpochSamples> epochs;
    epochs.reserve(endEpoch - firstEpoch);
    for (auto column = firstEpoch; column < endEpoch; ++column) {
        const auto& epoch = dataTable->observation(minObsNumber + column);
        const double divisor = normalizationB ? epoch.normalization[polarization] : 1.0;
        epochs.push_back({epoch.flux[polarization].data() + minRangeVelIndex,
                          divisor != 0.0 && std::isfinite(divisor) ? divisor : missing});
    }

    // Read consecutive channels from each observation while the corresponding map rows are in cache.
    constexpr std::size_t rowsPerBlock = 32;
    for (std::size_t start = 0; start < rozmiarY; start += rowsPerBlock) {
        const auto end = std::min<std::size_t>(start + rowsPerBlock, rozmiarY);
        for (std::size_t column = 0; column < epochs.size(); ++column) {
            const auto& epoch = epochs[column];
            for (auto channel = start; channel < end; ++channel) {
                double value = epoch.flux[channel];
                if (normalizationB)
                    value /= epoch.divisor;
                cells->setCell(firstEpoch + column, mapRow(minRangeVelIndex + channel),
                               std::isfinite(value) ? value : missing);
            }
        }
    }
}

Polarization heat_map_widget::selectedPolarization() const
{
    if (polV)
        return StokesV;
    if (polLHC)
        return Lhc;
    if (polRHC)
        return Rhc;
    return StokesI;
}

void heat_map_widget::setMinVelOnHeatMap()
{
    minRangeVelIndex = yIndex;
    rozmiarY = maxRangeVelIndex - minRangeVelIndex + 1;
    rebuildHeatMap(true);
}

void heat_map_widget::setMaxVelOnHeatMap()
{
    maxRangeVelIndex = yIndex;
    rozmiarY = maxRangeVelIndex - minRangeVelIndex + 1;
    rebuildHeatMap(true);
}

void heat_map_widget::setMinEpochOnHeatMap()
{
    minObsNumber = xIndex;
    rozmiarX = maxObsNumber - minObsNumber + 1;
    rebuildHeatMap(true);
}

void heat_map_widget::setMaxEpochOnHeatMap()
{
    maxObsNumber = xIndex;
    rozmiarX = maxObsNumber - minObsNumber + 1;
    rebuildHeatMap(true);
}

void heat_map_widget::resetZoom()
{
    if (!firstPlotDone)
        return;

    heatMap->rescaleAxes();
    colorRangeDirty = true;
    heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
}

void heat_map_widget::resetHeatMap()
{
    if (dataTable->empty())
        return;
    const auto& observations = dataTable->observations();
    const bool mixedGrids = std::any_of(observations.begin() + 1, observations.end(), [&](const auto& epoch) {
        return !spectral_analysis::compatibleVelocityGrids(observations.front(), epoch);
    });
    heatMapPlot->yAxis->setLabel(mixedGrids ? tr("Velocity (km/s, first displayed epoch)") : tr("Vel"));
    minRangeVelIndex = 0;
    maxRangeVelIndex = dataTable->commonChannelCount()-1;
    minObsNumber = 0;
    maxObsNumber = dataTable->size()-1;
    rozmiarX = dataTable->size();
    rozmiarY = dataTable->commonChannelCount();
    xIndex = std::min(xIndex, maxObsNumber);
    yIndex = std::min<unsigned long>(yIndex, maxRangeVelIndex);
    rebuildHeatMap(true);
}

void heat_map_widget::choosePolI()
{
    polI = true;
    polV = false;
    polLHC = false;
    polRHC = false;
    setDownPolButtons();
    updateHeatMap();
}
void heat_map_widget::choosePolV()
{
    polI = false;
    polV = true;
    polLHC = false;
    polRHC = false;
    setDownPolButtons();
    updateHeatMap();
}
void heat_map_widget::choosePolLHC()
{
    polI = false;
    polV = false;
    polLHC = true;
    polRHC = false;
    setDownPolButtons();
    updateHeatMap();
}
void heat_map_widget::choosePolRHC()
{
    polI = false;
    polV = false;
    polLHC = false;
    polRHC = true;
    setDownPolButtons();
    updateHeatMap();
}
void heat_map_widget::setDownPolButtons()
{
    Ibut->setChecked(polI);
    Vbut->setChecked(polV);
    LHCbut->setChecked(polLHC);
    RHCbut->setChecked(polRHC);
}


void heat_map_widget::rotateSpectrum(bool direction)
{
    if (dataTable->empty())
        return;
    const int noOfRotatedChannels =
        numberOfRotatedChannelsSpinBox->value();

    const int rotatedEpoch = static_cast<int>(xIndex);

    if (rotateAllPols->isChecked()) {
        dataTable->rotate(
            rotatedEpoch + 1,
            noOfRotatedChannels,
            direction,
            true, true, true, true
        );
    } else {
        dataTable->rotate(
            rotatedEpoch + 1,
            noOfRotatedChannels,
            direction,
            polI, polV, polLHC, polRHC
        );
    }

    const auto column = xIndex - minObsNumber;
    fillHeatMapCells(column, column + 1);
    refreshSelection(xIndex, yIndex, true);
    colorRangeDirty = true;
    heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
}

void heat_map_widget::rotatePlus()
{
    rotateSpectrum(true);
}

void heat_map_widget::rotateMinus()
{
    rotateSpectrum(false);
}

void heat_map_widget::saveEditedSpectra()
{
    if (!dataTable->hasEdits()) {
        CustomMessageBox message("Edited spectra", tr("There are no edited spectra."), this);
        message.exec();
        return;
    }
    if (QMessageBox::question(this, tr("Save edited spectra"),
                              tr("Save the edits to the original observation files?")) != QMessageBox::Yes)
        return;

    std::string paths;
    if (!runDataAction(this, "Spectrum save error", [&] {
            for (const auto& path : dataTable->saveModifiedEpochs())
                paths += "\n" + path;
        }))
        return;

    updateHeatMap();
    CustomMessageBox message("Edited spectra", tr("Saved edited spectra to") + QString::fromStdString(paths), this);
    message.exec();
}

void heat_map_widget::recal()
{
    dataTable->recalculateIfromPols();
    updateHeatMap();
}


void heat_map_widget::makeLCS()
{
    if (!runDataAction(this, "Light curve export error", [&] {
            dataTable->averageOverVelocity4Pols(yIndex+1, yIndex+1, dataTable->includesIsoTime());
        }))
        return;
    std::string message = "";
    message = "Created lc over channel " + std::to_string(yIndex+1) + "\n" + "Saved to " + dataTable->getAverOverVelFileName(yIndex+1, yIndex+1);
    CustomMessageBox ee(
        "Message to you",
        QString::fromStdString(message));
    ee.exec();
}

void heat_map_widget::makeSpectrum()
{   
    try {
        dataTable->averOverTime4Pols(xIndex + 1, xIndex + 1);
    } catch (const std::exception& error) {
        CustomMessageBox message("Spectrum export error", QString::fromUtf8(error.what()), this);
        message.exec();
        return;
    }
    std::string message = "";
    message = "Exported spectrum for epoch no. " + std::to_string(xIndex+1) + "\n" + "Saved to " + dataTable->getAverOverTimeFileName(xIndex+1, xIndex+1);
    CustomMessageBox ee(
        "Message to you",
        QString::fromStdString(message));
    ee.exec();
}

void heat_map_widget::setColorGradient(QCPColorGradient::GradientPreset preset)
{
    QCPColorGradient gradient(preset);
    gradient.setNanHandling(QCPColorGradient::nhTransparent);
    colorbar->setGradient(gradient);
    heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
    colorbarWidget->replot(QCustomPlot::rpQueuedReplot);
}

void heat_map_widget::setLogScale_slot()
{
    const bool logarithmic = setLogScale->isChecked();
    colorRangeDirty = true;
    colorbar->setDataScaleType(logarithmic ? QCPAxis::stLogarithmic : QCPAxis::stLinear);
    if (logarithmic)
        colorbar->axis()->setTicker(QSharedPointer<QCPAxisTickerLog>::create());
    else
        colorbar->axis()->setTicker(QSharedPointer<QCPAxisTicker>::create());

    heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
    colorbarWidget->replot(QCustomPlot::rpQueuedReplot);
}

void heat_map_widget::updateVisibleColorRange()
{
    if (!colorRangeDirty || !firstPlotDone)
        return;

    const auto range = visibleColorRange(*heatMap->data(), heatMapPlot->xAxis->range(),
                                         heatMapPlot->yAxis->range(), *dataTable, minObsNumber,
                                         selectedPolarization(), normalizationB, setLogScale->isChecked());
    colorbar->setDataRange(range);
    colorRangeDirty = false;
    colorbarWidget->replot(QCustomPlot::rpQueuedReplot);
}

void heat_map_widget::colorGraphs(QPen dataPen, QPen errorPen, QPen dotPen)
{
    spectrumPlot->graph(0)->setPen(dataPen);
    spectrumPlot->graph(1)->setPen(dotPen);
    lcsPlot->graph(0)->setPen(dataPen);
    lcsPlot->graph(1)->setPen(dotPen);
    errorBars->setPen(errorPen);
}

void heat_map_widget::colorSpines(QCustomPlot *plot, QPen pendulum)
{
    plot->axisRect()->axis(QCPAxis::atTop)->setBasePen(pendulum);
    plot->axisRect()->axis(QCPAxis::atLeft)->setBasePen(pendulum);
    plot->axisRect()->axis(QCPAxis::atBottom)->setBasePen(pendulum);
    plot->axisRect()->axis(QCPAxis::atRight)->setBasePen(pendulum);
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

void heat_map_widget::colorCanvas(QPen background, QPen spines)
{
    // -- tła --
    spectrumPlot->setBackground(background.color());
    spectrumPlot->axisRect()->setBackground(background.color());
    lcsPlot->setBackground(background.color());
    lcsPlot->axisRect()->setBackground(background.color());
    heatMapPlot->setBackground(background.color());
    heatMapPlot->axisRect()->setBackground(background.color());
    colorbarWidget->setBackground(background.color());
    // -- spines --
    colorSpines(spectrumPlot, spines);
    colorSpines(lcsPlot, spines);
    // szczególne przypadki
    // - heat map --
    heatMapPlot->xAxis->setTickLabelColor(spines.color());
    heatMapPlot->xAxis2->setTickLabelColor(spines.color());
    heatMapPlot->yAxis->setTickLabelColor(spines.color());
    heatMapPlot->yAxis2->setTickLabelColor(spines.color());
    // label
    heatMapPlot->xAxis->setLabelColor(spines.color());
    heatMapPlot->xAxis2->setLabelColor(spines.color());
    heatMapPlot->yAxis->setLabelColor(spines.color());
    heatMapPlot->yAxis2->setLabelColor(spines.color());
    // - colorbar -
    // ticklabele
    colorbar->axis()->setTickPen(spines);
    colorbar->axis()->setSubTickPen(spines);
    colorbar->axis()->setTickLabelColor(spines.color());
}

void heat_map_widget::setDarkMode()
{
    // -- odpowiednie długopisy --
    QPen dataPen(QColor(135,206,250));
    dataPen.setWidth(1);
    QPen errorPen(QColor(128,128,128));
    QPen dotPen(Qt::magenta);
    // -- kolorujemy wykresy --
    colorGraphs(dataPen, errorPen, dotPen);
    // ------------------------
    QPen spinesPen(Qt::white);
    QPen background(Qt::transparent);
//    QPen background(QColor(255,255,255, 9));
    colorCanvas(background, spinesPen);
    setToolbarIcons(true);
}

void heat_map_widget::setLightMode()
{
    colorGraphs(QPen(QColor("#355E9B")), QPen(QColor("#82737A")), QPen(QColor("#8E3D61")));
    colorCanvas(QPen(Qt::transparent), QPen(QColor("#514349")));
    setToolbarIcons(false);
}

void heat_map_widget::darthMode(bool enabled)
{
    if(enabled)
        setDarkMode();
    else
        setLightMode();
    heatMapPlot->replot();
    colorbarWidget->replot();
    spectrumPlot->replot();
    lcsPlot->replot();
}

void heat_map_widget::flagActualEpoch()
{
    runDataAction(this, "Flagging error", [&] { dataTable->flag(xIndex + 1); });
}

void heat_map_widget::nextEpoch()
{
    setMapPressed(xIndex < maxObsNumber ? xIndex + 1 : minObsNumber, yIndex);
}

void heat_map_widget::prevEpoch()
{
    setMapPressed(xIndex > minObsNumber ? xIndex - 1 : maxObsNumber, yIndex);
}

void heat_map_widget::nextChan()
{
    setMapPressed(xIndex, yIndex < maxRangeVelIndex ? yIndex + 1 : minRangeVelIndex);
}

void heat_map_widget::prevChan()
{
    setMapPressed(xIndex, yIndex > minRangeVelIndex ? yIndex - 1 : maxRangeVelIndex);
}
