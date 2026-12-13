#include "spectrum_3d_widget.h"
#include "plot_backend_choice.h"
#include "heat_map_widget.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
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
    spectrum3d::Mode mode=spectrum3d::Mode::Waterfall;
    spectrum3d::Plan plan;
    spectrum3d::Source source;
    spectrum3d::Domain domain;
    std::shared_ptr<const spectrum3d::Mesh> mesh;
    QString error;
};

Spectrum3DWidget::Spectrum3DWidget(heat_map_widget& map,rt4plot::ResourceManager& resources,QWidget* parent)
    : QWidget(parent),map_(map),native_(map.nativeView())
{
    setObjectName("spectrum3DWorkspace");
    setProperty("appSurface","view");
    scene_.map=scene_.axes=scene_.exactColor=false;
    scene_.spectrum=&display_;
    host_=new rt4plot::RenderHost(scene_,resources,applicationPlotBackend(),this);
    host_->setDiagnosticName(tr("3D Spectrum"));
    host_->setObjectName("spectrum3DRenderHost");
    host_->inputHandler=[this](QWidget* canvas,QEvent* event){return input(canvas,event);};
    host_->frameCompleted=[this](const rt4plot::FrameMetrics& frame){
        if(!frame.complete || !frame.usable || !isVisible())return;
        software_=!frame.gpu;
    };
    software_=applicationPlotBackend()==rt4plot::BackendChoice::Software;
    auto* layout=new QVBoxLayout(this);
    layout->setContentsMargins(6,6,6,6);
    auto* tools=new QHBoxLayout;
    auto* options=new QHBoxLayout;
    auto* navigation=new QHBoxLayout;
    auto* statusRow=new QHBoxLayout;
    layout->addLayout(tools);
    layout->addLayout(options);
    layout->addLayout(navigation);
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
    quality_=combo("spectrum3DQuality",{tr("Automatic"),tr("Native detail"),tr("Coverage overview")},settings.value(key("detailPolicy"),0).toInt());
    wheelAxis_=combo("spectrum3DWheelAxis",{tr("Camera"),tr("Velocity"),tr("MJD"),tr("Amplitude")},0);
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
    button(tr("Reset camera"),*tools,&Spectrum3DWidget::resetCamera);
    button(tr("Export PNG…"),*tools,&Spectrum3DWidget::pngRequested);
    addField(*options,tr("&Quality"),*quality_);
    addField(*options,tr("Amplitude &scale"),*height);
    options->addWidget(curves);
    options->addWidget(wire_);
    options->addStretch();
    button(tr("Axis ranges and scales…"),*options,&Spectrum3DWidget::configureAxes);
    button(tr("Observation gaps…"),*options,&Spectrum3DWidget::gapSettingsRequested);
    addField(*navigation,tr("Navigation &axis"),*wheelAxis_);
    wheelAxis_->setToolTip(tr("Wheel zooms the selected axis. Shift+wheel or Shift+left-drag pans a physical axis. "
                             "Drag horizontally for velocity or MJD and vertically for amplitude. Ctrl+wheel zooms the camera."));
    auto* panHint=new QLabel(tr("Shift+wheel or Shift+drag to pan"),this);
    panHint->setToolTip(wheelAxis_->toolTip());
    panHint->hide();
    navigation->addWidget(panHint);
    connect(wheelAxis_,qOverload<int>(&QComboBox::currentIndexChanged),panHint,
            [panHint](int index){panHint->setVisible(index>0);});
    synchronize_=new QCheckBox(tr("Synchronize with Dynamic Spectrum"),this);
    synchronize_->setObjectName("spectrum3DSynchronize");
    synchronize_->setChecked(settings.value(key("synchronizeViewport"),true).toBool());
    navigation->addWidget(synchronize_);
    navigation->addStretch();
    button(tr("Use Dynamic Spectrum viewport"),*navigation,&Spectrum3DWidget::useDynamicViewport);
    connect(synchronize_,&QCheckBox::toggled,this,[this](bool on){
        QSettings(organization,appName).setValue(key("synchronizeViewport"),on);
        if(on)useDynamicViewport();
    });
    connect(&map_,&heat_map_widget::physicalViewportChanged,this,[this]{
        if(synchronize_->isChecked())useDynamicViewport();
    });
    observation_=new QSpinBox(this);
    observation_->setObjectName("spectrum3DObservation");
    observation_->setMinimum(1);
    addField(*statusRow,tr("Observation"),*observation_);
    connect(observation_,qOverload<int>(&QSpinBox::valueChanged),this,&Spectrum3DWidget::inspectObservation);
    status_=new QLabel(this);
    status_->setObjectName("spectrum3DStatus");
    status_->setWordWrap(true);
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
        QSettings(organization,appName).setValue(key("detailPolicy"),index);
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
    connect(&buildTimer_,&QTimer::timeout,this,&Spectrum3DWidget::startGeometry);
    motionTimer_.setSingleShot(true);
    connect(&motionTimer_,&QTimer::timeout,this,[this]{
        display_.moving=false;
        if(isVisible())host_->requestFrame();
    });
    display_.amplitudeLabel=tr("Amplitude (native units)");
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
    motionTimer_.stop();
    display_.moving=false;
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
    generation_=0;
    selectedEpoch_=selectedChannel_=-1;
    domain_={};
    display_.bounds={};
    display_.mesh.reset();
    display_.selection.reset();
    display_.viewportPreview=false;
    std::vector<rt4plot::Spectrum3DView::Gap>().swap(display_.gaps);
    pending_=false;
    host_->collectObsolete();
    updateStatus();
    if(isVisible())host_->requestFrame();
}

