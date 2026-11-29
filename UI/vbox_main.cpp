#include "vbox_main.h"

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

    void setActiveIconColor(const QColor& color)
    {
        activeIconColor = color;
        update();
    }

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
            if (option.state.testFlag(QStyle::State_Selected)) {
                QPixmap icon = option.icon.pixmap(iconSize(), devicePixelRatioF());
                if (!icon.isNull()) {
                    QPainter tint(&icon);
                    tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
                    tint.fillRect(QRectF(QPointF(), icon.deviceIndependentSize()), activeIconColor);
                    tint.end();
                    const QRect tintedRect = QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter,
                                                                 icon.deviceIndependentSize().toSize(), iconRect);
                    painter.drawPixmap(tintedRect.topLeft(), icon);
                }
                if (option.state.testFlag(QStyle::State_HasFocus)) {
                    QStyleOptionFocusRect focus;
                    focus.initFrom(this);
                    focus.rect = iconRect.adjusted(-4, -4, 4, 4);
                    painter.drawPrimitive(QStyle::PE_FrameFocusRect, focus);
                }
            } else {
                option.icon.paint(&painter, iconRect, Qt::AlignCenter);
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
        const int last = vbox_mainw::RmsSection;
        const int current = currentIndex();
        const int next = current == vbox_mainw::NoView
            ? (key == Qt::Key_Down ? first : last)
            : qBound(first, current + (key == Qt::Key_Down ? 1 : -1), last);
        setCurrentIndex(next);
        event->accept();
    }

private:
    QColor activeIconColor;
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

    const QString names[] = {tr("Dynamic spectrum"), tr("Single spectrum"), tr("RMS section")};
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
    tabs->setActiveIconColor(QColor(enabled ? "#C2185B" : "#8E3D61"));
    tabs->setTabIcon(DynamicSpectrum, QIcon(enabled ? ":/images/openDynSpecIcon.svg" : ":/images/openDynSpecIcon_black.svg"));
    tabs->setTabIcon(SingleSpectrum, QIcon(enabled ? ":/images/openSingleSpecIcon.svg" : ":/images/openSingleSpecIcon_black.svg"));
    tabs->setTabIcon(RmsSection, QIcon(enabled ? ":/images/openRmsSection.svg" : ":/images/openRmsSection_black.svg"));
    quitButton->setIcon(QIcon(enabled ? ":/images/exitIcon.svg" : ":/images/exitIcon_black.svg"));
}
