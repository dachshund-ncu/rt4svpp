#include "varcoefscalcwidget.h"

#include <QFormLayout>
#include <limits>

varCoefsCalcWidget::varCoefsCalcWidget(QObject * parent, const char * name, const char * window_title)
{
    this->setWindowTitle(window_title);
    setUpWidget(name);
}

void varCoefsCalcWidget::setUpWidget(const char* name)
{
    setVisible(false);
    for (QSpinBox* spin : {startingChannelInt, endingChannelInt}) {
        spin->setRange(1, std::numeric_limits<int>::max());
        spin->setValue(1);
    }

    relativeErrorBox->setRange(0.0, std::numeric_limits<double>::max());
    relativeErrorBox->setDecimals(6);
    relativeErrorBox->setSingleStep(0.01);
    relativeErrorBox->setValue(0.1);
    relativeErrorBox->setMaximumWidth(150);
    relativeErrorBox->setToolTip("Relative calibration uncertainty. Enter 0.1 for 10%.");

    auto* heading = new QLabel(name ? name : "", this);
    heading->setProperty("textRole", "title");
    heading->setWordWrap(true);

    auto* form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(8);
    form->addRow(tr("Start"), startingChannelInt);
    form->addRow(tr("End"), endingChannelInt);
    form->addRow(tr("Cal. error (fraction)"), relativeErrorBox);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    cancel->setText(tr("Cancel"));
    cancel->setProperty("buttonRole", "secondary");
    make->setText(tr("Go"));
    make->setProperty("buttonRole", "primary");
    buttons->addWidget(cancel);
    buttons->addWidget(make);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);
    layout->addWidget(heading);
    layout->addLayout(form);
    layout->addLayout(buttons);
}
