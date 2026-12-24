#include "light_curve_panels.h"
#include "decimal_year_axis.h"
#include "plot_backend_choice.h"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPdfWriter>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>

using namespace light_curve_plot;
using namespace rt4plot;

LightCurvePanels::LightCurvePanels(Chart* single,QVBoxLayout* layout,QComboBox* groups)
    : QScrollArea(single->parentWidget()), single_(single), groups_(groups)
{
    setObjectName("curvePanels");
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    auto* body=new QWidget;
    grid_=new QGridLayout(body);
    grid_->setContentsMargins(0,0,0,0);
    grid_->setSpacing(6);
    empty_=new QLabel(tr("No visible panels. Add curves or open Manage panels."),body);
    empty_->setAlignment(Qt::AlignCenter);
    body->setObjectName("curvePanelSurface");
    body->setAttribute(Qt::WA_StyledBackground);
    setWidget(body);
    hide();
    layout->addWidget(this,1);
    auto* row=new QHBoxLayout;
    layout->insertLayout(0,row);
    auto* label=new QLabel(tr("Layout"));
    row->addWidget(label);
    mode_=new QComboBox;
    mode_->setObjectName("curveLayout");
    mode_->setAccessibleName(label->text());
    mode_->addItems({tr("Single"),tr("Stacked"),tr("Side by side"),tr("Grid")});
    label->setBuddy(mode_);
    row->addWidget(mode_);
    manage_=new QPushButton(tr("Manage panels…"));
    manage_->setObjectName("managePanels");
    row->addWidget(manage_);
    resetTime_=new QPushButton(tr("Reset time"));
    resetTime_->setObjectName("resetPanelTime");
    row->addWidget(resetTime_);
    row->addStretch();
    export_=new QPushButton(tr("Export figure…"));
    export_->setObjectName("exportFigure");
    row->addWidget(export_);
    connect(mode_,&QComboBox::currentIndexChanged,this,[this]{
        single_->setVisible(!multi());
        setVisible(multi());
        if (multi() && panels_.isEmpty()) return automatic();
        arrange();
    });
    connect(resetTime_,&QPushButton::clicked,this,&LightCurvePanels::resetTime);
    connect(manage_,&QPushButton::clicked,this,&LightCurvePanels::manage);
    connect(export_,&QPushButton::clicked,this,&LightCurvePanels::exportFigure);
    arrange();
}

bool LightCurvePanels::multi() const { return mode_->currentIndex()!=0; }

int LightCurvePanels::columns(int count) const
{
    if (mode_->currentIndex()==2) return std::max(1,count);
    return mode_->currentIndex()==3 && count>1 ? 2 : 1;
}

const LightCurvePanels::Trace& LightCurvePanels::trace(unsigned id) const
{
    return *std::find_if(traces_.cbegin(),traces_.cend(),[id](const Trace& t){return t.id==id;});
}

void LightCurvePanels::theme(Chart* plot,bool dark,bool white)
{
    const QColor ink=dark ? Qt::white : QColor("#514349");
    plot->setBackground(white ? Qt::white : dark ? QColor("#252525") : QColor("#fbf0f3"));
    for (auto* axis : {plot->xAxis,plot->xAxis2,plot->yAxis}) {
        axis->setBasePen(ink);
        axis->setTickPen(ink);
        axis->setSubTickPen(ink);
        axis->setLabelColor(ink);
        axis->setTickLabelColor(ink);
        axis->grid()->setPen(QPen(dark ? QColor("#454545") : QColor("#DDDDDD")));
    }
    plot->legend->setTextColor(ink);
    plot->legend->setBorderPen(QPen(dark ? QColor("#505050") : QColor("#D6C4CC")));
    plot->legend->setBrush(dark ? QColor("#E6222222") : QColor("#FBF0F3"));
}

