#include "vbox_main.h"
#include "body.h"

namespace {
class ViewButton final : public QToolButton
{
public:
    ViewButton(const QString& name, const QSize& iconSize, QWidget* parent)
        : QToolButton(parent)
    {
        setAccessibleName(name);
        setToolTip(name);
        setIconSize(iconSize);
        setToolButtonStyle(Qt::ToolButtonIconOnly);
        setFocusPolicy(Qt::TabFocus);
        setCheckable(true);
    }

private:
    // Clicking requests a view. The controller updates the selection once it displays it.
    void nextCheckState() override {}
};
} // namespace

vbox_mainw::vbox_mainw(body* parent)
    : QToolBar(parent)
    , DynamicSpectrum(new ViewButton(tr("Dynamic spectrum"), QSize(25, 25), this))
    , SingleSpectrum(new ViewButton(tr("Single spectrum"), QSize(25, 25), this))
    , RMSSection(new ViewButton(tr("RMS section"), QSize(25, 25), this))
{
    setObjectName("viewNavigation");
    setOrientation(Qt::Vertical);
    setIconSize(QSize(25, 25));
    setDarkMode();

    addWidget(DynamicSpectrum);
    addWidget(SingleSpectrum);
    addWidget(RMSSection);
    addWidget(new spacer());
    Quit->setText(tr("Exit"));
    Quit->setToolTip(tr("Exit the program"));
    addAction(Quit);
    widgetForAction(Quit)->setFocusPolicy(Qt::TabFocus);

    DarthMode->setChecked(true);
    DarthMode->hide();

    connect(DynamicSpectrum, &QToolButton::clicked, parent, &body::display_dynamic_spectrum);
    connect(SingleSpectrum, &QToolButton::clicked, parent, &body::display_single_spectrum);
    connect(RMSSection, &QToolButton::clicked, parent, &body::open_rms_section_slot);
    connect(Quit, &QAction::triggered, qApp, &QCoreApplication::quit, Qt::QueuedConnection);
}

void vbox_mainw::setDarkMode()
{
    RMSSection->setIcon(QIcon(":/images/openRmsSection.svg"));
    SingleSpectrum->setIcon(QIcon(":/images/openSingleSpecIcon.svg"));
    DynamicSpectrum->setIcon(QIcon(":/images/openDynSpecIcon.svg"));
    Quit->setIcon(QIcon(":/images/exitIcon.svg"));
}

void vbox_mainw::setLightMode()
{
    RMSSection->setIcon(QIcon(":/images/openRmsSection_black.svg"));
    SingleSpectrum->setIcon(QIcon(":/images/openSingleSpecIcon_black.svg"));
    DynamicSpectrum->setIcon(QIcon(":/images/openDynSpecIcon_black.svg"));
    Quit->setIcon(QIcon(":/images/exitIcon_black.svg"));
}

void vbox_mainw::darthMode(bool enabled)
{
    if (enabled)
        setDarkMode();
    else
        setLightMode();
}