void Spectrum3DWidget::refreshDataset()
{
    if(generation_==native_.generation())return;
    clearDataset();
    generation_=native_.generation();
    resetCamera();
    const auto& coverage=native_.temporalCoverage();
    gapMode_=coverage.mode();
    gapDays_=coverage.threshold();
    {
        const QSignalBlocker blocked(observation_);
        observation_->setMaximum(int(std::max<std::size_t>(native_.size(),1)));
    }
    useDynamicViewport();
}

void Spectrum3DWidget::useDynamicViewport()
{
    if(!native_.size() || generation_!=native_.generation())return;
    const auto [velocity,time]=map_.physicalViewport();
    auto domain=domain_;
    domain[0]={velocity.lower,velocity.upper};
    domain[1]={time.lower,time.upper};
    applyDomain(domain);
}

void Spectrum3DWidget::setPhysicalRanges(spectrum3d::Domain domain)
{
    if(!native_.size() || generation_!=native_.generation())return;
    if(synchronize_->isChecked() && (domain[0]!=domain_[0] || domain[1]!=domain_[1])) {
        map_.setPhysicalViewport({domain[0].lower,domain[0].upper},{domain[1].lower,domain[1].upper});
        const auto [velocity,time]=map_.physicalViewport();
        domain[0]={velocity.lower,velocity.upper};
        domain[1]={time.lower,time.upper};
    }
    applyDomain(domain);
}

void Spectrum3DWidget::applyDomain(spectrum3d::Domain domain)
{
    if(!domain[0].valid() || !domain[1].valid() || domain==domain_)return;
    domain_=domain;
    display_.bounds=domain_;
    display_.viewportPreview=bool(display_.mesh);
    if(display_.viewportPreview && !domain_[2].valid())
        display_.bounds[2]=display_.mesh->bounds[2];
    updateGapMarks();
    invalidate(false);
    if(isVisible())host_->requestFrame();
}

void Spectrum3DWidget::gapConfigurationChanged()
{
    const auto& coverage=native_.temporalCoverage();
    const bool wasMasked=gapMode_==GapDisplayMode::Masked;
    const bool thresholdChanged=gapDays_!=coverage.threshold();
    gapMode_=coverage.mode();
    gapDays_=coverage.threshold();
    const bool masked=gapMode_==GapDisplayMode::Masked;
    updateGapMarks();
    if(mode_->currentIndex()==1 && (wasMasked!=masked || (masked && thresholdChanged)))
        invalidate(true);
    else if(isVisible()) host_->requestFrame();
}

