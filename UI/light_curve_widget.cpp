#include "decimal_year_axis.h"
#include "export_destination.h"
#include "light_curve_widget.h"
#include "light_curve_plot.h"
#include "custom_ui_elements.h"
#include "action_icon.h"
#include <QTabBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QSignalBlocker>
#include <QMenu>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QDir>
#include <QSet>
#include <algorithm>
#include <cmath>

light_curve_widget::light_curve_widget(spectral_container* dataset)
    : plot(new LightCurvePlot(this)), legend(new QCheckBox(tr("Show legend"), this)),
      connected(new QCheckBox(tr("Connected points"), this)),
      markers(new QCheckBox(tr("Show markers"), this)), dataset(dataset)
{
    setAttribute(Qt::WA_StyledBackground);
    setProperty("appSurface", "view");
    analysisPool_.setMaxThreadCount(1);
    auto* outer=new QVBoxLayout(this);
    outer->setContentsMargins(0,0,0,0);
    tabs=new QTabWidget(this);tabs->setObjectName("lightCurveTabs");tabs->setTabsClosable(true);
    tabs->setElideMode(Qt::ElideRight);tabs->setUsesScrollButtons(true);outer->addWidget(tabs);
    collectionPage_=new QWidget(tabs);
    tabs->addTab(collectionPage_,tr("Collected curves"));
    tabs->tabBar()->setTabButton(0,QTabBar::RightSide,nullptr);
    tabs->tabBar()->setTabButton(0,QTabBar::LeftSide,nullptr);
    connect(tabs,&QTabWidget::tabCloseRequested,this,[this](int index) {
        if(index<=0)return;
        auto* page=tabs->widget(index);tabs->removeTab(index);delete page;
    });
    auto* layout=new QHBoxLayout(collectionPage_);layout->setContentsMargins(4,4,4,4);layout->setSpacing(6);
    auto* panel=new customWidget(collectionPage_);auto* plotLayout=new QVBoxLayout(panel);
    plotLayout->setContentsMargins(6,4,6,4);plotLayout->setSpacing(4);
    auto* toolbar=new QHBoxLayout;toolbar->setSpacing(3);
    auto button=[&](QHBoxLayout* row,const QString& text,const char* icon,auto action,const char* name) {
        auto* b=new QToolButton(collectionPage_);b->setObjectName(name);b->setText(text);b->setToolTip(text);b->setAccessibleName(text);if(*icon){b->setIcon(actionIcon(icon,true));b->setToolButtonStyle(Qt::ToolButtonIconOnly);b->setProperty("curveIcon",QString::fromLatin1(icon));}
        else b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        connect(b,&QToolButton::clicked,this,action);row->addWidget(b);return b;
    };
    auto* exportButton=button(toolbar,tr("Export collected curves"),"save",&light_curve_widget::exportCurves,"exportCollected");
    auto* resetButton=button(toolbar,tr("Reset zoom"),"maximize",&light_curve_widget::resetZoom,"resetCollectedZoom");
    toolbar->addStretch();
    for(auto* check:{legend,connected,markers}){toolbar->addWidget(check);check->setChecked(true);connect(check,&QCheckBox::toggled,this,&light_curve_widget::style);}
    plotLayout->addLayout(toolbar);plotLayout->addWidget(plot,1);layout->addWidget(panel,1);
    auto* controls=new customWidget(collectionPage_);auto* listLayout=new QVBoxLayout(controls);listLayout->setContentsMargins(8,6,8,6);listLayout->setSpacing(6);
    auto* heading=new QLabel(tr("Collected curves"),controls);heading->setProperty("textRole","title");listLayout->addWidget(heading);
    curveList=new QListWidget(controls);curveList->setObjectName("collectedCurveList");curveList->setSelectionMode(QAbstractItemView::SingleSelection);
    curveList->setTextElideMode(Qt::ElideRight);curveList->setWordWrap(true);curveList->setResizeMode(QListView::Adjust);curveList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);curveList->setIconSize(QSize(14,14));curveList->setContextMenuPolicy(Qt::CustomContextMenu);curveViewport_=curveList->viewport();curveViewport_->installEventFilter(this);
    auto* stack=new QStackedWidget(controls);stack->addWidget(curveList);
    auto* empty=new QLabel(tr("No collected curves yet.\n\nAdd a velocity sample or averaged interval from Dynamic Spectrum."),stack);
    empty->setWordWrap(true);empty->setAlignment(Qt::AlignCenter);empty->setProperty("textRole","secondary");stack->addWidget(empty);stack->setCurrentWidget(empty);
    listLayout->addWidget(stack,1);
    auto* actions=new QHBoxLayout;actions->setSpacing(4);
    auto* removeButton=button(actions,tr("Remove"),"",&light_curve_widget::removeSelected,"removeCollected");
    auto* clearButton=button(actions,tr("Clear"),"",&light_curve_widget::clear,"clearCollected");
    actions->addStretch();listLayout->addLayout(actions);
    auto refreshActions=[=]{
        const bool any=curveList->count()>0;
        stack->setCurrentWidget(any?static_cast<QWidget*>(curveList):empty);
        exportButton->setEnabled(any);
        resetButton->setEnabled(any);
        clearButton->setEnabled(any);
        removeButton->setEnabled(curveList->currentRow()>=0);
        heading->setText(tr("Collected curves (%1)").arg(curveList->count()));
    };
    connect(curveList->model(),&QAbstractItemModel::rowsInserted,this,refreshActions);
    connect(curveList->model(),&QAbstractItemModel::rowsRemoved,this,refreshActions);
    connect(curveList->model(),&QAbstractItemModel::modelReset,this,refreshActions);
    connect(curveList,&QListWidget::currentRowChanged,this,refreshActions);
    refreshActions();
    auto* analyze=new QPushButton(tr("Periodogram"),controls);analyze->setObjectName("openPeriodogram");analyze->setProperty("buttonRole","primary");analyze->setProperty("curveIcon","chart-no-axes-combined");listLayout->addWidget(analyze);
    analyze->setEnabled(false);
    connect(analyze,&QPushButton::clicked,this,[this]{openAnalysis();});
    connect(curveList,&QListWidget::currentRowChanged,this,[this,analyze](int row){analyze->setEnabled(row>=0);style();});
    connect(curveList,&QListWidget::itemChanged,this,[this](QListWidgetItem*){style();});
    connect(curveList,&QListWidget::customContextMenuRequested,this,[this](const QPoint& point){showCurveMenu(curveList->viewport()->mapToGlobal(point));});
    controls->setMinimumWidth(238);controls->setMaximumWidth(330);layout->addWidget(controls);
    plot->xAxis->setLabel(tr("MJD"));
    plot->setInteractions(QCP::iRangeZoom | QCP::iRangeDrag);
    plot->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    plot->axisRect()->setRangeZoom(Qt::Horizontal | Qt::Vertical);
    plot->setSelectionRectMode(QCP::srmZoom);
    plot->setCursor(Qt::CrossCursor);
    plot->installEventFilter(this);
    plot->setPlottingHint(QCP::phFastPolylines);
    decimal_year_axis::install(plot);
    darthMode(true);
}

