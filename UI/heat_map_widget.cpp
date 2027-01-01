#include "scientific_stroke.h"
#include "UI/plot_backend_choice.h"
#include "decimal_year_axis.h"
#include "data/velocity_grid.h"
#include "export_destination.h"
#include "heat_map_widget.h"
#include "light_curve_plot.h"
#include "action_icon.h"
#include <iomanip>
#include <sstream>
#include <QMenu>
#include <QPushButton>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QMessageBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QSettings>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QToolButton>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr auto gapThresholdKey = "DynamicSpectrum/gapThresholdDays";
constexpr auto gapModeKey = "DynamicSpectrum/gapDisplayMode";
constexpr std::array gapModes{GapDisplayMode::Disabled, GapDisplayMode::Markers, GapDisplayMode::Masked};
constexpr std::array gapModeIds{"disabled", "markers", "masked"};

// Reserve the same text area in every state, using the active theme's font.
class SpectrumLabelButton final : public QToolButton
{
public:
    SpectrumLabelButton(QWidget* parent, const QString& sample)
        : QToolButton(parent), sample_(sample) {}

    QSize sizeHint() const override
    {
        auto size = QToolButton::sizeHint();
        size.setWidth(textWidth() + 2 * fontMetrics().height() +
                      (menu() ? style()->pixelMetric(QStyle::PM_MenuButtonIndicator, nullptr, this) : 0));
        return size;
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void initStyleOption(QStyleOptionToolButton* option) const override
    {
        QToolButton::initStyleOption(option);
        option->text = fontMetrics().elidedText(option->text, Qt::ElideRight, textWidth());
    }

private:
    int textWidth() const { return fontMetrics().horizontalAdvance(sample_); }
    QString sample_;
};

// Keep the live spin box and rotation menu on the strip. Only action groups
// overflow, so the menu can share the original QActions without reparenting.
class SpectrumToolLayout final : public QLayout
{
public:
    enum Priority { Analysis, Exports, Maintenance, Bounds, Zoom, Polarization, Rotation };

    explicit SpectrumToolLayout(QWidget* parent) : QLayout(parent), more(new QToolButton(parent))
    {
        setContentsMargins(6, 6, 6, 6);
        setSpacing(6);
        more->setObjectName("spectrumOverflow");
        more->setText(QStringLiteral("»"));
        more->setAccessibleName(tr("More spectrum tools"));
        more->setToolTip(more->accessibleName());
        more->setFocusPolicy(Qt::StrongFocus);
        more->setPopupMode(QToolButton::InstantPopup);
        more->setMenu(new QMenu(more));
        more->menu()->setToolTipsVisible(true);
    }

    ~SpectrumToolLayout() override { qDeleteAll(groups); }
    void addItem(QLayoutItem* item) override { groups.append(item); }
    int count() const override { return groups.size(); }
    QLayoutItem* itemAt(int index) const override { return groups.value(index); }
    QLayoutItem* takeAt(int index) override
    {
        return index >= 0 && index < groups.size() ? groups.takeAt(index) : nullptr;
    }

    void addGroup(QWidget* group, Priority priority, const QList<QAction*>& actions)
    {
        group->setProperty("priority", int(priority));
        group->addActions(actions);
        addWidget(group);
    }

    QSize sizeHint() const override
    {
        QSize size(0, more->sizeHint().height());
        for (auto* item : groups) {
            // QWidgetItem reports zero when hidden. Measure the widget itself
            // so widening the window restores groups at the same thresholds.
            const auto group = item->widget()->sizeHint();
            size.rwidth() += group.width() + spacing();
            size.setHeight(qMax(size.height(), group.height()));
        }
        size.rwidth() -= spacing();
        return size.grownBy(contentsMargins());
    }

    QSize minimumSize() const override
    {
        auto size = sizeHint();
        size.setWidth(more->sizeHint().width() + spacing() + contentsMargins().left() + contentsMargins().right());
        for (auto* item : groups)
            if (priority(item) == Rotation) size.rwidth() += item->widget()->sizeHint().width();
        return size;
    }

    void setGeometry(const QRect& rect) override
    {
        QLayout::setGeometry(rect);
        const auto area = contentsRect();
        int cutoff = Analysis;
        int required = sizeHint().width();
        if (required > rect.width()) {
            required += more->sizeHint().width() + spacing();
            while (required > rect.width() && cutoff < Rotation) {
                for (auto* item : groups)
                    if (priority(item) == cutoff) required -= item->widget()->sizeHint().width() + spacing();
                ++cutoff;
            }
        }
        const bool rebuild = cutoff != lastCutoff;
        lastCutoff = cutoff;
        auto* menu = more->menu();
        if (rebuild) menu->clear();
        int x = area.x();
        for (auto* item : groups) {
            auto* group = item->widget();
            const bool visible = priority(item) >= cutoff;
            group->setVisible(visible);
            if (visible) {
                const auto size = group->sizeHint();
                group->setGeometry(x, area.y(), size.width(), area.height());
                x += size.width() + spacing();
            } else if (rebuild) {
                if (!menu->isEmpty()) menu->addSeparator();
                menu->addActions(group->actions());
            }
        }
        more->setVisible(cutoff != Analysis);
        more->setGeometry(area.right()+1-more->sizeHint().width(), area.y(), more->sizeHint().width(), area.height());
    }

private:
    static int priority(QLayoutItem* item) { return item->widget()->property("priority").toInt(); }
    QList<QLayoutItem*> groups;
    QToolButton* more;
    int lastCutoff = -1;
};

rt4plot::Range boundedRange(rt4plot::Range range,rt4plot::Range full)
{
    if (range.size() >= full.size()) return full;
    if (range.lower < full.lower) return {full.lower, full.lower + range.size()};
    if (range.upper > full.upper) return {full.upper - range.size(), full.upper};
    return range;
}

} // namespace

