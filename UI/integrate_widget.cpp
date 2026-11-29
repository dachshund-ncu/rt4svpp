
#include "integrate_widget.h"

#include <QFormLayout>

#include <limits>

integrate_widget::integrate_widget(
    QObject* parent,
    const char* name,
    const char* window_title
)
{
    if (window_title)
        setWindowTitle(window_title);

    setUpWidget(name);
}

void integrate_widget::setUpWidget(const char* name)
{
    setVisible(false);
    for (QSpinBox* spin : {startingChannelInt, endingChannelInt}) {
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
    form->addRow(tr("Start"), startingChannelInt);
    form->addRow(tr("End"), endingChannelInt);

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
