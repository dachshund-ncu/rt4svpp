#include "decimal_year_axis.h"
#include "export_destination.h"
#include "heat_map_widget.h"
#include "action_icon.h"
#include <iomanip>
#include <sstream>
#include <QMenu>
#include <QMessageBox>
#include <QStyle>
#include <QToolButton>
#include <QToolTip>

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

QCPRange boundedRange(QCPRange range, QCPRange full)
{
    if (range.size() >= full.size()) return full;
    if (range.lower < full.lower) return {full.lower, full.lower + range.size()};
    if (range.upper > full.upper) return {full.upper - range.size(), full.upper};
    return range;
}

// Temporary application-side compatibility adapter. No QCP painter, plot
// raster or GL object is passed to the generic renderer.
std::vector<rt4plot::AxisDecoration> decorations(QCPAxisRect* rect,bool map=false)
{
    std::vector<rt4plot::AxisDecoration> result;
    for(auto* axis:rect->axes()) {
        if(!axis->visible())continue;
        rt4plot::AxisDecoration a;
        switch(axis->axisType()) {
        case QCPAxis::atLeft:a.side=rt4plot::AxisSide::Left;break;
        case QCPAxis::atRight:a.side=rt4plot::AxisSide::Right;break;
        case QCPAxis::atTop:a.side=rt4plot::AxisSide::Top;break;
        case QCPAxis::atBottom:a.side=rt4plot::AxisSide::Bottom;break;
        }
        a.rect=rect->rect();a.spine=axis->basePen();a.majorPen=axis->tickPen();a.minorPen=axis->subTickPen();
        a.tickFont=axis->tickLabelFont();a.labelFont=axis->labelFont();a.tickColor=axis->tickLabelColor();a.labelColor=axis->labelColor();
        a.label=axis->label();a.majorIn=axis->tickLengthIn();a.majorOut=axis->tickLengthOut();a.minorIn=axis->subTickLengthIn();a.minorOut=axis->subTickLengthOut();
        a.tickPadding=axis->tickLabelPadding();a.labelPadding=axis->labelPadding();a.offset=axis->offset();
        a.scientificPowers=axis->numberFormat().contains('b');a.multiplyCross=axis->numberFormat().contains('c');
        a.abbreviatePowers=axis->scaleType()==QCPAxis::stLogarithmic;
        // The legacy map layer is above the QCP axis layer, concealing
        // inward tick strokes in covered cells. Preserve its visual edge.
        if(map)a.majorIn=a.minorIn=0;
        if(axis->ticks()){
            QVector<double> major,minor;QVector<QString> labels;
            axis->ticker()->generate(axis->range(),axis->parentPlot()->locale(),axis->numberFormat().front(),axis->numberPrecision(),major,axis->subTicks()?&minor:nullptr,axis->tickLabels()?&labels:nullptr);
            for(int i=0;i<major.size();++i)a.major.push_back({axis->coordToPixel(major[i]),labels.value(i)});
            for(double value:minor)a.minor.push_back(axis->coordToPixel(value));
        }
        result.push_back(std::move(a));
    }
    return result;
}
} // namespace

// -- konstruktor widgetu --
// -- od razu ustala wskaźnik na kontener z danymi --
heat_map_widget::heat_map_widget(spectral_container* dataTable, rt4plot::ResourceManager* resources) : dataTable(dataTable)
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
    if (qEnvironmentVariable("RT4SVPP_MAP_BACKEND") != "legacy") {
        if (!resources) {
            standaloneResources_ = std::make_unique<rt4plot::ResourceManager>();
            resources = standaloneResources_.get();
        }
        setupRenderer(*resources);
    }
}

heat_map_widget::~heat_map_widget()
{
    delete nativeColorScale_;
    nativeColorScale_=nullptr;
    nativeView_.clear();
    if (renderHost_) {
        renderHost_->collectObsolete();
        delete renderHost_;
    }
}