void Spectrum3DWidget::rowsChanged()
{
    if(generation_==native_.generation())invalidate(true);
}

void Spectrum3DWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshDataset();
    if(synchronize_->isChecked())useDynamicViewport();
    if(pending_)buildTimer_.start(0);
    updateSelection();
    updateStatus();
}

void Spectrum3DWidget::hideEvent(QHideEvent* event)
{
    ++ticket_;
    if(worker_){job_->cancel.store(true);pending_=true;}
    buildTimer_.stop();
    drag_=Qt::NoButton;
    physicalDragAxis_=-1;
    QWidget::hideEvent(event);
}

void Spectrum3DWidget::invalidate(bool clearDisplay)
{
    ++ticket_;
    pending_=native_.size()!=0 && domain_[0].valid() && domain_[1].valid();
    if(worker_)job_->cancel.store(true);
    if(clearDisplay) {
        const bool hadMesh=bool(display_.mesh);
        display_.mesh.reset();
        display_.selection.reset();
        display_.bounds=domain_;
        display_.viewportPreview=false;
        if(hadMesh)host_->collectObsolete();
        if(isVisible())host_->requestFrame();
    }
    if(isVisible() && pending_)buildTimer_.start(45);
    updateStatus();
}

Polarization Spectrum3DWidget::polarization() const { return static_cast<Polarization>(pol_->currentIndex()); }

spectrum3d::NativeRow Spectrum3DWidget::row(std::size_t index) const
{
    const auto& observation=native_.record(index);
    return {index,observation.mjd,observation.velocityKmPerSecond,observation.flux[polarization()],false};
}

spectrum3d::Plan Spectrum3DWidget::plan() const
{
    spectrum3d::Plan result;
    result.quality=static_cast<spectrum3d::Quality>(quality_->currentIndex());
    if(software_ && result.quality!=spectrum3d::Quality::Native) {
        result.vertices=96000;
        result.triangles=58000;
        result.velocityBins=72;
        result.timeBins=160;
    }
    return result;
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
        job->domain=domain_;
        job->plan=plan();
        const auto& coverage=native_.temporalCoverage();
        const auto& centers=coverage.centers();
        auto [first,last]=spectrum3d::rowWindow(centers,domain_[1],job->mode);
        const bool masked=coverage.mode()==GapDisplayMode::Masked;
        if(masked && job->mode==spectrum3d::Mode::Surface) {
            if(first<last && centers[first]<domain_[1].lower &&
               (first+1==last || !coverage.canConnect(first,first+1))) ++first;
            if(first<last && centers[last-1]>domain_[1].upper &&
               (last-1==first || !coverage.canConnect(last-2,last-1))) --last;
        }
        const auto& representatives=coverage.representatives();
        job->source.reserve(last-first);
        for(auto index=first;index<last;++index) {
            auto captured=row(representatives[index]);
            captured.connectPrevious=index>first && (!masked || coverage.canConnect(index-1,index));
            job->source.push_back(std::move(captured));
        }
        pending_=false;
        job_=job;
        worker_.reset(QThread::create([job]{
            try {
                job->mesh=std::make_shared<const spectrum3d::Mesh>(
                    spectrum3d::build(job->source,job->domain,job->mode,job->plan,&job->cancel));
            } catch(const std::exception& e){job->error=QString::fromUtf8(e.what());}
        }));
        connect(worker_.get(),&QThread::finished,this,[this,weak=std::weak_ptr<Job>(job)] {
            if(worker_ && job_==weak.lock())finishGeometry();
        },Qt::QueuedConnection);
        ++geometryJobsStarted_;
        worker_->start();
        updateStatus();
    } catch(const std::exception& e) {
        stopGeometry();
        pending_=false;
        status_->setText(tr("3D geometry unavailable. %1").arg(QString::fromUtf8(e.what())));
    }
}

