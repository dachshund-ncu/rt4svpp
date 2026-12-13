#include "spectrum_3d_widget.h"
#include "plot_backend_choice.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QThread>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
constexpr auto prefix="Spectrum3D/";
constexpr auto organization="NCU";
constexpr auto appName="RT4SV++";
QString key(const char* item) { return QString::fromLatin1(prefix)+QString::fromLatin1(item); }

void addField(QHBoxLayout& layout,const QString& text,QWidget& input)
{
    auto* label=new QLabel(text);
    label->setBuddy(&input);
    layout.addWidget(label);
    layout.addWidget(&input);
}

QDoubleSpinBox* proportion(QWidget& parent,double value,double low=.2,double high=3.)
{
    auto* control=new QDoubleSpinBox(&parent);
    control->setDecimals(2);
    control->setRange(low,high);
    control->setSingleStep(.1);
    control->setValue(value);
    return control;
}
}

struct Spectrum3DWidget::Job {
    std::atomic<bool> cancel{false};
    rt4plot::Id ticket=0, generation=0, payload=0;
    Polarization pol=StokesI;
    bool refine=false;
    spectrum3d::Mode mode=spectrum3d::Mode::Waterfall;
    spectrum3d::Plan plan;
    std::size_t selected=0;
    spectrum3d::Source source;
    std::shared_ptr<const spectrum3d::Summaries> prior, summaries;
    std::shared_ptr<const spectrum3d::Mesh> mesh;
    double summaryMs=0;
    QString error;
};

