#include "scientific_stroke.h"
#include "UI/plot_backend_choice.h"
#include "decimal_year_axis.h"
#include "export_destination.h"
#include "light_curve_widget.h"
#include "heat_map_widget.h"
#include "light_curve_plot.h"
#include "custom_ui_elements.h"
#include "action_icon.h"
#include <QTabBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QSignalBlocker>
#include <QMenu>
#include <QHelpEvent>
#include <QToolTip>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QDir>
#include <QSet>
#include <algorithm>
#include <cmath>

light_curve_widget::light_curve_widget(spectral_container* dataset,rt4plot::ResourceManager* resources)
    : plot(new LightCurvePlot(this,resources,nullptr,applicationPlotBackend())), legend(new QCheckBox(tr("Show legend"), this)),
      connected(new QCheckBox(tr("Connected points"), this)),
      markers(new QCheckBox(tr("Show markers"), this)), dataset(dataset)
{
    plot->setRetainHiddenSurface(true);
    plot->host()->setDiagnosticName(tr("Collected light curves"));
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
    plotLayout->setContentsMargins(3,2,3,2);plotLayout->setSpacing(2);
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
    groups_=new QComboBox(controls);
    groups_->setObjectName("observableGroup");
    groups_->setAccessibleName(tr("Plot group"));
    groups_->setToolTip(tr("Choose which curves to plot. The selected list row remains the periodogram source."));
    groups_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    groups_->hide();
    listLayout->addWidget(groups_);
    connect(groups_,&QComboBox::currentTextChanged,this,&light_curve_widget::displayGroup);
    curveList=new QListWidget(controls);curveList->setObjectName("collectedCurveList");curveList->setSelectionMode(QAbstractItemView::SingleSelection);
    curveList->setTextElideMode(Qt::ElideRight);curveList->setWordWrap(true);curveList->setResizeMode(QListView::Adjust);curveList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);curveList->setIconSize(QSize(14,14));curveList->setContextMenuPolicy(Qt::CustomContextMenu);curveViewport_=curveList->viewport();curveViewport_->installEventFilter(this);
    auto* stack=new QStackedWidget(controls);stack->addWidget(curveList);
    auto* empty=new QLabel(tr("No collected curves yet.\n\nAdd a velocity sample, average or measurement from Integrate."),stack);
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
    connect(curveList,&QListWidget::currentRowChanged,this,[this,analyze](int row){
        const bool valid=row>=0 && row<int(curves.size());
        analyze->setEnabled(valid);
        analyze->setText(valid ? tr("Periodogram · [%1]").arg(curves[row].result->id) : tr("Periodogram"));
        analyze->setToolTip(valid ? curveList->item(row)->text() : QString());
        style();
    });
    connect(curveList,&QListWidget::itemClicked,this,[this](QListWidgetItem* item){
        groups_->setCurrentText(curves.at(curveList->row(item)).group);
    });
    connect(curveList,&QListWidget::itemChanged,this,[this](QListWidgetItem*){style();});
    connect(curveList,&QListWidget::customContextMenuRequested,this,[this](const QPoint& point){showCurveMenu(curveList->viewport()->mapToGlobal(point));});
    controls->setMinimumWidth(238);controls->setMaximumWidth(330);layout->addWidget(controls);
    plot->xAxis->setLabel(tr("MJD"));
    plot->setInteractions(rt4plot::Chart::Zoom | rt4plot::Chart::Drag);
    plot->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    plot->axisRect()->setRangeZoom(Qt::Horizontal | Qt::Vertical);
    plot->setSelectionRectMode(rt4plot::Chart::BoxZoom);
    plot->setCursor(Qt::CrossCursor);
    plot->installEventFilter(this);

    panels=new LightCurvePanels(plot,plotLayout,groups_);
    decimal_year_axis::install(plot);
    darthMode(true);
}

void light_curve_widget::bindSelection(heat_map_widget* map)
{
    map_ = map;
    connect(map, &heat_map_widget::observationSelectionChanged, this, &light_curve_widget::updateSelection);
    panels->pickPoint = [map](rt4plot::Chart* chart, QPointF pixel) {
        if (auto id = light_curve_plot::pick(*chart, pixel))
            map->selectObservation(*id);
    };
    plot->setInteractions(plot->interactions() | rt4plot::Chart::Select);
    plot->setPointSelectionHandler([this](QPointF pixel){ panels->pickPoint(plot, pixel); });
}