void Spectrum3DWidget::finishGeometry()
{
    worker_->wait();
    worker_.reset();
    auto job=std::move(job_);
    if(job->ticket==ticket_ && job->generation==native_.generation() &&
       job->payload==native_.revisions()->payload && job->pol==polarization() && !job->cancel.load()){
        if(!job->error.isEmpty()){
            status_->setText(tr("3D geometry unavailable. %1").arg(job->error));
            return;
        }
        display_.mesh=job->mesh;
        display_.bounds=job->mesh->bounds;
        display_.viewportPreview=false;
        updateSelection();
        updateStatus();
        host_->requestFrame();
    }
    if(pending_ && isVisible() && !buildTimer_.isActive())buildTimer_.start(0);
}

bool Spectrum3DWidget::refinementPending() const { return pending_ || bool(worker_); }

std::size_t Spectrum3DWidget::workingBytes() const
{
    return (display_.mesh?display_.mesh->bytes():0)+(display_.selection?display_.selection->bytes():0)+
        display_.gaps.capacity()*sizeof(rt4plot::Spectrum3DView::Gap)+
        (job_?job_->source.capacity()*sizeof(spectrum3d::NativeRow):0);
}

void Spectrum3DWidget::selectNative(int index,int channel)
{
    if(index==selectedEpoch_ && channel==selectedChannel_)return;
    selectedEpoch_=index;
    selectedChannel_=channel;
    if(index>=0) {
        const QSignalBlocker blocked(observation_);
        observation_->setValue(index+1);
    }
    if(isVisible()) {
        updateSelection();
        updateStatus();
        host_->requestFrame();
    }
}

void Spectrum3DWidget::inspectObservation(int number)
{
    const auto index=std::size_t(number-1);
    if(index>=native_.size())return;
    const auto& record=native_.record(index);
    const auto target=domain_[0].physical(0.);
    const auto channel=native_.channelAt(index,target);
    const auto nativeChannel=channel>=0 ? channel : int(record.velocityKmPerSecond.size()/2);
    selectNative(int(index),nativeChannel);
    emit nativeSelected(int(index),nativeChannel);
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
    if(gapMode_==GapDisplayMode::Disabled || !domain_[1].valid())return;
    const auto bounds=domain_[1];
    const auto& gaps=native_.temporalCoverage().gaps();
    const auto first=std::lower_bound(gaps.begin(),gaps.end(),bounds.lower,
        [](const ObservationGap& gap,double limit){return gap.centers.upper<=limit;});
    const auto last=std::lower_bound(first,gaps.end(),bounds.upper,
        [](const ObservationGap& gap,double limit){return gap.centers.lower<limit;});
    const auto visible=std::size_t(last-first);
    const auto count=std::min<std::size_t>(visible,256);
    for(std::size_t i=0;i<count;++i){
        const auto& interval=first[i*visible/count].centers;
        display_.gaps.push_back({float(bounds.normalized(std::max(interval.lower,bounds.lower))),
                                 float(bounds.normalized(std::min(interval.upper,bounds.upper)))});
    }
}

void Spectrum3DWidget::updateStatus()
{
    const auto mesh=display_.mesh;
    QString text;
    if(display_.viewportPreview) {
        text=tr("Navigation preview · plot picking paused");
    }else if(mesh) {
        const auto detail=mesh->detail==spectrum3d::Detail::Native ? tr("Native detail") :
            mesh->detail==spectrum3d::Detail::Spectral ? tr("Reduced spectral detail") :
            quality_->currentIndex()==int(spectrum3d::Quality::Native) ? tr("Coverage overview · native detail exceeds budget") :
            quality_->currentIndex()==int(spectrum3d::Quality::Automatic) ? tr("Coverage overview · narrow a range for native detail") :
            tr("Coverage overview");
        const auto& coverage=native_.temporalCoverage();
        const auto& reps=coverage.representatives();
        const auto [first,last]=spectrum3d::rowWindow(coverage.centers(),mesh->bounds[1],spectrum3d::Mode::Waterfall);
        const auto original=[&](std::size_t i){return i<reps.size()?reps[i]:native_.size();};
        const auto files=original(last)-original(first);
        text=tr("%1 · %2/%3 distinct epochs represented (%4 observations in range) · %5 vertices")
            .arg(detail).arg(mesh->represented).arg(mesh->epochs).arg(files).arg(mesh->vertices.size());
        if(mode_->currentIndex()==1)
            text+=tr(" · %1 adjacent pairs · %2 triangles").arg(mesh->pairs).arg(mesh->triangles.size()/3);
    }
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
    status_->setToolTip(tr("Counts describe native velocity and time coverage before amplitude clipping. Distinct MJD epochs use their first observation. Use Observation to inspect individual files, including duplicates. Coverage overview uses binned amplitudes and neutral marks for supported surface cells."));
}