Spectrum3DWidget::Spectrum3DWidget(const rt4plot::DatasetView& native,rt4plot::ResourceManager& resources,QWidget* parent)
    : QWidget(parent),native_(native),resources_(resources)
{
    setObjectName("spectrum3DWorkspace");
    setProperty("appSurface","view");
    scene_.map=scene_.axes=scene_.exactColor=false;
    scene_.spectrum=&display_;
    host_=new rt4plot::RenderHost(scene_,resources_,applicationPlotBackend(),this);
    host_->setDiagnosticName(tr("3D Spectrum"));
    host_->setObjectName("spectrum3DRenderHost");
    host_->inputHandler=[this](QWidget* canvas,QEvent* event){return input(canvas,event);};
    host_->frameCompleted=[this](const rt4plot::FrameMetrics& frame){
        if(!frame.complete || !frame.usable || !isVisible())return;
        if(software_==frame.gpu){software_=!frame.gpu;updateLod();}
    };
    software_=applicationPlotBackend()==rt4plot::BackendChoice::Software;
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(6,6,6,6);
    auto* tools=new QHBoxLayout;
    auto* options=new QHBoxLayout;
    auto* statusRow=new QHBoxLayout;
    layout->addLayout(tools);
    layout->addLayout(options);
    layout->addWidget(host_,1);
    layout->addLayout(statusRow);
    QSettings settings(organization,appName);
    const auto combo=[&](const char* name,const QStringList& items,int selected){
        auto* field=new QComboBox(this);
        field->setObjectName(QString::fromLatin1(name));
        field->addItems(items);
        field->setCurrentIndex(std::clamp(selected,0,int(items.size())-1));
        return field;
    };
    mode_=combo("spectrum3DMode",{tr("Waterfall"),tr("Surface")},settings.value(key("surface"),true).toBool());
    pol_=combo("spectrum3DPolarization",{"I","V","LHC","RHC"},0);
    palette_=combo("spectrum3DPalette",{tr("Jet"),tr("Grayscale"),tr("Thermal"),tr("Polar"),tr("Hot"),tr("Cold")},settings.value(key("palette"),2).toInt());
    projection_=combo("spectrum3DProjection",{tr("Orthographic"),tr("Perspective")},settings.value(key("perspective"),false).toBool());
    quality_=combo("spectrum3DQuality",{tr("Automatic"),tr("Performance"),tr("High quality")},settings.value(key("quality"),0).toInt());
    auto* height=proportion(*this,settings.value(key("exaggeration"),1.).toDouble(),.1,8.);
    height->setObjectName("spectrum3DExaggeration");
    wire_=new QCheckBox(tr("Wireframe"),this);
    wire_->setObjectName("spectrum3DWireframe");
    wire_->setChecked(settings.value(key("wireframe"),false).toBool());
    auto* curves=new QCheckBox(tr("Curves"),this);
    curves->setChecked(true);
    const auto button=[&](const QString& name,QHBoxLayout& row,auto action){
        auto* control=new QPushButton(name,this);
        connect(control,&QPushButton::clicked,this,action);
        row.addWidget(control);
    };
    addField(*tools,tr("&Mode"),*mode_);
    addField(*tools,tr("P&olarization"),*pol_);
    addField(*tools,tr("Pa&lette"),*palette_);
    addField(*tools,tr("&Projection"),*projection_);
    tools->addStretch();
    button(tr("Reset camera"),*tools,[this]{
        auto& camera=display_.camera;
        camera.azimuth=-41.;camera.elevation=28.;camera.zoom=1.;camera.pan={};
        host_->requestFrame(); updateLod();
    });
    button(tr("Export PNG…"),*tools,&Spectrum3DWidget::pngRequested);
    addField(*options,tr("&Quality"),*quality_);
    addField(*options,tr("Amplitude &scale"),*height);
    options->addWidget(curves);
    options->addWidget(wire_);
    options->addStretch();
    button(tr("Axis proportions…"),*options,&Spectrum3DWidget::configureAxes);
    button(tr("Observation gaps…"),*options,&Spectrum3DWidget::gapSettingsRequested);
    status_=new QLabel(this);
    status_->setObjectName("spectrum3DStatus");
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    statusRow->addWidget(status_,1);
    scene_.palette=static_cast<rt4plot::Palette>(palette_->currentIndex());
    display_.camera.projection=static_cast<rt4plot::SpectrumCamera::Projection>(projection_->currentIndex());
    display_.camera.exaggeration=height->value();
    display_.camera.velocity=std::clamp(settings.value(key("velocityProportion"),1.).toDouble(),.2,3.);
    display_.camera.time=std::clamp(settings.value(key("timeProportion"),.88).toDouble(),.2,3.);
    display_.camera.amplitude=std::clamp(settings.value(key("heightProportion"),.58).toDouble(),.2,3.);
    wire_->setVisible(mode_->currentIndex()==1);
    display_.wireframe=wire_->isChecked();
    connect(mode_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int value){
        QSettings(organization,appName).setValue(key("surface"),value==1);
        wire_->setVisible(value==1);
        invalidate(true);
    });
    connect(pol_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{invalidate(true);});
    connect(palette_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index){
        scene_.palette=static_cast<rt4plot::Palette>(index);
        QSettings(organization,appName).setValue(key("palette"),index);
        host_->requestFrame();
    });
    connect(projection_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index){
        display_.camera.projection=static_cast<rt4plot::SpectrumCamera::Projection>(index);
        QSettings(organization,appName).setValue(key("perspective"),index==1);
        host_->requestFrame();
    });
    connect(quality_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index){
        QSettings(organization,appName).setValue(key("quality"),index);
        invalidate(false);
    });
    connect(height,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double value){
        display_.camera.exaggeration=value;
        QSettings(organization,appName).setValue(key("exaggeration"),value);
        host_->requestFrame();
    });
    connect(wire_,&QCheckBox::toggled,this,[this](bool on){
        display_.wireframe=on;
        QSettings(organization,appName).setValue(key("wireframe"),on);
        host_->requestFrame();
    });
    connect(curves,&QCheckBox::toggled,this,[this](bool visible){display_.curves=visible;host_->requestFrame();});
    buildTimer_.setSingleShot(true);
    lodTimer_.setSingleShot(true);
    connect(&buildTimer_,&QTimer::timeout,this,&Spectrum3DWidget::startGeometry);
    connect(&lodTimer_,&QTimer::timeout,this,&Spectrum3DWidget::updateLod);
    setAttribute(Qt::WA_StyledBackground);
    updateStatus();
}