bool light_curve_widget::eventFilter(QObject* watched, QEvent* event)
{
    if(watched==curveViewport_&&event->type()==QEvent::MouseButtonPress) {
        auto* mouse=static_cast<QMouseEvent*>(event);
        if(mouse->button()==Qt::RightButton){showCurveMenu(mouse->globalPosition().toPoint());return true;}
    }
    if(watched==curveViewport_&&event->type()==QEvent::ContextMenu)return true;
    if (watched == plot) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::MiddleButton && plot->axisRect()->rect().contains(mouse->position().toPoint())) {
                panning = true;
                lastPan = mouse->position();
                plot->setCursor(Qt::ClosedHandCursor);
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && panning) {
            const auto pos = static_cast<QMouseEvent*>(event)->position();
            plot->xAxis->moveRange(plot->xAxis->pixelToCoord(lastPan.x())-plot->xAxis->pixelToCoord(pos.x()));
            plot->yAxis->moveRange(plot->yAxis->pixelToCoord(lastPan.y())-plot->yAxis->pixelToCoord(pos.y()));
            lastPan = pos;
            plot->replot(QCustomPlot::rpQueuedReplot);
            return true;
        } else if ((event->type() == QEvent::MouseButtonRelease &&
                    static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton && panning) ||
                   event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse) {
            const bool wasPanning = panning;
            panning = false;
            plot->setCursor(Qt::CrossCursor);
            if (event->type() == QEvent::MouseButtonRelease) return wasPanning;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void light_curve_widget::addCurve(spectral_container::VelocityAverage result, Polarization polarization, bool aov,
                                  std::optional<double> nativeVelocity)
{
    if (result.epochs.empty())
        return;
    // Determine whether the newly added curve will be the first usable
    // visible series. Existing manually zoomed ranges are not a fit request.
    light_curve_plot::Bounds previous;
    for (const auto& curve : curves) previous.add(curve.graph, curve.errors);
    QVector<double> x, y, rms;
    x.reserve(result.epochs.size()); y.reserve(result.epochs.size()); rms.reserve(result.epochs.size());
    // Preserve duplicate observations at their exact physical times.
    plot->xAxis->setLabel(tr("MJD"));
    struct Point { double key, value, error; };
    std::vector<Point> points;
    points.reserve(result.epochs.size());
    const auto missing = std::numeric_limits<double>::quiet_NaN();
    for (std::size_t i = 0; i < result.epochs.size(); ++i) {
        const auto& epoch = result.epochs[i];
        const double key = epoch.mjd;
        if (!std::isfinite(key)) continue;
        const double value = epoch.flux[polarization];
        const double error = epoch.rms[polarization];
        points.push_back({key, std::isfinite(value) ? value : missing,
            std::isfinite(value) && std::isfinite(error) && error >= 0 ? error : missing});
    }
    const auto byKey = [](const Point& a, const Point& b) { return a.key < b.key; };
    if (!std::is_sorted(points.begin(), points.end(), byKey))
        std::stable_sort(points.begin(), points.end(), byKey);
    for (const auto& point : points) {
        x.push_back(point.key);
        y.push_back(point.value);
        rms.push_back(point.error);
    }
    plot->xAxis->setTicker(QSharedPointer<QCPAxisTicker>::create());
    plot->xAxis->setNumberFormat("f");
    const double span = x.isEmpty() ? 0 : x.back() - x.front();
    const int precision = span > 0 && std::isfinite(span)
        ? std::clamp(static_cast<int>(std::ceil(-std::log10(span))) + 2, 1, 9) : 4;
    plot->xAxis->setNumberPrecision(precision);
    auto* graph = plot->addGraph();
    graph->setData(x, y, true);
    static constexpr const char* names[] = {"I", "V", "LHC", "RHC"};
    graph->setName(aov ? tr("AOV · %1–%2 km/s · %3")
        .arg(result.lowerVelocity, 0, 'f', 6)
        .arg(result.upperVelocity, 0, 'f', 6).arg(names[polarization]) :
        tr("Velocity %1 km/s · %2").arg(nativeVelocity.value_or(result.centralVelocity), 0, 'f', 6).arg(names[polarization]));
    auto* errors = new QCPErrorBars(plot->xAxis, plot->yAxis);
    errors->setDataPlottable(graph);
    errors->setData(rms);
    errors->removeFromLegend();
    errors->setWhiskerWidth(3);
    auto snapshot=std::make_shared<const spectral_container::VelocityAverage>(std::move(result));
    const auto id=nextCurve_++;
    curves.push_back({snapshot,polarization,id,graph,errors});
    auto* item=new QListWidgetItem(QString("[%1] ").arg(id)+graph->name()+QString("\n%1").arg(QString::fromStdString(snapshot->polarizationUnit(polarization))),curveList);
    item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(Qt::Checked);item->setToolTip(item->text());
    curveList->setCurrentRow(curveList->count()-1);
    style();
    light_curve_plot::Bounds added;
    added.add(graph, errors);
    const bool expand = !previous.x.empty();
    light_curve_plot::apply(plot->xAxis, added.x, expand, light_curve_plot::Domain::Unbounded, 0.5);
    light_curve_plot::apply(plot->yAxis, added.y, expand);
    plot->replot(QCustomPlot::rpQueuedReplot);
}

light_curve_widget::~light_curve_widget()
{
    // The collection model may emit removal/current-row notifications while
    // its sibling controls are being destroyed. Disconnect while all exist.
    disconnect(curveList->model(),nullptr,this,nullptr);
    disconnect(curveList,nullptr,this,nullptr);
    plot->removeEventFilter(this);
    curveViewport_->removeEventFilter(this);
    closeAnalyses();
}

void light_curve_widget::showCurveMenu(const QPoint& global)
{
    if(curveList->currentRow()<0)return;
    QMenu menu(this);
    auto* periodogram=menu.addAction(tr("Periodogram"));
    auto* remove=menu.addAction(tr("Remove selected curve"));
    auto* action=menu.exec(global);
    if(action==periodogram)openAnalysis();
    else if(action==remove)removeSelected();
}

TimeSeriesWidget* light_curve_widget::openAnalysis()
{
    const int row=curveList->currentRow();
    if(row<0||row>=int(curves.size()))return nullptr;
    if(tabs->count()>=13){QMessageBox::warning(this,tr("Analysis tabs"),tr("Close an analysis tab before opening another (12 tab limit)."));return nullptr;}
    const auto& curve=curves[row];
    const auto label=tr("Curve %1 · %2").arg(curve.id).arg(curve.graph->name());
    auto* analysis=new TimeSeriesWidget(curve.result,curve.polarization,label,dataset,&analysisPool_,nextAnalysis_,tabs);
    const auto tabLabel=tr("Periodogram %1 — %2").arg(nextAnalysis_++).arg(label);
    const auto index=tabs->addTab(analysis,tabLabel);tabs->setTabToolTip(index,tabLabel);analysis->darthMode(dark);
    tabs->setCurrentIndex(index);
    return analysis;
}
void light_curve_widget::cancelAnalyses()
{
    for(int i=1;i<tabs->count();++i)if(auto* analysis=qobject_cast<TimeSeriesWidget*>(tabs->widget(i)))analysis->cancelWork();
    analysisPool_.waitForDone();
}
void light_curve_widget::closeAnalyses()
{
    cancelAnalyses();
    while(tabs->count()>1){auto* page=tabs->widget(1);tabs->removeTab(1);delete page;}
    tabs->setCurrentIndex(0);
}
void light_curve_widget::removeCurve(int index)
{
    if(index<0||index>=int(curves.size()))return;
    QSignalBlocker block(curveList);
    plot->removePlottable(curves[index].errors);plot->removeGraph(curves[index].graph);
    curves.erase(curves.begin()+index);
    delete curveList->takeItem(index);
    curveList->setCurrentRow(curves.empty()?-1:std::min(index,int(curves.size())-1));
    block.unblock();emit curveList->currentRowChanged(curveList->currentRow());style();
}
void light_curve_widget::removeSelected(){removeCurve(curveList->currentRow());}
void light_curve_widget::removeLast(){if(!curves.empty())removeCurve(int(curves.size())-1);}
void light_curve_widget::clear()
{
    QSignalBlocker block(curveList);
    for(auto& curve:curves){plot->removePlottable(curve.errors);plot->removeGraph(curve.graph);}
    curves.clear();curveList->clear();
    block.unblock();emit curveList->currentRowChanged(-1);style();
}

void light_curve_widget::reset()
{
    closeAnalyses();
    clear();
    const auto unit = QString::fromStdString(dataset->intensityUnit());
    plot->yAxis->setLabel(unit.isEmpty() ? tr("Amplitude (undeclared)") : tr("Amplitude (%1)").arg(unit));
    plot->xAxis->setLabel(tr("MJD"));
    plot->xAxis->setRange(0, 1);
    plot->yAxis->setRange(0, 1);
}

void light_curve_widget::resetZoom()
{
    light_curve_plot::Bounds bounds;
    for (const auto& curve : curves) bounds.add(curve.graph, curve.errors);
    light_curve_plot::apply(plot->xAxis, bounds.x, false, light_curve_plot::Domain::Unbounded, 0.5);
    light_curve_plot::apply(plot->yAxis, bounds.y);
    plot->replot(QCustomPlot::rpQueuedReplot);
}

void light_curve_widget::style()
{
    auto diagnostic = curves.empty() ? dataset->unitDiagnostic() : AmplitudeUnitSummary{};
    for (const auto& curve : curves) diagnostic.merge(curve.result->unitDiagnostic(curve.polarization));
    plot->yAxis->setLabel(tr("Amplitude (%1)").arg(QString::fromStdString(diagnostic.display())));
    plot->setToolTip(QString::fromStdString(diagnostic.warning()));
    static constexpr QRgb light[] = {0xFF1764B7,0xFFBC4B00,0xFF137B65,0xFF9B378B,0xFF967000,0xFF306D86,0xFFB23548,0xFF5849AC};
    static constexpr QRgb night[] = {0xFF68AFFF,0xFFFFAD65,0xFF55D4AE,0xFFE292CF,0xFFE4C453,0xFF72C7E6,0xFFFF8294,0xFFAA9AF8};
    for (std::size_t i = 0; i < curves.size(); ++i) {
        auto& curve = curves[i];
        QColor color = QColor::fromRgb((dark ? night : light)[i % 8]);
        curve.graph->setPen(QPen(color, curveList->currentRow()==int(i)?2:1));
        const bool visible=curveList->item(int(i))&&curveList->item(int(i))->checkState()==Qt::Checked;
        curve.graph->setVisible(visible);curve.errors->setVisible(visible);
        QPixmap swatch(28,28);swatch.setDevicePixelRatio(2);swatch.fill(Qt::transparent);
        QPainter painter(&swatch);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);painter.setBrush(color);painter.drawRoundedRect(QRectF(1,3,12,8),2,2);painter.end();
        if(auto* item=curveList->item(int(i))){QSignalBlocker block(curveList);item->setIcon(QIcon(swatch));}
        curve.graph->setLineStyle(connected->isChecked() ? QCPGraph::lsLine : QCPGraph::lsNone);
        curve.graph->setScatterStyle(markers->isChecked() ? QCPScatterStyle(QCPScatterStyle::ssDisc, color, 5) : QCPScatterStyle());
        color.setAlpha(90);
        curve.errors->setPen(QPen(color));
    }
    plot->legend->setVisible(legend->isChecked() && !curves.empty());
    plot->replot(QCustomPlot::rpQueuedReplot);
}

