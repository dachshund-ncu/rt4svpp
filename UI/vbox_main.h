#ifndef VBOX_MAIN_H
#define VBOX_MAIN_H

#include <QWidget>

class QToolButton;
class ViewTabBar;

class vbox_mainw : public QWidget
{
    Q_OBJECT

public:
    enum View { DynamicSpectrum, SingleSpectrum, RmsSection, LightCurve, Spectrum3D, NoView };

    explicit vbox_mainw(QWidget* parent);

    void setActiveView(View view);
    void darthMode(bool enabled);

signals:
    void viewRequested(View view);

private:
    ViewTabBar* tabs;
    QToolButton* quitButton;
};

#endif // VBOX_MAIN_H
