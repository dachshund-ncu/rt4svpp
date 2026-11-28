
#ifndef INTEGRATE_WIDGET_H
#define INTEGRATE_WIDGET_H

#include <iostream>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSpinBox>
#include <vector>
#include <string>
#include <QtGui>
#include <data/spectral_container.h>
#include <UI/custom_ui_elements.h>

class integrate_widget : public customPopupWidget
{
public:
    integrate_widget(
        QObject* parent = nullptr,
        const char* name = nullptr,
        const char* window_title = nullptr
    );

    // Buttons
    QPushButton* make = new QPushButton(this);
    QPushButton* cancel = new QPushButton(this);

    // Layouts
    QVBoxLayout* Layout = new QVBoxLayout(this);
    QHBoxLayout* startChannels = new QHBoxLayout();
    QHBoxLayout* endChannels = new QHBoxLayout();
    QHBoxLayout* buttonsLayout = new QHBoxLayout();

    // Channel selectors
    QSpinBox* startingChannelInt = new QSpinBox(this);
    QSpinBox* endingChannelInt = new QSpinBox(this);

    // Labels
    QLabel* sectionLabel = new QLabel(this);
    QLabel* startChannelLabel = new QLabel(this);
    QLabel* endChannelLabel = new QLabel(this);

private:
    void setUpWidget(const char* name = nullptr);
};

#endif // INTEGRATE_WIDGET_H