Spectrum3DWidget::~Spectrum3DWidget()
{
    stopGeometry();
    delete host_;
}

void Spectrum3DWidget::stopGeometry()
{
    buildTimer_.stop();
    lodTimer_.stop();
    if(worker_){
        job_->cancel.store(true);
        disconnect(worker_.get(),nullptr,this,nullptr);
        worker_->wait();
        worker_.reset();
        job_.reset();
    }
}

void Spectrum3DWidget::clearDataset()
{
    stopGeometry();
    ++ticket_;
    generation_=profileGeneration_=profilePayload_=0;
    selectedEpoch_=selectedChannel_=-1;
    display_.mesh.reset();display_.selection.reset();std::vector<rt4plot::Spectrum3DView::Gap>().swap(display_.gaps);summaries_.reset();
    pending_=previewBuilt_=false;
    summaryMs_=0.;
    host_->collectObsolete();
    updateStatus();
    if(isVisible())host_->requestFrame();
}

void Spectrum3DWidget::refreshDataset()
{
    if(generation_==native_.generation())return;
    clearDataset();
    generation_=native_.generation();
    // Keep view preferences but use a fresh zoom and pan for a new dataset.
    display_.camera.zoom=1.;display_.camera.pan={};
    const auto& coverage=native_.temporalCoverage();
    gapMode_=coverage.mode();gapDays_=coverage.threshold();
    invalidate(true);
}

void Spectrum3DWidget::gapConfigurationChanged()
{
    const auto& coverage=native_.temporalCoverage();
    const auto oldMode=gapMode_;
    const auto oldDays=gapDays_;
    gapMode_=coverage.mode();gapDays_=coverage.threshold();
    const bool wasMasked=oldMode==GapDisplayMode::Masked;
    const bool masked=gapMode_==GapDisplayMode::Masked;
    if(wasMasked!=masked || (masked && oldDays!=gapDays_)) invalidate(mode_->currentIndex()==1);
    if(display_.mesh){updateGapMarks();if(isVisible())host_->requestFrame();}
}

void Spectrum3DWidget::rowsChanged() {if (generation_==native_.generation()) invalidate(true);}

void Spectrum3DWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshDataset();
    if(pending_)buildTimer_.start(0);
    updateSelection();updateStatus();
}
void Spectrum3DWidget::hideEvent(QHideEvent* event)
{
    ++ticket_;
    if(worker_){job_->cancel.store(true);pending_=true;}
    buildTimer_.stop();lodTimer_.stop();drag_=Qt::NoButton;
    QWidget::hideEvent(event);
}
void Spectrum3DWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if(isVisible())lodTimer_.start(160);
}

void Spectrum3DWidget::invalidate(bool clearDisplay)
{
    ++ticket_;
    previewBuilt_=false;
    pending_=native_.size()!=0;
    if(worker_)job_->cancel.store(true);
    if(clearDisplay) {
        display_.mesh.reset();display_.selection.reset();display_.gaps.clear();
        if(isVisible())host_->requestFrame();
    }
    if(isVisible() && pending_)buildTimer_.start(0);
    updateStatus();
}

Polarization Spectrum3DWidget::polarization() const { return static_cast<Polarization>(pol_->currentIndex()); }
spectrum3d::NativeRow Spectrum3DWidget::row(std::size_t index) const
{
    const auto& o=native_.record(index);
    const auto p=polarization();
    return {index,o.mjd,o.velocityKmPerSecond,o.flux[p],native_.revisions()->rows[index][p]};
}