LightCurvePanels::Panel& LightCurvePanels::create(QString title)
{
    auto* card=new QWidget(widget());
    card->setMinimumSize(420,298);
    auto* layout=new QVBoxLayout(card);
    layout->setContentsMargins(3,2,3,2);
    layout->setSpacing(2);
    auto* row=new QHBoxLayout;
    auto* heading=new QLabel(card);
    heading->setTextFormat(Qt::PlainText);
    heading->setProperty("textRole","title");
    heading->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    row->addWidget(heading,1);
    auto* reset=new QPushButton(tr("Reset Y"),card);
    reset->setObjectName("resetPanelY");
    row->addWidget(reset);
    layout->addLayout(row);
    auto* legend=new QLabel(card);
    legend->setTextFormat(Qt::RichText);
    legend->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(legend);
    auto* chart=new Chart(card,&single_->resources(),nullptr,applicationPlotBackend());
    chart->setObjectName("curvePanelPlot");
    chart->setInteractions(Chart::Zoom|Chart::Drag);
    chart->axisRect()->setRangeDrag(Qt::Horizontal|Qt::Vertical);
    chart->axisRect()->setRangeZoom(Qt::Horizontal|Qt::Vertical);
    chart->setSelectionRectMode(Chart::BoxZoom);
    chart->xAxis->setLabel(tr("MJD"));
    chart->xAxis->setNumberFormat("f");
    decimal_year_axis::install(chart);
    chart->installEventFilter(this);
    chart->setMinimumHeight(190);
    layout->addWidget(chart,1);
    auto* cursor=new QWidget(chart);
    cursor->setObjectName("mjdCursor");
    cursor->setAttribute(Qt::WA_TransparentForMouseEvents);
    cursor->hide();
    auto* readout=new QLabel(card);
    readout->setObjectName("panelReadout");
    readout->setTextFormat(Qt::PlainText);
    readout->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    readout->setMinimumHeight(readout->fontMetrics().height()+2);
    layout->addWidget(readout);
    connect(reset,&QPushButton::clicked,this,[this,chart]{
        for(auto& p:panels_) if(p.chart==chart) resetY(p);
    });
    connect(chart->xAxis,&ChartAxis::rangeChanged,this,[this](Range r){if(!syncing_) shareTime(r);});
    panels_.append(Panel{{},title,{},card,chart,heading,legend,readout,cursor});
    return panels_.last();
}

void LightCurvePanels::erase(int i)
{
    auto p=panels_.takeAt(i);
    p.chart->removeEventFilter(this);
    delete p.card;
}

void LightCurvePanels::sync(QList<Trace> traces,bool dark)
{
    if(widget()->styleSheet().isEmpty() || dark!=dark_)
        widget()->setStyleSheet(dark ? "QWidget#curvePanelSurface {background:#252525;}" :
                                       "QWidget#curvePanelSurface {background:#fbf0f3;}");
    dark_=dark;
    QSet<unsigned> live;
    for(const auto& t:traces) live.insert(t.id);
    bool changed=traces.size()!=traces_.size();
    for(const auto& t:traces_) changed|=!live.contains(t.id);
    traces_=std::move(traces);
    if(changed) {
        for(int i=panels_.size()-1;i>=0;--i) {
            auto& p=panels_[i];
            const bool populated=!p.ids.isEmpty();
            p.ids.removeIf([&](unsigned id){return !live.contains(id);});
            if(live.isEmpty() || (populated && p.ids.isEmpty())) erase(i);
        }
        if(live.isEmpty()) time_.reset();
        if(multi() || !panels_.isEmpty()) assign();
        arrange();
    } else {
        for(auto& p:panels_) refresh(p);
        if(!multi()) groups_->setVisible(groups_->count()>1);
    }
}

void LightCurvePanels::assign()
{
    bool fitTime=!time_;
    QSet<unsigned> assigned;
    for(const auto& p:panels_) for(unsigned id:p.ids) assigned.insert(id);
    for(const auto& t:traces_) {
        if(assigned.contains(t.id)) continue;
        auto found=std::find_if(panels_.begin(),panels_.end(),[&](const Panel& p){return p.key==t.key;});
        const bool fresh=found==panels_.end();
        auto& p=fresh ? create(t.title) : *found;
        p.key=t.key;
        p.ids.append(t.id);
        if(t.visible) {
            apply(p.chart->yAxis,t.bounds.y,!fresh);
            if(p.enabled && time_ && t.bounds.x.outside(*time_)) fitTime=true;
        }
    }
    if(fitTime) resetTime();
}