void light_curve_widget::darthMode(bool enabled)
{
    dark = enabled;
    for(auto* button:collectionPage_->findChildren<QAbstractButton*>())if(button->property("curveIcon").isValid())button->setIcon(actionIcon(button->property("curveIcon").toString().toLatin1().constData(),dark || button->property("buttonRole")=="primary"));
    for(int i=1;i<tabs->count();++i)if(auto* a=qobject_cast<TimeSeriesWidget*>(tabs->widget(i)))a->darthMode(dark);
    const QColor foreground = dark ? Qt::white : QColor("#514349");
    plot->setBackground(Qt::transparent);
    plot->axisRect()->setBackground(Qt::transparent);
    for (auto* axis : {plot->xAxis, plot->xAxis2, plot->yAxis}) {
        axis->setBasePen(QPen(foreground));
        axis->setTickPen(QPen(foreground));
        axis->setSubTickPen(QPen(foreground));
        axis->setLabelColor(foreground);
        axis->setTickLabelColor(foreground);
        axis->grid()->setPen(QPen(dark ? QColor("#454545") : QColor("#DDDDDD")));
    }
    plot->legend->setTextColor(foreground);
    plot->legend->setBorderPen(QPen(dark ? QColor("#505050") : QColor("#D6C4CC")));
    plot->legend->setBrush(dark ? QColor("#E6222222") : QColor("#FBF0F3"));
    style();
}