void Spectrum3DWidget::setDarkMode(bool dark)
{
    scene_.background=dark?QColor(27,27,30):QColor(255,248,250);
    scene_.foreground=dark?QColor(235,231,236):QColor(56,44,52);
    if(isVisible())host_->requestFrame();
}

void Spectrum3DWidget::resetCamera()
{
    auto& camera=display_.camera;
    camera.azimuth=-41.;
    camera.elevation=28.;
    camera.zoom=1.;
    camera.pan={};
    host_->requestFrame();
}

void Spectrum3DWidget::cameraMoved()
{
    if(software_) {
        display_.moving=true;
        motionTimer_.start(140);
    }
    host_->requestFrame();
}

void Spectrum3DWidget::configureAxes()
{
    QDialog panel(this);
    panel.setWindowTitle(tr("Physical axis ranges and visual scales"));
    auto* layout=new QGridLayout(&panel);
    layout->addWidget(new QLabel(tr("Minimum"),&panel),0,1);
    layout->addWidget(new QLabel(tr("Maximum"),&panel),0,2);
    layout->addWidget(new QLabel(tr("Visual scale"),&panel),0,4);
    const QString axisNames[]={tr("Velocity (km/s)"),tr("Time (MJD)"),tr("Amplitude")};
    const auto velocity=native_.velocityRange(), time=native_.timeRange();
    const spectrum3d::Domain full{{{velocity.lower,velocity.upper},{time.lower,time.upper},{}}};
    std::array<QLineEdit*,3> minimum{}, maximum{};
    std::array<QDoubleSpinBox*,3> scales{};
    auto& camera=display_.camera;
    const std::array<double*,3> visual{{&camera.velocity,&camera.time,&camera.amplitude}};
    const std::array<double,3> defaults{{1.,.88,.58}};
    const auto number=[](double value){return QString::number(value,'g',17);};
    const auto fill=[&](int axis,spectrum3d::Extent range){
        minimum[axis]->setText(range.valid()?number(range.lower):QString());
        maximum[axis]->setText(range.valid()?number(range.upper):QString());
    };
    for(int axis=0;axis<3;++axis) {
        minimum[axis]=new QLineEdit(&panel);
        maximum[axis]=new QLineEdit(&panel);
        minimum[axis]->setObjectName(QStringLiteral("spectrum3DMin%1").arg(axis));
        maximum[axis]->setObjectName(QStringLiteral("spectrum3DMax%1").arg(axis));
        scales[axis]=proportion(panel,*visual[axis]);
        scales[axis]->setObjectName(QStringLiteral("spectrum3DScale%1").arg(axis));
        auto* resetRange=new QPushButton(tr("Reset range"),&panel);
        auto* resetScale=new QPushButton(tr("Reset scale"),&panel);
        resetRange->setObjectName(QStringLiteral("spectrum3DResetRange%1").arg(axis));
        resetScale->setObjectName(QStringLiteral("spectrum3DResetScale%1").arg(axis));
        layout->addWidget(new QLabel(axisNames[axis],&panel),axis+1,0);
        layout->addWidget(minimum[axis],axis+1,1);
        layout->addWidget(maximum[axis],axis+1,2);
        layout->addWidget(resetRange,axis+1,3);
        layout->addWidget(scales[axis],axis+1,4);
        layout->addWidget(resetScale,axis+1,5);
        fill(axis,domain_[axis]);
        connect(resetRange,&QPushButton::clicked,&panel,[&,axis]{fill(axis,full[axis]);});
        connect(resetScale,&QPushButton::clicked,&panel,[&,axis]{scales[axis]->setValue(defaults[axis]);});
    }
    minimum[2]->setPlaceholderText(display_.bounds[2].valid()?number(display_.bounds[2].lower):tr("Automatic"));
    maximum[2]->setPlaceholderText(display_.bounds[2].valid()?number(display_.bounds[2].upper):tr("Automatic"));
    auto* reset=new QPushButton(tr("Reset all ranges"),&panel);
    auto* resetBoth=new QPushButton(tr("Reset all ranges and camera"),&panel);
    auto* message=new QLabel(&panel);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&panel);
    layout->addWidget(reset,4,0,1,2);
    layout->addWidget(resetBoth,4,2,1,2);
    layout->addWidget(buttons,4,4,1,2);
    layout->addWidget(message,5,0,1,6);
    bool resetPose=false;
    const auto resetAll=[&](bool cameraToo){
        for(int axis=0;axis<3;++axis)fill(axis,full[axis]);
        resetPose=cameraToo;
    };
    connect(reset,&QPushButton::clicked,&panel,[&]{resetAll(false);});
    connect(resetBoth,&QPushButton::clicked,&panel,[&]{resetAll(true);});
    connect(buttons,&QDialogButtonBox::rejected,&panel,&QDialog::reject);
    connect(buttons,&QDialogButtonBox::accepted,&panel,[&]{
        spectrum3d::Domain requested;
        for(int axis=0;axis<3;++axis) {
            if(axis==2 && minimum[axis]->text().trimmed().isEmpty() && maximum[axis]->text().trimmed().isEmpty())
                continue;
            bool minOk=false,maxOk=false;
            const auto low=minimum[axis]->text().toDouble(&minOk);
            const auto high=maximum[axis]->text().toDouble(&maxOk);
            if(!minOk || !maxOk || !std::isfinite(low) || !std::isfinite(high) || low>=high ||
               (axis<2 && !rt4plot::Range::validRange(low,high))) {
                message->setText(tr("Enter finite bounds in increasing order for %1.").arg(axisNames[axis]));
                return;
            }
            requested[axis]={low,high};
        }
        for(int axis=0;axis<3;++axis)*visual[axis]=scales[axis]->value();
        QSettings settings(organization,appName);
        settings.setValue(key("velocityProportion"),camera.velocity);
        settings.setValue(key("timeProportion"),camera.time);
        settings.setValue(key("heightProportion"),camera.amplitude);
        setPhysicalRanges(requested);
        if(resetPose)resetCamera();
        else host_->requestFrame();
        panel.accept();
    });
    panel.exec();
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
    auto view=display_;
    view.moving=false;
    auto scene=scene_;
    scene.spectrum=&view;
    rt4plot::paintSoftware(painter,scene,viewport,{0.,1.},8*rt4plot::MiB);
    painter.end();
    return image.save(path,"PNG");
}

