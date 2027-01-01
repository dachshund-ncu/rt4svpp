#include "light_curve_panels.h"
#include "decimal_year_axis.h"
#include "plot_backend_choice.h"
#include <QCheckBox>
#include <QAbstractTextDocumentLayout>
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
#include <QTextDocument>
#include <QScrollBar>

using namespace light_curve_plot;
using namespace rt4plot;

// The same rich text layout measures the live heading and the print key.
// Inspection temporarily uses its rectangle, so the axes never move on hover.
static void setCaption(QTextDocument& doc,const QFont& font,const QString& html)
{
    doc.setDocumentMargin(0);
    doc.setDefaultFont(font);
    doc.setHtml(html);
}

class CurveHeading final : public QWidget {
    QTextDocument text_;
public:
    std::function<void(unsigned)> select;
    QLabel* readout=new QLabel(this);
    explicit CurveHeading(QWidget* parent,QScrollArea* scroller=nullptr):QWidget(parent),scroller_(scroller) {
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        readout->setAttribute(Qt::WA_TransparentForMouseEvents);
        setMouseTracking(true);
        readout->setObjectName("panelReadout");
        readout->setTextFormat(Qt::PlainText);
        readout->setAlignment(Qt::AlignLeft|Qt::AlignVCenter);
    }
    void setContent(const QString& html, const QString& details) {
        setCaption(text_,font(),html);
        setAccessibleName(text_.toPlainText().remove(QChar(0x2060)));
        setToolTip(tr("Click a curve to select its periodogram source.")+"<br>"+details);
        fit();
        inspect({});
    }
    void inspect(const QString& value) {
        readout->setText(fontMetrics().elidedText(value,Qt::ElideRight,width()));
        update();
    }
private:
    QScrollArea* scroller_;
    void fit() {
        text_.setTextWidth(std::max(100,width()));
        setFixedHeight(qCeil(text_.size().height())+4);
        if(scroller_) scroller_->setFixedHeight(std::min(height(),fontMetrics().lineSpacing()*5+4));
    }
    void resizeEvent(QResizeEvent*) override {
        fit();
        readout->setGeometry(rect());
    }
    QString anchor(QPointF pos) const {
        return readout->text().isEmpty() ? text_.documentLayout()->anchorAt(pos-QPointF(0,2)) : QString();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        setCursor(anchor(e->position()).isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
    }
    void mousePressEvent(QMouseEvent* e) override {
        bool ok=false;
        const auto id=anchor(e->position()).toUInt(&ok);
        if(ok && e->button()==Qt::LeftButton && select) select(id);
    }
    void paintEvent(QPaintEvent*) override {
        if(!readout->text().isEmpty()) return;
        QPainter painter(this);
        painter.translate(0,2);
        text_.drawContents(&painter);
    }
};

QString LightCurvePanels::caption(QString title,const QList<unsigned>& ids,bool white,bool single,bool showKey,bool interactive,bool detailed) const
{
    const auto ink=white?"#20242a":dark_?"#ffffff":"#514349";
    QStringList parts;
    if(!single && !ids.isEmpty()) {
        const auto& first=trace(ids.first());
        if(title==first.title || title==first.graph->name()) title.clear();
        if(!title.isEmpty()) title+=" · ";
        title+=first.axis;
    }
    if(!title.isEmpty()) parts.append("<b>"+title.toHtmlEscaped()+"</b>");
    int visible=0;
    for(auto id:ids) {
        const auto& t=trace(id);
        if(!t.visible) continue;
        ++visible;
        if(!showKey) continue;
        auto color=t.graph->pen().color();
        if(white && color.lightness()>145) color=color.darker(165);
        QString name=detailed ? t.detailedName : t.graph->name();
        if(!single && name.startsWith("Integral ")) name.remove(0,9);
        if(!single && name.startsWith("FWHM ")) name.remove(0,5);
        auto entry=QStringLiteral("<span style='color:%1'>●</span>&nbsp;[%2]&nbsp;%3")
                     .arg(color.name()).arg(id).arg(name.toHtmlEscaped().replace(" km/s","&nbsp;km/&#8288;s"));
        if(interactive) {
            entry=QStringLiteral("<a href='%1' style='color:%2;text-decoration:%3'>%4</a>")
                .arg(id).arg(ink,t.selected?"underline":"none",entry);
        }
        parts.append(entry);
    }
    if(!visible) parts.append(tr("No visible curves"));
    return QStringLiteral("<span style='color:%1'>%2</span>").arg(ink,parts.join(" &nbsp; "));
}

static void timeAxes(Chart* chart,bool first,bool last,bool scrolling=false)
{
    // Keep tick generation and grid geometry identical on the interior axes.
    chart->xAxis2->setVisible(first);
    chart->xAxis->setTickLabels(last || scrolling);
    chart->xAxis->setLabel(last || scrolling ? "MJD" : "");
    const int edge=chart->fontMetrics().height()/2+3;
    chart->axisRect()->setMinimumMargins({36,edge,12,edge});
    // The scrollbar must not change its own threshold.
    chart->setMinimumHeight(120+(first+last)*(2*chart->fontMetrics().height()+8));
}

LightCurvePanels::LightCurvePanels(Chart* single,QVBoxLayout* layout,QComboBox* groups)
    : QScrollArea(single->parentWidget()), single_(single), groups_(groups)
{
    setObjectName("curvePanels");
    setFrameShape(QFrame::NoFrame);
    setWidgetResizable(true);
    auto* body=new QWidget;
    grid_=new QGridLayout(body);
    grid_->setContentsMargins(0,0,0,0);
    grid_->setSpacing(2);
    empty_=new QLabel(tr("No visible panels. Add curves or open Manage panels."),body);
    empty_->setAlignment(Qt::AlignCenter);
    body->setObjectName("curvePanelSurface");
    body->setAttribute(Qt::WA_StyledBackground);
    setWidget(body);
    hide();
    singleKey_=new QScrollArea(single->parentWidget());
    singleKey_->setFrameShape(QFrame::NoFrame);
    singleKey_->setWidgetResizable(true);
    singleKey_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    singleHeading_=new CurveHeading(singleKey_,singleKey_);
    singleHeading_->select=[this](unsigned id){if(selectSource) selectSource(id);};
    singleKey_->setWidget(singleHeading_);
    singleKey_->viewport()->setAutoFillBackground(false);
    singleHeading_->setAutoFillBackground(false);
    layout->insertWidget(layout->indexOf(single),singleKey_);
    singleKey_->hide();
    connect(verticalScrollBar(),&QScrollBar::rangeChanged,this,&LightCurvePanels::updateTimeAxes);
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
    card->setMinimumWidth(360);
    auto* layout=new QVBoxLayout(card);
    layout->setContentsMargins(2,0,2,0);
    layout->setSpacing(0);
    auto* row=new QHBoxLayout;
    auto* heading=new CurveHeading(card);
    heading->select=[this](unsigned id){if(selectSource) selectSource(id);};
    row->addWidget(heading,1);
    auto* reset=new QPushButton(tr("Reset Y"),card);
    reset->setObjectName("resetPanelY");
    reset->setStyleSheet("QPushButton {min-height: 0; padding: 2px 9px; border-radius: 10px;}");
    row->addWidget(reset);
    layout->addLayout(row);
    auto* chart=new Chart(card,&single_->resources(),nullptr,applicationPlotBackend());
    chart->setObjectName("curvePanelPlot");
    chart->setInteractions(Chart::Zoom|Chart::Drag|Chart::Select);
    chart->setPointSelectionHandler([this,chart](QPointF p){ if (pickPoint) pickPoint(chart,p); });
    chart->axisRect()->setRangeDrag(Qt::Horizontal|Qt::Vertical);
    chart->axisRect()->setRangeZoom(Qt::Horizontal|Qt::Vertical);
    chart->setSelectionRectMode(Chart::BoxZoom);
    chart->xAxis->setNumberFormat("f");
    decimal_year_axis::install(chart);
    chart->installEventFilter(this);
    layout->addWidget(chart,1);
    auto* cursor=new QWidget(chart);
    cursor->setObjectName("mjdCursor");
    cursor->setAttribute(Qt::WA_TransparentForMouseEvents);
    cursor->hide();
    connect(reset,&QPushButton::clicked,this,[this,chart]{
        for(auto& p:panels_) if(p.chart==chart) resetY(p);
    });
    connect(chart->xAxis,&ChartAxis::rangeChanged,this,[this](Range r){if(!syncing_) shareTime(r);});
    panels_.append(Panel{{},title,{},card,chart,heading,cursor});
    return panels_.last();
}

void LightCurvePanels::erase(int i)
{
    auto p=panels_.takeAt(i);
    p.chart->removeEventFilter(this);
    delete p.card;
}

void LightCurvePanels::sync(QList<Trace> traces,bool dark,bool legend)
{
    if(widget()->styleSheet().isEmpty() || dark!=dark_)
        widget()->setStyleSheet(dark ? "QWidget#curvePanelSurface {background:#252525;}" :
                                       "QWidget#curvePanelSurface {background:#fbf0f3;}");
    dark_=dark;
    legend_=legend;
    QSet<unsigned> live;
    for(const auto& t:traces) live.insert(t.id);
    bool changed=traces.size()!=traces_.size();
    for(const auto& t:traces_) changed|=!live.contains(t.id);
    traces_=std::move(traces);
    QList<unsigned> singleIds;
    for(const auto& t:traces_) if(t.graph->visible()) singleIds.append(t.id);
    singleHeading_->setContent(caption({},singleIds,false,true,legend_,true),
                               caption({},singleIds,false,true,legend_,false,true));
    singleKey_->setVisible(!multi() && legend_ && !traces_.isEmpty());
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
    singleKey_->setVisible(!active && legend_ && !traces_.isEmpty());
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
    updateTimeAxes();
    inspect(NAN);
    for(auto& p:panels_) refresh(p);
}

void LightCurvePanels::updateTimeAxes()
{
    const int count=std::count_if(panels_.cbegin(),panels_.cend(),[](const auto& p){return p.enabled;});
    const int cols=columns(count);
    int i=0;
    for(const auto& p:panels_) if(p.enabled) {
        const bool scrolling=verticalScrollBar()->maximum()>0;
        timeAxes(p.chart,i<cols,i+cols>=count,scrolling);
        p.chart->yAxis->ticker()->setTickCount(scrolling ? 2 : 4);
        p.chart->replot(Chart::Queued);
        ++i;
    }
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
    if (!white) {
        g->observationAt = t.graph->observationAt;
        g->setSelection(t.graph->selection());
    }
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
    p.heading->setContent(caption(p.title,p.ids,false,false,legend_,true),
                          caption(p.title,p.ids,false,false,legend_,false,true));
    c->host()->setDiagnosticName(p.title);

    if(time_) c->xAxis->setRange(*time_);
    while(c->graphCount()>p.ids.size()) {
        c->removePlottable(static_cast<ErrorSeries*>(c->plottable(c->plottableCount()-1)));
        c->removeGraph(c->graphCount()-1);
    }
    int i=0;
    for(auto id:p.ids) copyTrace(c,i++,trace(id));
    c->legend->setVisible(false);
    p.cursor->hide();
    p.chart->setToolTip({});
    c->replot(Chart::Queued);
}

void LightCurvePanels::updateSelection()
{
    for (auto& panel : panels_) {
        bool changed = false;
        int i = 0;
        for (auto id : panel.ids) {
            auto* graph = panel.chart->graph(i++);
            const auto selection = trace(id).graph->selection();
            if (graph && graph->selection().index != selection.index) {
                graph->setSelection(selection);
                changed = true;
            }
        }
        if (changed) panel.chart->replot();
    }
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
        p.heading->inspect({});
        p.chart->setToolTip({});
        bool any=false;
        for(int i=0;i<p.chart->graphCount();++i) any|=p.chart->graph(i)->visible();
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
                if(!std::isfinite(point.value) || distance>best) continue;
                if(distance<best) sample.clear();
                else if(!sample.isEmpty()) sample += "  |  ";
                best=distance;
                const double error=t.errors->data()->at(it-data->begin()).errorPlus;
                sample+=tr("MJD %1 · %2%3 %4").arg(QString::number(point.key,'g',17),
                    QString::number(point.value,'g',9),!t.interval && std::isfinite(error)?tr(" ± %1").arg(error,0,'g',6):QString(),t.unit);
                if (t.interval) sample += " · " + t.interval(it-data->begin());
            }
            if(sample.isEmpty()) sample=tr("MJD %1 · No nearby measurement").arg(mjd,0,'g',14);
            rows.append(tr("[%1] %2").arg(id).arg(sample));
            details.append(t.detailedName+" · "+sample);
        }
        p.heading->inspect(rows.join("    "));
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
        Tile tile{{},single_,{}};
        for(const auto& t:traces_) if(t.graph->visible()) tile.ids.append(t.id);
        tiles.append(tile);
    }
    if(tiles.isEmpty()) return false;
    const int cols=columns(tiles.size()), rows=(tiles.size()+cols-1)/cols;
    const int width=cols==1 ? 1080 : 840;
    // Only peers in one row share a heading height. A wrapped key in an
    // earlier row cannot introduce empty space in subsequent rows.
    std::vector<std::unique_ptr<QTextDocument>> headings;
    QList<int> keyHeight(rows,0), offset;
    auto label=font();
    label.setPixelSize(15);
    for(const auto& tile:tiles) {
        const int row=headings.size()/cols;
        auto& doc=*headings.emplace_back(std::make_unique<QTextDocument>());
        setCaption(doc,label,caption(tile.title,tile.ids,white,!multi(),true));
        doc.setTextWidth(width-32);
        if(!doc.isEmpty()) keyHeight[row]=std::max(keyHeight[row],qCeil(doc.size().height())+6);
    }
    auto chartHeight=[rows](int row) {return 308+(row==0?40:0)+(row==rows-1?40:0);};
    int total=0;
    for(int row=0;row<rows;++row) {
        offset.append(total);
        total+=keyHeight[row]+chartHeight(row)+12;
    }
    const QSize size(cols*width,total);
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
        const int row=(linked.size()-1)/cols;
        c->setFont(label);
        c->resize(width-20,chartHeight(row));
        theme(c,night,white);
        c->xAxis->setRange(tile.source->xAxis->range());
        c->xAxis->setNumberFormat("f");
        c->xAxis->setNumberPrecision(tile.source->xAxis->numberPrecision());
        c->yAxis->setRange(tile.source->yAxis->range());
        c->yAxis->setLabel(tile.source->yAxis->label());
        decimal_year_axis::install(c);
        timeAxes(c,row==0,row==rows-1);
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
            const int row=i/cols;
            painter.translate((i%cols)*width+10,offset[row]+6);
            headings[i]->drawContents(&painter);
            painter.setFont(label);
            painter.translate(0,keyHeight[row]);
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
