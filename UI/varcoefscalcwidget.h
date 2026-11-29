
#ifndef VARCOEFSCALCWIDGET_H
#define VARCOEFSCALCWIDGET_H

#include <QWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <UI/custom_ui_elements.h>

class varCoefsCalcWidget : public customPopupWidget
{
    Q_OBJECT

public:
    varCoefsCalcWidget(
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
    QHBoxLayout* calibrationLayout = new QHBoxLayout();

    // Numeric inputs
    QSpinBox* startingChannelInt = new QSpinBox(this);
    QSpinBox* endingChannelInt = new QSpinBox(this);
    QDoubleSpinBox* relativeErrorBox = new QDoubleSpinBox(this);

    // Labels
    QLabel* sectionLabel = new QLabel(this);
    QLabel* startChannelLabel = new QLabel(this);
    QLabel* endChannelLabel = new QLabel(this);
    QLabel* relativeCalibrationLabel = new QLabel(this);

private:
    void setUpWidget(const char* name = nullptr);
};

#endif // VARCOEFSCALCWIDGET_H