void Spectrum3DWidget::panPhysicalAxis(int axis,double fraction)
{
    const auto range=display_.bounds[axis];
    if(!range.valid() || range.lower>=range.upper || !std::isfinite(fraction) || fraction==0.)return;
    auto domain=domain_;
    spectrum3d::Extent next;
    if(axis<2) {
        const auto limit=axis==0?native_.velocityRange():native_.timeRange();
        const double width=range.upper-range.lower;
        if(width>=limit.size())return;
        const double shift=width*fraction;
        if(shift<=limit.lower-range.lower)next={limit.lower,limit.lower+width};
        else if(shift>=limit.upper-range.upper)next={limit.upper-width,limit.upper};
        else next={range.lower+shift,range.upper+shift};
    }else{
        // A signed amplitude interval can have finite endpoints even when
        // its full span overflows. Apply the same shift to both endpoints.
        const double halfWidth=range.upper*.5-range.lower*.5;
        next={std::fma(fraction*2.,halfWidth,range.lower),std::fma(fraction*2.,halfWidth,range.upper)};
    }
    if(!next.valid() || next.lower>=next.upper || next==range)return;
    domain[axis]=next;
    setPhysicalRanges(domain);
}

bool Spectrum3DWidget::input(QWidget* canvas,QEvent* event)
{
    auto& camera=display_.camera;
    if(event->type()==QEvent::Wheel){
        const auto* wheel=static_cast<QWheelEvent*>(event);
        const int axis=(wheel->modifiers()&Qt::ControlModifier) ? -1 : wheelAxis_->currentIndex()-1;
        if(axis>=0 && (wheel->modifiers()&Qt::ShiftModifier)){
            const auto angle=wheel->angleDelta(), pixels=wheel->pixelDelta();
            const auto component=[](QPoint delta){return delta.y()?delta.y():delta.x();};
            const double steps=angle.isNull()?component(pixels)/40.:component(angle)/120.;
            panPhysicalAxis(axis,steps*.1);
            return true;
        }
        const double factor=std::pow(1.13,wheel->angleDelta().y()/120.);
        if(axis<0) {
            camera.zoom=std::clamp(camera.zoom*factor,.42,8.);
            cameraMoved();
        } else {
            auto domain=domain_;
            const auto range=display_.bounds[axis];
            if(range.valid() && range.lower<range.upper && std::isfinite(factor) && factor>0.) {
                const auto lower=range.physical(-.5/factor), upper=range.physical(.5/factor);
                if(lower<upper && std::isfinite(lower) && std::isfinite(upper)) {
                    domain[axis]={lower,upper};
                    setPhysicalRanges(domain);
                }
            }
        }
        return true;
    }
    if(event->type()==QEvent::MouseButtonPress){
        const auto* mouse=static_cast<QMouseEvent*>(event);
        drag_=mouse->button();pressed_=previous_=mouse->position();
        physicalDragAxis_=drag_==Qt::LeftButton && (mouse->modifiers()&Qt::ShiftModifier) &&
            !(mouse->modifiers()&Qt::ControlModifier) ? wheelAxis_->currentIndex()-1 : -1;
        return true;
    }
    if(event->type()==QEvent::MouseMove && drag_!=Qt::NoButton){
        const auto* mouse=static_cast<QMouseEvent*>(event);
        if(physicalDragAxis_>=0){
            const auto delta=mouse->position()-previous_;
            previous_=mouse->position();
            const double fraction=physicalDragAxis_==2 ? delta.y()/std::max(canvas->height(),1) :
                -delta.x()/std::max(canvas->width(),1);
            panPhysicalAxis(physicalDragAxis_,fraction);
            return true;
        }
        if(drag_==Qt::LeftButton && QLineF(pressed_,mouse->position()).length()<4.)return true;
        const auto delta=mouse->position()-previous_;previous_=mouse->position();
        if(drag_==Qt::LeftButton){
            camera.azimuth=std::remainder(camera.azimuth-.35*delta.x(),360.);
            camera.elevation=std::clamp(camera.elevation+.35*delta.y(),-88.,88.);
        }else if(drag_==Qt::MiddleButton || drag_==Qt::RightButton){
            camera.pan+=QPointF(2.*delta.x()/std::max(canvas->width(),1),-2.*delta.y()/std::max(canvas->height(),1));
            camera.pan.setX(std::clamp(camera.pan.x(),-2.,2.));camera.pan.setY(std::clamp(camera.pan.y(),-2.,2.));
        }
        cameraMoved();
        return true;
    }
    if(event->type()==QEvent::MouseButtonRelease){
        const auto* mouse=static_cast<QMouseEvent*>(event);
        const bool click=physicalDragAxis_<0 && drag_==Qt::LeftButton && QLineF(pressed_,mouse->position()).length()<4.;
        drag_=Qt::NoButton;
        physicalDragAxis_=-1;
        if(click && generation_==native_.generation()){
            const auto pick=rt4plot::pickSpectrum(display_,canvas->size(),mouse->position());
            if(pick){selectNative(int(pick->observation),int(pick->channel));emit nativeSelected(selectedEpoch_,selectedChannel_);}
        }
        return true;
    }
    if(event->type()==QEvent::UngrabMouse || event->type()==QEvent::Hide){
        drag_=Qt::NoButton;
        physicalDragAxis_=-1;
    }
    return false;
}
