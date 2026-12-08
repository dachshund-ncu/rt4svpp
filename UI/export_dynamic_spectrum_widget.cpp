#include "export_dynamic_spectrum_widget.h"

#include <QFormLayout>
#include <limits>

export_dynamic_spectrum_widget::export_dynamic_spectrum_widget(QObject * parent, const char * name)
{
    this->setWindowTitle("Export file for dynamic spectrum");
    setUpWidgets(name);
}

void export_dynamic_spectrum_widget::setUpWidgets(const char* name)
{
    setVisible(false);
    for (QSpinBox* spin : {
             startChannelSpinBox, endChannelSpinBox, startEpochSpinBox, endEpochSpinBox}) {
        spin->setRange(1, std::numeric_limits<int>::max());
        spin->setValue(1);
    }

    auto* heading = new QLabel(name ? name : "", this);
    heading->setProperty("textRole", "title");
    heading->setWordWrap(true);

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(8);
    form->addRow(tr("Start channel"), startChannelSpinBox);
    form->addRow(tr("End channel"), endChannelSpinBox);
    form->addRow(tr("Start epoch"), startEpochSpinBox);
    form->addRow(tr("End epoch"), endEpochSpinBox);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    cancel->setText(tr("Cancel"));
    cancel->setProperty("buttonRole", "secondary");
    make->setText(tr("Export dynspec."));
    make->setProperty("buttonRole", "primary");
    buttons->addWidget(cancel);
    buttons->addWidget(make);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);
    layout->addWidget(heading);
    auto* explanation=new QLabel(tr("The rectangular export requires identical native velocity grids for the selected epochs."),this);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    layout->addLayout(form);
    layout->addLayout(buttons);
}