spectrum3d::Plan Spectrum3DWidget::plan(bool preview) const
{
    const auto size=host_->size();
    const auto budget=software_?spectrum3d::Plan{96,100,30000,14500}:spectrum3d::Plan{176,176,98000,58000};
    double scale=std::clamp(double(size.width())*size.height()/(1100.*660.),.52,1.35);
    if(preview || quality_->currentIndex()==1)scale*=.55;
    if(quality_->currentIndex()==2)scale*=1.25;
    const double zoom=std::clamp(display_.camera.zoom,1.,2.8);
    const auto convert=[](double value){return static_cast<std::size_t>(std::max(8.,value));};
    return {convert(budget.epochs*scale*std::sqrt(zoom)),convert(budget.knots*std::sqrt(scale)*std::sqrt(zoom)),
            convert(budget.vertices*scale),convert(budget.triangles*scale)};
}

void Spectrum3DWidget::updateLod()
{
    const auto settings=plan(false);
    const int band=int(settings.epochs/24)+int(settings.knots/24)*32+(software_?2048:0);
    if(band==lodBand_)return;
    lodBand_=band;
    if(display_.mesh)invalidate(false);
}

void Spectrum3DWidget::startGeometry()
{
    if(worker_ || !pending_ || !isVisible() || !native_.size())return;
    try {
        auto job=std::make_shared<Job>();
        job->ticket=ticket_;
        job->generation=native_.generation();
        job->payload=native_.revisions()->payload;
        job->pol=polarization();
        job->mode=static_cast<spectrum3d::Mode>(mode_->currentIndex());
        job->selected=static_cast<std::size_t>(selectedEpoch_);
        job->source.coverage=native_.temporalCoverage();
        const auto& reps=job->source.coverage.representatives();
        job->source.rows.reserve(reps.size());
        for(auto observation:reps)job->source.rows.push_back(row(observation));
        if(profileGeneration_==job->generation && profilePol_==job->pol)job->prior=summaries_;
        const bool currentProfile=job->prior && profilePayload_==job->payload;
        job->refine=currentProfile || previewBuilt_;
        if(currentProfile)job->summaries=job->prior;
        job->plan=plan(!job->refine);
        pending_=false;
        job_=job;
        worker_.reset(QThread::create([job]{
            try {
                if(job->refine && !job->summaries){
                    QElapsedTimer clock;clock.start();
                    job->summaries=std::make_shared<const spectrum3d::Summaries>(
                        spectrum3d::summarize(job->source,job->prior.get(),&job->cancel));
                    job->summaryMs=clock.nsecsElapsed()/1e6;
                }
                if(job->cancel.load())return;
                job->mesh=std::make_shared<const spectrum3d::Mesh>(spectrum3d::build(job->source,job->mode,
                    job->plan,job->summaries.get(),job->selected,&job->cancel));
            }catch(const std::exception& e){job->error=QString::fromUtf8(e.what());}
        }));
        connect(worker_.get(),&QThread::finished,this,[this,weak=std::weak_ptr<Job>(job)] {
            if (worker_ && job_==weak.lock()) finishGeometry();
        },Qt::QueuedConnection);
        worker_->start();
        updateStatus();
    } catch (const std::exception& e) {
        stopGeometry();pending_=false;
        status_->setText(tr("3D geometry unavailable. %1").arg(QString::fromUtf8(e.what())));
    }
}

void Spectrum3DWidget::finishGeometry()
{
    worker_->wait();
    worker_.reset();
    auto job=std::move(job_);
    if(job->ticket==ticket_ && job->generation==native_.generation() && !job->cancel.load()){
        if(!job->error.isEmpty()){status_->setText(tr("3D geometry unavailable. %1").arg(job->error));return;}
        if(job->summaries){
            summaries_=job->summaries;
            profileGeneration_=job->generation;profilePayload_=job->payload;profilePol_=job->pol;
            if(job->summaryMs>0)summaryMs_=job->summaryMs;
        }
        display_.mesh=job->mesh;
        // Metadata is informational, including mixed or undeclared units.
        display_.amplitudeLabel=tr("Amplitude (native units)");
        previewBuilt_=true;
        pending_=!job->refine;
        updateGapMarks();updateSelection();updateStatus();
        host_->requestFrame();
    }
    if(pending_ && isVisible())buildTimer_.start(45);
}