// -- konstruktor widgetu --
// -- od razu ustala wskaźnik na kontener z danymi --
heat_map_widget::heat_map_widget(spectral_container* dataTable, rt4plot::ResourceManager* resources) : dataTable(dataTable)
{
    if(!resources){standaloneResources_=std::make_unique<rt4plot::ResourceManager>();resources=standaloneResources_.get();}
    setupRenderer(*resources);
    spectrumPlot=new rt4plot::Chart(spectrum_w,resources,nullptr,applicationPlotBackend());lcsPlot=new rt4plot::Chart(lcs_w,resources,nullptr,applicationPlotBackend());
    spectrumPlot->setRetainHiddenSurface(true);lcsPlot->setRetainHiddenSurface(true);
    spectrumPlot->host()->setDiagnosticName(tr("Linked spectrum"));
    lcsPlot->host()->setDiagnosticName(tr("Linked light curve"));
    spectrumVline=new rt4plot::LineAnnotation(spectrumPlot);lcsVline=new rt4plot::LineAnnotation(lcsPlot);
    errorBars=new rt4plot::ErrorSeries(lcsPlot);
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

heat_map_widget::~heat_map_widget()
{
    delete spectrumPlot;delete lcsPlot;
    delete nativeColorScale_;
    nativeView_.clear();
    renderHost_->collectObsolete();
    delete heatMapPlot;
}

void heat_map_widget::setupRenderer(rt4plot::ResourceManager& resources)
{
    scene_.source=&nativeView_;scene_.map=true;scene_.embeddedColorbar=false;
    scene_.selectionPen=QPen(Qt::white);
    heatMapPlot=new rt4plot::Chart(heatMapWidget_w,&resources,&scene_,applicationPlotBackend());
    heatMapPlot->host()->setDiagnosticName(tr("Dynamic Spectrum"));
    renderHost_=heatMapPlot->host();
    renderHost_->setObjectName("dynamicSpectrumRenderHost");
    QSettings settings("NCU", "RT4SV++");
    const double gapDays = settings.value(gapThresholdKey).toDouble();
    if (TemporalCoverage::validThreshold(gapDays)) {
        // E.4 encoded enabled markers as a positive threshold and off as zero.
        const auto mode = settings.value(gapModeKey, "markers").toString();
        setObservationGapDisplay(mode == "masked" ? GapDisplayMode::Masked :
            mode == "markers" ? GapDisplayMode::Markers : GapDisplayMode::Disabled, gapDays);
    }
    selectionBand=new QRubberBand(QRubberBand::Rectangle,heatMapPlot);
    nativeColorScale_=new rt4plot::ColorScaleWidget(colorMapping_,colorbarWidget_w);
    nativeColorScale_->setObjectName("dynamicSpectrumColorScale");
    nativeColorScale_->setMaximumHeight(70);
    colorbarWidget_w->setMaximumHeight(84);
    colorbarWidget_w->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
    nativeColorScale_->setLayoutHints(QSize(60,65),QSize(400,70));
    nativeColorScale_->setHorizontalMargins([this]{return heatMapPlot->axisRect()->margins();});
    colorMapping_.setLogarithmic(setLogScale->isChecked());
    renderHost_->bindColorMapping(&colorMapping_);
    connect(heatMapPlot,&rt4plot::Chart::afterReplot,nativeColorScale_,[this]{
        auto margins=heatMapPlot->axisRect()->margins();
        if(margins.left()!=colorScaleMargins_.left()||margins.right()!=colorScaleMargins_.right()){
            colorScaleMargins_=margins;nativeColorScale_->update();
        }
    });
}
QWidget* heat_map_widget::activeCanvas() const{return heatMapPlot;}
QRect heat_map_widget::activePlotRect() const{return heatMapPlot->axisRect()->rect();}
QPointF heat_map_widget::nativeCoordinate(QPointF p)const{return {heatMapPlot->xAxis->pixelToCoord(p.x()),heatMapPlot->yAxis->pixelToCoord(p.y())};}
rt4plot::Range heat_map_widget::nativeCellRange(std::size_t epoch,std::size_t channel) const{
    VelocityGrid grid(dataTable->observation(epoch).velocityKmPerSecond);
    auto r=grid.row(channel);return {grid.edge(r),grid.edge(r+1)};
}
void heat_map_widget::requestMapFrame(){heatMapPlot->replot();}

void heat_map_widget::configureObservationGaps()
{
    const auto& coverage = nativeView_.temporalCoverage();
    QDialog panel(this);
    panel.setObjectName("observationGapDialog");
    panel.setWindowTitle(tr("Observation gaps"));
    auto* layout = new QFormLayout(&panel);
    auto* mode = new QComboBox(&panel);
    mode->setObjectName("observationGapDisplayMode");
    mode->addItems({tr("Disabled"), tr("Mark gaps"), tr("Mask gaps")});
    mode->setCurrentIndex(int(std::find(gapModes.begin(), gapModes.end(), coverage.mode()) - gapModes.begin()));
    auto* threshold = new QLineEdit(&panel);
    threshold->setObjectName("observationGapThresholdDays");
    if (TemporalCoverage::validThreshold(coverage.threshold()))
        threshold->setText(QString::number(coverage.threshold(), 'g', 17));
    const auto updateThreshold = [=] { threshold->setEnabled(mode->currentIndex() != 0); };
    connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), &panel, updateThreshold);
    updateThreshold();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &panel);
    layout->addRow(tr("&Display"), mode);
    layout->addRow(tr("&Threshold (days)"), threshold);
    layout->addRow(buttons);
    double days = coverage.threshold();
    connect(buttons, &QDialogButtonBox::accepted, &panel, [&] {
        if (mode->currentIndex() != 0) {
            bool valid = false;
            const double parsed = QLocale::c().toDouble(threshold->text().trimmed(), &valid);
            if (!valid || !TemporalCoverage::validThreshold(parsed)) {
                QMessageBox::warning(&panel, tr("Observation gaps"), tr("Enter a positive number of days."));
                threshold->setFocus();
                return;
            }
            days = parsed;
        }
        panel.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &panel, &QDialog::reject);
    if (panel.exec() != QDialog::Accepted) return;
    const auto index = mode->currentIndex();
    setObservationGapDisplay(gapModes[index], days);
    QSettings settings("NCU", "RT4SV++");
    settings.setValue(gapModeKey, QString::fromLatin1(gapModeIds[index]));
    settings.setValue(gapThresholdKey, days);
}

void heat_map_widget::setObservationGapDisplay(GapDisplayMode mode, double days)
{
    const auto oldMode=nativeView_.temporalCoverage().mode();
    const auto oldThreshold=nativeView_.temporalCoverage().threshold();
    const bool coverageChanged = nativeView_.setTemporalCoverage(mode, days);
    if (nativeView_.temporalCoverage().mode() != GapDisplayMode::Disabled) {
        scene_.plotOverlay = [this](QPainter& painter, const auto& camera, const auto& viewport) {
            paintObservationGaps(painter, camera, viewport);
        };
    } else scene_.plotOverlay = {};
    if (firstPlotDone) {
        if (coverageChanged) {
            if (!selectedChannelAvailable_) setCrosshair(xIndex, yIndex);
            renderHost_->requestAutomaticColorRange();
        } else renderHost_->requestFrame();
    }
    if(oldMode!=nativeView_.temporalCoverage().mode() || oldThreshold!=nativeView_.temporalCoverage().threshold())
        emit gapConfigurationChanged();
}

