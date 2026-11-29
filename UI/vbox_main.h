#ifndef VBOX_MAIN_H
#define VBOX_MAIN_H

#include <QAction>
#include <QCheckBox>
#include <QToolBar>
#include <QToolButton>

class body;

class vbox_mainw : public QToolBar
{
public:
    explicit vbox_mainw(body* parent);

    QToolButton* DynamicSpectrum;
    QToolButton* SingleSpectrum;
    QToolButton* RMSSection;
    QCheckBox* DarthMode = new QCheckBox("Darth Mode", this);

    void darthMode(bool enabled);

private:
    QAction* Quit = new QAction(this);

    void setLightMode();
    void setDarkMode();
};

#endif // VBOX_MAIN_H
