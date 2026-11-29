#ifndef CUSTOM_WIDGET_H
#define CUSTOM_WIDGET_H

#include <QWidget>

class custom_widget : public QWidget
{
    Q_OBJECT
public:
    explicit custom_widget(){
        setAttribute(Qt::WA_StyledBackground);
        setProperty("appSurface", "panel");
    };

signals:

};

#endif // CUSTOM_WIDGET_H