void heat_map_widget::paintObservationGaps(QPainter& painter, const rt4plot::Camera& camera,
                                          const rt4plot::Viewport& viewport) const
{
    const auto range = camera.x.range;
    const auto& coverage = nativeView_.temporalCoverage();
    const auto& gaps = coverage.gaps();
    const bool masked = coverage.mode() == GapDisplayMode::Masked;
    const auto interval = [masked](const ObservationGap& gap) {
        return masked ? gap.uncovered : gap.centers;
    };
    auto it = std::lower_bound(gaps.begin(), gaps.end(), range.lower,
        [&](const auto& gap, double lower) { return interval(gap).upper <= lower; });
    const auto plot = viewport.logicalPlot();
    const auto metrics = painter.fontMetrics();
    const auto x = [&](double mjd) { return plot.left() + plot.width() * camera.x.fraction(mjd); };
    const double top = plot.top() + 2.;
    painter.save();
    for (; it != gaps.end(); ++it) {
        const auto gap = interval(*it);
        if (gap.lower >= range.upper) break;
        const double left = x(std::max(range.lower, gap.lower));
        const double right = x(std::min(range.upper, gap.upper));
        const double width = right - left;
        if (width < 1.) continue;
        QString label;
        if (width > 10.) label = tr("Gap · %1 d").arg(it->centers.upper-it->centers.lower,0,'g',5);
        const bool showLabel = !label.isEmpty() && width > metrics.horizontalAdvance(label) + 10;
        const QRectF rail(left, top, width, showLabel ? metrics.height()+4. : 5.);
        painter.fillRect(rail, QColor(22,22,25,220));
        painter.setPen(QPen(QColor(246,236,191), 1.0, Qt::DashLine));
        painter.drawLine(rail.bottomLeft(), rail.bottomRight());
        if (showLabel) {
            painter.setPen(QColor(255,249,228));
            painter.drawText(rail, Qt::AlignCenter, label);
        }
    }
    painter.restore();
}
void heat_map_widget::prepareMapFrame()
{
    if (previewsDirty) fitLinkedPreviews(false);
    const auto x=heatMapPlot->xAxis->range(), y=heatMapPlot->yAxis->range();
    const rt4plot::Range newX{x.lower,x.upper},newY{y.lower,y.upper};
    scene_.camera.x.range=newX;
    scene_.camera.y.range=newY;
    scene_.normalized=normalizationB;
    scene_.pol=selectedPolarization();
    if(colorRangeDirty&&firstPlotDone){
        colorRangeDirty=false;
        renderHost_->requestAutomaticColorRange();
    }else renderHost_->requestFrame();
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
    emit nativeSpectraChanged();
}

void heat_map_widget::allRowsChanged()
{
    for (std::size_t i=0;i<nativeView_.size();++i) nativeView_.rowsChanged(i,15);
    if (renderHost_) renderHost_->collectObsolete();
    emit nativeSpectraChanged();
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
    saveEdition->setText(tr("Save all edited files…"));
    // -------------------------
    // -- action icons --

    yDownBorder->setText(tr("Set lower velocity limit"));
    yUpBorder->setText(tr("Set upper velocity limit"));
    xDownBorder->setText(tr("Set first epoch"));
    xUpBorder->setText(tr("Set last epoch"));
    resetZoomAction->setText(tr("Reset zoom"));
    resetZoomAction->setToolTip(tr("Fit the complete dataset without changing the analysis range"));
    rotate->setText(tr("Rotate +"));
    rotate_minus->setText(tr("Rotate −"));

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
    using Tools = SpectrumToolLayout;
    const int iconSize = std::min(20, spectrumTools->style()->pixelMetric(QStyle::PM_ToolBarIconSize));
    const auto addToolGroup = [&](Tools::Priority priority, const QList<QAction*>& actions, QWidget* input = nullptr,
                                  Qt::ToolButtonStyle style = Qt::ToolButtonIconOnly) {
        auto* group = new QWidget(spectrumTools);
        auto* groupLayout = new QHBoxLayout(group);
        groupLayout->setContentsMargins(0, 0, 0, 0);
        groupLayout->setSpacing(3);
        if (input)
            groupLayout->addWidget(input);
        for (auto* action : actions) {
            QToolButton* button = action == resetAnalysis
                ? new SpectrumLabelButton(group, tr("Reset analysis · E999–999 · Full native"))
                : new QToolButton(group);
            button->setDefaultAction(action);
            button->setToolButtonStyle(style);
            button->setIconSize(QSize(iconSize, iconSize));
            button->setFocusPolicy(Qt::TabFocus);
            groupLayout->addWidget(button);
        }
        toolsLayout->addGroup(group, priority, actions);
        return groupLayout;
    };
    addToolGroup(Tools::Polarization, {Ibut, Vbut, LHCbut, RHCbut}, nullptr, Qt::ToolButtonTextOnly);
    addToolGroup(Tools::Bounds, {yDownBorder, yUpBorder, xDownBorder, xUpBorder});
    addToolGroup(Tools::Zoom, {resetZoomAction});
    addToolGroup(Tools::Maintenance, {recreateIButton, flag});
    auto* rotationGroup = addToolGroup(Tools::Rotation, {rotate, rotate_minus}, numberOfRotatedChannelsSpinBox);
    rotationTools = new SpectrumLabelButton(this, tr("Rotate RHC · 999+ unsaved"));
    rotationTools->setPopupMode(QToolButton::InstantPopup);
    rotationTools->setText(tr("Rotate L+R"));
    auto* menu = new QMenu(rotationTools);
    rotationTools->setMenu(menu);
    menu->setToolTipsVisible(true);
    rotationInfo->setEnabled(false);
    menu->addAction(rotationInfo);
    menu->addAction(undoRotation);
    menu->addAction(undoAllRotations);
    menu->addSeparator();
    auto* both = menu->addAction(tr("Rotate L/RHC together"));
    both->setCheckable(true);
    both->setChecked(rotateAllPols->isChecked());
    connect(both, &QAction::triggered, rotateAllPols, &QCheckBox::click);
    connect(rotateAllPols, &QCheckBox::toggled, both, &QAction::setChecked);
    menu->addAction(rotateRange);
    menu->addSeparator();
    menu->addAction(saveCurrent);
    menu->addAction(saveEdition);
    rotationGroup->addWidget(rotationTools);
    addToolGroup(Tools::Exports, {makeLcsButton, makeSpectrumButton});
    resetAnalysis->setObjectName("resetAnalysisRange");
    resetAnalysis->setText(tr("Reset analysis range"));
    addToolGroup(Tools::Analysis, {resetAnalysis}, nullptr, Qt::ToolButtonTextOnly);
    connect(resetAnalysis,&QAction::triggered,this,&heat_map_widget::resetAnalysisRange);
    // --
    heatMapLayout->addWidget(heatMapPlot);
    colorbarLayout->addWidget(nativeColorScale_);
    spectrumLayout->addWidget(spectrumPlot);
    // Reserve room for both time axes.
    lcsPlot->setMinimumHeight(4 * lcsPlot->fontMetrics().height() + 66);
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
    heatMapPlot->axisRect()->setMinimumMargins(QMargins(55,49,14,46));
    heatMapPlot->xAxis->ticker()->setTickCount(7);heatMapPlot->yAxis->ticker()->setTickCount(5);
    heatMapPlot->xAxis2->setVisible(true);heatMapPlot->yAxis2->setVisible(true);
    heatMapPlot->yAxis2->setTickLabels(false);
    for(auto* axis:{heatMapPlot->xAxis,heatMapPlot->yAxis,heatMapPlot->xAxis2,heatMapPlot->yAxis2}){
        axis->setBasePen(QPen(Qt::black,0));axis->setTickLengths(0,0);axis->grid()->setVisible(false);
    }
    heatMapPlot->setInteractions(rt4plot::Chart::Zoom);
    heatMapPlot->xAxis->setLabel("MJD");heatMapPlot->yAxis->setLabel("Velocity (km/s)");
    heatMapPlot->installEventFilter(this);heatMapPlot->setContextMenuPolicy(Qt::CustomContextMenu);
    setColorGradient(rt4plot::Palette::Jet);

    // dane
    QPen pendane;
    pendane.setColor(QColor(0,0,255));
    pendane.setWidthF(scientific_stroke::ordinary);

    QPen penkropka;
    penkropka.setColor(QColor(182,26,26));

    QPen penerrory;
    penerrory.setColor(QColor(105,105,105));
    penerrory.setWidthF(scientific_stroke::errorBar);

    // teraz widmo singlowe
    // -- dodajemy podpis --
    spectrumPlot->xAxis->setLabel("Velocity (km/s)");
    spectrumPlot->xAxis->ticker()->setTickCount(5);
    // -- pokazujemy ticki po prawej stronie i na górnej osi --
    spectrumPlot->xAxis2->setVisible(true);
    spectrumPlot->yAxis2->setVisible(true);
    spectrumPlot->xAxis2->setTickLabels(false);
    spectrumPlot->yAxis2->setTickLabels(false);
    // -- setujemy interakcje --
    spectrumPlot->setInteractions(rt4plot::Chart::Drag | rt4plot::Chart::Zoom | rt4plot::Chart::Select);
    // -- kolory --
    spectrumPlot->graph(0)->setPen(pendane);
    //spectrumPlot->graph(0)->setLineStyle(rt4plot::Series::Disconnected);
    //spectrumPlot->graph(0)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 4));
    spectrumPlot->graph(1)->setPen(penkropka);
    spectrumPlot->graph(1)->setLineStyle(rt4plot::Series::Disconnected);
    spectrumPlot->graph(1)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 9));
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
    lcsPlot->setInteractions(rt4plot::Chart::Drag | rt4plot::Chart::Zoom | rt4plot::Chart::Select);
    // -- kolory --
    lcsPlot->graph(0)->setPen(pendane);
    lcsPlot->graph(0)->setLineStyle(rt4plot::Series::Disconnected);
    lcsPlot->graph(0)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 4));
    lcsPlot->graph(1)->setPen(penkropka);
    lcsPlot->graph(1)->setLineStyle(rt4plot::Series::Disconnected);
    lcsPlot->graph(1)->setScatterStyle(rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, 9));
    errorBars->setPen(penerrory);
    spectrumVline->setPen(penkropka);

    spectrumPlot->setPointSelectionHandler([this](QPointF pixel) {
        selectVelocity(spectrumPlot->xAxis->pixelToCoord(pixel.x()));
    });
    lcsPlot->setPointSelectionHandler([this](QPointF pixel) {
        if (const auto id = light_curve_plot::pick(*lcsPlot,pixel)) selectObservation(*id);
    });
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

    hiddenRebuildPending_=false;
    firstPlotDone = true;
    nativeView_.publish(*dataTable);
    if (renderHost_) renderHost_->collectObsolete();
    homogeneous_=true;
    for(std::size_t i=1;i<nativeView_.size();++i)if(nativeView_.axisId(i)!=nativeView_.axisId(0)){homogeneous_=false;break;}
    heatMapPlot->xAxis->setLabel(tr("MJD"));
    heatMapPlot->yAxis->setLabel(tr("Velocity (km/s)"));
    lcsPlot->xAxis->setLabel(tr("MJD"));
    heatMapPlot->xAxis->setNumberFormat("f");
    lcsPlot->xAxis->setNumberFormat("f");
    auto ticker = QSharedPointer<rt4plot::TickPolicy>::create();
    heatMapPlot->xAxis->setTicker(ticker);
    lcsPlot->xAxis->setTicker(QSharedPointer<rt4plot::TickPolicy>::create());
    xIndex = std::min<unsigned long>(xIndex, dataTable->size()-1);
    yIndex = std::min<unsigned long>(yIndex, dataTable->observation(xIndex).channels.size()-1);
    requestedVelocity_ = dataTable->observation(xIndex).velocityKmPerSecond[yIndex];
    referenceEpoch_=xIndex; referenceChannel_=yIndex;
    selectedChannelAvailable_=true; referenceChannelAvailable_=true; velocityChanged_=true;
    resetAnalysisRange();
    rozmiarX = dataTable->size();
    rozmiarY = dataTable->commonChannelCount();
    countRotations();
    rebuildHeatMap(true);
    emit observationSelectionChanged();
}

