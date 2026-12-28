#ifndef RMS_SELECTOR_H
#define RMS_SELECTOR_H

/*
 * Very simple class, that allows us to set up custom ranges for calculating observation RMS
 */

#include <QWidget>
#include <QGridLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QLabel>
#include <QComboBox>
#include "data/noise.h"
#include <array>
#include <UI/custom_ui_elements.h>

class rms_selector : public customPopupWidget
{
    Q_OBJECT
public:
    IntegralModel model() const { return static_cast<IntegralModel>(modelBox->currentIndex()); }
    void setModel(IntegralModel m) { modelBox->setCurrentIndex(static_cast<int>(m)); }
    QComboBox* modelBox = new QComboBox(this);
    explicit rms_selector(QWidget* parent = nullptr);
    // layout
    QGridLayout * grid = new QGridLayout(this);
    // buttons
    QPushButton * perform = new QPushButton(this);
    QPushButton * cancel = new QPushButton(this);
    // spin boxes
    QSpinBox * rmsRange1Start = new QSpinBox(this);
    QSpinBox * rmsRange1Stop = new QSpinBox(this);
    QSpinBox * rmsRange2Start = new QSpinBox(this);
    QSpinBox * rmsRange2Stop = new QSpinBox(this);
    // labels
    QLabel * rmsRange1 = new QLabel(this);
    QLabel * rmsRange2 = new QLabel(this);
    QLabel * arrow1 = new QLabel(this);
    QLabel * arrow2 = new QLabel(this);
    // methods
    void setUpWidgets();
    void setMaximumValues(int value);
    NoiseEstimator estimator() const;
    void setEstimator(NoiseEstimator estimator);
private:
    QComboBox* estimatorBox = new QComboBox(this);
public slots:
    void cancelSlot();
    void show();
    std::array<int, 4> getValuesFromBoxes();
    void setValuesOfBoxes(const std::array<int, 4>& values);
};

#endif // RMS_SELECTOR_H