void LightCurvePanels::automatic()
{
    while(!panels_.isEmpty()) erase(0);
    assign();
    std::stable_sort(panels_.begin(),panels_.end(),[&](const Panel& a,const Panel& b){
        return trace(a.ids.first()).rank<trace(b.ids.first()).rank;
    });
    resetFigure();
    arrange();
}

void LightCurvePanels::arrange()
{
    const bool active=multi();
    groups_->setVisible(!active && groups_->count()>1);
    manage_->setVisible(active);
    manage_->setEnabled(!traces_.isEmpty());
    resetTime_->setVisible(active);
    single_->setVisible(!active);
    const int count=std::count_if(panels_.begin(),panels_.end(),[](const auto& p){return p.enabled;});
    export_->setEnabled(!traces_.isEmpty() && (!active || count));
    while(grid_->count()) delete grid_->takeAt(0);
    empty_->setVisible(!count);
    if(!count) grid_->addWidget(empty_,0,0);
    QList<Chart*> charts;
    const int cols=columns(count);
    for(auto& p:panels_) {
        p.card->setVisible(p.enabled);
        if(!p.enabled) continue;
        const int i=charts.size();
        grid_->addWidget(p.card,i/cols,i%cols);
        charts.append(p.chart);
    }
    Chart::shareHorizontalMargins(charts);
    inspect(NAN);
    for(auto& p:panels_) refresh(p);
}

static void copyTrace(Chart* chart,int index,const LightCurvePanels::Trace& t,bool white=false)
{
    if(chart->graphCount()<=index) {
        auto* graph=chart->addGraph();
        auto* error=new ErrorSeries(chart);
        error->setDataPlottable(graph);
    }
    auto* g=chart->graph(index);
    auto* e=static_cast<ErrorSeries*>(chart->plottable(chart->graphCount()+index));
    *g->data()=*t.graph->data();
    *e->data()=*t.errors->data();
    auto pen=t.graph->pen();
    auto marker=t.graph->scatterStyle();
    auto errorPen=t.errors->pen;
    if(white && pen.color().lightness()>145) {
        auto c=pen.color().darker(165);
        pen.setColor(c);
        marker.color=c;
        c.setAlpha(130);
        errorPen.setColor(c);
    }
    g->setName(t.graph->name());
    g->setLineStyle(t.graph->lineStyle());
    g->setPen(pen);
    g->setScatterStyle(marker);
    g->setVisible(t.visible);
    e->setPen(errorPen);
    e->setWhiskerWidth(t.errors->whisker);
    e->setVisible(t.visible && e->data()->size());
}

void LightCurvePanels::refresh(Panel& p)
{
    auto* c=p.chart;
    theme(c,dark_);
    p.cursor->setStyleSheet(dark_?"background:#ffcc80":"background:#73401c");
    p.heading->setText(p.title);
    p.heading->setToolTip(p.title);
    c->host()->setDiagnosticName(p.title);
    c->yAxis->setLabel(p.ids.isEmpty()?QString():trace(p.ids.first()).axis);
    if(time_) c->xAxis->setRange(*time_);
    while(c->graphCount()>p.ids.size()) {
        c->removePlottable(static_cast<ErrorSeries*>(c->plottable(c->plottableCount()-1)));
        c->removeGraph(c->graphCount()-1);
    }
    int i=0;
    for(auto id:p.ids) copyTrace(c,i++,trace(id));
    c->legend->setVisible(false);
    QStringList entries;
    for(auto id:p.ids) {
        const auto& t=trace(id);
        if(t.visible) entries.append(QStringLiteral("<span style='color:%1'>●</span> [%2] %3")
            .arg(t.graph->pen().color().name()).arg(id).arg(t.graph->name().toHtmlEscaped()));
    }
    p.legend->setVisible(single_->legend->visible() && !entries.isEmpty());
    p.legend->setText(entries.join("<br>"));
    p.legend->setToolTip(p.legend->text());
    p.readout->setMinimumHeight(std::max(1,int(entries.size()))*p.readout->fontMetrics().lineSpacing()+3);
    p.readout->setText(entries.isEmpty()?tr("No visible curves"):QString());
    p.cursor->hide();
    p.chart->setToolTip({});
    c->replot(Chart::Queued);
}