void heat_map_widget::setupRenderer(rt4plot::ResourceManager& resources)
{
    scene_.source = &nativeView_;
    scene_.embeddedColorbar = false;
    scene_.background = QColor("#252525");
    scene_.foreground = Qt::white;
    scene_.selectionPen = x_axis_line->pen();
    const auto choice = qEnvironmentVariable("RT4SVPP_MAP_BACKEND") == "software"
        ? rt4plot::BackendChoice::Software : rt4plot::BackendChoice::Auto;
    renderHost_ = new rt4plot::RenderHost(scene_, resources, choice, heatMapWidget_w);
    renderHost_->setObjectName("dynamicSpectrumRenderHost");
    nativeColorScale_ = new rt4plot::ColorScaleWidget(colorMapping_,colorbarWidget_w);
    nativeColorScale_->setObjectName("dynamicSpectrumColorScale");
    nativeColorScale_->setMaximumHeight(colorbarWidget->maximumHeight());
    nativeColorScale_->setColors(scene_.background,scene_.foreground);
    colorMapping_.setPalette(scene_.palette);
    colorMapping_.setLogarithmic(setLogScale->isChecked());
    connect(&colorMapping_,&rt4plot::ColorMapping::changed,this,[this]{
        const auto range=colorMapping_.range();
        // The hidden QCP objects mirror the authoritative mapping for tick
        // generation and legacy geometry only; never feed back into it.
        const auto scale=colorMapping_.logarithmic()?QCPAxis::stLogarithmic:QCPAxis::stLinear;
        if(colorbar->dataScaleType()!=scale){
            colorbar->setDataScaleType(scale);
            if(colorMapping_.logarithmic())colorbar->axis()->setTicker(QSharedPointer<QCPAxisTickerLog>::create());
            else colorbar->axis()->setTicker(QSharedPointer<QCPAxisTicker>::create());
        }
        colorbar->setDataRange({range.lower,range.upper});
    });
    renderHost_->bindColorMapping(&colorMapping_);
    renderHost_->setViewportLayout([this](QSize size, double dpr) {
        prepareLegacyLayout(size,nativeColorScale_->size());
        const QRect r=heatMapPlot->axisRect()->rect();
        return rt4plot::Viewport{size,dpr,QRect(qRound(r.x()*dpr),qRound(r.y()*dpr),
            std::max(0,qRound(r.width()*dpr)),std::max(0,qRound(r.height()*dpr))),QRectF(r)};
    });
    renderHost_->setAxisDecorations([this](const rt4plot::Viewport&){return decorations(heatMapPlot->axisRect(),true);});
    nativeColorScale_->setLayoutProvider([this](QSize size,double){
        prepareLegacyLayout(renderHost_->canvas()->size(),size);
        auto* rect=colorbar->axis()->axisRect();
        return rt4plot::ColorScaleLayout{rect->rect(),decorations(rect),rect->rect().adjusted(0,-1,0,-1)};
    });
    renderHost_->inputHandler = [this](QWidget* canvas,QEvent* event) {
        if (!nativeBand_ || nativeBand_->parentWidget()!=canvas) {
            nativeBand_ = canvas->findChild<QRubberBand*>(QString(),Qt::FindDirectChildrenOnly);
            if (!nativeBand_) return false;
            canvas->setCursor(Qt::CrossCursor);
            panning = selecting = false;
        }
        return eventFilter(canvas,event);
    };
    // Keep both original Material panels and all application layout roles.
    heatMap->setVisible(false);
    heatMapLayout->removeWidget(heatMapPlot);
    colorbarLayout->removeWidget(colorbarWidget);
    heatMapPlot->hide();
    colorbarWidget->hide();
    heatMapLayout->addWidget(renderHost_);
    colorbarLayout->addWidget(nativeColorScale_);
    renderHost_->setSizePolicy(heatMapPlot->sizePolicy());
    nativeColorScale_->setSizePolicy(colorbarWidget->sizePolicy());
    prepareLegacyLayout(QSize(500,300),QSize(500,60));
}

void heat_map_widget::prepareLegacyLayout(QSize mapSize,QSize scaleSize)
{
    heatMapPlot->setViewport(QRect(QPoint(),mapSize.expandedTo(QSize(1,1))));
    colorbarWidget->setViewport(QRect(QPoint(),scaleSize.expandedTo(QSize(1,1))));
    for(auto phase:{QCPLayoutElement::upPreparation,QCPLayoutElement::upMargins,QCPLayoutElement::upLayout}){
        colorbarWidget->plotLayout()->update(phase);
        heatMapPlot->plotLayout()->update(phase);
    }
    // Reproduce QCP's dynamically computed minimum/preferred dimensions.
    // In particular the independent scale must meet the axis text + 20px
    // gradient height after its label is installed, even in compact windows.
    auto* mapReference=static_cast<QWidget*>(heatMapPlot);
    auto* barReference=static_cast<QWidget*>(colorbarWidget);
    renderHost_->setLayoutHints(mapReference->minimumSizeHint(),mapReference->sizeHint());
    nativeColorScale_->setLayoutHints(barReference->minimumSizeHint(),barReference->sizeHint());
}

QWidget* heat_map_widget::activeCanvas() const
{
    return renderHost_ ? renderHost_->canvas() : heatMapPlot;
}

QRect heat_map_widget::activePlotRect() const
{
    return renderHost_ ? renderHost_->viewport().logicalPlot().toRect() : heatMapPlot->axisRect()->rect();
}

QPointF heat_map_widget::nativeCoordinate(QPointF pixel) const
{
    if (renderHost_) {
        const rt4plot::Camera camera{{{heatMapPlot->xAxis->range().lower,heatMapPlot->xAxis->range().upper}},
                                    {{heatMapPlot->yAxis->range().lower,heatMapPlot->yAxis->range().upper}}};
        return renderHost_->viewport().coordinate(camera,pixel);
    }
    return {heatMapPlot->xAxis->pixelToCoord(pixel.x()),heatMapPlot->yAxis->pixelToCoord(pixel.y())};
}

void heat_map_widget::requestMapFrame()
{
    if (!renderHost_) {
        heatMapPlot->replot(QCustomPlot::rpQueuedReplot);
        return;
    }
    if (previewsDirty) fitLinkedPreviews(false);
    const auto x=heatMapPlot->xAxis->range(), y=heatMapPlot->yAxis->range();
    const rt4plot::Range newX{x.lower,x.upper},newY{y.lower,y.upper};
    const bool cameraChanged=!(scene_.camera.x.range==newX)||!(scene_.camera.y.range==newY);
    scene_.camera.x.range=newX;
    scene_.camera.y.range=newY;
    scene_.normalized=normalizationB;
    scene_.pol=selectedPolarization();
    if(colorRangeDirty&&firstPlotDone){
        colorRangeDirty=false;
        renderHost_->requestAutomaticColorRange();
    }else renderHost_->requestFrame();
    if(cameraChanged)nativeColorScale_->update(); // alignment may change even if thresholds do not
}

void heat_map_widget::displayMetadataChanged()
{
    nativeView_.displayChanged();
    if (renderHost_) renderHost_->collectObsolete();
}

