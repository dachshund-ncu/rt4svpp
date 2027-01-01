
#include "integrate_widget.h"
#include "mjd_display.h"

#include <QFormLayout>
#include <QDialogButtonBox>
#include <QLineEdit>
#include "heat_map_widget.h"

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

CurveTimeRange::CurveTimeRange(heat_map_widget* map, QWidget* parent)
    : QWidget(parent), map_(map), mode_(new QComboBox(this)), start_(new QLineEdit(this)),
      end_(new QLineEdit(this)), summary_(new QLabel(this))
{
    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(0,0,0,0);
    mode_->setObjectName("curveTimeMode");
    mode_->setAccessibleName(tr("Time range"));
    mode_->addItems({tr("Current viewport"), tr("Full time range"), tr("Custom range")});
    mode_->setCurrentIndex(1);
    layout->addWidget(mode_,0,0);
    start_->setObjectName("curveStartMjd");
    end_->setObjectName("curveEndMjd");
    start_->setPlaceholderText(tr("Start MJD UTC"));
    end_->setPlaceholderText(tr("End MJD UTC"));
    for (auto* edit : {start_,end_}) {
        edit->setAccessibleName(edit->placeholderText());
        edit->setToolTip(edit->placeholderText()+tr(" (inclusive)"));
        layout->addWidget(edit,0,edit==start_ ? 1 : 2);
        connect(edit,&QLineEdit::textChanged,this,&CurveTimeRange::refresh);
    }
    summary_->setObjectName("curveTimeSummary");
    summary_->setWordWrap(true);
    layout->addWidget(summary_,1,0,1,3);
    connect(mode_,&QComboBox::currentIndexChanged,this,&CurveTimeRange::refresh);
    auto updateViewport = [this] { if (mode_->currentIndex()==0) refresh(); };
    connect(map_,&heat_map_widget::physicalViewportChanged,this,updateViewport);
    connect(map_,&heat_map_widget::gapConfigurationChanged,this,updateViewport);
    refresh();
}

void CurveTimeRange::reset()
{
    const auto& rows = map_->dataTable->observations();
    mode_->setCurrentIndex(1);
    if (!rows.empty()) {
        start_->setText(mjd_display::exact(rows.front().mjd));
        end_->setText(mjd_display::exact(rows.back().mjd));
    }
    refresh();
}

std::optional<CurveTimeRange::Epochs> CurveTimeRange::selection(QString* error) const
{
    auto invalid = [error](QString reason) {
        if (error) *error = reason;
        return std::nullopt;
    };
    const auto& rows = map_->dataTable->observations();
    if (rows.empty()) return invalid(tr("Load observations first."));
    const auto begin = rows.begin();
    auto first = begin, end = rows.end();
    if (mode_->currentIndex()==0) {
        const auto axis = map_->physicalViewport()[1];
        const auto& view = map_->nativeView();
        if (view.size()!=rows.size()) return invalid(tr("Dynamic Spectrum is unavailable."));
        // Use the same positive cell overlap and masked gaps as map statistics.
        // Expand distinct boundary timestamps back to all original rows below.
        const auto& coverage = view.temporalCoverage();
        const auto [a,b] = coverage.overlapping({axis.lower,axis.upper});
        if (a==b) return invalid(tr("No observations in this viewport."));
        first = std::lower_bound(begin,end,coverage.centers()[a],[](const auto& row,double t){ return row.mjd<t; });
        end = std::upper_bound(first,end,coverage.centers()[b-1],[](double t,const auto& row){ return t<row.mjd; });
    } else if (mode_->currentIndex()==2) {
        bool a=false, b=false;
        const double low=start_->text().toDouble(&a), high=end_->text().toDouble(&b);
        if (!a || !b || !std::isfinite(low) || !std::isfinite(high))
            return invalid(tr("Enter two finite MJD UTC values."));
        if (low>high) return invalid(tr("Start MJD must not exceed end MJD."));
        first = std::lower_bound(begin,end,low,[](const auto& row,double t){ return row.mjd<t; });
        end = std::upper_bound(first,end,high,[](double t,const auto& row){ return t<row.mjd; });
    }

    if (first==end) return invalid(tr("No observations in this time range."));
    return Epochs{int(first-begin)+1,int(end-begin)};
}

void CurveTimeRange::refresh()
{
    for (auto* edit : {start_,end_}) edit->setEnabled(mode_->currentIndex()==2);
    QString text;
    auto range = selection(&text);
    if (range) {
        const auto& data = *map_->dataTable;
        const auto first=data.observation(range->first-1).mjd;
        const auto last=data.observation(range->last-1).mjd;
        auto summary = [&](bool detailed) {
            return tr("MJD UTC %1 · %2 obs. (rows %3–%4)")
                .arg(mjd_display::range(first,last,detailed))
                .arg(range->last-range->first+1).arg(range->first).arg(range->last);
        };
        text=summary(false);
        summary_->setToolTip(summary(true));
    } else summary_->setToolTip({});
    summary_->setText(text);
    emit validityChanged(range.has_value());
}

std::optional<CurveTimeRange::Epochs> CurveTimeRange::choose(heat_map_widget* map, QWidget* parent, const QString& title)
{
    QDialog dialog(parent);
    dialog.setObjectName("curveTimeDialog");
    dialog.setWindowTitle(title);
    auto* layout = new QVBoxLayout(&dialog);
    auto* time = new CurveTimeRange(map,&dialog);
    layout->addWidget(time);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);
    layout->addWidget(buttons);
    connect(time,&CurveTimeRange::validityChanged,buttons->button(QDialogButtonBox::Ok),&QPushButton::setEnabled);
    time->reset();
    connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    return dialog.exec()==QDialog::Accepted ? time->selection() : std::nullopt;
}

ProfileControls::ProfileControls(CurveTimeRange* range, QWidget* parent) : QWidget(parent), time(range)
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
    connect(time,&CurveTimeRange::validityChanged,this,&ProfileControls::refresh);

    auto* warning=new QLabel(tr("Emission profiles require a positive native peak ≥ 5 RMS. One channel suffices for detection. Stokes V retains signed diagnostics. Missing RMS leaves profile velocities and widths undefined. Blends can shift these measurements."),this);
    warning->setWordWrap(true);
    warning->setMinimumHeight(5*warning->fontMetrics().lineSpacing());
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

void ProfileControls::reset(Polarization pol)
{
    for (const auto& field : fields_) field.second->setChecked(field.first==light_curve::Kind::VelocityIntegral);
    polarization->setCurrentIndex(pol);
    time->reset();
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
    add->setEnabled(!selected().empty() && time->selection().has_value());
    add->setToolTip(!time->selection() ? tr("Choose a valid time range.") :
        selected().empty() ? tr("Choose at least one observable.") : tr("Collect without writing files."));
}