void LightCurvePanels::shareTime(Range range)
{
    QScopedValueRollback<bool> guard(syncing_,true);
    time_=range;
    inspect(NAN);
    for(auto& p:panels_) {
        auto* axis=p.chart->xAxis;
        axis->setNumberPrecision(std::clamp(int(std::ceil(-std::log10(range.size())))+3,0,10));
        if(axis->range()==range) continue;
        axis->setRange(range);
        p.chart->replot(Chart::Queued);
    }
}

void LightCurvePanels::resetTime()
{
    Extent x;
    for(const auto& p:panels_) if(p.enabled) for(auto id:p.ids) {
        const auto& t=trace(id);
        if(t.visible && !t.bounds.x.empty()) { x.add(t.bounds.x.lower); x.add(t.bounds.x.upper); }
    }
    if(auto r=fitted(x,Domain::Unbounded,.5)) shareTime(*r);
}

void LightCurvePanels::resetY(Panel& p)
{
    Extent y;
    for(auto id:p.ids) {
        const auto& t=trace(id);
        if(t.visible && !t.bounds.y.empty()) {y.add(t.bounds.y.lower);y.add(t.bounds.y.upper);}
    }
    apply(p.chart->yAxis,y);
    p.chart->replot(Chart::Queued);
}

void LightCurvePanels::resetCollection()
{
    mode_->setCurrentIndex(0);
    time_.reset();
}

void LightCurvePanels::resetFigure()
{
    resetTime();
    for(auto& p:panels_) if(p.enabled) resetY(p);
}

bool LightCurvePanels::eventFilter(QObject* obj,QEvent* event)
{
    if(event->type()==QEvent::Leave || event->type()==QEvent::Hide) inspect(NAN);
    if(event->type()==QEvent::MouseMove) {
        auto* chart=qobject_cast<Chart*>(obj);
        auto* mouse=static_cast<QMouseEvent*>(event);
        if(chart) inspect(!mouse->buttons() && chart->axisRect()->rect().contains(mouse->pos()) ?
                          chart->xAxis->pixelToCoord(mouse->position().x()) : NAN);
    }
    return QScrollArea::eventFilter(obj,event);
}

void LightCurvePanels::inspect(double mjd)
{
    for(auto& p:panels_) {
        p.cursor->hide();
        p.readout->clear();
        p.chart->setToolTip({});
        bool any=false;
        for(int i=0;i<p.chart->graphCount();++i) any|=p.chart->graph(i)->visible();
        if(!any) p.readout->setText(tr("No visible curves"));
        if(!p.enabled || !std::isfinite(mjd)) continue;
        auto* axis=p.chart->xAxis;
        const auto rect=p.chart->axisRect()->rect();
        const double x=axis->coordToPixel(mjd);
        p.cursor->setGeometry(qRound(x),rect.top(),1,rect.height());
        p.cursor->show();
        p.cursor->raise();
        if(!any) continue;
        QStringList rows,details;
        for(auto id:p.ids) {
            const auto& t=trace(id);
            if(!t.visible) continue;
            const auto* data=t.graph->data();
            const auto end=data->findEnd(axis->pixelToCoord(x+8));
            double best=8.001;
            QString sample;
            for(auto it=data->findBegin(axis->pixelToCoord(x-8));it!=end;++it) {
                const auto point=*it;
                const auto distance=std::abs(axis->coordToPixel(point.key)-x);
                if(!std::isfinite(point.value) || distance>=best) continue;
                best=distance;
                const double error=t.errors->data()->at(it-data->begin()).errorPlus;
                sample=tr("MJD %1 · %2%3 %4").arg(QString::number(point.key,'g',17),
                    QString::number(point.value,'g',9),std::isfinite(error)?tr(" ± %1").arg(error,0,'g',6):QString(),t.unit);
            }
            if(sample.isEmpty()) sample=tr("MJD %1 · No nearby measurement").arg(mjd,0,'g',14);
            rows.append(tr("[%1] %2 · %3").arg(id).arg(sample,t.graph->name()));
            details.append(t.graph->name()+" · "+sample);
        }
        p.readout->setText(rows.join("\n"));
        p.chart->setToolTip(details.join("\n"));
    }
}

