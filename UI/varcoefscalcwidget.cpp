#include "varcoefscalcwidget.h"

varCoefsCalcWidget::varCoefsCalcWidget(QObject * parent, const char * name, const char * window_title)
{
    this->setWindowTitle(window_title);
    styleSheetDark = R"(
            QWidget {
                background-color: #121212;
                border-radius: 8px; /* border radius */
            }
            QPushButton {
                background-color: rgba(255,255,255,5%); /* background color */
                color: white; /* text color */
                padding: 12px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }

            QPushButton:hover {
                background-color: rgba(255,255,255,10%);
                border: 1px solid rgba(255,255,255, 15%);
            }
            QPushButton:pressed {
                background-color: rgba(255,255,255,18%);
                border: 1px solid rgba(255,255,255, 15%);
            }
            QPushButton:checked {
                background-color: rgba(255,255,255,18%);
                border: 1px solid rgba(255,255,255, 15%);
            }
            QToolButton {
                background-color: transparent; /* background color */
                color: white; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }

            QToolButton:hover {
                background-color: rgba(255,255,255,5%);
            }
            QToolButton:pressed {
                background-color: rgba(255,255,255,10%);
            }
            QToolButton:checked {
                background-color: rgba(255,255,255,10%);
            }
            QToolTip {
                background-color: #141414;
                color: white; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }
            QTextEdit {
                background-color: rgba(255,255,255,5%);
                color: white; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }
            QCheckBox {
                background-color: transparent;
                color: white; /* text color */
                font-size: 15px; /* font size */
                text-align: left;
                font-family: silka;
            }
            QCheckBox::indicator {
                background-color: #000000;
                padding: 4px; /* padding */
                border-radius: 4px; /* border radius */
            }
            QCheckBox::indicator::checked {
                background-color: #C2185B;
            }
            QLabel {
                background-color: transparent;
                color: white; /* text color */
                font-size: 15px; /* font size */
                text-align: left;
                font-family: silka;
            }
            QTabWidget::pane {
                background-color: transparent; /* background color */
                color: white; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }
            QTabBar::tab {
                background-color: transparent; /* background color */
                color: white; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 8px; /* border radius */
                text-align: left;
                font-family: silka;
                padding: 8px 12px;
                min-width: 100px;
            }
            QTabBar::tab:selected {
                background-color: #C2185B;
                color: white; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 8px; /* border radius */
                text-align: left;
                font-family: silka;
                padding: 8px 12px;
                min-width: 100px;
            }
            QListWidget {
                background-color: rgba(255,255,255,5%);
            }
            QListWidget::item {
                background-color: transparent;
                color: white; /* text color */
                padding: 4px;
                font-size: 12px;
                font-family: silka;
                padding: 8px 12px;
                border-radius: 4px; /* border radius */
            }
            QListWidget::item:hover {
                background-color: rgba(255,255,255,5%);
                border: 1px solid rgba(255,255,255, 15%);
            }
            QListWidget::item:selected {
                background-color: #C2185B;
            }

            QSpinBox, QDoubleSpinBox {
                background-color: rgba(255,255,255,5%);
                color: white;
                padding: 8px 12px;
                font-size: 15px;
                border-radius: 8px;
                text-align: left;
                font-family: silka;
            }

            QSpinBox::up-button, QSpinBox::down-button,
            QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
                background-color: transparent;
                border: 1px solid rgba(255,255,255,5%);
                padding: 2px;
            }

            QSpinBox::up-button:pressed, QSpinBox::down-button:pressed,
            QDoubleSpinBox::up-button:pressed, QDoubleSpinBox::down-button:pressed {
                background-color: #C2185B;
            }

            QSpinBox::up-arrow, QSpinBox::down-arrow,
            QDoubleSpinBox::up-arrow, QDoubleSpinBox::down-arrow {
                padding: 2px;
            }

        )";
    styleSheetLight = R"(
            QWidget {
                background-color: #DEE4E7;
                border-radius: 8px; /* border radius */
            }
            QPushButton {
                background-color: rgba(0,0,0,9%); /* background color */
                color: black; /* text color */
                padding: 12px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }

            QPushButton:hover {
                background-color: rgba(0,0,0, 10%);
                border: 1px solid rgba(0,0,0, 15%);
            }
            QPushButton:pressed {
                background-color: rgba(0,0,0, 18%);
                border: 1px solid rgba(0,0,0, 15%);
            }
            QPushButton:checked {
                background-color: rgba(0,0,0, 18%);
                border: 1px solid rgba(0,0,0, 15%);
            }
            QToolButton {
                background-color: transparent; /* background color */
                color: black; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }

            QToolButton:hover {
                background-color: rgba(0,0,0,5%);
            }
            QToolButton:pressed {
                background-color: rgba(0,0,0,10%);
            }
            QToolButton:checked {
                background-color: rgba(0,0,0,10%);
            }
            QToolTip {
                background-color: #141414;
                color: white; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }
            QCheckBox {
                background-color: transparent;
                color: black; /* text color */
                font-size: 15px; /* font size */
                text-align: left;
                font-family: silka;
            }
            QCheckBox::indicator {
                background-color: rgba(255,255,255,100%);;
                padding: 4px; /* padding */
                border-radius: 4px; /* border radius */
            }
            QCheckBox::indicator::checked {
                background-color: #C2185B;
            }
            QLabel {
                background-color: transparent;
                color: black; /* text color */
                font-size: 15px; /* font size */
                text-align: left;
                font-family: silka;
            }
            QTabWidget::pane {
                background-color: transparent; /* background color */
                color: black; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 4px; /* border radius */
                text-align: left;
                font-family: silka;
            }
            QTabBar::tab {
                background-color: transparent; /* background color */
                color: black; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 8px; /* border radius */
                text-align: left;
                font-family: silka;
                padding: 8px 12px;
                min-width: 100px;
            }
            QTabBar::tab:selected {
                background-color: #C2185B;
                color: black; /* text color */
                padding: 4px; /* padding */
                font-size: 15px; /* font size */
                border-radius: 8px; /* border radius */
                text-align: left;
                font-family: silka;
                padding: 8px 12px;
                min-width: 100px;
            }
            QListWidget {
                background-color: rgba(0,0,0,5%);
            }
            QListWidget::item {
                background-color: transparent;
                color: black; /* text color */
                padding: 4px;
                font-size: 12px;
                font-family: silka;
                padding: 8px 12px;
                border-radius: 4px; /* border radius */
            }
            QListWidget::item:hover {
                background-color: rgba(0,0,0,5%);
                border: 1px solid rgba(0,0,0, 15%);
            }
            QListWidget::item:selected {
                background-color: #C2185B;
            }

            QSpinBox, QDoubleSpinBox {
                background-color: rgba(0,0,0,5%);
                color: black;
                padding: 8px 12px;
                font-size: 15px;
                border-radius: 8px;
                text-align: left;
                font-family: silka;
            }

            QSpinBox::up-button, QSpinBox::down-button,
            QDoubleSpinBox::up-button, QDoubleSpinBox::down-button {
                background-color: transparent;
                border: 1px solid rgba(0,0,0,5%);
                padding: 2px;
            }

            QSpinBox::up-button:pressed, QSpinBox::down-button:pressed,
            QDoubleSpinBox::up-button:pressed, QDoubleSpinBox::down-button:pressed {
                background-color: #C2185B;
            }

            QSpinBox::up-arrow, QSpinBox::down-arrow,
            QDoubleSpinBox::up-arrow, QDoubleSpinBox::down-arrow {
                padding: 2px;
            }

        )";
    setUpWidget(name);
}

