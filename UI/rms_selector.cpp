#include "rms_selector.h"

rms_selector::rms_selector(QWidget* parent) : customPopupWidget(parent)
{
    setWindowFlag(Qt::Window);
    this->setWindowTitle("Noise estimation");
    this->setVisible(false);
    setUpWidgets();
}

void rms_selector::setUpWidgets()
{
    perform->setText("Apply");
    perform->setProperty("buttonRole", "primary");
    cancel->setText("Cancel");
    cancel->setProperty("buttonRole", "secondary");

    grid->setContentsMargins(20, 16, 20, 16);
    grid->setSpacing(8);

    rmsRange1->setText("Window 1");
    rmsRange2->setText("Window 2");
    arrow1->setText("->");
    arrow2->setText("->");

    grid->addWidget(rmsRange1, 0, 0);
    grid->addWidget(rmsRange1Start, 0, 1);
    grid->addWidget(arrow1, 0, 2);
    grid->addWidget(rmsRange1Stop, 0, 3);

    grid->addWidget(rmsRange2, 1, 0);
    grid->addWidget(rmsRange2Start, 1, 1);
    grid->addWidget(arrow2, 1, 2);
    grid->addWidget(rmsRange2Stop, 1, 3);

    estimatorBox->setAccessibleName(tr("Noise estimator"));
    estimatorBox->addItem(tr("3 sigma clipped pooled noise"), static_cast<int>(NoiseEstimator::Clipped));
    estimatorBox->addItem(tr("Pooled noise standard deviation"), static_cast<int>(NoiseEstimator::Pooled));
    estimatorBox->addItem(tr("Legacy RMS about zero"), static_cast<int>(NoiseEstimator::LegacyRms));
    grid->addWidget(new QLabel(tr("Estimator"), this), 2, 0);
    grid->addWidget(estimatorBox, 2, 1, 1, 3);
    modelBox->addItems({tr("Auto"), tr("Independent"), tr("Hanning ×1")});
    modelBox->setAccessibleName(tr("Integrated uncertainty"));
    modelBox->setToolTip(tr("Auto uses confirmed full-rate Hanning, including native historical RT4 and AVR. Hanning assumes one pass for missing history. Conflicts always use independent weights."));
    grid->addWidget(new QLabel(tr("Integral errors"), this), 3, 0);
    grid->addWidget(modelBox, 3, 1, 1, 3);
    grid->addWidget(cancel, 4, 0, 1, 2);
    grid->addWidget(perform, 4, 2, 1, 2);

    rmsRange1Start->setMaximum(9999999);
    rmsRange1Start->setMinimum(1);
    rmsRange1Stop->setMaximum(9999999);
    rmsRange1Stop->setMinimum(1);

    rmsRange2Start->setMaximum(9999999);
    rmsRange2Start->setMinimum(1);
    rmsRange2Stop->setMaximum(9999999);
    rmsRange2Stop->setMinimum(1);

    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 6);
    grid->setColumnStretch(2, 1);
    grid->setColumnStretch(3, 6);
    QObject::connect(cancel, SIGNAL(clicked()), this, SLOT(cancelSlot()));
}

void rms_selector::cancelSlot()
{
    this->setVisible(false);
}

void rms_selector::show()
{
    this->setVisible(true);
}

std::array<int, 4> rms_selector::getValuesFromBoxes()
{
    return {rmsRange1Start->value(), rmsRange1Stop->value(),
            rmsRange2Start->value(), rmsRange2Stop->value()};
}

void rms_selector::setValuesOfBoxes(const std::array<int, 4>& values)
{
    rmsRange1Start->setValue(values[0]);
    rmsRange1Stop->setValue(values[1]);
    rmsRange2Start->setValue(values[2]);
    rmsRange2Stop->setValue(values[3]);
}

NoiseEstimator rms_selector::estimator() const
{
    return static_cast<NoiseEstimator>(estimatorBox->currentData().toInt());
}

void rms_selector::setEstimator(NoiseEstimator estimator)
{
    estimatorBox->setCurrentIndex(estimatorBox->findData(static_cast<int>(estimator)));
}

void rms_selector::setMaximumValues(int value)
{
    rmsRange1Start->setMaximum(value);
    rmsRange1Stop->setMaximum(value);
    rmsRange2Start->setMaximum(value);
    rmsRange2Stop->setMaximum(value);
}