bool Spectrum3DWidget::refinementPending() const { return pending_ || bool(worker_); }
std::size_t Spectrum3DWidget::workingBytes() const
{
    return (display_.mesh?display_.mesh->bytes():0)+(display_.selection?display_.selection->bytes():0)+
        display_.gaps.capacity()*sizeof(rt4plot::Spectrum3DView::Gap)+
        (summaries_?summaries_->capacity()*sizeof(spectrum3d::RowSummary):0)+
        (job_?job_->source.rows.capacity()*sizeof(spectrum3d::NativeRow)+job_->source.coverage.capacityBytes():0);
}

void Spectrum3DWidget::selectNative(int index,int channel)
{
    if(index==selectedEpoch_ && channel==selectedChannel_)return;
    selectedEpoch_=index;selectedChannel_=channel;
    if(isVisible()) {updateSelection();updateStatus();host_->requestFrame();}
}

void Spectrum3DWidget::updateSelection()
{
    display_.selection.reset();
    if(display_.mesh && selectedEpoch_>=0 && std::size_t(selectedEpoch_)<native_.size())
        display_.selection=std::make_shared<const spectrum3d::Mesh>(
            spectrum3d::selectedCurve(row(selectedEpoch_),display_.mesh->bounds));
}

void Spectrum3DWidget::updateGapMarks()
{
    display_.gaps.clear();
    if(gapMode_==GapDisplayMode::Disabled || !display_.mesh)return;
    const auto bounds=display_.mesh->bounds[1];
    const auto& gaps=native_.temporalCoverage().gaps();
    const auto count=std::min<std::size_t>(gaps.size(),256);
    for(std::size_t i=0;i<count;++i){
        const auto& interval=gaps[i*gaps.size()/count].centers;
        display_.gaps.push_back({float(bounds.normalized(interval.lower)),float(bounds.normalized(interval.upper))});
    }
}

void Spectrum3DWidget::updateStatus()
{
    const auto mesh=display_.mesh;
    QString text;
    if(mesh)text=tr("%1 displayed epochs · %2 triangles").arg(mesh->epochs).arg(mesh->triangles.size()/3);
    if(refinementPending())text+=text.isEmpty()?tr("Preparing geometry…"):tr(" · Refining geometry…");
    if(selectedEpoch_>=0 && std::size_t(selectedEpoch_)<native_.size()){
        const auto& o=native_.record(selectedEpoch_);
        QString native=tr("Observation %1 · MJD %2 · %3").arg(selectedEpoch_+1).arg(o.mjd,0,'f',7).arg(pol_->currentText());
        if(selectedChannel_>=0 && std::size_t(selectedChannel_)<o.channels.size()) {
            const auto value=o.flux[polarization()][selectedChannel_];
            native+=tr(" · channel %1 · %2 km/s · %3 %4").arg(o.channels[selectedChannel_])
                .arg(o.velocityKmPerSecond[selectedChannel_],0,'g',9)
                .arg(std::isfinite(value)?QString::number(value,'g',10):tr("Unavailable"))
                .arg(QString::fromStdString(o.displayUnit(polarization())));
        }
        text=native+(text.isEmpty()?QString():QStringLiteral("\n")+text);
    }
    status_->setText(text);
}

void Spectrum3DWidget::setDarkMode(bool dark)
{
    scene_.background=dark?QColor(27,27,30):QColor(255,248,250);
    scene_.foreground=dark?QColor(235,231,236):QColor(56,44,52);
    if(isVisible())host_->requestFrame();
}

