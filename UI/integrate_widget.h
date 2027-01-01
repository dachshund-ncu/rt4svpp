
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

class heat_map_widget;
class CurveTimeRange : public QWidget
{
    Q_OBJECT
public:
    using Epochs = spectral_container::EpochRange;
    CurveTimeRange(heat_map_widget* map, QWidget* parent);
    void reset();
    std::optional<Epochs> selection(QString* error = nullptr) const;
    static std::optional<Epochs> choose(heat_map_widget* map, QWidget* parent, const QString& title);
signals:
    void validityChanged(bool valid);
private:
    void refresh();
    heat_map_widget* map_;
    QComboBox* mode_;
    QLineEdit *start_, *end_;
    QLabel* summary_;
};

class ProfileControls : public QWidget
{
public:
    ProfileControls(CurveTimeRange* time, QWidget* parent);
    void reset(Polarization pol);
    std::vector<light_curve::Kind> selected() const;
    QComboBox* polarization;
    CurveTimeRange* time;
    QPushButton* add;
    QLabel* status;
private:
    void refresh();
    std::vector<std::pair<light_curve::Kind,QCheckBox*>> fields_;
};

#endif // INTEGRATE_WIDGET_H