void LightCurvePanels::manage()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Manage panels"));
    dialog.setMinimumWidth(440);
    auto* layout=new QVBoxLayout(&dialog);
    auto* form=new QFormLayout;
    layout->addLayout(form);
    auto* selected=new QComboBox;
    selected->setObjectName("panelChoice");
    auto* name=new QLineEdit;
    name->setObjectName("panelTitle");
    name->setMaxLength(64);
    auto* enabled=new QCheckBox(tr("Show panel"));
    enabled->setObjectName("showPanel");
    form->addRow(tr("Panel"),selected);
    form->addRow(tr("Title"),name);
    form->addRow(enabled);
    auto* actions=new QHBoxLayout;
    layout->addLayout(actions);
    auto button=[&](QString text,const char* id) {
        auto* b=new QPushButton(text);
        b->setObjectName(id);
        b->setAutoDefault(false);
        actions->addWidget(b);
        return b;
    };
    auto* up=button(tr("Up"),"movePanelUp");
    auto* down=button(tr("Down"),"movePanelDown");
    auto* createPanel=button(tr("New panel"),"newPanel");
    auto* remove=button(tr("Remove"),"removePanel");
    remove->setToolTip(tr("Return curves to a compatible panel or a new automatic group."));
    auto* assignment=new QFormLayout;
    layout->addLayout(assignment);
    auto* curve=new QComboBox;
    curve->setObjectName("panelCurve");
    auto* target=new QComboBox;
    target->setObjectName("panelDestination");
    assignment->addRow(tr("Curve"),curve);
    assignment->addRow(tr("Move to"),target);
    for(const auto& t:traces_) curve->addItem(tr("[%1] %2").arg(t.id).arg(t.graph->name()),t.id);
    actions=new QHBoxLayout;
    layout->addLayout(actions);
    auto* move=button(tr("Move curve"),"movePanelCurve");
    auto* split=button(tr("Split into new panel"),"splitPanel");
    auto* restore=button(tr("Automatic groups"),"automaticPanels");
    auto* done=new QDialogButtonBox(QDialogButtonBox::Close);
    connect(done,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    layout->addWidget(done);
    auto choices=[&]{
        const auto& t=trace(curve->currentData().toUInt());
        target->clear();
        for(int i=0;i<panels_.size();++i) {
            const auto& p=panels_[i];
            if(p.ids.contains(t.id)) split->setEnabled(p.ids.size()>1);
            else if(p.ids.isEmpty() || p.key==t.key) target->addItem(selected->itemText(i),i);
        }
        move->setEnabled(target->count()>0);
        target->setEnabled(target->count()>0);
    };
    auto showPanel=[&](int i){
        const auto& p=panels_.at(i);
        name->setText(p.title);
        enabled->setChecked(p.enabled);
        up->setEnabled(i>0);
        down->setEnabled(i+1<panels_.size());
    };
    auto reload=[&](int i){
        QSignalBlocker block(selected);
        selected->clear();
        for(const auto& p:panels_) selected->addItem(tr("%1. %2 (%3)").arg(selected->count()+1).arg(p.title).arg(p.ids.size()));
        selected->setCurrentIndex(std::clamp(i,0,int(panels_.size())-1));
        showPanel(selected->currentIndex());
        choices();
        arrange();
    };
    connect(selected,&QComboBox::currentIndexChanged,&dialog,showPanel);
    connect(curve,&QComboBox::currentIndexChanged,&dialog,choices);
    connect(name,&QLineEdit::editingFinished,&dialog,[&]{
        const int i=selected->currentIndex();
        if(!name->text().trimmed().isEmpty()) panels_[i].title=name->text().trimmed();
        reload(i);
    });
    connect(enabled,&QCheckBox::clicked,&dialog,[&](bool show){
        panels_[selected->currentIndex()].enabled=show;
        arrange();
    });
    for(auto* b:{up,down}) connect(b,&QPushButton::clicked,&dialog,[&,b]{
        const int i=selected->currentIndex(), j=i+(b==up?-1:1);
        panels_.swapItemsAt(i,j);
        reload(j);
    });
    connect(createPanel,&QPushButton::clicked,&dialog,[&]{
        create(tr("Panel %1").arg(panels_.size()+1));
        reload(panels_.size()-1);
        name->selectAll();
        name->setFocus();
    });
    connect(remove,&QPushButton::clicked,&dialog,[&]{
        const int i=selected->currentIndex();
        erase(i);
        assign();
        reload(i);
    });
    for(auto* b:{move,split}) connect(b,&QPushButton::clicked,&dialog,[&,b]{
        const auto& t=trace(curve->currentData().toUInt());
        int dest=target->currentData().toInt();
        if(b==split) {dest=panels_.size();create(t.graph->name());}
        for(auto& p:panels_) if(p.ids.removeOne(t.id)) {
            if(p.ids.isEmpty()) p.key.clear();
            resetY(p);
        }
        auto& p=panels_[dest];
        p.key=t.key;
        p.ids.append(t.id);
        resetY(p);
        reload(dest);
    });
    connect(restore,&QPushButton::clicked,&dialog,[&]{automatic();reload(0);});
    reload(0);
    dialog.exec();
}