void heat_map_widget::rowsChanged(std::size_t epoch,unsigned mask)
{
    if (nativeView_.data()) nativeView_.rowsChanged(epoch,mask);
    if (renderHost_) renderHost_->collectObsolete();
}

void heat_map_widget::allRowsChanged()
{
    for (std::size_t i=0;i<nativeView_.size();++i) nativeView_.rowsChanged(i,15);
    if (renderHost_) renderHost_->collectObsolete();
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
    resetZoomAction->setToolTip(tr("Reset zoom to the complete dataset and reset analysis bounds"));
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
    heatMapPlot->xAxis->setLabel("MJD");
    heatMapPlot->yAxis->setLabel("Vel");
    heatMap->setInterpolate(false);
    heatMap->setTightBoundary(false);
    heatMapPlot->setCursor(QCursor(Qt::CrossCursor));
    heatMapPlot->installEventFilter(this);
    heatMapPlot->setFocusPolicy(Qt::StrongFocus);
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
    nativeView_.publish(*dataTable);
    if (renderHost_) renderHost_->collectObsolete();
    heatMap->prepareGeometry();
    heatMapPlot->xAxis->setLabel(tr("MJD"));
    heatMapPlot->yAxis->setLabel(tr("Velocity (km/s)"));
    lcsPlot->xAxis->setLabel(tr("MJD"));
    heatMapPlot->xAxis->setNumberFormat("f");
    lcsPlot->xAxis->setNumberFormat("f");
    auto ticker = QSharedPointer<QCPAxisTicker>::create();
    heatMapPlot->xAxis->setTicker(ticker);
    lcsPlot->xAxis->setTicker(ticker);
    xIndex = std::min<unsigned long>(xIndex, dataTable->size()-1);
    yIndex = std::min<unsigned long>(yIndex, dataTable->observation(xIndex).channels.size()-1);
    requestedVelocity_ = dataTable->observation(xIndex).velocityKmPerSecond[yIndex];
    referenceEpoch_=xIndex; referenceChannel_=yIndex;
    selectedChannelAvailable_=true; referenceChannelAvailable_=true; velocityChanged_=true;
    minRangeVelIndex = minObsNumber = 0;
    maxRangeVelIndex = dataTable->commonChannelCount()-1;
    maxObsNumber = dataTable->size()-1;
    rozmiarX = dataTable->size();
    rozmiarY = dataTable->commonChannelCount();
    rebuildHeatMap(true);
}

