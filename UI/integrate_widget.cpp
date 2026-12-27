
#include "integrate_widget.h"

#include <QFormLayout>

#include <limits>

integrate_widget::integrate_widget(
    QObject* parent,
    const char* name,
    const char* window_title
)
{
    if (window_title)
        setWindowTitle(window_title);

    setUpWidget(name);
}

void integrate_widget::setUpWidget(const char* name)
{
    setVisible(false);
    for (QSpinBox* spin : {startingChannelInt, endingChannelInt}) {
        spin->setRange(1, std::numeric_limits<int>::max());
        spin->setValue(1);
    }

    auto* heading = new QLabel(name ? name : "", this);
    heading->setProperty("textRole", "title");
    heading->setWordWrap(true);

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(8);
    form->addRow(tr("Start"), startingChannelInt);
    form->addRow(tr("End"), endingChannelInt);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    cancel->setText(tr("Cancel"));
    cancel->setProperty("buttonRole", "secondary");
    make->setText(tr("Go"));
    make->setProperty("buttonRole", "primary");
    buttons->addWidget(cancel);
    buttons->addWidget(make);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);
    layout->addWidget(heading);
    layout->addLayout(form);
    layout->addLayout(buttons);
}

ProfileControls::ProfileControls(QWidget* parent) : QWidget(parent)
{
    using light_curve::Kind;
    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->setVerticalSpacing(8);
    layout->setHorizontalSpacing(10);
    int index=0;
    for (auto kind : {Kind::VelocityIntegral,Kind::VelocityCentroid,Kind::Fwhm,Kind::PeakVelocity}) {
        const auto& observable=light_curve::describe(kind);
        auto* box=new QCheckBox(QString::fromUtf8(observable.title),this);
        box->setObjectName(observable.id);
        fields_.push_back({kind,box});
        layout->addWidget(box,index/2,index%2);
        connect(box,&QCheckBox::toggled,this,&ProfileControls::refresh);
        ++index;
    }
    polarization=new QComboBox(this);
    polarization->addItems({"I","V","LHC","RHC"});
    polarization->setObjectName("profilePolarization");
    polarization->setAccessibleName(tr("Polarization"));
    layout->addWidget(new QLabel(tr("Polarization"),this),2,0);
    layout->addWidget(polarization,2,1);
    first=new QSpinBox(this);
    last=new QSpinBox(this);
    first->setObjectName("profileFirstEpoch");
    last->setObjectName("profileLastEpoch");
    first->setAccessibleName(tr("First observation"));
    last->setAccessibleName(tr("Last observation"));
    auto* interval=new QHBoxLayout;
    interval->setSpacing(6);
    interval->addWidget(first);
    interval->addWidget(new QLabel(tr("to"),this));
    interval->addWidget(last);
    layout->addWidget(new QLabel(tr("Observations"),this),3,0);
    layout->addLayout(interval,3,1);
    for (auto* spin : {first,last})
        connect(spin,qOverload<int>(&QSpinBox::valueChanged),this,&ProfileControls::refresh);
    auto* warning=new QLabel(tr("Emission profiles require a positive native peak ≥ 5 RMS. One channel suffices for detection. Stokes V retains signed diagnostics. Missing RMS leaves profile velocities and widths undefined. Blends can shift these measurements."),this);
    warning->setWordWrap(true);
    warning->setMinimumHeight(3*warning->fontMetrics().lineSpacing());
    warning->setProperty("textRole","secondary");
    layout->addWidget(warning,4,0,1,2);
    add=new QPushButton(tr("Add to Light Curve"),this);
    add->setObjectName("collectProfiles");
    add->setProperty("buttonRole","primary");
    layout->addWidget(add,5,0,1,2);
    status=new QLabel(this);
    status->setMinimumHeight(status->fontMetrics().lineSpacing());
    status->setWordWrap(true);
    layout->addWidget(status,6,0,1,2);
}

void ProfileControls::reset(int count, Polarization pol)
{
    for (const auto& field : fields_) field.second->setChecked(field.first==light_curve::Kind::VelocityIntegral);
    polarization->setCurrentIndex(pol);
    for (auto* spin : {first,last}) spin->setRange(1,count);
    first->setValue(1);
    last->setValue(count);
    status->clear();
    refresh();
}

std::vector<light_curve::Kind> ProfileControls::selected() const
{
    std::vector<light_curve::Kind> kinds;
    for (const auto& field : fields_) if (field.second->isChecked()) kinds.push_back(field.first);
    return kinds;
}

void ProfileControls::refresh()
{
    add->setEnabled(!selected().empty() && first->value()<=last->value());
    add->setToolTip(first->value()>last->value() ? tr("Choose an ordered observation range.") :
        selected().empty() ? tr("Choose at least one observable.") : tr("Collect without writing files."));
}