#include <limits>

// ...

void varCoefsCalcWidget::setUpWidget(const char* name)
{
    setVisible(false);
    setMaximumSize(240, 220);

    // Channel selectors
    for (QSpinBox* spin : {startingChannelInt, endingChannelInt})
    {
        spin->setRange(1, std::numeric_limits<int>::max());
        spin->setValue(1);
        spin->setMaximumSize(110, 30);
        spin->setMinimumSize(0, 0);
    }

    // Relative calibration error
    relativeErrorBox->setRange(
        0.0, std::numeric_limits<double>::max()
    );
    relativeErrorBox->setDecimals(6);
    relativeErrorBox->setSingleStep(0.01);
    relativeErrorBox->setValue(0.1);
    relativeErrorBox->setMaximumSize(110, 30);
    relativeErrorBox->setMinimumSize(0, 0);

    // Buttons
    make->setMinimumSize(0, 0);
    cancel->setMinimumSize(0, 0);

    // Labels
    startChannelLabel->setText("Start");
    endChannelLabel->setText("End");
    make->setText("Go");
    cancel->setText("Cancel");
    sectionLabel->setText(name ? name : "");
    relativeCalibrationLabel->setText("Cal. error (fraction)");
    relativeErrorBox->setToolTip("Relative calibration uncertainty. Enter 0.1 for 10%.");

    // Start channel
    startChannels->addWidget(startChannelLabel, Qt::AlignHCenter);
    startChannels->addWidget(startingChannelInt, Qt::AlignHCenter);

    // End channel
    endChannels->addWidget(endChannelLabel, Qt::AlignHCenter);
    endChannels->addWidget(endingChannelInt, Qt::AlignHCenter);

    // Calibration error
    calibrationLayout->addWidget(
        relativeCalibrationLabel, Qt::AlignHCenter
    );
    calibrationLayout->addWidget(
        relativeErrorBox, Qt::AlignHCenter
    );

    // Buttons
    buttonsLayout->addWidget(cancel, Qt::AlignHCenter);
    buttonsLayout->addWidget(make, Qt::AlignHCenter);

    // Main layout
    Layout->addWidget(sectionLabel, Qt::AlignHCenter);
    Layout->addLayout(startChannels, Qt::AlignHCenter);
    Layout->addLayout(endChannels, Qt::AlignHCenter);
    Layout->addLayout(calibrationLayout, Qt::AlignHCenter);
    Layout->addLayout(buttonsLayout, Qt::AlignHCenter);
}

