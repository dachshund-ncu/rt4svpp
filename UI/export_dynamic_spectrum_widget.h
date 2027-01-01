
#ifndef EXPORT_DYNAMIC_SPECTRUM_WIDGET_H
#define EXPORT_DYNAMIC_SPECTRUM_WIDGET_H

#include <QtGui>
#include <QPushButton>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QSpinBox>
#include <QLabel>
#include <QComboBox>
#include <QLineEdit>
#include <data/spectral_container.h>
#include <UI/custom_ui_elements.h>

class export_dynamic_spectrum_widget : public customPopupWidget
{
public:
    export_dynamic_spectrum_widget(
        QObject* parent = nullptr,
        const char* name = nullptr
    );

    // Buttons
    QPushButton* useViewport = new QPushButton(tr("Use current viewport"),this);
    QPushButton* make = new QPushButton(this);
    QPushButton* cancel = new QPushButton(this);

    QComboBox* mode = new QComboBox(this);
    QLineEdit* lower = new QLineEdit(this);
    QLineEdit* upper = new QLineEdit(this);
    QLabel* explanation = new QLabel(this);
    spectral_container::IntegrationSelection selection() const;

    // Channel and epoch selectors
    QSpinBox* startChannelSpinBox= new QSpinBox(this);
    QSpinBox* endChannelSpinBox = new QSpinBox(this);
    QSpinBox* startEpochSpinBox = new QSpinBox(this);
    QSpinBox* endEpochSpinBox = new QSpinBox(this);

private:
    void setUpWidgets(const char* name = nullptr);
};

#endif // EXPORT_DYNAMIC_SPECTRUM_WIDGET_H
