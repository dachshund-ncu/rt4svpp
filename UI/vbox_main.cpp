#include "vbox_main.h"
#include "action_icon.h"

#include <QApplication>
#include <QKeyEvent>
#include <QSignalBlocker>
#include <QStyleOptionFocusRect>
#include <QStyleOptionTab>
#include <QStylePainter>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

class ViewTabBar final : public QTabBar
{
public:
    using QTabBar::QTabBar;

protected:
    QSize tabSizeHint(int) const override
    {
        return iconSize() + QSize(24, 24);
    }

    void paintEvent(QPaintEvent*) override
    {
        QStylePainter painter(this);
        for (int index = 0; index < count(); ++index) {
            if (!isTabVisible(index))
                continue;
            QStyleOptionTab option;
            initStyleOption(&option, index);
            painter.drawControl(QStyle::CE_TabBarTabShape, option);

            // Keep the view icons upright in the vertical tab bar.
            const QRect iconRect = QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter,
                                                       iconSize(), option.rect);
            const bool selected = option.state.testFlag(QStyle::State_Selected);
            option.icon.paint(&painter, iconRect, Qt::AlignCenter,
                              selected ? QIcon::Selected : QIcon::Normal,
                              selected ? QIcon::On : QIcon::Off);
            if (selected && option.state.testFlag(QStyle::State_HasFocus)) {
                QStyleOptionFocusRect focus;
                focus.initFrom(this);
                focus.rect = iconRect.adjusted(-4, -4, 4, 4);
                painter.drawPrimitive(QStyle::PE_FrameFocusRect, focus);
            }
        }
    }

    bool event(QEvent* event) override
    {
        // The Dynamic Spectrum also uses the arrow keys as window shortcuts.
        if (event->type() == QEvent::ShortcutOverride) {
            const auto* key = static_cast<QKeyEvent*>(event);
            if (key->modifiers() == Qt::NoModifier &&
                (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down ||
                 key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
                event->accept();
                return true;
            }
        }
        return QTabBar::event(event);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        const int key = event->key();
        if (event->modifiers() != Qt::NoModifier || (key != Qt::Key_Up && key != Qt::Key_Down)) {
            QTabBar::keyPressEvent(event);
            return;
        }
        const int first = vbox_mainw::DynamicSpectrum;
        const int last = vbox_mainw::NoView - 1;
        const int current = currentIndex();
        const int next = current == vbox_mainw::NoView
            ? (key == Qt::Key_Down ? first : last)
            : qBound(first, current + (key == Qt::Key_Down ? 1 : -1), last);
        setCurrentIndex(next);
        event->accept();
    }
};

vbox_mainw::vbox_mainw(QWidget* parent)
    : QWidget(parent)
    , tabs(new ViewTabBar(this))
    , quitButton(new QToolButton(this))
{
    tabs->setObjectName("viewTabs");
    tabs->setShape(QTabBar::RoundedWest);
    tabs->setDrawBase(false);
    tabs->setExpanding(false);
    tabs->setUsesScrollButtons(false);
    tabs->setIconSize(QSize(25, 25));
    tabs->setFocusPolicy(Qt::TabFocus);

    const QString names[] = {tr("Dynamic spectrum"), tr("Single spectrum"), tr("Light curve"),
                             tr("3D Spectrum"), tr("RMS section")};
    for (const auto& name : names) {
        const int index = tabs->addTab(QString());
        tabs->setAccessibleTabName(index, name);
        tabs->setTabToolTip(index, name);
    }

    // QTabBar needs a current index even when the workspace is empty.
    tabs->addTab(QString());
    tabs->setTabVisible(NoView, false);
    setActiveView(NoView);

    quitButton->setToolTip(tr("Exit the program"));
    quitButton->setAccessibleName(tr("Exit"));
    quitButton->setIconSize(QSize(25, 25));
    quitButton->setFocusPolicy(Qt::TabFocus);
    darthMode(true);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs);
    layout->addStretch();
    layout->addWidget(quitButton, 0, Qt::AlignHCenter);

    connect(tabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= DynamicSpectrum && index < NoView)
            emit viewRequested(static_cast<View>(index));
    });
    connect(tabs, &QTabBar::tabBarClicked, this, [this](int index) {
        if (index == DynamicSpectrum && index == tabs->currentIndex())
            emit viewRequested(DynamicSpectrum);
    });
    connect(quitButton, &QToolButton::clicked, qApp, &QCoreApplication::quit, Qt::QueuedConnection);
}

void vbox_mainw::setActiveView(View view)
{
    const QSignalBlocker blocker(tabs);
    tabs->setCurrentIndex(view);
}

void vbox_mainw::darthMode(bool enabled)
{
    // Match the primary accents in material.qss and light.qss.
    const QColor accent(enabled ? "#C2185B" : "#8E3D61");
    tabs->setTabIcon(DynamicSpectrum, actionIcon("grid-3x3", enabled, accent));
    tabs->setTabIcon(SingleSpectrum, actionIcon("chart-line", enabled, accent));
    tabs->setTabIcon(RmsSection, actionIcon("chart-scatter", enabled, accent));
    tabs->setTabIcon(LightCurve, actionIcon("chart-no-axes-combined", enabled, accent));
    tabs->setTabIcon(Spectrum3D, actionIcon("box", enabled, accent));
    quitButton->setIcon(actionIcon("log-out", enabled));
}
