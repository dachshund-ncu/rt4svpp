
#include "integrate_widget.h"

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
    setMaximumSize(200, 150);

    // Spin boxes
    for (QSpinBox* spin : {startingChannelInt, endingChannelInt})
    {
        spin->setRange(1, std::numeric_limits<int>::max());
        spin->setValue(1);
        spin->setMaximumSize(100, 30);
        spin->setMinimumSize(0, 0);
    }

    // Buttons
    make->setMinimumSize(100, 50);
    cancel->setMinimumSize(100, 50);

    // Labels
    startChannelLabel->setText("Start");
    endChannelLabel->setText("End");
    make->setText("Go");
    cancel->setText("Cancel");
    sectionLabel->setText(name ? name : "");

    // Start
    startChannels->addWidget(startChannelLabel, Qt::AlignHCenter);
    startChannels->addWidget(startingChannelInt, Qt::AlignHCenter);

    // End
    endChannels->addWidget(endChannelLabel, Qt::AlignHCenter);
    endChannels->addWidget(endingChannelInt, Qt::AlignHCenter);

    // Buttons
    buttonsLayout->addWidget(cancel, Qt::AlignHCenter);
    buttonsLayout->addWidget(make, Qt::AlignHCenter);

    // Main layout
    Layout->addWidget(sectionLabel, Qt::AlignHCenter);
    Layout->addLayout(startChannels, Qt::AlignHCenter);
    Layout->addLayout(endChannels, Qt::AlignHCenter);
    Layout->addLayout(buttonsLayout, Qt::AlignHCenter);
}