void light_curve_widget::exportCurves()
{
    if (curves.empty()) return;
    const auto initial = QString::fromStdString(dataset->getVelocityAverageFileName(*curves.front().result));
    if (curves.size() == 1) {
        const auto path = chooseExportPath(this, initial.toStdString());
        if (path) runDataAction(this, tr("Light curve export error"), [&] {
            dataset->exportVelocityAverage(*curves.front().result, dataset->includesIsoTime(), *path);
        });
        return;
    }
    const auto directory = automaticExportDestination() ? QFileInfo(initial).absolutePath() :
        QFileDialog::getExistingDirectory(this, tr("Export collected light curves"), QFileInfo(initial).absolutePath());
    if (directory.isEmpty()) return;
    QSet<QString> used;
    std::vector<std::string> paths;
    for (const auto& curve : curves) {
        const QFileInfo base(QString::fromStdString(dataset->getVelocityAverageFileName(*curve.result)));
        auto path = QDir(directory).filePath(base.fileName());
        int number = 2;
        while (used.contains(path))
            path = QDir(directory).filePath(base.completeBaseName() + "_" + QString::number(number++) + "." + base.suffix());
        used.insert(path);
        paths.push_back(path.toStdString());
    }
    if (std::any_of(paths.begin(), paths.end(), [](const auto& path) { return QFileInfo::exists(QString::fromStdString(path)); }) &&
        QMessageBox::question(this, tr("Overwrite exports?"), tr("Replace existing files with the collected results?")) != QMessageBox::Yes)
        return;
    runDataAction(this, tr("Light curve export error"), [&] {
        for (std::size_t i = 0; i < curves.size(); ++i)
            dataset->exportVelocityAverage(*curves[i].result, dataset->includesIsoTime(), paths[i]);
    });
}
