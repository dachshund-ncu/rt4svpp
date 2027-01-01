#include "export_dynamic_spectrum_widget.h"

#include <QFormLayout>
#include <limits>
#include <cmath>

export_dynamic_spectrum_widget::export_dynamic_spectrum_widget(QObject * parent, const char * name)
{
    setParent(qobject_cast<QWidget*>(parent), Qt::Window);
    setWindowTitle(tr("Export dynamic spectrum"));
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
    mode->addItems({tr("Velocity bounds (km/s)"), tr("Full native velocity range"),
                    tr("Legacy channels (matching grids)")});
    lower->setObjectName("dynamicExportLower");
    upper->setObjectName("dynamicExportUpper");
    form->addRow(tr("Selection"), mode);
    form->addRow(tr("Lower (km/s)"), lower);
    form->addRow(tr("Upper (km/s)"), upper);
    form->addRow(tr("Start channel"), startChannelSpinBox);
    form->addRow(tr("End channel"), endChannelSpinBox);
    form->addRow(tr("Start epoch"), startEpochSpinBox);
    form->addRow(tr("End epoch"), endEpochSpinBox);
    form->addRow(useViewport);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    cancel->setText(tr("Cancel"));
    cancel->setProperty("buttonRole", "secondary");
    make->setText(tr("Export"));
    make->setProperty("buttonRole", "primary");
    buttons->addWidget(cancel);
    buttons->addWidget(make);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);
    layout->addWidget(heading);
    explanation->setWordWrap(true);
    explanation->setProperty("textRole", "secondary");
    layout->addLayout(form);
    layout->addWidget(explanation);
    layout->addLayout(buttons);

    auto updateForm = [this, form] {
        auto showField = [form](QWidget* field, bool visible) {
            field->setVisible(visible);
            form->labelForField(field)->setVisible(visible);
        };
        for (auto* edit : {lower, upper}) showField(edit, mode->currentIndex() == 0);
        for (auto* spin : {startChannelSpinBox, endChannelSpinBox}) showField(spin, mode->currentIndex() == 2);
        try {
            selection();
            explanation->setText(mode->currentIndex() == 2
                ? tr("Selected epochs must have identical native velocity grids.")
                : tr("One row per native channel center, in observation order. Empty epochs appear in the summary."));
            make->setEnabled(true);
        } catch (const std::invalid_argument& error) {
            explanation->setText(QString::fromUtf8(error.what()));
            make->setEnabled(false);
        }
    };
    connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), this, updateForm);
    for (auto* edit : {lower, upper}) connect(edit, &QLineEdit::textChanged, this, updateForm);
    for (auto* spin : {startChannelSpinBox, endChannelSpinBox, startEpochSpinBox, endEpochSpinBox})
        connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, updateForm);
    updateForm();
}

spectral_container::IntegrationSelection export_dynamic_spectrum_widget::selection() const
{
    using Selection = spectral_container::IntegrationSelection;
    if (startEpochSpinBox->value() > endEpochSpinBox->value())
        throw std::invalid_argument("Start epoch must not exceed end epoch.");
    if (mode->currentIndex() == 2) {
        if (startChannelSpinBox->value() > endChannelSpinBox->value())
            throw std::invalid_argument("Start channel must not exceed end channel.");
        return Selection::channels(startChannelSpinBox->value(), endChannelSpinBox->value());
    }
    if (mode->currentIndex() == 1) return Selection::full();
    bool lowerOk, upperOk;
    const double low = lower->text().toDouble(&lowerOk);
    const double high = upper->text().toDouble(&upperOk);
    if (!lowerOk || !upperOk || !std::isfinite(low) || !std::isfinite(high) || low > high)
        throw std::invalid_argument("Enter finite, ordered velocity bounds (lower <= upper).");
    return Selection::velocity(low, high);
}