void LightCurvePanels::exportFigure()
{
    QFileDialog dialog(this,tr("Export figure"),"light-curves.png");
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setNameFilters({tr("High-resolution PNG (*.png)"),tr("Single-page PDF (*.pdf)")});
    dialog.setDefaultSuffix("png");
    auto* white=new QCheckBox(tr("White background"),&dialog);
    white->setChecked(true);
    auto* layout=qobject_cast<QGridLayout*>(dialog.layout());
    layout->addWidget(white,layout->rowCount(),0,1,layout->columnCount());
    connect(&dialog,&QFileDialog::filterSelected,&dialog,[&](const QString& filter){
        const auto suffix=filter.contains("*.pdf")?"pdf":"png";
        dialog.setDefaultSuffix(suffix);
        const QFileInfo file(dialog.selectedFiles().value(0));
        dialog.selectFile(file.completeBaseName()+"."+suffix);
    });
    if(dialog.exec()!=QDialog::Accepted) return;
    if(!saveFigure(dialog.selectedFiles().first(),white->isChecked()))
        QMessageBox::warning(this,tr("Export figure"),tr("Could not write the complete figure. Check its size, file extension and destination."));
}

bool LightCurvePanels::saveFigure(const QString& path,bool white)
{
    struct Tile {QString title;Chart* source;QList<unsigned> ids;};
    QList<Tile> tiles;
    if(multi()) {
        for(const auto& p:panels_) if(p.enabled) tiles.append({p.title,p.chart,p.ids});
    } else {
        Tile tile{tr("Light Curve"),single_,{}};
        for(const auto& t:traces_) if(t.graph->visible()) tile.ids.append(t.id);
        tiles.append(tile);
    }
    if(tiles.isEmpty()) return false;
    const bool legend=single_->legend->visible();
    const int cols=columns(tiles.size()), rows=(tiles.size()+cols-1)/cols;
    const int width=cols==1 ? 1080 : 840;
    int legendRows=0;
    for(const auto& tile:tiles) if(legend) {
        const int count=std::count_if(tile.ids.cbegin(),tile.ids.cend(),[&](auto id){return trace(id).visible;});
        legendRows=std::max(legendRows,count);
    }
    const int height=432+legendRows*22;
    const QSize size(cols*width,rows*height);
    const bool night=dark_ && !white;
    const auto background=white?QColor(Qt::white):night?QColor("#252525"):QColor("#fbf0f3");
    // Isolated painter charts borrow the providers. No interaction annotations,
    // widget screenshots or changes to the live palette and cameras.
    std::vector<std::unique_ptr<Chart>> charts;
    QList<Chart*> linked;
    for(const auto& tile:tiles) {
        auto* c=new Chart(nullptr,&single_->resources(),nullptr,BackendChoice::Software);
        charts.emplace_back(c);
        linked.append(c);
        c->resize(width-32,388);
        theme(c,night,white);
        c->xAxis->setLabel("MJD");
        c->xAxis->setRange(tile.source->xAxis->range());
        c->xAxis->setNumberFormat("f");
        c->xAxis->setNumberPrecision(tile.source->xAxis->numberPrecision());
        c->yAxis->setRange(tile.source->yAxis->range());
        c->yAxis->setLabel(tile.source->yAxis->label());
        decimal_year_axis::install(c);
        int i=0;
        for(auto id:tile.ids) if(trace(id).visible) copyTrace(c,i++,trace(id),white);
        c->legend->setVisible(false);
    }
    Chart::shareHorizontalMargins(linked);
    auto paint=[&](QPainter& painter,double ratio){
        painter.fillRect(QRect(QPoint(),size),background);
        painter.setRenderHint(QPainter::Antialiasing);
        for(int i=0;i<tiles.size();++i) {
            painter.save();
            painter.translate((i%cols)*width+16,(i/cols)*height+4);
            painter.setPen(night?Qt::white:Qt::black);
            auto title=font(); title.setBold(true);title.setPixelSize(17);
            painter.setFont(title);
            painter.drawText(QRect(0,0,width-32,32),Qt::AlignCenter,tiles[i].title);
            // Reserve legend space outside the axes so extreme points remain visible.
            auto label=font();
            label.setPixelSize(14);
            painter.setFont(label);
            for(int j=0;legend && j<charts[i]->graphCount();++j) {
                const auto* graph=charts[i]->graph(j);
                const int y=32+j*22;
                const int x=std::max(0,(width-76-painter.fontMetrics().horizontalAdvance(graph->name()))/2);
                painter.save();
                painter.setPen(graph->pen());
                painter.setBrush(graph->pen().color());
                if(graph->lineStyle()==Series::Connected) painter.drawLine(x,y+11,x+30,y+11);
                if(graph->scatterStyle().shape()==MarkerStyle::Disc) painter.drawEllipse(QPoint(x+15,y+11),2,2);
                painter.restore();
                painter.drawText(QRect(x+40,y,width-72-x,22),Qt::AlignVCenter,graph->name());
            }
            painter.setFont(single_->font());
            painter.translate(0,32+legendRows*22);
            charts[i]->renderToPainter(painter,charts[i]->size(),ratio);
            painter.restore();
        }
    };
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly)) return false;
    if(path.endsWith(".pdf",Qt::CaseInsensitive)) {
        QPdfWriter pdf(&file);
        pdf.setResolution(96);
        pdf.setPageSize(QPageSize(QSizeF(size)*.75,QPageSize::Point,{},QPageSize::ExactMatch));
        pdf.setPageMargins(QMarginsF());
        QPainter painter(&pdf);
        if(!painter.isActive()) return false;
        paint(painter,1);
        if(!painter.end()) return false;
    } else if(path.endsWith(".png",Qt::CaseInsensitive)) {
        if(qint64(size.width())*size.height()>32000000) return false;
        QImage image(size*2,QImage::Format_RGB32);
        if(image.isNull()) return false;
        image.setDevicePixelRatio(2);
        QPainter painter(&image);
        paint(painter,2);
        if(!painter.end() || !image.save(&file,"PNG")) return false;
    } else return false;
    return file.commit();
}