void light_curve_widget::updateSelection()
{
    if (!map_) return;
    const auto selected = map_->selectedObservation();
    bool changed = false;
    for (const auto& curve : curves) {
        auto* graph = curve.graph;
        int index = -1;
        if (selected && graph->observationAt) {
            // MJD bounds the search only. Duplicate epochs retain distinct identities.
            const auto mjd = dataset->observation(selected->epoch).mjd;
            const auto* data = graph->data();
            const auto end = data->findEnd(mjd);
            for (auto it = data->findBegin(mjd); it != end; ++it) {
                const int i = int(it - data->begin());
                if (graph->observationAt(i) == selected && std::isfinite(it->value)) {
                    index = i;
                    break;
                }
            }
        }
        if (graph->selection().index != index) {
            graph->setSelection({index});
            changed = true;
        }
    }
    if (changed) {
        plot->replot();
        panels->updateSelection();
    }
}

QString light_curve_widget::measurementTip(const QPoint& position) const
{
    const auto left=plot->xAxis->pixelToCoord(position.x()-8);
    const auto right=plot->xAxis->pixelToCoord(position.x()+8);
    double best=64;
    const Curve* closest=nullptr;
    std::size_t index=0;
    for (const auto& curve : curves) {
        if (!curve.graph->visible()) continue;
        const auto* points=curve.graph->data();
        const auto end=points->findEnd(std::max(left,right));
        for (auto it=points->findBegin(std::min(left,right)); it!=end; ++it) {
            const double dx=plot->xAxis->coordToPixel(it->key)-position.x();
            const double dy=plot->yAxis->coordToPixel(it->value)-position.y();
            if (dx*dx+dy*dy<best) {
                best=dx*dx+dy*dy;
                closest=&curve;
                index=std::size_t(it-points->begin());
            }
        }
    }
    if (!closest) return {};
    if (closest->order) index=closest->order->at(index);
    const auto& source=*closest->result;
    const auto m=source.sample(index);
    const auto error=std::isfinite(m.uncertainty) ? tr(" ± %1").arg(m.uncertainty,0,'g',8) : QString();
    QString tip=tr("[%1] %2\nObservation %3 · MJD %4\n%5%6 %7\n%8 channels · %9 to %10 km/s")
        .arg(source.id).arg(closest->graph->name()).arg(m.observationNumber).arg(m.mjd,0,'g',17)
        .arg(m.value,0,'g',12).arg(error,QString::fromStdString(source.unit(source.amplitudeUnits(index))))
        .arg(m.native.count).arg(m.native.minimum,0,'g',12).arg(m.native.maximum,0,'g',12);
    if (!std::isfinite(m.uncertainty)) tip+=tr("\nMeasurement uncertainty unavailable");
    return tip;
}