void heat_map_widget::connectForAxis()
{
    // single
    connect(spectrumPlot->xAxis, SIGNAL(rangeChanged(QCPRange)), spectrumPlot->xAxis2, SLOT(setRange(QCPRange)));
    connect(spectrumPlot->yAxis, SIGNAL(rangeChanged(QCPRange)), spectrumPlot->yAxis2, SLOT(setRange(QCPRange)));
    // lcs
    decimal_year_axis::install(heatMapPlot);
    decimal_year_axis::install(lcsPlot);
    connect(lcsPlot->yAxis, SIGNAL(rangeChanged(QCPRange)), lcsPlot->yAxis2, SLOT(setRange(QCPRange)));
    auto rangeChanged = [this](QCPAxis* axis, QCPRange full) {
        if (!firstPlotDone) return;
        const auto bounded = boundedRange(axis->range(), full);
        if (bounded != axis->range()) axis->setRange(bounded);
        colorRangeDirty = true;
        previewsDirty = true;
    };
    connect(heatMapPlot->xAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged), this,
        [this, rangeChanged](const QCPRange&) { rangeChanged(heatMapPlot->xAxis, heatMap->fullTimeRange()); });
    connect(heatMapPlot->yAxis, qOverload<const QCPRange&>(&QCPAxis::rangeChanged), this,
        [this, rangeChanged](const QCPRange&) { rangeChanged(heatMapPlot->yAxis, heatMap->fullVelocityRange()); });
    connect(heatMapPlot, &QCustomPlot::beforeReplot, this, &heat_map_widget::updateVisibleColorRange);
    connect(colorbar, &QCPColorScale::dataRangeChanged, this, [this] {
        if (!renderHost_ && !colorRangeDirty)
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
    if (watched != activeCanvas() || !firstPlotDone)
        return QWidget::eventFilter(watched, event);
    const QRect rect = activePlotRect();
    auto* canvas = activeCanvas();
    auto* band = renderHost_ ? nativeBand_.data() : selectionBand;
    auto* xAxis = heatMapPlot->xAxis;
    auto* yAxis = heatMapPlot->yAxis;
    const auto boundedPoint = [&](QPointF point) {
        return QPointF(std::clamp(point.x(), double(rect.left()), double(rect.right())),
                       std::clamp(point.y(), double(rect.top()), double(rect.bottom())));
    };
    switch (event->type()) {
    case QEvent::ContextMenu:
        if (renderHost_) {
            showSpectrumMenu(static_cast<QContextMenuEvent*>(event)->pos());
            return true;
        }
        break;
    case QEvent::ToolTip: {
        const auto* help = static_cast<QHelpEvent*>(event);
        if (rect.contains(help->pos()) && !panning && !selecting) {
            const int epoch = renderHost_ ? nativeView_.epochAt(nativeCoordinate(help->pos()).x()) : heatMap->epochAt(nativeCoordinate(help->pos()).x());
            const int channel = epoch<0 ? -1 : renderHost_ ? nativeView_.channelAt(epoch,nativeCoordinate(help->pos()).y()) : heatMap->channelAt(epoch,nativeCoordinate(help->pos()).y());
            if (epoch >= 0 && channel >= 0) {
                const auto& record = dataTable->observation(epoch);
                static constexpr const char* names[] = {"I", "V", "LHC", "RHC"};
                const auto pol = selectedPolarization();
                const auto unit = QString::fromStdString(record.displayUnit(pol));
                auto text = tr("Observation %1 · MJD %2\nChannel %3 · %4 km/s\n%5: %6 (%7)")
                    .arg(epoch + 1).arg(record.mjd, 0, 'f', 6).arg(channel + 1)
                    .arg(record.velocityKmPerSecond[channel], 0, 'f', 6)
                    .arg(names[pol]).arg(record.flux[pol][channel], 0, 'g', 8).arg(unit);
                if (normalizationB) {
                    const auto normalized = heatMap->sample(epoch, channel);
                    text += tr("\nNormalized: %1").arg(std::isfinite(normalized) ?
                        QString::number(normalized, 'g', 8) : tr("Unavailable"));
                }
                QToolTip::showText(help->globalPos(), text, canvas, rect);
                return true;
            }
        }
        QToolTip::hideText();
        return true;
    }
    case QEvent::Wheel: {
        const auto* wheel = static_cast<QWheelEvent*>(event);
        const auto pos = wheel->position();
        const bool x = pos.x() >= rect.left() && pos.x() <= rect.right();
        const bool y = pos.y() >= rect.top() && pos.y() <= rect.bottom();
        const double steps = wheel->angleDelta().y() / 120.0;
        if ((x || y) && steps != 0) {
            if (x) xAxis->scaleRange(std::pow(heatMapPlot->axisRect()->rangeZoomFactor(Qt::Horizontal), steps), nativeCoordinate(pos).x());
            if (y) yAxis->scaleRange(std::pow(heatMapPlot->axisRect()->rangeZoomFactor(Qt::Vertical), steps), nativeCoordinate(pos).y());
            requestMapFrame();
            return true;
        }
        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (rect.contains(mouse->position().toPoint())) {
            if (mouse->button() == Qt::MiddleButton) {
                lastPanPosition = mouse->position();
                panning = true;
                canvas->setCursor(Qt::ClosedHandCursor);
                return true;
            }
            if (mouse->button() == Qt::LeftButton) {
                boxStart = mouse->position();
                selecting = true;
                canvas->setFocus();
                return true;
            }
        }
        break;
    }
    case QEvent::MouseMove: {
        const auto position = static_cast<QMouseEvent*>(event)->position();
        if (panning) {
            xAxis->moveRange(nativeCoordinate(lastPanPosition).x() - nativeCoordinate(position).x());
            yAxis->moveRange(nativeCoordinate(lastPanPosition).y() - nativeCoordinate(position).y());
            lastPanPosition = position;
            requestMapFrame();
            return true;
        }
        if (selecting) {
            if (QLineF(boxStart, position).length() > 8) {
                band->setGeometry(QRect(boxStart.toPoint(), boundedPoint(position).toPoint()).normalized());
                band->show();
            }
            return true;
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (panning && mouse->button() == Qt::MiddleButton) {
            panning = false;
            canvas->setCursor(Qt::CrossCursor);
            return true;
        }
        if (selecting && mouse->button() == Qt::LeftButton) {
            selecting = false;
            band->hide();
            const auto end = boundedPoint(mouse->position());
            if (QLineF(boxStart, mouse->position()).length() <= 8) {
                pressMap(mouse);
            } else if (std::abs(end.x()-boxStart.x()) >= 10 && std::abs(end.y()-boxStart.y()) >= 10) {
                xAxis->setRange(nativeCoordinate(boxStart).x(), nativeCoordinate(end).x());
                yAxis->setRange(nativeCoordinate(boxStart).y(), nativeCoordinate(end).y());
                requestMapFrame();
            }
            return true;
        }
        break;
    }
    case QEvent::KeyPress:
        if (selecting && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            selecting = false;
            band->hide();
            return true;
        }
        break;
    case QEvent::Hide:
    case QEvent::UngrabMouse:
        panning = selecting = false;
        band->hide();
        canvas->setCursor(Qt::CrossCursor);
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void heat_map_widget::pressMap(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || dataTable->empty() ||
        !activePlotRect().contains(event->position().toPoint()))
        return;

    const int epoch = renderHost_ ? nativeView_.epochAt(nativeCoordinate(event->position()).x()) : heatMap->epochAt(nativeCoordinate(event->position()).x());
    const int channel = epoch<0 ? -1 : renderHost_ ? nativeView_.channelAt(epoch,nativeCoordinate(event->position()).y()) : heatMap->channelAt(epoch,nativeCoordinate(event->position()).y());
    if(epoch>=0 && channel>=0) setMapPressed(epoch,channel);
    else if(epoch>=0) {
        requestedVelocity_=nativeCoordinate(event->position()).y();
        referenceEpoch_=epoch;
        referenceChannelAvailable_=false;
        velocityChanged_=true;
        selectVelocityAtEpoch(epoch);
    }
}

void heat_map_widget::showSpectrumMenu(const QPoint& position)
{
    if (dataTable->empty() || !activePlotRect().contains(position))
        return;

    const auto epoch = xIndex;
    const auto polarization = selectedPolarization();
    QMenu menu(this);
    auto* addSpectrum = menu.addAction(tr("Add to Single Spectrum View"));
    auto* addLightCurve = menu.addAction(tr("Add to Light Curve View"));
    auto* chosen = menu.exec(activeCanvas()->mapToGlobal(position));
    if (chosen == addSpectrum)
        emit addSpectrumRequested(static_cast<int>(epoch), polarization);
    else if (chosen == addLightCurve)
        emit addLightCurveRequested(requestedVelocity_, polarization);
}

spectral_container::VelocityAverage heat_map_widget::selectedLightCurve() const
{
    return dataTable->lightCurveAtVelocity(requestedVelocity_, referenceEpoch_+1, referenceChannelAvailable_ ? referenceChannel_+1 : 0);
}

void heat_map_widget::setMapPressed(unsigned long x, unsigned long y)
{
    if (dataTable->empty() || x>=dataTable->size() || y>=dataTable->observation(x).channels.size()) return;
    const double velocity=dataTable->observation(x).velocityKmPerSecond[y];
    velocityChanged_=velocityChanged_ || requestedVelocity_!=velocity || !selectedChannelAvailable_;
    requestedVelocity_=velocity;
    referenceEpoch_=x; referenceChannel_=y; referenceChannelAvailable_=true;
    selectVelocityAtEpoch(x);
}

void heat_map_widget::selectVelocityAtEpoch(unsigned long epoch,bool force)
{
    if(dataTable->empty() || epoch>=dataTable->size()) return;
    const int channel=renderHost_?nativeView_.channelAt(epoch,requestedVelocity_):heatMap->channelAt(epoch,requestedVelocity_);
    const bool available=channel>=0;
    const bool changed=available!=selectedChannelAvailable_;
    selectedChannelAvailable_=available;
    refreshSelection(epoch,available ? static_cast<unsigned long>(channel) : 0,force || changed);
    fitLinkedPreviews();
    if (renderHost_) requestMapFrame();
    else heatMapPlot->layer("crosshair")->replot();
}

void heat_map_widget::refreshSelection(unsigned long x, unsigned long y, bool refreshData)
{
    const bool epochChanged = refreshData || x != xIndex;
    const bool channelChanged = refreshData || y != yIndex || velocityChanged_;
    if (!epochChanged && !channelChanged) return;
    setCrosshair(x,y);
    plotSingleSpectrum(x,y,epochChanged);
    plotLCS(x,y,refreshData || velocityChanged_);
    setLabelClicked(x,y);
    xIndex=x; yIndex=y; velocityChanged_=false;
    if(epochChanged) {
        const auto& observation=dataTable->observation(x);
        cv->setContent(observation.properties(),observation.absolutePath);
    }
    spectrumPlot->replot(QCustomPlot::rpQueuedReplot);
    lcsPlot->replot(QCustomPlot::rpQueuedReplot);
}

// metody pomocnicze do klikałke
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
    const double time = dataTable->observation(x).mjd;
    const double velocity = selectedChannelAvailable_ ? dataTable->observation(x).velocityKmPerSecond[y] : requestedVelocity_;
    if (renderHost_) {
        scene_.segments.clear();
        if (selectedChannelAvailable_) {
            scene_.interaction.selectNative(nativeView_,x,y,selectedPolarization(),normalizationB);
        } else {
            scene_.interaction.selection.reset();
            const auto t=nativeView_.timeRange(),v=nativeView_.velocityRange();
            scene_.segments={{{time,v.lower},{time,v.upper},Qt::white},
                             {{t.lower,velocity},{t.upper,velocity},Qt::white}};
        }
    }
    x_axis_line->start->setCoords(time, -QCPRange::maxRange);
    x_axis_line->end->setCoords(time, QCPRange::maxRange);
    y_axis_line->start->setCoords(-QCPRange::maxRange, velocity);
    y_axis_line->end->setCoords(QCPRange::maxRange, velocity);
    rectangle->setVisible(selectedChannelAvailable_);
    if(selectedChannelAvailable_) {
        const auto cell=heatMap->nativeCellRange(x,y);
        rectangle->topLeft->setCoords(heatMap->temporalCellRange(x).lower,cell.upper);
        rectangle->bottomRight->setCoords(heatMap->temporalCellRange(x).upper,cell.lower);
    }
}

void heat_map_widget::plotSingleSpectrum(unsigned long x, unsigned long y, bool refreshData)
{
    const auto& velocity = dataTable->observation(x).velocityKmPerSecond;
    if (refreshData) {
        const auto count = velocity.size();
        QVector<double> velocities(count), fluxes(count);
        for (std::size_t i = 0; i < count; ++i) {
            velocities[i] = velocity[i];
            fluxes[i] = heatMap->sample(x, i);
        }
        spectrumPlot->graph(0)->setData(velocities, fluxes, velocity.front() < velocity.back());
    }
    const double marker=selectedChannelAvailable_ ? velocity[y] : requestedVelocity_;
    if(selectedChannelAvailable_) spectrumPlot->graph(1)->setData({marker},{heatMap->sample(x,y)},true);
    else spectrumPlot->graph(1)->data()->clear();
    spectrumVline->start->setCoords(marker,-QCPRange::maxRange);
    spectrumVline->end->setCoords(marker,QCPRange::maxRange);
}

void heat_map_widget::plotLCS(unsigned long x, unsigned long y, bool refreshData)
{
    if (refreshData) {
        const auto count = dataTable->size();
        QVector<double> epochs(count), fluxes(count), errors(count);
        const auto polarization = selectedPolarization();
        const int sharedChannel=heatMap->homogeneous()?heatMap->channelAt(0,requestedVelocity_):-1;
        for (std::size_t i = 0; i < count; ++i) {
            epochs[i] = dataTable->observation(i).mjd;
            const int channel=heatMap->homogeneous()?sharedChannel:heatMap->channelAt(i,requestedVelocity_);
            fluxes[i]=channel<0 ? std::numeric_limits<double>::quiet_NaN() : heatMap->sample(i,channel);
            errors[i]=std::isfinite(fluxes[i]) ? dataTable->observation(i).rms[polarization] : std::numeric_limits<double>::quiet_NaN();
        }
        lcsPlot->graph(0)->setData(epochs, fluxes, true);
        errorBars->setData(errors);
        errorBars->setVisible(!normalizationB);
    }
    const double time = dataTable->observation(x).mjd;
    if(selectedChannelAvailable_) lcsPlot->graph(1)->setData({time},{heatMap->sample(x,y)},true);
    else lcsPlot->graph(1)->data()->clear();
    lcsVline->start->setCoords(time, -QCPRange::maxRange);
    lcsVline->end->setCoords(time, QCPRange::maxRange);
}

void heat_map_widget::fitLinkedPreviews(bool force)
{
    if (dataTable->empty() || !firstPlotDone) return;
    const auto velocityRange = heatMapPlot->yAxis->range();
    const auto timeRange = heatMapPlot->xAxis->range();
    const bool fitSpectrum = force || fittedVelocity != velocityRange;
    const bool fitLight = force || fittedTime != timeRange;
    if (fitSpectrum) spectrumPlot->xAxis->setRange(velocityRange);
    if (fitLight) lcsPlot->xAxis->setRange(timeRange);
    const int precision = std::clamp(static_cast<int>(std::ceil(-std::log10(timeRange.size()))) + 2, 1, 9);
    heatMapPlot->xAxis->setNumberPrecision(precision);
    lcsPlot->xAxis->setNumberPrecision(precision);
    auto fit = [](QCustomPlot* plot, QCPRange range, auto errorAt) {
        const auto data = plot->graph(0)->data();
        auto begin = data->findBegin(range.lower, true);
        auto end = data->findEnd(range.upper, true);
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (auto it = begin; it != end; ++it) {
            if (!std::isfinite(it->value)) continue;
            const double error = errorAt(it - data->constBegin());
            low = std::min(low, it->value - error);
            high = std::max(high, it->value + error);
        }
        if (std::isfinite(low) && std::isfinite(high)) {
            const double padding = high > low ? 0.05 * (high-low) : std::max(std::abs(low)*0.05, 1e-6);
            plot->yAxis->setRange(low-padding, high+padding);
        }
        plot->replot(QCustomPlot::rpQueuedReplot);
    };
    if (fitSpectrum) fit(spectrumPlot, velocityRange, [](int) { return 0.0; });
    if (fitLight) fit(lcsPlot, timeRange, [this](int index) {
        return normalizationB ? 0.0 : dataTable->observation(index).rms[selectedPolarization()];
    });
    fittedVelocity = velocityRange;
    fittedTime = timeRange;
    previewsDirty = false;
}

void heat_map_widget::setLabelClicked(unsigned long x, unsigned long y)
{
    // -- setujemy tekst do displayowania informacji --
    // --------------
    // Lewy
    std::string text_mjdlabel = "";
    text_mjdlabel.append(std::string("MJD = "));
    text_mjdlabel.append(QString::number(dataTable->observation(x).mjd, 'f', 6).toStdString());
    text_mjdlabel.append(std::string("\nChannel: "));
    text_mjdlabel.append(selectedChannelAvailable_ ? std::to_string(y+1) : "Unavailable");
    text_mjdlabel.append(std::string("\nVel: "));
    // Tworzymy ostringstream
    std::ostringstream streamObjvel;
    // ustalamy notację o stałej liczbie po przecinku
    streamObjvel << std::fixed;
    streamObjvel << std::setprecision(3);
    // zapisujemy double do ostringstreama
    streamObjvel << (selectedChannelAvailable_ ? dataTable->observation(x).velocityKmPerSecond[y] : requestedVelocity_);
    // wyłuskujemy to jako stringi
    std::string strObjvel = streamObjvel.str();
    text_mjdlabel.append(strObjvel + " km/s");
    if(!selectedChannelAvailable_ || dataTable->observation(x).velocityKmPerSecond[y]!=requestedVelocity_)
        text_mjdlabel.append(" (ref "+QString::number(requestedVelocity_,'g',8).toStdString()+")");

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
    const double value = selectedChannelAvailable_ ? heatMap->sample(x,y) : std::numeric_limits<double>::quiet_NaN();
    if (std::isfinite(value)) {
        if (value > 1e6)
            streamObj3 << std::scientific;
        streamObj3 << value;
        cocochanel_txt.append(streamObj3.str());
        if (!normalizationB)
            cocochanel_txt.append(" " + dataTable->observation(x).displayUnit(selectedPolarization()));
    } else {
        cocochanel_txt.append("Unavailable");
    }
    cocochanel_txt.append("\n");
    cocochanel_txt.append(std::string("Number: "));
    cocochanel_txt.append(std::to_string(x+1));

    const auto unit = dataTable->observation(x).displayUnit(selectedPolarization());
    spectrumPlot->yAxis->setLabel(normalizationB ? tr("Normalized amplitude") :
        tr("Amplitude (%1)").arg(QString::fromStdString(unit)));
    leftLabel->setText(QString::fromStdString(text_mjdlabel));
    rightLabel->setText(QString::fromStdString(cocochanel_txt));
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

    const auto unit = dataTable->polarizationUnit(selectedPolarization());
    const auto label = normalizationB ? tr("Normalized amplitude") :
        unit.empty() ? tr("Amplitude (undeclared)") : tr("Amplitude (%1)").arg(QString::fromStdString(unit));
    scene_.colorLabel=label;
    if(nativeColorScale_)nativeColorScale_->setLabel(label);
    colorbar->setLabel(label);
    if(renderHost_)prepareLegacyLayout(renderHost_->canvas()->size(),nativeColorScale_->size());
    lcsPlot->yAxis->setLabel(label);
    heatMap->setSamples(selectedPolarization(), normalizationB);
    if (resetAxes) {
        heatMapPlot->xAxis->setRange(heatMap->fullTimeRange());
        heatMapPlot->yAxis->setRange(heatMap->fullVelocityRange());
    }
    selectVelocityAtEpoch(xIndex,true);
    fitLinkedPreviews();
    setDownPolButtons();
    colorRangeDirty = true;
    requestMapFrame();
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

void heat_map_widget::applyBoundary(bool time, bool lower)
{
    if (!firstPlotDone || dataTable->empty()) return;
    if(!time && !selectedChannelAvailable_) return;
    const auto index=time ? xIndex : yIndex;
    if(time || heatMap->homogeneous()) {
        auto& minimum=time ? minObsNumber : minRangeVelIndex;
        auto& maximum=time ? maxObsNumber : maxRangeVelIndex;
        const bool indexLower = time || heatMap->ascendingVelocity() ? lower : !lower;
        if(indexLower ? index<=maximum : index>=minimum) {
            if(indexLower) minimum=index; else maximum=index;
        }
    }
    auto* axis=time ? heatMapPlot->xAxis : heatMapPlot->yAxis;
    const auto cell=time ? heatMap->temporalCellRange(index) :
                          heatMap->nativeCellRange(xIndex,index);
    const auto full=time ? heatMap->fullTimeRange() : heatMap->fullVelocityRange();
    const bool lowerCoordinate=lower;
    auto range=axis->range();
    if(lowerCoordinate) {
        range.lower=cell.lower;
        if(range.lower>=range.upper) range.upper=full.upper;
    } else {
        range.upper=cell.upper;
        if(range.upper<=range.lower) range.lower=full.lower;
    }
    axis->setRange(range);
    fitLinkedPreviews();
    requestMapFrame();
}

void heat_map_widget::setMinVelOnHeatMap() { applyBoundary(false, true); }
void heat_map_widget::setMaxVelOnHeatMap() { applyBoundary(false, false); }
void heat_map_widget::setMinEpochOnHeatMap() { applyBoundary(true, true); }
void heat_map_widget::setMaxEpochOnHeatMap() { applyBoundary(true, false); }

void heat_map_widget::resetZoom() { resetHeatMap(); }

void heat_map_widget::resetHeatMap()
{
    if (!firstPlotDone || dataTable->empty()) return;
    minRangeVelIndex = minObsNumber = 0;
    maxRangeVelIndex = dataTable->commonChannelCount()-1;
    maxObsNumber = dataTable->size()-1;
    rozmiarX = dataTable->size();
    rozmiarY = dataTable->commonChannelCount();
    xIndex = std::min(xIndex, maxObsNumber);
    // Reset camera only: native selection and physical reference remain intact.
    heatMapPlot->xAxis->setRange(heatMap->fullTimeRange());
    heatMapPlot->yAxis->setRange(heatMap->fullVelocityRange());
    fitLinkedPreviews();
    colorRangeDirty = true;
    requestMapFrame();
}

void heat_map_widget::clearDataset()
{
    firstPlotDone = false;
    scene_.interaction.reset();
    scene_.segments.clear();
    nativeView_.clear();
    if (renderHost_) renderHost_->collectObsolete();
    heatMap->clearGeometry();
    cv->setContent({});
    for (auto* plot : {spectrumPlot, lcsPlot}) {
        for (int graph = 0; graph < plot->graphCount(); ++graph)
            plot->graph(graph)->data()->clear();
    }
    errorBars->data()->clear();
    rozmiarX = rozmiarY = 0;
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

    if(!runDataAction(this,"Rotation error",[&] {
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

    })) return;
    const auto& record=dataTable->observation(rotatedEpoch);
    if (noOfRotatedChannels>0 && std::size_t(noOfRotatedChannels)%record.channels.size()) {
        unsigned mask=rotateAllPols->isChecked()?15u:1u<<selectedPolarization();
        if (record.format==ObservationFormat::Fits && !record.fitsStokesEdited && (mask&12u)) mask|=3u;
        rowsChanged(rotatedEpoch,mask);
    }
    heatMap->invalidateSamples();
    selectVelocityAtEpoch(xIndex,true);
    fitLinkedPreviews();
    colorRangeDirty = true;
    requestMapFrame();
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

    std::vector<std::size_t> dirty;
    for (std::size_t i=0;i<dataTable->size();++i)
        if (dataTable->observation(i).dirty()) dirty.push_back(i);
    // A batch can save some epochs before throwing. Publish the verified
    // stored rows before the error dialog starts its nested event loop.
    const auto refreshSavedRows=[&] {
        for (auto i:dirty)
            if (nativeView_.data() && !dataTable->observation(i).dirty())
                nativeView_.rowsChanged(i,15);
        if (renderHost_) renderHost_->collectObsolete();
        updateHeatMap();
    };
    std::string paths;
    const bool saved=runDataAction(this, "Spectrum save error", [&] {
        try {
            for (const auto& path : dataTable->saveModifiedEpochs())
                paths += "\n" + path;
        } catch (...) {
            refreshSavedRows();
            throw;
        }
        refreshSavedRows();
    });
    if (!saved) return;
    CustomMessageBox message("Edited spectra", tr("Saved edited spectra to") + QString::fromStdString(paths), this);
    message.exec();
}

void heat_map_widget::recal()
{
    for (std::size_t i=0;i<dataTable->size();++i) {
        const auto& o=dataTable->observation(i);
        if (nativeView_.data() && o.dirty() && (o.format!=ObservationFormat::Fits || o.fitsStokesEdited))
            nativeView_.rowsChanged(i,3);
    }
    dataTable->recalculateIfromPols();
    if (renderHost_) renderHost_->collectObsolete();
    updateHeatMap();
}


void heat_map_widget::makeLCS()
{
    const auto result=selectedLightCurve();
    const auto destination=chooseExportPath(this,dataTable->getVelocityAverageFileName(result));
    if(!destination) return;
    if(!runDataAction(this,"Light curve export error",[&] {
        dataTable->exportVelocityAverage(result,dataTable->includesIsoTime(),*destination);
    })) return;
    std::string message="Created light curve at "+std::to_string(requestedVelocity_)+" km/s\nSaved to "+*destination;
    CustomMessageBox ee(
        "Message to you",
        QString::fromStdString(message));
    if (automaticExportDestination()) ee.exec();
}

void heat_map_widget::makeSpectrum()
{   
    const auto destination = chooseExportPath(this, dataTable->getAverOverTimeFileName(xIndex+1, xIndex+1));
    if (!destination) return;
    try {
        dataTable->averOverTime4Pols(xIndex + 1, xIndex + 1, *destination);
    } catch (const std::exception& error) {
        CustomMessageBox message("Spectrum export error", QString::fromUtf8(error.what()), this);
        message.exec();
        return;
    }
    std::string message = "";
    message = "Exported spectrum for epoch no. " + std::to_string(xIndex+1) + "\n" + "Saved to " + *destination;
    CustomMessageBox ee(
        "Message to you",
        QString::fromStdString(message));
    if (automaticExportDestination()) ee.exec();
}

void heat_map_widget::setColorGradient(QCPColorGradient::GradientPreset preset)
{
    switch(preset) {
    case QCPColorGradient::gpGrayscale: scene_.palette=rt4plot::Palette::Grayscale; break;
    case QCPColorGradient::gpThermal: scene_.palette=rt4plot::Palette::Thermal; break;
    case QCPColorGradient::gpPolar: scene_.palette=rt4plot::Palette::Polar; break;
    case QCPColorGradient::gpHot: scene_.palette=rt4plot::Palette::Hot; break;
    case QCPColorGradient::gpCold: scene_.palette=rt4plot::Palette::Cold; break;
    default: scene_.palette=rt4plot::Palette::Jet; break;
    }
    QCPColorGradient gradient(preset);
    gradient.setNanHandling(QCPColorGradient::nhTransparent);
    colorbar->setGradient(gradient);
    if(renderHost_)colorMapping_.setPalette(scene_.palette);
    requestMapFrame();
    if (!renderHost_) colorbarWidget->replot(QCustomPlot::rpQueuedReplot);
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

    if(renderHost_)colorMapping_.setLogarithmic(logarithmic);
    requestMapFrame();
    if (!renderHost_) colorbarWidget->replot(QCustomPlot::rpQueuedReplot);
}

void heat_map_widget::updateVisibleColorRange()
{
    if (!firstPlotDone || renderHost_) return;
    if (previewsDirty) fitLinkedPreviews(false);
    if (!colorRangeDirty) return;
    const auto range = heatMap->visibleColorRange(heatMapPlot->xAxis->range(), heatMapPlot->yAxis->range(), setLogScale->isChecked());
    colorbar->setDataRange(range);
    colorRangeDirty = false;
    if (!renderHost_) colorbarWidget->replot(QCustomPlot::rpQueuedReplot);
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
    colorbar->axis()->setLabelColor(spines.color());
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
    scene_.background=QColor(enabled?"#252525":"#FBF0F3");
    scene_.foreground=QColor(enabled?"#FFFFFF":"#514349");
    if (renderHost_) { nativeColorScale_->setColors(scene_.background,scene_.foreground); requestMapFrame(); }
    else {
        heatMapPlot->replot();
        colorbarWidget->replot();
    }
    spectrumPlot->replot();
    lcsPlot->replot();
}

void heat_map_widget::flagActualEpoch()
{
    runDataAction(this, "Flagging error", [&] { dataTable->flag(xIndex + 1); });
}

void heat_map_widget::nextEpoch()
{
    selectVelocityAtEpoch(xIndex < maxObsNumber ? xIndex + 1 : minObsNumber);
}

void heat_map_widget::prevEpoch()
{
    selectVelocityAtEpoch(xIndex > minObsNumber ? xIndex - 1 : maxObsNumber);
}

void heat_map_widget::nextChan()
{
    if(!selectedChannelAvailable_) return;
    const auto max=heatMap->homogeneous() ? maxRangeVelIndex : dataTable->observation(xIndex).channels.size()-1;
    const auto min=heatMap->homogeneous() ? minRangeVelIndex : 0;
    setMapPressed(xIndex,yIndex<max ? yIndex+1 : min);
}

void heat_map_widget::prevChan()
{
    if(!selectedChannelAvailable_) return;
    const auto max=heatMap->homogeneous() ? maxRangeVelIndex : dataTable->observation(xIndex).channels.size()-1;
    const auto min=heatMap->homogeneous() ? minRangeVelIndex : 0;
    setMapPressed(xIndex,yIndex>min ? yIndex-1 : max);
}
