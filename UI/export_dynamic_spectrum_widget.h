
#ifndef EXPORT_DYNAMIC_SPECTRUM_WIDGET_H
#define EXPORT_DYNAMIC_SPECTRUM_WIDGET_H

#include <QtGui>
#include <QPushButton>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QSpinBox>
#include <QLabel>
#include <UI/custom_ui_elements.h>

class export_dynamic_spectrum_widget : public customPopupWidget
{
public:
    export_dynamic_spectrum_widget(
        QObject* parent = nullptr,
        const char* name = nullptr
    );

    // Buttons
    QPushButton* make = new QPushButton(this);
    QPushButton* cancel = new QPushButton(this);

    // Layouts
    QVBoxLayout* layout = new QVBoxLayout(this);
    QHBoxLayout* startChannelLayout = new QHBoxLayout();
    QHBoxLayout* endChannelLayout = new QHBoxLayout();
    QHBoxLayout* startEpochLayout = new QHBoxLayout();
    QHBoxLayout* endEpochlayout = new QHBoxLayout();
    QHBoxLayout* buttonsLayout = new QHBoxLayout();

    // Channel and epoch selectors
    QSpinBox* startChannelSpinBox= new QSpinBox(this);
    QSpinBox* endChannelSpinBox = new QSpinBox(this);
    QSpinBox* startEpochSpinBox = new QSpinBox(this);
    QSpinBox* endEpochSpinBox = new QSpinBox(this);

    // Labels
    QLabel* widgetLabel = new QLabel(this);
    QLabel* startChannelLabel = new QLabel(this);
    QLabel* endChannelLabel = new QLabel(this);
    QLabel* startEpochLabel = new QLabel(this);
    QLabel* endEpochLabel = new QLabel(this);

private:
    void setUpWidgets(const char* name = nullptr);
};

#endif // EXPORT_DYNAMIC_SPECTRUM_WIDGET_H