void Spectrum3DWidget::configureAxes()
{
    QDialog panel(this);
    panel.setWindowTitle(tr("Axis proportions"));
    QFormLayout form(&panel);
    auto& camera=display_.camera;
    auto* x=proportion(panel,camera.velocity);
    auto* y=proportion(panel,camera.time);
    auto* z=proportion(panel,camera.amplitude);
    form.addRow(tr("Velocity"),x);form.addRow(tr("Time"),y);form.addRow(tr("Amplitude"),z);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&panel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&panel,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&panel,&QDialog::reject);
    if(panel.exec()!=QDialog::Accepted)return;
    camera.velocity=x->value();camera.time=y->value();camera.amplitude=z->value();
    QSettings settings(organization,appName);
    settings.setValue(key("velocityProportion"),camera.velocity);
    settings.setValue(key("timeProportion"),camera.time);
    settings.setValue(key("heightProportion"),camera.amplitude);
    host_->requestFrame();
}

bool Spectrum3DWidget::exportPng(const QString& path)
{
    if(!display_.mesh)return false;
    const QSize size=host_->size().expandedTo(QSize(1,1)).boundedTo(QSize(2200,1400));
    const double dpr=std::min(host_->devicePixelRatioF(),2.);
    const auto viewport=rt4plot::Viewport::layout(size,dpr,false);
    QImage image(viewport.framebuffer(),QImage::Format_ARGB32_Premultiplied);
    if(image.isNull())return false;
    image.setDevicePixelRatio(dpr);
    QPainter painter(&image);
    rt4plot::paintSoftware(painter,scene_,viewport,{0.,1.},8*rt4plot::MiB);
    painter.end();
    return image.save(path,"PNG");
}

bool Spectrum3DWidget::input(QWidget* canvas,QEvent* event)
{
    auto& camera=display_.camera;
    if(event->type()==QEvent::Wheel){
        const auto* wheel=static_cast<QWheelEvent*>(event);
        camera.zoom=std::clamp(camera.zoom*std::pow(1.13,wheel->angleDelta().y()/120.),.42,8.);
        host_->requestFrame();lodTimer_.start(160);
        return true;
    }
    if(event->type()==QEvent::MouseButtonPress){
        const auto* mouse=static_cast<QMouseEvent*>(event);
        drag_=mouse->button();pressed_=previous_=mouse->position();
        return true;
    }
    if(event->type()==QEvent::MouseMove && drag_!=Qt::NoButton){
        const auto* mouse=static_cast<QMouseEvent*>(event);
        if(drag_==Qt::LeftButton && QLineF(pressed_,mouse->position()).length()<4.)return true;
        const auto delta=mouse->position()-previous_;previous_=mouse->position();
        if(drag_==Qt::LeftButton){
            camera.azimuth=std::remainder(camera.azimuth-.35*delta.x(),360.);
            camera.elevation=std::clamp(camera.elevation+.35*delta.y(),-88.,88.);
        }else if(drag_==Qt::MiddleButton || drag_==Qt::RightButton){
            camera.pan+=QPointF(2.*delta.x()/std::max(canvas->width(),1),-2.*delta.y()/std::max(canvas->height(),1));
            camera.pan.setX(std::clamp(camera.pan.x(),-2.,2.));camera.pan.setY(std::clamp(camera.pan.y(),-2.,2.));
        }
        host_->requestFrame();
        return true;
    }
    if(event->type()==QEvent::MouseButtonRelease){
        const auto* mouse=static_cast<QMouseEvent*>(event);
        const bool click=drag_==Qt::LeftButton && QLineF(pressed_,mouse->position()).length()<4.;
        drag_=Qt::NoButton;
        if(click && generation_==native_.generation()){
            const auto pick=rt4plot::pickSpectrum(display_,canvas->size(),mouse->position());
            if(pick){selectNative(int(pick->observation),int(pick->channel));emit nativeSelected(selectedEpoch_,selectedChannel_);}
        }
        return true;
    }
    if(event->type()==QEvent::UngrabMouse || event->type()==QEvent::Hide)drag_=Qt::NoButton;
    return false;
}