void heat_map_widget::connectForAxis()
{
    // single
    connect(spectrumPlot->xAxis, SIGNAL(rangeChanged(rt4plot::Range)), spectrumPlot->xAxis2, SLOT(setRange(rt4plot::Range)));
    connect(spectrumPlot->yAxis, SIGNAL(rangeChanged(rt4plot::Range)), spectrumPlot->yAxis2, SLOT(setRange(rt4plot::Range)));
    // lcs
    decimal_year_axis::install(heatMapPlot);
    decimal_year_axis::install(lcsPlot);
    connect(lcsPlot->yAxis, SIGNAL(rangeChanged(rt4plot::Range)), lcsPlot->yAxis2, SLOT(setRange(rt4plot::Range)));
    auto rangeChanged = [this](rt4plot::ChartAxis* axis, rt4plot::Range full) {
        if (!firstPlotDone) return;
        const auto bounded = boundedRange(axis->range(), full);
        if (bounded != axis->range()) axis->setRange(bounded);
        colorRangeDirty = true;
        previewsDirty = true;
        if(viewportNotificationPending_) return;
        viewportNotificationPending_=true;
        QTimer::singleShot(0,this,[this]{
            viewportNotificationPending_=false;
            if(!firstPlotDone || notifiedViewport_==physicalViewport()) return;
            notifiedViewport_=physicalViewport();
            emit physicalViewportChanged();
        });
    };
    connect(heatMapPlot->xAxis, qOverload<const rt4plot::Range&>(&rt4plot::ChartAxis::rangeChanged), this,
        [this, rangeChanged](const rt4plot::Range&) { rangeChanged(heatMapPlot->xAxis, nativeView_.timeRange()); });
    connect(heatMapPlot->yAxis, qOverload<const rt4plot::Range&>(&rt4plot::ChartAxis::rangeChanged), this,
        [this, rangeChanged](const rt4plot::Range&) { rangeChanged(heatMapPlot->yAxis, nativeView_.velocityRange()); });
    connect(heatMapPlot,&rt4plot::Chart::beforeReplot,this,&heat_map_widget::prepareMapFrame);
    connect(heatMapPlot,&QWidget::customContextMenuRequested,this,&heat_map_widget::showSpectrumMenu);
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
    connect(numberOfRotatedChannelsSpinBox, &QSpinBox::valueChanged, this, &heat_map_widget::updateRotationTools);
    connect(rotateAllPols, &QCheckBox::toggled, this, &heat_map_widget::updateRotationTools);
    connect(this, &heat_map_widget::nativeSpectraChanged, this, &heat_map_widget::countRotations);
    connect(rotateRange, &QAction::triggered, this, &heat_map_widget::rotateEpochRange);
    connect(saveCurrent, &QAction::triggered, this, [this] { saveFiles(int(xIndex)+1); });
    connect(undoRotation, &QAction::triggered, this, [this] {
        runDataAction(this, "Undo rotation", [&] { publishRotations(dataTable->undoRotation(int(xIndex)+1)); });
    });
    connect(undoAllRotations, &QAction::triggered, this, [this] {
        if (QMessageBox::question(this, tr("Undo all rotations"),
                undoAllPrompt(), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
            runDataAction(this, "Undo all rotations", [&] { publishRotations(dataTable->undoAllRotations()); });
    });
    updateRotationTools();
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

std::array<rt4plot::Range,2> heat_map_widget::physicalViewport() const
{
    return {heatMapPlot->yAxis->range(),heatMapPlot->xAxis->range()};
}

void heat_map_widget::setPhysicalViewport(rt4plot::Range velocity,rt4plot::Range time)
{
    if(!firstPlotDone || !rt4plot::Range::validRange(velocity) || !rt4plot::Range::validRange(time)) return;
    const auto before=physicalViewport();
    heatMapPlot->yAxis->setRange(boundedRange(velocity,nativeView_.velocityRange()));
    heatMapPlot->xAxis->setRange(boundedRange(time,nativeView_.timeRange()));
    if(isVisible() && physicalViewport()!=before) requestMapFrame();
}

bool heat_map_widget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != activeCanvas() || !firstPlotDone)
        return QWidget::eventFilter(watched, event);
    const QRect rect = activePlotRect();
    auto* canvas = activeCanvas();
    auto* band=selectionBand;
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
            const auto coordinate = nativeCoordinate(help->pos());
            const int epoch = nativeView_.epochAt(coordinate.x());
            if (epoch < 0 && showObservationGap(help->pos(), help->globalPos())) return true;
            const int channel = epoch<0 ? -1 : nativeView_.channelAt(epoch,coordinate.y());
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
                    const auto normalized = displayedSample(epoch, channel);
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

    const auto coordinate = nativeCoordinate(event->position());
    const int epoch = nativeView_.epochAt(coordinate.x());
    const int channel = epoch<0 ? -1 : nativeView_.channelAt(epoch,coordinate.y());
    if (epoch < 0) {
        showObservationGap(event->position().toPoint(), event->globalPosition().toPoint());
        return;
    }
    const double velocity = channel < 0 ? coordinate.y() : nativeView_.record(epoch).velocityKmPerSecond[channel];
    selectMapPosition(epoch,velocity,channel);
}

bool heat_map_widget::showObservationGap(const QPoint& position, const QPoint& globalPosition)
{
    const double mjd = nativeCoordinate(position).x();
    const auto* gap = nativeView_.temporalCoverage().uncoveredAt(mjd);
    if (!gap) return false;
    QToolTip::showText(globalPosition, tr("No observation — gap: %1 days\nMJD %2")
        .arg(gap->centers.upper - gap->centers.lower, 0, 'g', 6).arg(mjd, 0, 'f', 6),
        activeCanvas(), activePlotRect());
    return true;
}

void heat_map_widget::showSpectrumMenu(const QPoint& position)
{
    if (dataTable->empty() || !activePlotRect().contains(position))
        return;

    const auto globalPosition = activeCanvas()->mapToGlobal(position);
    if (showObservationGap(position, globalPosition)) return;

    const auto epoch = xIndex;
    const auto polarization = selectedPolarization();
    QMenu menu(this);
    auto* addSpectrum = menu.addAction(tr("Add to Single Spectrum View"));
    auto* addLightCurve = menu.addAction(tr("Add to Light Curve View"));
    auto* chosen = menu.exec(globalPosition);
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
    selectMapPosition(x,dataTable->observation(x).velocityKmPerSecond[y],int(y));
}

void heat_map_widget::selectMapPosition(unsigned long epoch, double velocity, int channel)
{
    velocityChanged_ = velocityChanged_ || requestedVelocity_ != velocity;
    requestedVelocity_ = velocity;
    referenceEpoch_ = epoch;
    // Keep the physical request between epochs. Only exact centers qualify
    // as reference channels in exported provenance.
    referenceChannelAvailable_ = channel >= 0 && nativeView_.record(epoch).velocityKmPerSecond[channel] == velocity;
    referenceChannel_ = referenceChannelAvailable_ ? channel : 0;
    applyNativeSelection(epoch,channel,false);
}

std::optional<rt4plot::ObservationIdentity> heat_map_widget::selectedObservation() const
{
    if(!firstPlotDone || xIndex>=nativeView_.size())return {};
    return rt4plot::ObservationIdentity{nativeView_.generation(),xIndex};
}

void heat_map_widget::selectVelocity(double velocity)
{
    if (!selectedObservation() || !std::isfinite(velocity)) return;
    // A repeat restores both cameras without changing the reference epoch.
    if (velocity == requestedVelocity_) return fitLinkedPreviews();
    selectMapPosition(xIndex,velocity,nativeView_.channelAt(xIndex,velocity));
}

void heat_map_widget::selectObservation(rt4plot::ObservationIdentity observation)
{
    if (!firstPlotDone || !observation.validFor(nativeView_)) return;
    if (observation.epoch == xIndex) return fitLinkedPreviews();
    selectVelocityAtEpoch(observation.epoch);
}

void heat_map_widget::selectVelocityAtEpoch(unsigned long epoch,bool force)
{
    if(dataTable->empty() || epoch>=dataTable->size()) return;
    applyNativeSelection(epoch,nativeView_.channelAt(epoch,requestedVelocity_),force);
}

void heat_map_widget::applyNativeSelection(unsigned long epoch,int channel,bool force)
{
    const bool available=channel>=0;
    const bool changed=available!=selectedChannelAvailable_;
    selectedChannelAvailable_=available;
    const bool updated = refreshSelection(epoch,available ? static_cast<unsigned long>(channel) : 0,force,changed);
    fitLinkedPreviews(); // Reuses cached amplitude bounds and queues both frames.
    if (updated && isVisible()) requestMapFrame();
}

bool heat_map_widget::refreshSelection(unsigned long x, unsigned long y, bool refreshData, bool availabilityChanged)
{
    QElapsedTimer elapsed;elapsed.start();const auto timing=qScopeGuard([&]{previewPreparationMs_+=elapsed.nsecsElapsed()/1e6;});
    const bool observationChanged=x!=xIndex;
    const bool epochChanged = refreshData || observationChanged;
    const bool channelChanged = refreshData || availabilityChanged || y != yIndex || velocityChanged_;
    if (!epochChanged && !channelChanged) return false;
    setCrosshair(x,y);
    plotSingleSpectrum(x,y,epochChanged,observationChanged && !refreshData);
    plotLCS(x,y,refreshData || velocityChanged_);
    setLabelClicked(x,y);
    xIndex=x; yIndex=y; velocityChanged_=false;
    if (epochChanged) updateRotationTools();
    emit nativeSelectionChanged(int(x),selectedChannelAvailable_?int(y):-1);
    if (epochChanged) cv->setObservation(&dataTable->observation(x));
    if (observationChanged) emit observationSelectionChanged();
    return true;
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
            if (nativeView_.temporalCoverage().hasMaskedCoverage()) {
                scene_.interaction.selectionWithoutChannel = QPointF(time, velocity);
            } else {
                scene_.interaction.selectionWithoutChannel.reset();
                const auto t = nativeView_.timeRange(), v = nativeView_.velocityRange();
                scene_.segments={{{time,v.lower},{time,v.upper},Qt::white},
                                 {{t.lower,velocity},{t.upper,velocity},Qt::white}};
            }
        }
    }

}

