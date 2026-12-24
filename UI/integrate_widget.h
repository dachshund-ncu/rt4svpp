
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
#include "data/light_curve.h"
#include <QCheckBox>
#include <QComboBox>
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

    // Channel selectors
    QSpinBox* startingChannelInt = new QSpinBox(this);
    QSpinBox* endingChannelInt = new QSpinBox(this);

private:
    void setUpWidget(const char* name = nullptr);
};

class ProfileControls : public QWidget
{
public:
    explicit ProfileControls(QWidget* parent);
    void reset(int count, Polarization pol);
    std::vector<light_curve::Kind> selected() const;
    QComboBox* polarization;
    QSpinBox *first, *last;
    QPushButton* add;
    QLabel* status;
private:
    std::vector<std::pair<light_curve::Kind,QCheckBox*>> fields_;
    void refresh();
};

#endif // INTEGRATE_WIDGET_H