bool light_curve_widget::eventFilter(QObject* watched, QEvent* event)
{
    if(watched==curveViewport_&&event->type()==QEvent::MouseButtonPress) {
        auto* mouse=static_cast<QMouseEvent*>(event);
        if(mouse->button()==Qt::RightButton){showCurveMenu(mouse->globalPosition().toPoint());return true;}
    }
    if(watched==curveViewport_&&event->type()==QEvent::ContextMenu)return true;
    if (watched == plot) {
        if (event->type()==QEvent::ToolTip) {
            auto* help=static_cast<QHelpEvent*>(event);
            const auto tip=measurementTip(help->pos());
            if (!tip.isEmpty()) {
                QToolTip::showText(help->globalPos(),tip,plot);
                return true;
            }
        }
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
            plot->replot(rt4plot::Chart::Queued);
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

void light_curve_widget::addCurve(spectral_container::VelocityAverage result, Polarization polarization)
{
    addSnapshot(light_curve::Snapshot::fromAmplitude(
        std::make_shared<const spectral_container::VelocityAverage>(std::move(result)),
        polarization,dataset->dataRevision()));
}

void light_curve_widget::displayGroup(const QString& name)
{
    if (name==group_) return;
    if (!group_.isEmpty() && groups_->findText(group_)>=0)
        cameras_.insert(group_,{plot->xAxis->range(),plot->yAxis->range(),plot->xAxis->numberPrecision()});
    group_=name;
    if (cameras_.contains(name)) {
        const auto camera=cameras_.value(name);
        plot->xAxis->setRange(camera.x);
        plot->yAxis->setRange(camera.y);
        plot->xAxis->setNumberPrecision(camera.precision);
    } else {
        plot->xAxis->setRange(0,1);
        plot->yAxis->setRange(0,1);
    }
    style();
}

static QString integralDescription(const light_curve::Profile& profile)
{
    QMap<QString,int> reasons;
    for (const auto& e : profile.epochs)
        ++reasons[QString::fromLatin1(chooseIntegral(profile.model,e.smoothing).reason)];
    QString text = QString::fromLatin1(integralId(profile.model));
    for (auto it=reasons.cbegin(); it!=reasons.cend(); ++it)
        text += QString(" · %1 %2").arg(it.key()).arg(it.value());
    return text;
}

void light_curve_widget::changeIntegralModel(IntegralModel model)
{
    using namespace light_curve;
    // Invalidate only analyses of integral traces. Existing snapshots are immutable.
    for (int i=tabs->count()-1; i>0; --i) {
        auto* analysis = qobject_cast<TimeSeriesWidget*>(tabs->widget(i));
        if (analysis && analysis->source()->kind == Kind::VelocityIntegral) {
            analysis->cancelWork();
            tabs->removeTab(i);
            delete analysis;
        }
    }
    for (std::size_t i=0; i<curves.size(); ++i) {
        auto& curve = curves[i];
        if (curve.result->kind != Kind::VelocityIntegral) continue;
        auto updated = std::make_shared<Snapshot>(*curve.result);
        auto profile = std::make_shared<Profile>(*updated->profile);
        profile->model = model;
        for (auto& e : profile->epochs)
            e.uncertainty = chooseIntegral(model,e.smoothing).effective == IntegralModel::Hanning ?
                e.hanning : e.independent;
        updated->profile = profile;
        updated->revision.model = dataset->dataRevision().model;
        curve.result = updated;
        auto order = curve.order;
        curve.errors->setStableSource(order ? order->size() : updated->size(),[updated,order](std::size_t j){
            const auto sample = updated->sample(order ? (*order)[j] : j);
            const auto e = std::isfinite(sample.value) ? sample.uncertainty : NAN;
            return rt4plot::ErrorPoint{e,e};
        });
        curve.bounds = {};
        curve.bounds.add(curve.graph,curve.errors);
        curveList->item(int(i))->setToolTip(integralDescription(*profile));
    }
    style();
}

void light_curve_widget::addSnapshot(light_curve::Snapshot result)
{
    using namespace light_curve;
    if (!result.size() || result.revision!=dataset->dataRevision()) return;
    result.id=nextCurve_++;
    const auto snapshot=std::make_shared<const Snapshot>(std::move(result));
    const auto units=snapshot->amplitudeUnits();
    const auto unit=QString::fromStdString(snapshot->unit(units));
    QString group;
    switch (snapshot->observable().group) {
    case Group::Amplitude: group=tr("Amplitude (%1)").arg(unit); break;
    case Group::Integral: group=tr("Integrated flux density (%1)").arg(unit); break;
    case Group::Position: group=tr("Line velocity (km/s)"); break;
    case Group::Width: group=tr("FWHM (km/s)"); break;
    }
    if (groups_->findText(group)<0) groups_->addItem(group);
    groups_->setVisible(!panels->multi() && groups_->count()>1);
    groups_->setCurrentText(group);
    const bool expand=std::any_of(curves.begin(),curves.end(),[](const auto& curve) {
        return curve.graph->visible() && !curve.bounds.x.empty();
    });
    auto order=std::make_shared<std::vector<std::size_t>>();
    bool direct=true;
    double previousKey=-INFINITY;
    std::size_t available=0;
    for(std::size_t i=0;i<snapshot->size();++i) {
        const auto e=snapshot->sample(i);
        if(!std::isfinite(e.mjd)||e.mjd<previousKey)direct=false;
        previousKey=e.mjd;
        if(std::isfinite(e.value))++available;
    }
    if(!direct){
        for(std::size_t i=0;i<snapshot->size();++i)
            if(std::isfinite(snapshot->sample(i).mjd))order->push_back(i);
        std::stable_sort(order->begin(),order->end(),[snapshot](auto a,auto b){return snapshot->sample(a).mjd<snapshot->sample(b).mjd;});
    }
    const auto count=direct?snapshot->size():order->size();
    auto epoch=[snapshot,order,direct](std::size_t i){return snapshot->sample(direct?i:(*order)[i]);};
    plot->xAxis->setLabel(tr("MJD"));
    plot->xAxis->setTicker(QSharedPointer<rt4plot::TickPolicy>::create());
    plot->xAxis->setNumberFormat("f");
    const double span=count?epoch(count-1).mjd-epoch(0).mjd:0;
    const int precision=span>0&&std::isfinite(span)?std::clamp(static_cast<int>(std::ceil(-std::log10(span)))+2,1,9):4;
    plot->xAxis->setNumberPrecision(precision);
    auto* graph=plot->addGraph();
    if (map_) {
        const auto& native = map_->nativeView();
        graph->observationAt = [epoch,&native,generation=native.generation()](std::size_t i) {
            return light_curve_plot::identity(native, generation, epoch(i));
        };
    }
    graph->setStableSource(count,[epoch](std::size_t i){
        const auto e=epoch(i);return rt4plot::Point{e.mjd,std::isfinite(e.value)?e.value:NAN};});
    const auto pol=QString::fromLatin1(polarizationName(snapshot->polarization));
    QString name;
    if (snapshot->profile) {
        const auto sel=snapshot->profile->selection;
        const auto range=sel.mode==Selection::Mode::FullNative ? tr("full native") :
            tr("%1 to %2 km/s").arg(sel.lower,0,'g',10).arg(sel.upper,0,'g',10);
        const auto title=snapshot->kind==Kind::VelocityIntegral ? tr("Integral") :
            QString::fromUtf8(snapshot->observable().title);
        name=tr("%1 %2 · %3").arg(title,range,pol);
    } else {
        const auto& a=*snapshot->amplitude;
        name=snapshot->kind==Kind::VelocityAverage ? tr("AOV · %1–%2 km/s · %3")
            .arg(a.lowerVelocity,0,'f',6).arg(a.upperVelocity,0,'f',6).arg(pol) :
            tr("Velocity %1 km/s · %2").arg(a.centralVelocity,0,'f',6).arg(pol);
    }
    graph->setName(name);
    auto* errors = new rt4plot::ErrorSeries(plot);
    errors->setDataPlottable(graph);
    if (snapshot->hasUncertainty()) {
        errors->setStableSource(count,[epoch](std::size_t i){
            const auto e=epoch(i);
            const double error=std::isfinite(e.value)&&std::isfinite(e.uncertainty)&&e.uncertainty>=0?e.uncertainty:NAN;
            return rt4plot::ErrorPoint{error,error};});
    }
    errors->setWhiskerWidth(3);
    light_curve_plot::Bounds added;
    added.add(graph, errors);
    curves.push_back({snapshot,group,graph,errors,units,added,direct ? nullptr : order});
    QString description=tr("[%1] %2\n%3 · %4 available, %5 unavailable")
        .arg(snapshot->id).arg(name,unit).arg(available).arg(snapshot->size()-available);
    if (snapshot->profile) description+=tr("\nObservations %1–%2")
        .arg(snapshot->profile->epochs.front().observationNumber).arg(snapshot->profile->epochs.back().observationNumber);
    auto* item=new QListWidgetItem(description,curveList);
    item->setFlags(item->flags()|Qt::ItemIsUserCheckable);
    item->setCheckState(Qt::Checked);
    auto tooltip=description+"\n"+QString::fromUtf8(snapshot->observable().method);
    if (!snapshot->hasUncertainty()) tooltip+=tr("\nUncertainty unavailable · unweighted analysis");
    if (units.mixed()) tooltip+="\n"+QString::fromStdString(units.warning());
    if (snapshot->kind == Kind::VelocityIntegral) tooltip+="\n"+integralDescription(*snapshot->profile);
    item->setToolTip(tooltip);
    curveList->setCurrentRow(curveList->count()-1);
    style();
    updateSelection();

    light_curve_plot::apply(plot->xAxis, added.x, expand, light_curve_plot::Domain::Unbounded, 0.5);
    light_curve_plot::apply(plot->yAxis, added.y, expand);
    plot->replot(rt4plot::Chart::Queued);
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
    auto* save=menu.addAction(tr("Export selected curve…"));
    auto* remove=menu.addAction(tr("Remove selected curve"));
    auto* action=menu.exec(global);
    if(action==periodogram)openAnalysis();
    else if(action==save && curveList->currentRow()>=0)exportOne(curves.at(curveList->currentRow()).result);
    else if(action==remove)removeSelected();
}

TimeSeriesWidget* light_curve_widget::openAnalysis()
{
    const int row=curveList->currentRow();
    if(row<0||row>=int(curves.size()))return nullptr;
    if(tabs->count()>=13){QMessageBox::warning(this,tr("Analysis tabs"),tr("Close an analysis tab before opening another (12 tab limit)."));return nullptr;}
    const auto& curve=curves[row];
    const auto label=tr("Curve %1 · %2").arg(curve.result->id).arg(curve.graph->name());
    auto* analysis=new TimeSeriesWidget(curve.result,label,dataset,&analysisPool_,nextAnalysis_,tabs,&plot->resources());
    if (map_) analysis->bindSelection(map_);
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
    const auto group=curves[index].group;
    curves.erase(curves.begin()+index);
    delete curveList->takeItem(index);
    if (std::none_of(curves.begin(),curves.end(),[&](const Curve& c){return c.group==group;})) {
        groups_->removeItem(groups_->findText(group));
        cameras_.remove(group);
        groups_->setVisible(!panels->multi() && groups_->count()>1);
    }
    curveList->setCurrentRow(curves.empty()?-1:std::min(index,int(curves.size())-1));
    block.unblock();emit curveList->currentRowChanged(curveList->currentRow());style();
}
void light_curve_widget::removeSelected(){removeCurve(curveList->currentRow());}
void light_curve_widget::removeLast(){if(!curves.empty())removeCurve(int(curves.size())-1);}
void light_curve_widget::clear()
{
    QSignalBlocker block(curveList);
    for(auto& curve:curves){plot->removePlottable(curve.errors);plot->removeGraph(curve.graph);}
    curves.clear();curveList->clear();plot->collectObsolete();
    groups_->clear();groups_->hide();cameras_.clear();
    block.unblock();emit curveList->currentRowChanged(-1);style();
}

void light_curve_widget::reset()
{
    closeAnalyses();
    clear();
    panels->resetCollection();
    const auto unit = QString::fromStdString(dataset->intensityUnit());
    plot->yAxis->setLabel(unit.isEmpty() ? tr("Amplitude (undeclared)") : tr("Amplitude (%1)").arg(unit));
    plot->xAxis->setLabel(tr("MJD"));
    plot->xAxis->setRange(0, 1);
    plot->yAxis->setRange(0, 1);
}

void light_curve_widget::resetZoom()
{
    if(panels->multi()) return panels->resetFigure();
    light_curve_plot::Bounds bounds;
    for (const auto& curve : curves) bounds.add(curve.graph, curve.errors);
    light_curve_plot::apply(plot->xAxis, bounds.x, false, light_curve_plot::Domain::Unbounded, 0.5);
    light_curve_plot::apply(plot->yAxis, bounds.y);
    plot->replot(rt4plot::Chart::Queued);
}

void light_curve_widget::style()
{
    auto diagnostic = curves.empty() ? dataset->unitDiagnostic() : AmplitudeUnitSummary{};
    for (const auto& curve : curves)
        if (curve.group==group_) diagnostic.merge(curve.units);
    plot->yAxis->setLabel(group_.isEmpty() ? tr("Amplitude (%1)").arg(QString::fromStdString(diagnostic.display())) : group_);
    plot->setToolTip(QString::fromStdString(diagnostic.warning()));
    QList<LightCurvePanels::Trace> traces;
    static constexpr QRgb light[] = {0xFF1764B7,0xFFBC4B00,0xFF137B65,0xFF9B378B,0xFF967000,0xFF306D86,0xFFB23548,0xFF5849AC};
    static constexpr QRgb night[] = {0xFF68AFFF,0xFFFFAD65,0xFF55D4AE,0xFFE292CF,0xFFE4C453,0xFF72C7E6,0xFFFF8294,0xFFAA9AF8};
    for (std::size_t i = 0; i < curves.size(); ++i) {
        auto& curve = curves[i];
        QColor color = QColor::fromRgb((dark ? night : light)[(curve.result->id-1) % 8]);
        curve.graph->setPen(scientific_stroke::trace(color, curveList->currentRow()==int(i)?scientific_stroke::emphasized:scientific_stroke::ordinary));
        const bool checked=curveList->item(int(i)) && curveList->item(int(i))->checkState()==Qt::Checked;
        const bool visible=curve.group==group_ && checked;
        using Group=light_curve::Group;
        const auto group=curve.result->observable().group;
        const auto title=group==Group::Amplitude ? tr("Flux density") : group==Group::Integral ?
            tr("Integrated flux") : group==Group::Position ? tr("Line position") : tr("Line width");
        const auto unit=QString::fromStdString(curve.result->unit(curve.units));
        QString key=QString::number(int(group))+"|"+unit;
        if(group==Group::Amplitude || group==Group::Integral) {
            if(curve.units.mixed()) key+="|"+QString::number(curve.result->id);
            else if(curve.units.declared.empty()) key+="|unknown";
        }
        traces.append({curve.result->id,key,title,curve.group,unit,int(group),curve.graph,curve.errors,curve.bounds,checked});
        curve.graph->setVisible(visible);curve.errors->setVisible(visible && curve.result->hasUncertainty());
        QPixmap swatch(28,28);swatch.setDevicePixelRatio(2);swatch.fill(Qt::transparent);
        QPainter painter(&swatch);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);painter.setBrush(color);painter.drawRoundedRect(QRectF(1,3,12,8),2,2);painter.end();
        if(auto* item=curveList->item(int(i))){QSignalBlocker block(curveList);item->setIcon(QIcon(swatch));}
        curve.graph->setLineStyle(connected->isChecked() ? rt4plot::Series::Connected : rt4plot::Series::Disconnected);
        curve.graph->setScatterStyle(markers->isChecked() ? rt4plot::MarkerStyle(rt4plot::MarkerStyle::Disc, color, 5) : rt4plot::MarkerStyle());
        color.setAlpha(90);
        curve.errors->setPen(QPen(color, scientific_stroke::errorBar));
    }
    plot->legend->setVisible(false);
    panels->sync(std::move(traces),dark,legend->isChecked());
    plot->replot(rt4plot::Chart::Queued);
}

void light_curve_widget::darthMode(bool enabled)
{
    dark = enabled;
    for(auto* button:collectionPage_->findChildren<QAbstractButton*>())if(button->property("curveIcon").isValid())button->setIcon(actionIcon(button->property("curveIcon").toString().toLatin1().constData(),dark || button->property("buttonRole")=="primary"));
    for(int i=1;i<tabs->count();++i)if(auto* a=qobject_cast<TimeSeriesWidget*>(tabs->widget(i)))a->darthMode(dark);
    LightCurvePanels::theme(plot,dark);
    style();
}

void light_curve_widget::exportOne(std::shared_ptr<const light_curve::Snapshot> source)
{
    const auto path=chooseExportPath(this,source->fileName(*dataset));
    if (path && runDataAction(this,tr("Light curve export error"),[&] {
            source->write(*dataset,*path);
        }) && automaticExportDestination()) showExportComplete(this,{*path});
}

void light_curve_widget::exportCurves()
{
    if (curves.empty()) return;
    if (curves.size()==1) return exportOne(curves.front().result);
    const auto initial = QString::fromStdString(curves.front().result->fileName(*dataset));
    const auto directory = automaticExportDestination() ? QFileInfo(initial).absolutePath() :
        QFileDialog::getExistingDirectory(this, tr("Export collected light curves"), QFileInfo(initial).absolutePath());
    if (directory.isEmpty()) return;
    QSet<QString> used;
    std::vector<std::string> paths;
    for (const auto& curve : curves) {
        const QFileInfo base(QString::fromStdString(curve.result->fileName(*dataset)));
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
    if (runDataAction(this, tr("Light curve export error"), [&] {
        for (std::size_t i = 0; i < curves.size(); ++i)
            curves[i].result->write(*dataset,paths[i]);
    }) && automaticExportDestination()) showExportComplete(this, paths);
}