void heat_map_widget::plotSingleSpectrum(unsigned long x, unsigned long y, bool refreshData,bool residentOnly)
{
    const auto& velocity = dataTable->observation(x).velocityKmPerSecond;
    if (refreshData)
        spectrumPlot->graph(0)->setNative(nativeView_,x,selectedPolarization(),normalizationB,residentOnly);
    const double marker=selectedChannelAvailable_ ? velocity[y] : requestedVelocity_;
    if(selectedChannelAvailable_) spectrumPlot->graph(1)->setData({marker},{displayedSample(x,y)},true);
    else spectrumPlot->graph(1)->data()->clear();
    spectrumVline->start->setCoords(marker,-rt4plot::Range::maxRange);
    spectrumVline->end->setCoords(marker,rt4plot::Range::maxRange);
}

void heat_map_widget::plotLCS(unsigned long x, unsigned long y, bool refreshData)
{
    if (refreshData) {
        const auto count=dataTable->size();
        const auto generation=nativeView_.generation();
        const auto polarization=selectedPolarization();
        const bool normalized=normalizationB;
        // One nearest-native index per shared grid, not a flux/time copy.
        auto channels=std::make_shared<std::unordered_map<std::size_t,int>>();
        channels->emplace(nativeView_.axisId(x),selectedChannelAvailable_ ? int(y) : -1);
        for(std::size_t i=0;i<count;++i){
            auto id=nativeView_.axisId(i);
            if(channels->find(id)==channels->end())channels->emplace(id,nativeView_.channelAt(i,requestedVelocity_));
        }
        auto value=[this,channels,generation,polarization,normalized](std::size_t i){
            if(generation!=nativeView_.generation()||i>=nativeView_.size())return rt4plot::Point{NAN,NAN};
            const int channel=channels->at(nativeView_.axisId(i));
            return rt4plot::Point{nativeView_.record(i).mjd,channel<0?NAN:nativeView_.sample(i,channel,polarization,normalized)};
        };
        // This provider retains every native epoch, including unavailable rows.
        // Bind its generation here so neither the marker nor error bars are pickable.
        auto* measurements = lcsPlot->graph(0);
        measurements->setStableSource(count,value);
        measurements->observationAt = [generation](std::size_t epoch) {
            return rt4plot::ObservationIdentity{generation,epoch};
        };
        errorBars->setStableSource(count,[this,generation,polarization](std::size_t i){
            double rms=generation==nativeView_.generation()&&i<nativeView_.size()?nativeView_.record(i).rms[polarization]:NAN;
            return rt4plot::ErrorPoint{rms,rms};
        });
        errorBars->setVisible(!normalizationB);
    }
    const double time = dataTable->observation(x).mjd;
    if(selectedChannelAvailable_) lcsPlot->graph(1)->setData({time},{displayedSample(x,y)},true);
    else lcsPlot->graph(1)->data()->clear();
    lcsVline->start->setCoords(time, -rt4plot::Range::maxRange);
    lcsVline->end->setCoords(time, rt4plot::Range::maxRange);
}

