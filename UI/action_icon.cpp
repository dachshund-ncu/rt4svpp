#include "action_icon.h"

#include <QFile>
#include <QIconEngine>
#include <QPainter>
#include <QSvgRenderer>

namespace {

QByteArray withColor(QByteArray svg, const QByteArray& color)
{
    return svg.replace("currentColor", color);
}

class ActionIconEngine final : public QIconEngine
{
public:
    ActionIconEngine(const QByteArray& svg, bool darkMode, const QColor& selectedColor)
        : svg_(svg),
          darkMode_(darkMode),
          selectedColor_(selectedColor),
          normal_(withColor(svg, darkMode ? "#F5EFF3" : "#34252D")),
          disabled_(withColor(svg, darkMode ? "#8B8B8B" : "#74686D"))
    {
        if (selectedColor_.isValid())
            selected_.load(withColor(svg, selectedColor_.name().toLatin1()));
    }

    QIconEngine* clone() const override
    {
        return new ActionIconEngine(svg_, darkMode_, selectedColor_);
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override
    {
        if (mode == QIcon::Disabled)
            disabled_.render(painter, rect);
        else if (mode == QIcon::Selected && selected_.isValid())
            selected_.render(painter, rect);
        else
            normal_.render(painter, rect);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), size), mode, state);
        painter.end();
        return result;
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        // Qt switched this argument from physical to logical pixels in 6.8.
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        auto result = pixmap(size * scale, mode, state);
#else
        auto result = pixmap(size, mode, state);
#endif
        result.setDevicePixelRatio(scale);
        return result;
    }

private:
    QByteArray svg_;
    bool darkMode_;
    QColor selectedColor_;
    QSvgRenderer normal_;
    QSvgRenderer disabled_;
    QSvgRenderer selected_;
};

} // namespace

QIcon actionIcon(const char* name, bool darkMode, const QColor& selectedColor)
{
    QFile file(QStringLiteral(":/images/lucide/%1.svg").arg(QString::fromLatin1(name)));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QIcon(new ActionIconEngine(file.readAll(), darkMode, selectedColor));
}