void heat_map_widget::fitLinkedPreviews(bool force)
{
    QElapsedTimer elapsed;elapsed.start();const auto timing=qScopeGuard([&]{previewPreparationMs_+=elapsed.nsecsElapsed()/1e6;});
    if (dataTable->empty() || !firstPlotDone) return;
    const auto vy=heatMapPlot->yAxis->range(),tx=heatMapPlot->xAxis->range();
    const rt4plot::Range velocityRange{vy.lower,vy.upper},timeRange{tx.lower,tx.upper};
    const bool fitSpectrum = force || fittedVelocity != velocityRange;
    const bool fitLight = force || fittedTime != timeRange;
    if (fitSpectrum) spectrumPlot->xAxis->setRange(velocityRange);
    if (fitLight) lcsPlot->xAxis->setRange(timeRange);
    const int precision = std::clamp(static_cast<int>(std::ceil(-std::log10(timeRange.size()))) + 2, 1, 9);
    heatMapPlot->xAxis->setNumberPrecision(precision);
    lcsPlot->xAxis->setNumberPrecision(precision);
    auto fit = [](rt4plot::Chart* plot, rt4plot::Range range, PreviewFit& cached, auto errorAt) {
        const auto data = plot->graph(0)->data();
        if(cached.revision==data->revision()&&cached.x==range){
            if(cached.y)plot->yAxis->setRange(*cached.y);
            plot->replot();return;
        }
        cached={data->revision(),range,{}};
        auto begin = data->findBegin(range.lower, true);
        auto end = data->findEnd(range.upper, true);
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (auto it = begin; it != end; ++it) {
            const double value = (*it).value;
            if (!std::isfinite(value)) continue;
            const double error = errorAt(it - data->constBegin());
            low = std::min(low, value - error);
            high = std::max(high, value + error);
        }
        if (std::isfinite(low) && std::isfinite(high)) {
            const double padding = high > low ? 0.05 * (high-low) : std::max(std::abs(low)*0.05, 1e-6);
            cached.y=rt4plot::Range{low-padding,high+padding};plot->yAxis->setRange(*cached.y);
        }
        plot->replot(rt4plot::Chart::Queued);
    };
    if (fitSpectrum) fit(spectrumPlot, velocityRange,spectrumFit_, [](int) { return 0.0; });
    if (fitLight) fit(lcsPlot, timeRange,lightFit_, [this](int index) {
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
    const double value = selectedChannelAvailable_ ? displayedSample(x,y) : std::numeric_limits<double>::quiet_NaN();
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
    if(!firstPlotDone)return;
    if(!isVisible()&&!standaloneResources_){hiddenRebuildPending_=true;return;}
    rebuildHeatMap(false);
}
void heat_map_widget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if(hiddenRebuildPending_){hiddenRebuildPending_=false;rebuildHeatMap(false);}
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
    lcsPlot->yAxis->setLabel(label);
    if (resetAxes) {
        heatMapPlot->xAxis->setRange(nativeView_.timeRange());
        heatMapPlot->yAxis->setRange(nativeView_.velocityRange());
    }
    selectVelocityAtEpoch(xIndex,true);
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
    if(time || homogeneous_) {
        auto& minimum=time ? minObsNumber : minRangeVelIndex;
        auto& maximum=time ? maxObsNumber : maxRangeVelIndex;
        const bool indexLower = time || VelocityGrid(dataTable->observation(0).velocityKmPerSecond).ascending() ? lower : !lower;
        if(indexLower ? index<=maximum : index>=minimum) {
            if(indexLower) minimum=index; else maximum=index;
        }
    }
    if(!time) {
        auto bounds=analysisVelocity.value_or(nativeView_.velocityRange());
        const auto center=dataTable->observation(xIndex).velocityKmPerSecond[index];
        if(lower ? center<=bounds.upper : center>=bounds.lower) {
            (lower ? bounds.lower : bounds.upper)=center;
            analysisVelocity=bounds;
        }
    }
    showAnalysisRange();
    auto* axis=time ? heatMapPlot->xAxis : heatMapPlot->yAxis;
    const auto cell=time ? nativeView_.timeCell(index) :
                          nativeCellRange(xIndex,index);
    const auto full=time ? nativeView_.timeRange() : nativeView_.velocityRange();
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

void heat_map_widget::showAnalysisRange()
{
    const auto range=analysisVelocity ? tr("%1 to %2 km/s").arg(analysisVelocity->lower,0,'g',6)
        .arg(analysisVelocity->upper,0,'g',6) : tr("Full native");
    resetAnalysis->setText(tr("Reset analysis · E%1–%2 · %3").arg(minObsNumber+1).arg(maxObsNumber+1).arg(range));
    resetAnalysis->setToolTip(resetAnalysis->text() + tr("\nReset analysis only (L/P epochs, D/G velocity). Keep the current zoom."));
}

void heat_map_widget::resetAnalysisRange()
{
    if(dataTable->empty()) return;
    analysisVelocity.reset();
    minRangeVelIndex = minObsNumber = 0;
    maxRangeVelIndex = dataTable->commonChannelCount()-1;
    maxObsNumber = dataTable->size()-1;
    showAnalysisRange();
}

void heat_map_widget::resetHeatMap()
{
    if (!firstPlotDone || dataTable->empty()) return;
    // Reset camera only: native selection and physical reference remain intact.
    heatMapPlot->xAxis->setRange(nativeView_.timeRange());
    heatMapPlot->yAxis->setRange(nativeView_.velocityRange());
    fitLinkedPreviews();
    colorRangeDirty = true;
    requestMapFrame();
}

void heat_map_widget::clearDataset()
{
    firstPlotDone = false;hiddenRebuildPending_=false;
    scene_.interaction.reset();
    scene_.segments.clear();
    nativeView_.clear();
    if (renderHost_) renderHost_->collectObsolete();
    cv->setObservation(nullptr);
    for (auto* plot : {spectrumPlot, lcsPlot}) {
        for (int graph = 0; graph < plot->graphCount(); ++graph)
            plot->graph(graph)->data()->clear();
    }
    lcsPlot->graph(0)->observationAt = {};
    errorBars->data()->clear();
    spectrumPlot->collectObsolete();lcsPlot->collectObsolete();
    spectrumPlot->replot();lcsPlot->replot();
    xIndex=yIndex=0;
    updateRotationTools();
    rozmiarX = rozmiarY = 0;
    emit observationSelectionChanged();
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


namespace {
QString rotationName(unsigned mask)
{
    if (mask == 15) return QStringLiteral("LHC + RHC");
    QStringList names;
    const QStringList labels{"I", "V", "LHC", "RHC"};
    for (unsigned p = 0; p < polarizationCount; ++p)
        if (mask & (1u << p)) names << labels[p];
    return names.join(" + ");
}
}

unsigned heat_map_widget::rotationMask() const
{
    return rotateAllPols->isChecked() ? 15u : 1u << selectedPolarization();
}

void heat_map_widget::countRotations()
{
    rotatedCount_ = editedCount_ = 0;
    for (const auto& row : dataTable->observations()) {
        rotatedCount_ += !row.rotations.empty();
        editedCount_ += row.dirty();
    }
    updateRotationTools();
}

QString heat_map_widget::undoAllPrompt() const
{
    const auto affected = rotatedCount_ == 1 ? tr("1 observation") : tr("%1 observations").arg(rotatedCount_);
    return tr("Undo all unsaved rotations in the entire loaded dataset?\n\n"
              "This will affect %1, including any outside the current view.\n\n"
              "Previously saved changes will be preserved.").arg(affected);
}

void heat_map_widget::updateRotationTools()
{
    const bool ready = firstPlotDone && xIndex < dataTable->size();
    rotationTools->setEnabled(ready);
    undoAllRotations->setEnabled(ready && rotatedCount_);
    undoRotation->setEnabled(ready && !dataTable->observation(xIndex).rotations.empty());
    saveCurrent->setEnabled(ready && dataTable->observation(xIndex).dirty());
    if (!ready) return;
    const auto& row = dataTable->observation(xIndex);
    const auto target = tr("Epoch %1 · %2 · %3 ch").arg(xIndex+1)
        .arg(rotationName(rotationMask())).arg(numberOfRotatedChannelsSpinBox->value());
    rotate->setToolTip(tr("Rotate + · %1\nLower channels (+3 moves 100 to 97)").arg(target));
    rotate_minus->setToolTip(tr("Rotate − · %1\nHigher channels (−3 moves 100 to 103)").arg(target));
    QString last = tr("No unsaved rotation");
    if (!row.rotations.empty()) {
        const auto& op = row.rotations.back();
        last = tr("Last %1%2 ch · %3").arg(op.channels > 0 ? "+" : "").arg(op.channels).arg(rotationName(op.mask));
    }
    rotationInfo->setText(tr("Epoch %1 · %2").arg(xIndex+1).arg(last));
    undoRotation->setToolTip(rotationInfo->text() + "\n" + QString::fromStdString(row.filename));
    undoAllRotations->setToolTip(undoAllPrompt());
    rotationTools->setText(tr("Rotate %1").arg(rotationMask()==15 ? "L+R" : rotationName(rotationMask())) +
        (editedCount_ ? tr(" · %1 unsaved").arg(editedCount_ > 999 ? QStringLiteral("999+") : QString::number(editedCount_)) : QString()));
    rotationTools->setToolTip(target + tr("\n%1 unsaved").arg(editedCount_) + "\n" + last + tr("\nBase file · ") + QString::fromStdString(row.filename));
    saveCurrent->setText(tr("Save epoch %1 to original file…").arg(xIndex+1));
    saveEdition->setToolTip(tr("Save all edits to %1 original file(s)…").arg(editedCount_));
}

void heat_map_widget::publishRotations(const spectral_container::ChangedEpochs& epochs)
{
    if (epochs.empty()) return;
    if (nativeView_.data())
        for (const auto& [index, mask] : epochs) nativeView_.rowsChanged(index, mask);
    if (renderHost_) renderHost_->collectObsolete();
    emit nativeSpectraChanged();
    selectVelocityAtEpoch(xIndex, true);
    colorRangeDirty = true;
    requestMapFrame();
}

void heat_map_widget::rotateSpectrum(bool direction)
{
    if (dataTable->empty()) return;
    const int epoch = int(xIndex) + 1;
    const int k = numberOfRotatedChannelsSpinBox->value();
    runDataAction(this, "Rotation error", [&] {
        publishRotations(dataTable->rotateRange(epoch, epoch, direction ? k : -k, rotationMask()));
    });
}

void heat_map_widget::rotateEpochRange()
{
    if (dataTable->empty()) return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Rotate epoch range"));
    auto* layout = new QFormLayout(&dialog);
    QSpinBox first, last;
    for (auto* box : {&first, &last}) {
        box->setRange(1, int(dataTable->size()));
        box->setValue(int(xIndex)+1);
    }
    first.setObjectName("rotationFirst");
    last.setObjectName("rotationLast");
    layout->addRow(tr("First epoch"), &first);
    layout->addRow(tr("Last epoch"), &last);
    QComboBox direction;
    direction.addItems({tr("+ Lower channel numbers"), tr("− Higher channel numbers")});
    layout->addRow(tr("Direction"), &direction);
    const auto mask = rotationMask();
    const int k = numberOfRotatedChannelsSpinBox->value();
    QLabel summary;
    layout->addRow(&summary);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addRow(&buttons);
    const auto preview = [&] {
        const int count = last.value() - first.value() + 1;
        buttons.button(QDialogButtonBox::Ok)->setEnabled(count > 0);
        summary.setText(tr("%1 epochs · %2 · %3 ch").arg(std::max(0, count)).arg(rotationName(mask)).arg(k));
    };
    for (auto* box : {&first, &last}) connect(box, &QSpinBox::valueChanged, &dialog, preview);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    preview();
    if (dialog.exec() == QDialog::Accepted)
        runDataAction(this, "Rotation error", [&] {
            publishRotations(dataTable->rotateRange(first.value(), last.value(), direction.currentIndex() ? -k : k, mask));
        });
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
    saveFiles({});
}

void heat_map_widget::saveFiles(std::optional<int> onlyEpoch)
{
    if (!dataTable->hasEdits()) {
        CustomMessageBox message("Edited spectra", tr("There are no edited spectra."), this);
        message.exec();
        return;
    }
    std::vector<std::size_t> dirty;
    for (std::size_t i = 0; i < dataTable->size(); ++i)
        if ((!onlyEpoch || *onlyEpoch == int(i)+1) && dataTable->observation(i).dirty()) dirty.push_back(i);
    if (dirty.empty()) return;
    const auto target = onlyEpoch
        ? tr("epoch %1 in %2").arg(*onlyEpoch).arg(QString::fromStdString(dataTable->observation(*onlyEpoch-1).absolutePath))
        : tr("all %1 edited original file(s)").arg(dirty.size());
    if (QMessageBox::question(this, tr("Save edited spectra"),
            tr("Overwrite %1? This masks edges and ends undo for each saved file.").arg(target),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;

    // A batch can save some epochs before throwing. Publish the verified
    // stored rows before the error dialog starts its nested event loop.
    const auto refreshSavedRows=[&] {
        if (std::none_of(dirty.begin(), dirty.end(), [&](auto i) { return !dataTable->observation(i).dirty(); })) return;
        for (auto i:dirty)
            if (nativeView_.data() && !dataTable->observation(i).dirty())
                nativeView_.rowsChanged(i,15);
        if (renderHost_) renderHost_->collectObsolete();
        emit nativeSpectraChanged();
        updateHeatMap();
    };
    std::string paths;
    const bool saved=runDataAction(this, "Spectrum save error", [&] {
        try {
            for (const auto& path : dataTable->saveModifiedEpochs(onlyEpoch))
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
    emit nativeSpectraChanged();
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

void heat_map_widget::setColorGradient(rt4plot::Palette preset)
{
    colorMapping_.setPalette(preset);
    if(firstPlotDone)requestMapFrame();
}
void heat_map_widget::setLogScale_slot()
{
    colorRangeDirty=true;colorMapping_.setLogarithmic(setLogScale->isChecked());
    requestMapFrame();
}

void heat_map_widget::colorGraphs(QPen dataPen, QPen errorPen, QPen dotPen)
{
    dataPen.setWidthF(scientific_stroke::ordinary);
    errorPen.setWidthF(scientific_stroke::errorBar);
    spectrumPlot->graph(0)->setPen(dataPen);
    spectrumPlot->graph(1)->setPen(dotPen);
    lcsPlot->graph(0)->setPen(dataPen);
    lcsPlot->graph(1)->setPen(dotPen);
    errorBars->setPen(errorPen);
}

void heat_map_widget::colorSpines(rt4plot::Chart *plot, QPen pendulum)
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

void heat_map_widget::colorCanvas(QPen, QPen spines)
{
    // -- tła --
    spectrumPlot->setBackground(spines.color()==Qt::white?QColor("#252525"):QColor("#FBF0F3"));

    lcsPlot->setBackground(spines.color()==Qt::white?QColor("#252525"):QColor("#FBF0F3"));

    heatMapPlot->setBackground(spines.color()==Qt::white?QColor("#252525"):QColor("#FBF0F3"));
    // -- spines --
    colorSpines(spectrumPlot, spines);
    colorSpines(lcsPlot, spines);
    for(auto* plot:{spectrumPlot,lcsPlot})for(auto* axis:{plot->xAxis,plot->yAxis})axis->grid()->setPen(QPen(QColor(200,200,200),0,Qt::DotLine));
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
    for(auto* axis:{heatMapPlot->xAxis,heatMapPlot->yAxis,heatMapPlot->xAxis2,heatMapPlot->yAxis2}){
        axis->setTickPen(spines);axis->setSubTickPen(spines);
    }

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
    const auto max=homogeneous_ ? maxRangeVelIndex : dataTable->observation(xIndex).channels.size()-1;
    const auto min=homogeneous_ ? minRangeVelIndex : 0;
    setMapPressed(xIndex,yIndex<max ? yIndex+1 : min);
}

void heat_map_widget::prevChan()
{
    if(!selectedChannelAvailable_) return;
    const auto max=homogeneous_ ? maxRangeVelIndex : dataTable->observation(xIndex).channels.size()-1;
    const auto min=homogeneous_ ? minRangeVelIndex : 0;
    setMapPressed(xIndex,yIndex>min ? yIndex-1 : max);
}
