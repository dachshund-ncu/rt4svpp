#include "body.h"
#include <QObject>
#include <QApplication>
#include <QPushButton>
#include <QMainWindow>
#include <QLabel>
#include <QtGui>
#include <iostream>
#include <fstream>
#include <exception>
#include <vector>
#include <string>
#include <CCfits/CCfits>
#include <QProgressDialog>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QCoreApplication>
#include <QEventLoop>
#include <functional>
#include <QCoreApplication>
#include <QEventLoop>
#include <QProgressBar>
#include <QMenuBar>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QByteArray>
#include <QTimer>
#include <QEvent>
#include <QDebug>

namespace {
constexpr auto exportFormatKey = "Export/format";
constexpr auto csvSeparatorKey = "Export/csvSeparator";
constexpr auto includeIsoTimeKey = "Export/includeIsoTime";

void showInformationDialog(QDialog& dialog, QFormLayout& layout, bool darkMode,
                           int verticalSpacing = 10)
{
    const auto& popupStyle = darkMode ? customPopupWidget::defaultDarkStyleSheet
                                    : customPopupWidget::defaultLightStyleSheet;
    dialog.setStyleSheet(popupStyle + QStringLiteral(
        "QLabel { color: %1; }"
        "QPushButton { min-width: 72px; text-align: center; }"
        "QPushButton:focus { border: 1px solid #C2185B; }"
    ).arg(darkMode ? "#FFFFFF" : "#000000"));

    QPalette palette = dialog.palette();
    palette.setColor(QPalette::Link, QColor(darkMode ? "#8CC9FF" : "#005A9C"));
    dialog.setPalette(palette);

    layout.setContentsMargins(20, 20, 20, 20);
    layout.setHorizontalSpacing(16);
    layout.setVerticalSpacing(verticalSpacing);
    layout.setLabelAlignment(Qt::AlignLeft);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout.addRow(buttons);
    dialog.exec();
}

void saveBooleanPreference(const QString& key, bool value)
{
    QSettings settings("NCU", "RT4SV++");
    settings.setValue(key, value);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        qWarning() << "Cannot save preference:" << key
                   << settings.fileName() << "status:" << settings.status();
}

class WindowGeometrySaver final : public QObject
{
public:
    explicit WindowGeometrySaver(QWidget* window)
        : QObject(window), window_(window)
    {
        timer_.setSingleShot(true);
        timer_.setInterval(500);
        connect(&timer_, &QTimer::timeout, this, [this]() { save(); });
        window_->installEventFilter(this);
    }

    void save()
    {
        if (window_->isMinimized())
            return;

        const QByteArray geometry = window_->saveGeometry();
        if (geometry == lastSaved_)
            return;

        QSettings settings("NCU", "RT4SV++");
        settings.setValue("MainWindow/geometry", geometry);
        settings.sync();
        if (settings.status() == QSettings::NoError)
            lastSaved_ = geometry;
        else
            qWarning() << "Cannot save window geometry:" << settings.fileName()
                       << "status:" << settings.status();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == window_)
        {
            switch (event->type())
            {
            case QEvent::Move:
            case QEvent::Resize:
            case QEvent::WindowStateChange:
            case QEvent::Show:
                timer_.start();
                break;
            case QEvent::Close:
                timer_.stop();
                save();
                break;
            default:
                break;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget* window_;
    QTimer timer_;
    QByteArray lastSaved_;
};
} // namespace

using namespace std;
using namespace CCfits;
// -- konstruktor klasy programu --
body::body(
    QWidget* parent,
    const CliOptions& options
) : QMainWindow(parent)
{
    Q_INIT_RESOURCE(resources);
    customizeApperance();
    customizeApperanceLight();
    dataTable->setFlaggedFile(options.flaggedFile);

    QSettings settings("NCU", "RT4SV++");
    const auto exportFormat = settings.value(exportFormatKey).toString() == "csv"
        ? spectral_container::ExportFormat::Csv : spectral_container::ExportFormat::Text;
    const char csvSeparator = settings.value(csvSeparatorKey).toString() == ";" ? ';' : ',';
    dataTable->setExportFormat(exportFormat, csvSeparator);
    dataTable->setIncludeIsoTime(settings.value(includeIsoTimeKey, false).toBool());
    
    window.setVisible(false);
    // -- ustawiamy tytul okna --
    this->setWindowTitle("RT4SV++");
    // -- setting up SUPER MEGA MENU BAR --
    createMenuEntries();
    makeActions();
    updateBar();
    connectActionsInSuperBar();
    connectSomeButtons();
    // -- RMS SELECTION --
    connectButtonsOnRmsSelection();
    // --

    // -- University branding in the top-right corner of the menu bar --
    const QPixmap umkLogo(":/images/logo-umk-en.png");
    auto* brandingWidget = new QWidget(superMegaMenuBar);
    brandingWidget->setStyleSheet("background: transparent; border: none;");

    auto* brandingLayout = new QHBoxLayout(brandingWidget);
    brandingLayout->setContentsMargins(8, 8, 12, 2);
    brandingLayout->setSpacing(7);

    if (!umkLogo.isNull())
    {
        auto* logoLabel = new QLabel(brandingWidget);
        logoLabel->setPixmap(umkLogo.scaledToHeight(26, Qt::SmoothTransformation));
        brandingLayout->addWidget(logoLabel, 0, Qt::AlignVCenter);
    }

    auto* brandingText = new QLabel(
        "<span style='font-weight: 700;'>NCU</span>"
        "<span style='font-weight: 300;'> | </span>"
        "<span style='font-weight: 400;'>Institute of Astronomy</span>",
        brandingWidget
    );
    brandingText->setObjectName("universityBrandingText");
    brandingText->setContentsMargins(0, 2, 0, 0);
    brandingText->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    brandingLayout->addWidget(brandingText, 0, Qt::AlignVCenter);

    brandingWidget->setToolTip("Nicolaus Copernicus University in Torun");
    superMegaMenuBar->setCornerWidget(brandingWidget, Qt::TopRightCorner);
    // --

    window.layout()->setMenuBar(superMegaMenuBar);
    grid->addWidget(left_hand_list, 0, 0, 9, 1, Qt::AlignLeft);
    grid->setColumnStretch(0, 0);
    grid->setColumnStretch(1, 1);

    // -- setujemy widgety roznych sekcji --
    connectSectionsToSlots();

    // Load input files provided through CLI
    if (!options.inputFiles.empty())
    {
        const auto& files = options.inputFiles;
        if (files.size() == 1 && !checkIfFits(files[0].c_str()))
        {
            std::cout
                << "Loading observations list: "
                << files[0] << std::endl;

            loadSpectra(files[0]);
        }
        else
        {
            
            
            std::cout
                << "Loading " << files.size()
                << " file(s)..." << std::endl;



            loadSpectra(files);
        }

        if (dataTable->loadedData &&
            !dataTable->spectraTableI.empty() &&
            !dataTable->spectraTableI[0].empty())
        {
            loaded_data = true;

            list_filename =
                files.size() == 1 ? files[0] : "";

            display_dynamic_spectrum();
            dynspecWidget->setMapPressed(0, 0);

            geometry_window_set = true;

            this->setWindowTitle(
                QString::fromStdString(
                    "RT4SV++: " +
                    dataTable->nameOfSource
                )
            );

            selectorOfRMS->setValuesOfBoxes(
                dataTable->rmsChannelsTab
            );

            selectorOfRMS->setMaximumValues(
                static_cast<int>(
                    dataTable->spectraTableI[0].size()
                )
            );
        }
        else
        {
            std::cerr
                << "Could not load input data."
                << std::endl;
        }
    }

    set_dark_mode(settings.value("Appearance/darkMode", true).toBool());
    window.setVisible(true);

    // -- Adaptive window geometry (logical pixels) --
    const QScreen* currentScreen = screen();
    if (!currentScreen)
        currentScreen = QGuiApplication::primaryScreen();

    const QRect available = currentScreen
        ? currentScreen->availableGeometry()
        : QRect(0, 0, 1360, 800);

    const int usableWidth = qMax(1, qRound(available.width() * 0.9));
    const int usableHeight = qMax(1, qRound(available.height() * 0.9));

    setMinimumSize(qMin(1024, usableWidth), qMin(600, usableHeight));

    const QByteArray savedGeometry =
        settings.value("MainWindow/geometry").toByteArray();

    if (savedGeometry.isEmpty() || !restoreGeometry(savedGeometry))
    {
        resize(qMin(1360, usableWidth), qMin(800, usableHeight));
        move(available.center() - rect().center());
    }

    // Save after geometry changes, not only during application shutdown.
    qInfo() << "----> Settings saved to:" << settings.fileName();
    auto* geometrySaver = new WindowGeometrySaver(this);
    connect(qApp, &QCoreApplication::aboutToQuit, geometrySaver,
            [geometrySaver]() { geometrySaver->save(); });

    this->show();
}


void body::customizeApperance()
{
    /*
     * Aims to customize apperance of the main window of the app
     */
    QString styleSheet_widget = R"(
        QWidget {
            background-color: #121212;
            border-radius: 4px; /* border radius */
        }
    )";
    QString styleSheet_mw = R"(
        QWidget {
            background-color: #121212;
            border-radius: 4px; /* border radius */
        }
    )";
    QString menuSS = R"(
        QMenuBar {
            background-color: transparent;
        }
        QMenuBar::item {
            background-color: transparent;
            padding: 8px; /* padding */
            border-radius: 2px; /* border radius */
            font-size: 12px; /* font size */
            text-align: left;
            font-family: silka;
            color: white; /* text color */
        }
        QMenuBar::item:selected {
            background-color: rgba(255,255,255,9%);
            border: 1px solid rgba(255,255,255, 15%);
        }
        QMenu {
            background-color: #121212;
            color: white; /* text color */
            padding: 4px; /* padding */
            font-size: 12px; /* font size */
            border-radius: 2px; /* border radius */
            text-align: left;
            font-family: silka;
        }
        QAction{
            color: white; /* text color */
            padding: 4px; /* padding */
            font-size: 15px; /* font size */
            border-radius: 2px; /* border radius */
            text-align: left;
            font-family: silka;
        }
        QMenu::item {
            padding: 8px 12px;
            border-radius: 2px; /* border radius */
        }
        QMenu::item:selected {
            background-color: rgba(255,255,255,9%);
            border: 1px solid rgba(255,255,255, 15%);
        }
        QMenu::item:checked {
            background-color: #C2185B;
        }
    )";


    this->setCentralWidget(&window);
    this->window.setStyleSheet(styleSheet_widget);
    this->setStyleSheet(styleSheet_mw);

    superMegaMenuBar->setStyleSheet(menuSS);
    filesM->setStyleSheet(menuSS);
    advancedM->setStyleSheet(menuSS);
    dynSpecM->setStyleSheet(menuSS);
    singSpecM->setStyleSheet(menuSS);
    rmsSecM->setStyleSheet(menuSS);

    // -- customize popup widgets apperance --
    intWidget->setDarkModeW();
    averOverVelocityWidget->setDarkModeW();
    averOverTimeWidget->setDarkModeW();
    normalizationSelector->setDarkModeW();
    lcsExtractorWidget->setDarkModeW();
    SpectralIndexWidget->setDarkModeW();
    exDynspWidget->setDarkModeW();
    selectorOfRMS->setDarkModeW();
}

void body::customizeApperanceLight(){
    /*
     * Aims to customize apperance of the main window of the app
     */
    QString styleSheet_widget = R"(
        QWidget {
            background-color: #DEE4E7;
            border-radius: 4px; /* border radius */
        }
    )";
    QString styleSheet_mw = R"(
        QWidget {
            background-color: #DEE4E7;
            border-radius: 4px; /* border radius */
        }
    )";
    QString menuSS = R"(
        QMenuBar {
            background-color: transparent;
        }
        QMenuBar::item {
            background-color: #DEE4E7;
            padding: 8px; /* padding */
            border-radius: 2px; /* border radius */
            font-size: 12px; /* font size */
            text-align: left;
            font-family: silka;
            color: black; /* text color */
        }
        QMenuBar::item:selected {
            background-color: rgba(0,0,0,9%);
            border: 1px solid rgba(0,0,0, 15%);
        }
        QMenu {
            background-color: #DEE4E7;
            color: black; /* text color */
            padding: 4px; /* padding */
            font-size: 12px; /* font size */
            border-radius: 2px; /* border radius */
            text-align: left;
            font-family: silka;
        }
        QAction{
            color: black; /* text color */
            padding: 4px; /* padding */
            font-size: 15px; /* font size */
            border-radius: 2px; /* border radius */
            text-align: left;
            font-family: silka;
        }
        QMenu::item {
            padding: 8px 12px;
            border-radius: 2px; /* border radius */
        }
        QMenu::item:selected {
            background-color: rgba(0,0,0,9%);
            border: 1px solid rgba(0,0,0, 15%);
        }
        QMenu::item:checked {
            background-color: #C2185B;
        }
    )";


    this->setCentralWidget(&window);
    this->window.setStyleSheet(styleSheet_widget);
    this->setStyleSheet(styleSheet_mw);

    // -- customize menus apperance --
    superMegaMenuBar->setStyleSheet(menuSS);
    filesM->setStyleSheet(menuSS);
    advancedM->setStyleSheet(menuSS);
    dynSpecM->setStyleSheet(menuSS);
    singSpecM->setStyleSheet(menuSS);
    rmsSecM->setStyleSheet(menuSS);

    // -- customize popup widgets apperance --
    intWidget->setLightModeW();
    averOverVelocityWidget->setLightModeW();
    averOverTimeWidget->setLightModeW();
    normalizationSelector->setLightModeW();
    lcsExtractorWidget->setLightModeW();
    SpectralIndexWidget->setLightModeW();
    exDynspWidget->setLightModeW();
    selectorOfRMS->setLightModeW();

}

void body::setCheckedProperButtons()
{
    left_hand_list->DynamicSpectrum->setChecked(dynamic_spectrum_opened);
    left_hand_list->SingleSpectrum->setChecked(single_spectrum_opened);
    left_hand_list->RMSSection->setChecked(rms_section_opened);
}


void body::createMenuEntries()
{
    superMegaMenuBar->addMenu(filesM);
    superMegaMenuBar->addMenu(advancedM);
    superMegaMenuBar->addMenu(dynSpecM);
    superMegaMenuBar->addMenu(singSpecM);
    superMegaMenuBar->addMenu(rmsSecM);
}

void body::makeActions()
{
    // -----------------------
    loadAVRFile->setText("Load AVR files");
    loadFITSFile->setText("Load FITS files");
    reload->setText("Reload");
    quit->setText("Quit");
    // --
    filesM->addAction(loadAVRFile);
    filesM->addAction(loadFITSFile);
    filesM->addAction(reload);
    filesM->addSeparator();
    filesM->addAction(quit);
    // -----------------------
    openDynamicSpectrumA->setText("Show dynamic spectrum");
    openSingleSpectrumA->setText("Show single spectrum");
    openRmsSectionA->setText("Show RMS section");
    openIntegrationA->setText("Integrate");
    openAverOverVelA->setText("Aver over velocity");
    openAverOverTimeA->setText("Aver over time");
    openSpindicateA->setText("Variability coefficients");
    extractLCSA->setText("Extract light curve");
    openExportDynSpectrumA->setText("Export dynamic spectrum");
    //openCalibrateSectionA->setText("Open calibrate section");
    darthModeA->setText("Darth Mode");
    setRmsChannelsA->setText("Set channels for RMS calculation");
    darthModeA->setCheckable(true);
    darthModeA->setChecked(true);
    showIonDS->setCheckable(true);
    showVonDS->setCheckable(true);
    showLHConDS->setCheckable(true);
    showRHConDS->setCheckable(true);
    showIonDS->setChecked(true);
    // --
    advancedM->addAction(openDynamicSpectrumA);
    advancedM->addAction(openSingleSpectrumA);
    advancedM->addAction(openRmsSectionA);
    advancedM->addSeparator();
    advancedM->addAction(openIntegrationA);
    advancedM->addAction(openAverOverVelA);
    advancedM->addAction(openAverOverTimeA);
    advancedM->addAction(openSpindicateA);
    advancedM->addAction(extractLCSA);
    advancedM->addAction(openExportDynSpectrumA);
    //advancedM->addAction(openCalibrateSectionA);
    advancedM->addSeparator();
    advancedM->addAction(darthModeA);
    auto* exportSettingsAction = advancedM->addAction(tr("Export settings…"));
    connect(exportSettingsAction, &QAction::triggered, this, &body::showExportSettings);
    advancedM->addSeparator();
    advancedM->addAction(setRmsChannelsA);
    advancedM->addSeparator();
    advancedM->addAction(tr("Help…"), this, &body::showShortcutHelp);
    advancedM->addAction(tr("About…"), this, &body::showAbout);
    // -----------------------
    showIonDS->setText("Show I on dynamic spectrum");
    showVonDS->setText("Show V on dynamic spectrum");
    showLHConDS->setText("Show LHC on dynamic spectrum");
    showRHConDS->setText("Show RHC on dynamic spectrum");
    rotatePlus->setText("Rotate +");
    rotateMinus->setText("Rotate -");
    save->setText("Save edited spectra");
    recalIVA->setText("Recalibrate I and V from L/RHC");
    flagA->setText("Flag");

    makeLCS->setText("Export light curve");
    makeSpectrumHMW->setText("Export spectrum");
    logScale->setText("Set log color scale");
    rotate_IVLR->setText("Rotate L/RHC together");
    resetDS->setText("Reset heat map");
    normalize->setText("Normalize heat map");
    cancelNormalize->setText("Cancel normalization");
    showCV->setText("Show details");
    logScale->setCheckable(true);
    rotate_IVLR->setCheckable(true);
    logScale->setChecked(false);
    rotate_IVLR->setChecked(true);
    cancelNormalize->setEnabled(false);
    // --
    dynSpecM->addAction(showIonDS);
    dynSpecM->addAction(showVonDS);
    dynSpecM->addAction(showLHConDS);
    dynSpecM->addAction(showRHConDS);
    dynSpecM->addSeparator();
    dynSpecM->addAction(flagA);
    dynSpecM->addAction(makeLCS);
    dynSpecM->addAction(makeSpectrumHMW);
    dynSpecM->addSeparator();
    dynSpecM->addAction(rotatePlus);
    dynSpecM->addAction(rotateMinus);
    dynSpecM->addAction(save);
    dynSpecM->addAction(recalIVA);
    dynSpecM->addAction(rotate_IVLR);
    dynSpecM->addSeparator();
    dynSpecM->addAction(resetDS);
    dynSpecM->addAction(logScale);
    dynSpecM->addSeparator();
    dynSpecM->addAction(normalize);
    dynSpecM->addAction(cancelNormalize);
    dynSpecM->addSeparator();
    dynSpecM->addAction(showCV);
    // -----------------------
    exportAllSpectraA->setText("Export all spectra to ASCII");
    displayOnSingleSpecA->setText("Display marked epoch on plot");
    setDefaultRangeA->setText("Autorange plot");
    eraseLastGraphA->setText("Erase last added epoch from plot");
    exportSpectraFromGraphA->setText("Save epochs from plot to ASCII");
    // --
    singSpecM->addAction(displayOnSingleSpecA);
    singSpecM->addAction(eraseLastGraphA);
    singSpecM->addAction(setDefaultRangeA);
    singSpecM->addSeparator();
    singSpecM->addAction(exportSpectraFromGraphA);
    singSpecM->addAction(exportAllSpectraA);
    // -----------------------
    stokesIA->setText("Show I");
    stokesVA->setText("Show V");
    stokesLHCA->setText("Show LHC");
    stokesRHCA->setText("Show RHC");
    stokesIA->setCheckable(true);
    stokesVA->setCheckable(true);
    stokesLHCA->setCheckable(true);
    stokesRHCA->setCheckable(true);
    stokesIA->setChecked(true);
    // -
    showPointsA->setText("Show points");
    showLinesA->setText("Show lines");
    rectangleZoomA->setText("Rectangle zoom");
    showCrosshairA->setText("Show crosshair");
    showPointsA->setCheckable(true);
    showLinesA->setCheckable(true);
    rectangleZoomA->setCheckable(true);
    showCrosshairA->setCheckable(true);
    showPointsA->setChecked(true);
    rectangleZoomA->setChecked(true);
    showCrosshairA->setChecked(true);
    // -
    showSelSpectrumA->setText("Show selected spectrum");
    rescaleA->setText("Rescale");
    // -
    exportRmsVsTimeA->setText("Export RMS vs Time");
    exportSintVsTimeA->setText("Export Sint vs Time");
    exportTsysVsTimeA->setText("Export Tsys vs Time");
    exportAllParameA->setText("Export all of the above");
    // -
    recalculateIntegrationA->setText("Recalculate integration");
    // ---
    rmsSecM->addAction(stokesIA);
    rmsSecM->addAction(stokesVA);
    rmsSecM->addAction(stokesLHCA);
    rmsSecM->addAction(stokesRHCA);
    rmsSecM->addSeparator();
    rmsSecM->addAction(showPointsA);
    rmsSecM->addAction(showLinesA);
    rmsSecM->addAction(rectangleZoomA);
    rmsSecM->addAction(showCrosshairA);
    rmsSecM->addAction(rescaleA);
    rmsSecM->addAction(showSelSpectrumA);
    rmsSecM->addSeparator();
    rmsSecM->addAction(exportRmsVsTimeA);
    rmsSecM->addAction(exportSintVsTimeA);
    rmsSecM->addAction(exportTsysVsTimeA);
    rmsSecM->addAction(exportAllParameA);
    rmsSecM->addSeparator();
    rmsSecM->addAction(recalculateIntegrationA);
}

void body::updateBar()
{
    //dynSpecM->setVisible(dynSpecOpened);
    dynSpecM->menuAction()->setVisible(dynamic_spectrum_opened);
    //singSpecM->setVisible(singSpecOpened);
    singSpecM->menuAction()->setVisible(single_spectrum_opened);
    //rmsSecM->setVisible(rmsSpecOpened);
    rmsSecM->menuAction()->setVisible(rms_section_opened);
}

void body::connectActionsInSuperBar()
{
    // -------
    QObject::connect(loadAVRFile, SIGNAL(triggered()), this, SLOT(load_time_series_AVR()));
    QObject::connect(loadFITSFile, SIGNAL(triggered()), this, SLOT(load_time_series_FITS()));
    QObject::connect(reload, SIGNAL(triggered()), this, SLOT(reload_slot()));
    QObject::connect(quit, SIGNAL(triggered()), qApp, SLOT(quit()), Qt::QueuedConnection);
    // -------
    QObject::connect(openDynamicSpectrumA, SIGNAL(triggered()), this, SLOT(display_dynamic_spectrum()));
    QObject::connect(openSingleSpectrumA, SIGNAL(triggered()), this, SLOT(display_single_spectrum()));
    QObject::connect(openRmsSectionA, SIGNAL(triggered()), this, SLOT(open_rms_section_slot()));
    QObject::connect(openIntegrationA, SIGNAL(triggered()), this, SLOT(openIntegrateSection()));
    QObject::connect(openAverOverVelA, SIGNAL(triggered()), this, SLOT(openAOVSection()));
    QObject::connect(openAverOverTimeA, SIGNAL(triggered()), this, SLOT(openAOTSection()));
    QObject::connect(openSpindicateA, SIGNAL(triggered()), this, SLOT(openSPINDSection()));
    QObject::connect(extractLCSA, SIGNAL(triggered()), this, SLOT(showExtractionWindow()));
    QObject::connect(openExportDynSpectrumA, SIGNAL(triggered()), this, SLOT(openWDSection()));
    //QObject::connect(openCalibrateSectionA, SIGNAL(triggered()), this, SLOT(openCALSection()));
    QObject::connect(darthModeA, SIGNAL(triggered()), this, SLOT(darkModeAction()));
    QObject::connect(setRmsChannelsA, SIGNAL(triggered()), this, SLOT(showRmsSelector()));
    // -------
    QObject::connect(showIonDS, SIGNAL(triggered()), this, SLOT(choosePolIButton()));
    QObject::connect(showVonDS, SIGNAL(triggered()), this, SLOT(choosePolVButton()));
    QObject::connect(showLHConDS, SIGNAL(triggered()), this, SLOT(choosePolLHCButton()));
    QObject::connect(showRHConDS, SIGNAL(triggered()), this, SLOT(choosePolRHCButton()));
    QObject::connect(recalIVA, SIGNAL(triggered()), dynspecWidget, SLOT(recal()));
    QObject::connect(flagA, SIGNAL(triggered()), dynspecWidget, SLOT(flagActualEpoch()));
    QObject::connect(rotatePlus, SIGNAL(triggered()), dynspecWidget, SLOT(rotatePlus()));
    QObject::connect(rotateMinus, SIGNAL(triggered()), dynspecWidget, SLOT(rotateMinus()));
    QObject::connect(save, SIGNAL(triggered()), dynspecWidget, SLOT(saveEditedSpectra()));
    QObject::connect(makeLCS, SIGNAL(triggered()), dynspecWidget, SLOT(makeLCS()));
    QObject::connect(makeSpectrumHMW, SIGNAL(triggered()), dynspecWidget, SLOT(makeSpectrum()));
    QObject::connect(logScale, SIGNAL(triggered()), this, SLOT(setLogScaleForAction()));
    QObject::connect(rotate_IVLR, SIGNAL(triggered()), this, SLOT(setIVLRCheckBox()));
    QObject::connect(resetDS, SIGNAL(triggered()), dynspecWidget, SLOT(resetHeatMap()));
    QObject::connect(showCV, SIGNAL(triggered()), dynspecWidget->cv, SLOT(show()));
    // -------
    QObject::connect(exportAllSpectraA, SIGNAL(triggered()), ssWidget, SLOT(saveAllSpectraToGnuplotSlot()));
    QObject::connect(displayOnSingleSpecA, SIGNAL(triggered()), ssWidget, SLOT(add()));
    QObject::connect(setDefaultRangeA, SIGNAL(triggered()), ssWidget, SLOT(setDefaultRangeSlot()));
    QObject::connect(eraseLastGraphA, SIGNAL(triggered()), ssWidget, SLOT(pop()));
    QObject::connect(exportSpectraFromGraphA, SIGNAL(triggered()), ssWidget, SLOT(savePlotsOnSingleSpectrumSlot()));
    // -------
    QObject::connect(stokesIA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));
    QObject::connect(stokesVA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));
    QObject::connect(stokesLHCA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));
    QObject::connect(stokesRHCA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));

    QObject::connect(rms_sec_w->IOnRms, SIGNAL(clicked()), this, SLOT(checkboxPolRmsWrapperButton()));
    QObject::connect(rms_sec_w->VOnRms, SIGNAL(clicked()), this, SLOT(checkboxPolRmsWrapperButton()));
    QObject::connect(rms_sec_w->LHCOnRms, SIGNAL(clicked()), this, SLOT(checkboxPolRmsWrapperButton()));
    QObject::connect(rms_sec_w->RHCOnRms, SIGNAL(clicked()), this, SLOT(checkboxPolRmsWrapperButton()));

    QObject::connect(showPointsA, SIGNAL(triggered()), this, SLOT(otherCheckboxesWrapperAction()));
    QObject::connect(showLinesA, SIGNAL(triggered()), this, SLOT(otherCheckboxesWrapperAction()));
    QObject::connect(rectangleZoomA, SIGNAL(triggered()), this, SLOT(otherCheckboxesWrapperAction()));
    QObject::connect(showCrosshairA, SIGNAL(triggered()), this, SLOT(otherCheckboxesWrapperAction()));

    QObject::connect(rms_sec_w->showPoints, SIGNAL(clicked()), this, SLOT(otherCheckboxesWrapperButton()));
    QObject::connect(rms_sec_w->showLines, SIGNAL(clicked()), this, SLOT(otherCheckboxesWrapperButton()));
    QObject::connect(rms_sec_w->rectZoom, SIGNAL(clicked()), this, SLOT(otherCheckboxesWrapperButton()));
    QObject::connect(rms_sec_w->showCross, SIGNAL(clicked()), this, SLOT(otherCheckboxesWrapperButton()));

    QObject::connect(showPointsA, SIGNAL(triggered()), rms_sec_w, SLOT(showPointsSlot()));
    QObject::connect(showLinesA, SIGNAL(triggered()), rms_sec_w, SLOT(showLinesSlot()));
    QObject::connect(rectangleZoomA, SIGNAL(triggered()), rms_sec_w, SLOT(changeInteractions()));
    QObject::connect(showCrosshairA, SIGNAL(triggered()), rms_sec_w, SLOT(showCrosshairSlot()));

    QObject::connect(showSelSpectrumA, SIGNAL(triggered()), rms_sec_w, SLOT(showPopupWindowSlot()));
    QObject::connect(recalculateIntegrationA, SIGNAL(triggered()), rms_sec_w, SLOT(recalculateIntegrationSlot()));
    QObject::connect(rescaleA, SIGNAL(triggered()), rms_sec_w, SLOT(rescaleGraphs()));

    QObject::connect(exportRmsVsTimeA, SIGNAL(triggered()), rms_sec_w, SLOT(exportRmsVsTimeSlot()));
    QObject::connect(exportSintVsTimeA, SIGNAL(triggered()), rms_sec_w, SLOT(exportTintVsTimeSlot()));
    QObject::connect(exportTsysVsTimeA, SIGNAL(triggered()), rms_sec_w, SLOT(exportTsysVsTimeSlot()));
    QObject::connect(exportAllParameA, SIGNAL(triggered()), rms_sec_w, SLOT(exportAllAboveSlot()));

    QObject::connect(normalize, SIGNAL(triggered()), this, SLOT(showNormalizationWindow()));
    QObject::connect(cancelNormalize, SIGNAL(triggered()), this, SLOT(cancelNormalization()));
    QObject::connect(normalizationSelector->cancel, SIGNAL(clicked()), this, SLOT(hideNormalizationWindow()));
    QObject::connect(normalizationSelector->make, SIGNAL(clicked()), this, SLOT(goWithNormalization()));

    QObject::connect(lcsExtractorWidget->make, SIGNAL(clicked()), this, SLOT(performExtraction()));
    QObject::connect(lcsExtractorWidget->cancel, SIGNAL(clicked()), this, SLOT(hideExtractionWindow()));

}

void body::connectSomeButtons()
{
    QObject::connect(dynspecWidget->Ibut, SIGNAL(triggered()), this, SLOT(choosePolIButton()));
    QObject::connect(dynspecWidget->Vbut, SIGNAL(triggered()), this, SLOT(choosePolVButton()));
    QObject::connect(dynspecWidget->LHCbut, SIGNAL(triggered()), this, SLOT(choosePolLHCButton()));
    QObject::connect(dynspecWidget->RHCbut, SIGNAL(triggered()), this, SLOT(choosePolRHCButton()));

    QObject::connect(dynspecWidget->setLogScale, SIGNAL(clicked()), this, SLOT(setLogScaleSlot()));
    QObject::connect(dynspecWidget->rotateAllPols, SIGNAL(clicked()), this, SLOT(setIVLRAction()));
}

void body::showShortcutHelp()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Help — Keyboard shortcuts"));
    QFormLayout layout(&dialog);

    const auto addHeading = [&](const QString& title) {
        auto* label = new QLabel(title, &dialog);
        QFont font = label->font();
        font.setBold(true);
        label->setFont(font);
        layout.addRow(label);
    };
    const auto addShortcut = [&](const QKeySequence& key, const QString& description) {
        layout.addRow(key.toString(QKeySequence::NativeText), new QLabel(description, &dialog));
    };

    addHeading(tr("Dynamic spectrum"));
    addShortcut(dynspecWidget->prevEpochKey->key(), tr("Select the previous epoch"));
    addShortcut(dynspecWidget->nextEpochKey->key(), tr("Select the next epoch"));
    addShortcut(dynspecWidget->prevChanKey->key(), tr("Select the previous channel"));
    addShortcut(dynspecWidget->nextChanKey->key(), tr("Select the next channel"));
    addShortcut(dynspecWidget->xDownBorder_shrt->key(), tr("Set the first epoch to the selection"));
    addShortcut(dynspecWidget->xUpBorder_shrt->key(), tr("Set the last epoch to the selection"));
    addShortcut(dynspecWidget->yDownBorder_shrt->key(), tr("Set the lower velocity limit to the selection"));
    addShortcut(dynspecWidget->yUpBorder_shrt->key(), tr("Set the upper velocity limit to the selection"));
    addShortcut(dynspecWidget->heatMapReset->key(), tr("Reset the heat map range"));

    addHeading(tr("Observation properties"));
    addShortcut(QKeySequence::Copy, tr("Copy selected cells"));

    showInformationDialog(dialog, layout, dark_mode_enabled);
}

void body::showAbout()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("About RT4SV++"));
    QFormLayout layout(&dialog);

    auto* description = new QLabel(tr(
        "RT4SV++ (Radio Telescope Spectra Visualizer) visualizes and analyzes "
        "radio spectra from the 32 m radio telescope operated by the Institute of Astronomy "
        "at Nicolaus Copernicus University in Toruń, Poland."), &dialog);
    description->setWordWrap(true);
    layout.addRow(description);

    layout.addRow(tr("Version"), new QLabel(QCoreApplication::applicationVersion(), &dialog));
    layout.addRow(tr("Author"), new QLabel(QStringLiteral("Michał Durjasz"), &dialog));

    const auto addLink = [&](const QString& title, const QString& address, const QString& text) {
        auto* link = new QLabel(&dialog);
        link->setTextFormat(Qt::RichText);
        link->setText(QStringLiteral("<a href=\"%1\">%2</a>").arg(address, text));
        link->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
        link->setOpenExternalLinks(true);
        layout.addRow(title, link);
    };
    const auto email = QStringLiteral("michaldurjasz@gmail.com");
    addLink(tr("Contact"), QStringLiteral("mailto:") + email, email);
    addLink(tr("Project"), QStringLiteral("https://github.com/dachshund-ncu/rt4svpp"),
            QStringLiteral("github.com/dachshund-ncu/rt4svpp"));

    showInformationDialog(dialog, layout, dark_mode_enabled, 16);
}

void body::showExportSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Export settings"));
    const auto& popupStyle = dark_mode_enabled ? customPopupWidget::defaultDarkStyleSheet
                                              : customPopupWidget::defaultLightStyleSheet;
    dialog.setStyleSheet(popupStyle + QStringLiteral(R"(
        QComboBox {
            combobox-popup: 0;
            background-color: %1;
            color: %2;
            border: 1px solid %3;
            border-radius: 4px;
            padding: 8px 26px 8px 12px;
            min-width: 140px;
            font-family: silka;
            font-size: 15px;
        }
        QComboBox::drop-down {
            width: 24px;
            border: none;
        }
        QComboBox::down-arrow {
            image: url(:/images/dropdown-chevron.svg);
            width: 12px;
            height: 12px;
        }
        QComboBox:hover:enabled, QComboBox:focus, QPushButton:focus {
            border: 1px solid #C2185B;
        }
        QComboBox:disabled {
            background-color: transparent;
            color: %4;
        }
        QComboBox QAbstractItemView {
            background-color: %1;
            color: %2;
            border: 1px solid %3;
            selection-background-color: #C2185B;
            selection-color: white;
        }
        QCheckBox::indicator {
            width: 14px;
            height: 14px;
            padding: 0;
            background-color: %1;
            border: 1px solid %3;
        }
        QCheckBox::indicator:checked {
            background-color: #C2185B;
            border-color: #C2185B;
        }
        QCheckBox::indicator:focus {
            border-color: %2;
        }
        QPushButton {
            border: 1px solid transparent;
            min-width: 72px;
            text-align: center;
        }
        QPushButton:default {
            background-color: #C2185B;
            color: white;
        }
        QPushButton:default:hover { background-color: #AD1457; }
        QPushButton:default:pressed { background-color: #880E4F; }
    )").arg(dark_mode_enabled ? "#252525" : "#F0F3F5",
            dark_mode_enabled ? "#FFFFFF" : "#000000",
            dark_mode_enabled ? "#484848" : "#AAB4BC",
            dark_mode_enabled ? "#8B8B8B" : "#59656D"));

    auto* format = new QComboBox(&dialog);
    format->addItem(tr("Plain text (.txt)"));
    format->addItem(tr("CSV (.csv)"));
    format->setCurrentIndex(dataTable->getExportFormat() == spectral_container::ExportFormat::Csv ? 1 : 0);

    auto* separator = new QComboBox(&dialog);
    separator->addItem(tr("Comma (,)"));
    separator->addItem(tr("Semicolon (;)"));
    separator->setCurrentIndex(dataTable->getCsvSeparator() == ';' ? 1 : 0);
    separator->setEnabled(format->currentIndex() == 1);
    connect(format, &QComboBox::currentIndexChanged, separator, [separator](int index) {
        separator->setEnabled(index == 1);
    });

    auto* isoTime = new QCheckBox(tr("Include &ISO time"), &dialog);
    isoTime->setChecked(dataTable->includesIsoTime());

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Save)->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto* layout = new QFormLayout(&dialog);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setHorizontalSpacing(16);
    layout->setVerticalSpacing(12);
    layout->addRow(tr("File &format"), format);
    layout->addRow(tr("CSV &separator"), separator);
    layout->addRow(isoTime);
    layout->addRow(buttons);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const bool useCsv = format->currentIndex() == 1;
    const auto exportFormat = useCsv ? spectral_container::ExportFormat::Csv : spectral_container::ExportFormat::Text;
    const char csvSeparator = separator->currentIndex() == 1 ? ';' : ',';
    dataTable->setExportFormat(exportFormat, csvSeparator);
    dataTable->setIncludeIsoTime(isoTime->isChecked());

    QSettings settings("NCU", "RT4SV++");
    settings.setValue(exportFormatKey, useCsv ? QStringLiteral("csv") : QStringLiteral("txt"));
    settings.setValue(csvSeparatorKey, QString(QChar::fromLatin1(csvSeparator)));
    settings.setValue(includeIsoTimeKey, isoTime->isChecked());
    settings.sync();
    if (settings.status() != QSettings::NoError)
        popupMessage("Export settings", "The export preferences apply to this session, but could not be saved to the configuration file.");
}


void body::setIVLRCheckBox()
{
    dynspecWidget->rotateAllPols->setChecked(rotate_IVLR->isChecked());
}
void body::setIVLRAction()
{
    rotate_IVLR->setChecked(dynspecWidget->rotateAllPols->isChecked());
}

/*
 * This is handler for displaying LOG color scale on a heatmap
 * LOG itself is handled in heat_map_widget class
*/
void body::setLogScaleSlot()
{
    logScale->setChecked(dynspecWidget->setLogScale->isChecked());
    dynspecWidget->setLogScale_slot();
}
void body::setLogScaleForAction()
{
    dynspecWidget->setLogScale->setChecked(logScale->isChecked());
    dynspecWidget->setLogScale_slot();
}

/*
 * This is for choosing STOKES on dynamic spectrum
 * We need this to be cross compatible (change on DS will change also actions in menu)
*/

void body::choosePolIButton()
{
    dynspecWidget->choosePolI();
    setProperActionsChecked();
}
void body::choosePolVButton()
{
    dynspecWidget->choosePolV();
    setProperActionsChecked();
}
void body::choosePolLHCButton()
{
    dynspecWidget->choosePolLHC();
    setProperActionsChecked();
}
void body::choosePolRHCButton()
{
    dynspecWidget->choosePolRHC();
    setProperActionsChecked();
}


void body::setProperActionsChecked()
{
    showIonDS->setChecked(dynspecWidget->polI);
    showVonDS->setChecked(dynspecWidget->polV);
    showLHConDS->setChecked(dynspecWidget->polLHC);
    showRHConDS->setChecked(dynspecWidget->polRHC);
}

/*
 * These two are for controlling, if on RMS_Section checked boxes are
 * consistent with menu
 */
void body::checkboxPolRmsWrapperAction()
{
    rms_sec_w->IOnRms->setChecked(stokesIA->isChecked());
    rms_sec_w->VOnRms->setChecked(stokesVA->isChecked());
    rms_sec_w->LHCOnRms->setChecked(stokesLHCA->isChecked());
    rms_sec_w->RHCOnRms->setChecked(stokesRHCA->isChecked());
    rms_sec_w->showIVLR();
}
void body::checkboxPolRmsWrapperButton()
{
    stokesIA->setChecked(rms_sec_w->IOnRms->isChecked());
    stokesVA->setChecked(rms_sec_w->VOnRms->isChecked());
    stokesLHCA->setChecked(rms_sec_w->LHCOnRms->isChecked());
    stokesRHCA->setChecked(rms_sec_w->RHCOnRms->isChecked());
    // -- no showIVLR(), cause it is already connected in the rms_sec_w widget! --
}

void body::otherCheckboxesWrapperAction()
{
    rms_sec_w->showPoints->setChecked(showPointsA->isChecked());
    rms_sec_w->showLines->setChecked(showLinesA->isChecked());
    rms_sec_w->rectZoom->setChecked(rectangleZoomA->isChecked());
    rms_sec_w->showCross->setChecked(showCrosshairA->isChecked());
}

void body::otherCheckboxesWrapperButton()
{
    showPointsA->setChecked(rms_sec_w->showPoints->isChecked());
    showLinesA->setChecked(rms_sec_w->showLines->isChecked());
    rectangleZoomA->setChecked(rms_sec_w->rectZoom->isChecked());
    showCrosshairA->setChecked(rms_sec_w->showCross->isChecked());
}

//-------------------------------------------------------------------------------
/*
 *Below we will handle the RMS Selecting window
 */
void body::connectButtonsOnRmsSelection()
{
    QObject::connect(selectorOfRMS->perform, SIGNAL(clicked()), this, SLOT(setNewRMSChannels()));
}

void body::setNewRMSChannels()
{
    dataTable->setNewRMSChannels(selectorOfRMS->getValuesFromBoxes());
    selectorOfRMS->setVisible(false);
    dataTable->recalculateRMS();
    // ----------
    dynspecWidget->updateHeatMap();
    if (rms_section_opened)
    {
        rms_sec_w->fillWithData();
        rms_sec_w->replotGraphs();
    }
}

void body::showRmsSelector()
{
    if(!dataTable->loadedData)
    {
        popupMessage("Error!", "Please, load data first!");
//        QMessageBox::information(&window, tr("Error!"), tr("Please, load data first!"));
        return;
    }
    selectorOfRMS->show();
}

//-------------------------------------------------------------------------------
bool body::checkIfFits(const char * filename)
{
    try
    {
        CCfits::FITS pies(filename, CCfits::Read);
        CCfits::ExtHDU & table = pies.extension(1);
        return true;
    }
    catch (...)
    {
        return false;
    }
}
//-------------------------------------------------------------------------------

//-------------------------------------------------------------------------------
/*
 * Below: normalization slots, connected to "normalize" and "cancelNormalize" menu entries
 */
void body::showNormalizationWindow()
{
    /*
     * Shows simple window with channels, used for normalization
     */
    normalizationSelector->startingChannelInt->setValue(dynspecWidget->yIndex);
    normalizationSelector->endingChannelInt->setValue(dynspecWidget->yIndex + 2);
    normalizationSelector->setVisible(true);
}
void body::hideNormalizationWindow()
{
    /*
     * Hides this normalization window
     */
    normalizationSelector->setVisible(false);
}
void body::goWithNormalization()
{
    const auto channels = readMinMaxValuesFromChannels(*normalizationSelector->startingChannelInt,
                                                        *normalizationSelector->endingChannelInt);
    if (channels[0] == -1)
        return;
    try {
        dataTable->setNormalizationCoeffs(channels[0], channels[1]);
    } catch (const std::exception& error) {
        popupMessage("Normalization error", error.what());
        return;
    }
    dynspecWidget->normalizationB = true;
    cancelNormalize->setEnabled(true);
    // --
    hideNormalizationWindow();
    // --
    dynspecWidget->updateHeatMap();
}
void body::cancelNormalization()
{
    dynspecWidget->normalizationB = false;
    cancelNormalize->setEnabled(false);
    // --
    dynspecWidget->updateHeatMap();
}
//-------------------------------------------------------------------------------

//-------------------------------------------------------------------------------
/*
 * BELOW: slots, connected to the Light Curve Extraction widget
 */
void body::showExtractionWindow()
{
    lcsExtractorWidget->startingChannelInt->setValue(dynspecWidget->yIndex+1 - 2);
    lcsExtractorWidget->endingChannelInt->setValue(dynspecWidget->yIndex+1 + 2);
    lcsExtractorWidget->setVisible(true);
}
void body::hideExtractionWindow()
{
    lcsExtractorWidget->setVisible(false);
}
void body::performExtraction()
{
    std::vector < int > chns = readMinMaxValuesFromChannels(*(lcsExtractorWidget->startingChannelInt), *(lcsExtractorWidget->endingChannelInt));
    if (chns[0] < 1) // -- failsafe in case of incorrect channel selection --
    {
        hideExtractionWindow();
        return;
    }
    dataTable->extractLCS4Pol(chns[0], chns[1], dataTable->includesIsoTime());
    hideExtractionWindow();
    // -- message to the user --
    string message = "";
    message = "Extracted lifht curve from channels " + std::to_string(chns[0]) + " -> " + std::to_string(chns[1]) + "\n" + "Saved to " + dataTable->getExtractedFileName(chns[0], chns[1]);
    popupMessage("Message to you", message);
}
//-------------------------------------------------------------------------------

// - wyswietla w programie sekcje "single spectrum"
void body::display_single_spectrum()
{
    // --- zmiana
    // -- obwarowanie warunkami --
    if (!dataTable->loadedData)
    {
        popupMessage("Error!", "Please, load data first!");
        left_hand_list->SingleSpectrum->setChecked(false);
        return;
    }
    if (dynamic_spectrum_opened)
       kill_dynamic_spectrum();
    else if (rms_section_opened)
        close_rms_section_slot();
    else if (single_spectrum_opened)
        return;

    // -- dodajemy widget do głównego gridu --
    grid->addWidget(ssWidget, 0,1,9,5);
    // -- dodajemy kill singspec do vboxa --
    // -- ustalamy szerokości kolumny --
    grid->setColumnStretch(1,1);
    grid->setColumnStretch(2,2);
    grid->setColumnStretch(3,2);
    grid->setColumnStretch(4,2);
    grid->setColumnStretch(5,2);
    // -- zapelniamy wstepnie single spectrum --
    ssWidget->fillListWithObservations();
    // -- ustawiamy visibility naszego widgetu --
    ssWidget->setVisible(true);
    // -- ustawiamy boola, informujacego co jest akurat otwarte --
    single_spectrum_opened=1;
    // -----------
    setCheckedProperButtons();

    updateBar();
}

// - zamyka sekcję "single spectrum"
void body::kill_single_spectrum()
{
    // - odpinamy od grida -
    grid->removeWidget(ssWidget);
    // - odpinamy od vboxa -
    // - znikamy -
    ssWidget->setVisible(false);
    // - ustawiamy widoczność -
    single_spectrum_opened=0;
    //
    setCheckedProperButtons();

    updateBar();
}

void body::loadTimeSeriesWrapper(QFileDialog* dialog)
{
    dialog->setFileMode(QFileDialog::ExistingFiles);

    if (!dialog->exec())
        return;

    const QStringList selectedFiles = dialog->selectedFiles();

    if (selectedFiles.isEmpty())
        return;

    std::vector<std::string> filenames;
    filenames.reserve(selectedFiles.size());

    for (const QString& filename : selectedFiles)
        filenames.push_back(filename.toStdString());

    QFileInfo info(selectedFiles.first());
    working_directory = info.absolutePath().toStdString();

    loadSpectra(filenames);

    if (!dataTable->loadedData ||
        dataTable->spectraTableI.empty())
    {
        return;
    }

    loaded_data = true;

    dynspecWidget->resetHeatMap();
    ssWidget->reset();
    rms_sec_w->fillWithData();

    if (geometry_window_set == 0)
    {
        display_dynamic_spectrum();
        geometry_window_set = 1;
    }

    dynspecWidget->setMapPressed(0, 0);

    this->setWindowTitle(
        QString::fromStdString(
            "RT4SV++: " + dataTable->nameOfSource
        )
    );

    selectorOfRMS->setValuesOfBoxes(
        dataTable->rmsChannelsTab
    );

    selectorOfRMS->setMaximumValues(
        static_cast<int>(
            dataTable->spectraTableI[0].size()
        )
    );
}

// -- to samo robi, co read time series - ale po wcisnieciu przycisku --
void body::load_time_series_AVR()
{
    QFileDialog dialog(nullptr, tr("Select AVR files"), tr(""), tr("AVR files (*AVR.DAT);;All Files (*);;FITS files(*fits)"));
    loadTimeSeriesWrapper(&dialog);
}

void body::load_time_series_FITS()
{
    QFileDialog dialog(nullptr, tr("Select FITS files"), tr(""), tr("FITS files(*fits);;All Files (*);;AVR files (*AVR.DAT)"));
//    dialog.setObjectName("loadFitsFiles");
    loadTimeSeriesWrapper(&dialog);
}


// -- liczy calke z wszystkich widm --
void body::integrate_time_series()
{
    std::vector < int > minmax = readMinMaxValuesFromChannels(*intWidget->startingChannelInt, *intWidget->endingChannelInt);
    int min = minmax[0];
    int max = minmax[1];
    if (min == -1 and max == -1)
        return;
    // --- całka właściwa ---
    try {
        dataTable->integrate4Pols(min, max, dataTable->includesIsoTime());
    } catch (const std::exception& error) {
        popupMessage("Integration error", error.what());
        return;
    }
    // --- wiadomość końcowa ---
    string message = "";
    message = "Integrated over channels " + to_string(min) + " -> " + to_string(max) + "\n" + "Saved to " + dataTable->getIntegrationFileName(min, max);
    closeIntegrateSection();
    popupMessage("Message to you", message);
}


// -- wyswietla widmo dynamiczne --
void body::display_dynamic_spectrum()
{
    if (!dataTable->loadedData)
    {
        popupMessage("Error!", "Please, load data first!");
        left_hand_list->DynamicSpectrum->setChecked(false);
        return;
    }
    if (single_spectrum_opened == 1)
        kill_single_spectrum();
    else if (rms_section_opened == 1)
        close_rms_section_slot();
    else if (dynamic_spectrum_opened == 1)
        dynspecWidget->resetHeatMap();
    // -- chwilunia --
    if (!dynspecWidget->firstPlotDone)
        dynspecWidget->firstPlotOnDynamicSpectrum();
    // -- dodajemy widget do grida --
    grid->addWidget(dynspecWidget, 0,1,9,5);
    // -- dodajemy do vbox maina przycisk killujacy dynspec --
    // -- ustalamy szerokości kolumny --
    grid->setColumnStretch(1,1);
    grid->setColumnStretch(2,2);
    grid->setColumnStretch(3,2);
    grid->setColumnStretch(4,2);
    grid->setColumnStretch(5,2);
    // -- visibility --
    dynspecWidget->setVisible(true);
    // -- bool --
    dynamic_spectrum_opened = true;

    setCheckedProperButtons();

    updateBar();
}

// -- zamyka widmo dynamiczne --
void body::kill_dynamic_spectrum()
{
    dynspecWidget->setVisible(false);
    grid->removeWidget(dynspecWidget);
    dynamic_spectrum_opened = false;

    setCheckedProperButtons();

    updateBar();
}

// -- czyta kanały do liczenia rms z pliku 'chan4rms.sv' --
void body::read_chan4rms()
{
    // na początek - sprawdzamy rozmiar pliku:
    ifstream fle_check_tmp( (working_directory + "/" + "chan4rms.sv").c_str(), ios::binary | ios::ate);
    //cout << "rozmiar: " << fle_check_tmp.tellg() << endl;
    if (fle_check_tmp.tellg() < 10)
    {
        fle_check_tmp.close();
        chan4rms_loaded = 0;
        cout << " ---> Are you sure, that \"chan4rms.sv\" contains what it should? It's too small to be correct!" << endl;
        return;
    }
    fle_check_tmp.close();
    // obiekt pliku chan4rms
    ifstream chan4rms_file;
    // otwieramy chan4rms
    chan4rms_file.open((working_directory + "/" + "chan4rms.sv").c_str());
    // bufor
    string bufor;
    // char do sprawdzania, czy linia zaczyna się od #
    char spr;
    // umieszczamy w otoczeniu try... catch... by złapać ewentualny błąd w czytaniu pliku
    try
    {

        if (chan4rms_file.good())
        {
                chan4rms_file.get(spr);
                if (spr != '#')
                {
                    chan4rms_file.seekg(-1, ios::cur);
                    chan4rms_file >> rms_start_channel1;
                    chan4rms_file >> rms_end_channel1;
                    chan4rms_file >> rms_start_channel2;
                    chan4rms_file >> rms_end_channel1;
                }
                else
                {

                    getline(chan4rms_file, bufor);
                    //cout << bufor << endl;
                    chan4rms_file >> rms_start_channel1 >> rms_end_channel1;
                    chan4rms_file >> rms_start_channel2 >> rms_end_channel2;
                }
           chan4rms_loaded = 1;
           cout << "---> chan4rms.sv loaded!\n";
         }
        chan4rms_file.close();
    }

    catch (...)
    {
        chan4rms_file.close();
        chan4rms_loaded = 0;
        cout << " ---> found chan4rms.sv, but did not manage to read it" << endl;
    }

}

// -- czyta wartości kanałów z pliku 'chan4int.sv' --
bool body::read_chan4int()
{
    // na początek - sprawdzamy rozmiar pliku:
    ifstream fle_check_tmp( (working_directory + "/" + "chan4int.sv").c_str(), ios::binary | ios::ate);
    //cout << "rozmiar: " << fle_check_tmp.tellg() << endl;
    if (fle_check_tmp.tellg() < 10)
    {
        fle_check_tmp.close();
        //chan4rms_loaded = 0;
        cout << " ---> Are you sure, that \"chan4int.sv\" contains what it should? It's too small to be correct!" << endl;
        return 0;
    }
    fle_check_tmp.close();

    ifstream chan4int;
    chan4int.open((working_directory + "/" + "chan4int.sv").c_str());
    string bufor;
    char spr;

    try
    {
        if (chan4int.good())
        {
            chan4int.get(spr);
            if (spr != '#')
            {
                chan4int.seekg(-1, ios::cur);
                chan4int >> chan4int_start;
                chan4int >> chan4int_end;
            }
            else
            {
                getline(chan4int, bufor);
                chan4int >> chan4int_start;
                chan4int >> chan4int_end;
            }
        }
        else
        {
            //cout << endl;
            //cout << "----> Could not find chan4int.sv!" << endl;
            chan4int.close();
            return 0;
        }
        chan4int.close();
        return 1;
     }
    catch (...)
    {
        chan4int.close();
        return 0;
    }

}

// -- liczy srednia po predkosci - dla wszystkich epok --
void body::calculate_aver_over_velocity()
{
    std::vector < int > minmax = readMinMaxValuesFromChannels(*averOverVelocityWidget->startingChannelInt, *averOverVelocityWidget->endingChannelInt);
    int min = minmax[0];
    int max = minmax[1];
    if (min == -1 and max == -1)
        return;

    // liczymy aver over velocity
    dataTable->averageOverVelocity4Pols(min, max, dataTable->includesIsoTime());

    string message = "";
    message = "Averaged over channels " + to_string(min) + " -> " + to_string(max) + "\n" + "Saved to " + dataTable->getAverOverVelFileName(min, max);
    closeAOVSection();
    popupMessage("Message to you", message);

}

// -- liczy srednia po czasie - dla jednej epoki --
vector < double > body::average_over_time(int min_epoch, int max_epoch, vector < double > time_series, vector < double >  error)
{
    double suma = 0.0;
    int number_of_epochs;
    number_of_epochs = max_epoch - min_epoch + 1;
    if (number_of_epochs <= 0)
        number_of_epochs = 1;

    // petla liczaca srednia
    for (int i = 0; i < number_of_epochs; i++)
    {
        suma = suma + time_series[min_epoch + i];
    }
    suma = suma / number_of_epochs;

    // peyla liczaca blad
    double sumaer = 0.0;
    for (int i = 0; i < number_of_epochs; i++)
    {
        sumaer = sumaer + error[min_epoch + i];
    }

    sumaer = sumaer / number_of_epochs;

    vector < double > wyniki (2);
    wyniki[0] = suma;
    wyniki[1] = sumaer;

    return wyniki;
}

// -- liczy srednia po czasie - dla wszystkich epok --
void body::calculate_aver_over_time()
{
    // wypisujemy co chcemy
    std::vector < int > minmax = readMinMaxValuesFromEpochs(*averOverTimeWidget->startingChannelInt, *averOverTimeWidget->endingChannelInt);
    int min = minmax[0];
    int max = minmax[1];
    if (min == -1 and max == -1)
        return;

    // wykonujemy właściwej transformacji
    try {
        dataTable->averOverTime4Pols(min, max);
    } catch (const std::exception& error) {
        popupMessage("Time averaging error", error.what());
        return;
    }

    // wiadomość dla usera
    string message;
    message = "Averaged over epochs: " + to_string(min) + " " + " -> " + to_string(max) + "\n";
    message = message + "Saved to " + dataTable->getAverOverTimeFileName(min, max);
    closeAOTSection();
    popupMessage("Message to you", message);
}


// -- liczy VI, FI i chi2red dla wszystkich kanałów --
void body::calculate_spectral_index()
{
    // Read epoch range from spin boxes
    const std::vector<int> minmax = readMinMaxValuesFromEpochs(
        *SpectralIndexWidget->startingChannelInt,
        *SpectralIndexWidget->endingChannelInt
    );

    if (minmax[0] == -1 || minmax[1] == -1)
        return;

    const int min = minmax[0];
    const int max = minmax[1];

    const double relativeError = SpectralIndexWidget->relativeErrorBox->value();
    try {
        dataTable->spectralIndex4Pol(min, max, relativeError);
    } catch (const std::exception& error) {
        popupMessage("Variability calculation error", error.what());
        return;
    }

    // Build output message
    std::string message =
        "Spectral-indexed over epochs: " +
        std::to_string(min) + " -> " +
        std::to_string(max) + "\n";

    message += "VI Saved to " +
        dataTable->getVIFileName(min, max) + "\n";

    message += "FI Saved to " +
        dataTable->getFIFileName(min, max) + "\n";

    message += "Chi2Red Saved to " +
        dataTable->getChi2RedFileName(min, max) + "\n";

    closeSPINDSection();
    popupMessage("Message to you", message);
}

void body::save_all_to_gnuplot_slot()
{
    dataTable->saveAllSpectra();
    // - zapisujemy wiadomość -
    std::string message = "Saved all spectra to directory: " + dataTable->saveDirectory;
    // - wyświetlamy -
    popupMessage("Message to you!", message);
}

// -- przeładowuje obecnie załadowane dane --
void body::reload_slot()
{
    if (loaded_data == 0)
    {
        popupMessage("Error!" ,"Please, load data first!");
        return;
    }

    if (dataTable->fileNamesTab.size() != 0)
    {
        // --- tymczasowo ---
        const auto filenames = dataTable->fileNamesTab;
        loadSpectra(filenames);
        // -------------------
        // -- zapełniamy danymi sekcję RMS --
        rms_sec_w->fillWithData();
        // -- updatujemy widmo dynamiczne --
        dynspecWidget->setMapPressed(0,0);
        dynspecWidget->resetHeatMap();
        // -- i również widmo zwykłe --
        ssWidget->reset();
        // -- i RMS section --
        rms_sec_w->fillWithData();
    }
}

// -- czyta nazwy plików z pliku 'flagged_obs.dat' --
bool body::read_flagged_files()
{
    flagged_avr_files.clear();
    ifstream flagfile;
    flagfile.open((working_directory + "/" + "flagged_obs.dat").c_str());
    if (!flagfile.good())
    {
        cout << "No flagfile_obs.dat file" << endl;
        return false;
    }

    string bufor_do_listy; // maly bufor do przechowywania linii z listy

    // - petla wczytujaca pliki z obserwacjami -
    while(flagfile.good())
    {
      // czytamy linie z pliku
      getline(flagfile, bufor_do_listy);
      // jesli jest zerowej dlugosci, to mamy koniec pliku i wywalamy z petli
      if(bufor_do_listy.size() < 1)
      {
        break;
      }
      // czytamy plik z listy
      flagged_avr_files.push_back(bufor_do_listy);

    }
    return true;
}

// -- sprawdza, czy podana w argumencie nazwa pliku nie widnieje jako zaflagowana --
bool body::check_if_flagged(string avr_filename)
{
    // jesli nie ma zaladowanych flag to zawsze zwracamy false
    if (flagged_files_loaded == 0)
        return false;

    for (int i = 0; i < flagged_avr_files.size(); i++)
    {
        // albo zwykłe nazwy plików - jak wybieramy z listy
        if (avr_filename == flagged_avr_files[i])
            return true; // jesli znajdziemy na liscie nasza obserwacje - konczymy
        // albo nazwy z pełną ścieżką - jak wybieramy same pliki
        if (avr_filename == working_directory + "/" + flagged_avr_files[i])
            return true; // jesli znajdziemy na liscie nasza obserwacje - konczymy
    }


    return false;
}

/*
// -- funkcja do flagowania zaznaczonej na widmie dynamicznym epoki --
void body::flag_slot()
{
    // zapisujemy nazwe oflagowanego pliku
    string flagged_filename = dataTable->fileNamesTab[xind];

    // -- okno do upewniania sie, ze na pewno chcesz --
    QMessageBox::StandardButton upewka;
    upewka = QMessageBox::question(&window, "Are you sure?", QString::fromStdString("Do you realy want to flag " + flagged_filename + "?"), QMessageBox::Yes| QMessageBox::No);
    if (upewka == QMessageBox::No)
    {
        return;
    }


    flags_number = flags_number + 1;



    // dopisujemy jego nazwe do pliku z flagami
    ofstream flagfile;
    flagfile.open((working_directory + "/" + "flagged_obs.dat").c_str(), ios::app);
    if (!flagfile.good())
        flagfile.open((working_directory + "/" + "flagged_obs.dat").c_str());

    flagfile << flagged_filename << endl;

    cout << endl << "----> flagged " << flagged_filename << endl;

    flagfile.close();

    // oznaczamy obserwacje na widmie dynamicznym
    //QCPItemRect * rectangleflag = new QCPItemRect(&dynamic_spectrum_pl);
    QCPItemRect * tmp = new QCPItemRect(&dynamic_spectrum_pl);
    flagi.push_back(tmp);
    QBrush pen;
    QPen pennywise;
    pen.setColor(Qt::black);
    pennywise.setColor(Qt::black);
    flagi[flags_number-1]->setBrush(pen);
    flagi[flags_number-1]->setPen(pennywise);
    flagi[flags_number-1]->topLeft->setCoords(double(xind)-0.5, dataTable->velocityTable[xind][0]);
    //cout << dataTable->velocityTable[xind][0] << endl;
    //cout << dataTable->velocityTable[xind][dataTable->velocityTable[xind].size()-1] << endl;
    flagi[flags_number-1]->bottomRight->setCoords(double(xind)+0.5, dataTable->velocityTable[xind][dataTable->velocityTable[xind].size()-1]);

    flagi[flags_number-1]->setLayer("flags");
    dynamic_spectrum_pl.moveLayer(flagi[flags_number-1]->layer(), colorMap->layer(), QCustomPlot::limAbove );
    dynamic_spectrum_pl.replot();
    flagged_files_on_spectrum = 1;
    string message;
    message = "Flagged " + flagged_filename + "\nRELOAD the data to make changes";
    QMessageBox::information(&window, tr("Message to you"), QString::fromStdString(message));

}
*/


void body::export_file_for_dynamic_spectrum()
{
    // -- inty z przechowywanymi granicami --
    std::vector < int > minmaxchannels = readMinMaxValuesFromChannels(*exDynspWidget->startChannelSpinBox, *exDynspWidget->endChannelSpinBox);
    std::vector < int > minmaxepochs = readMinMaxValuesFromEpochs(*exDynspWidget->startEpochSpinBox, *exDynspWidget->endEpochSpinBox);

    int min, max, min_epoch, max_epoch;
    min = minmaxchannels[0];
    max = minmaxchannels[1];
    min_epoch = minmaxepochs[0];
    max_epoch = minmaxepochs[1];
    if(min == -1 || max == -1 || min_epoch == -1 || max_epoch == -1)
        return;
    dataTable->saveDynamicSpectrumToFile(min_epoch, max_epoch, min, max, dataTable->includesIsoTime());

    // wiadomość końcowa
    string message = "";
    message = "Dynamic spectrum over channels " + to_string(min) + " -> " + to_string(max) + "\n" + "Saved to " + dataTable->getDynSpecFileName(min_epoch, max_epoch);
    popupMessage("Message to you", message);

    // -- zamykamy sekcje dynspec --
    closeWDSection();
}

void body::open_rms_section_slot()
{
    // -- obwarowanie warunkami --
    if (!dataTable->loadedData)
    {
        popupMessage("Error!", "Please, load data first!");
        left_hand_list->RMSSection->setChecked(false);
        return;
    }
    if (dynamic_spectrum_opened)
       kill_dynamic_spectrum();
    else if (single_spectrum_opened)
        kill_single_spectrum();
    else if (rms_section_opened)
        return;
    // ----------------------------

    if(rms_sec_w->popupWindowOpened)
    {
        rms_sec_w->closePopupWindowSlot();
        rms_sec_w->popupWindowOpened = false;
    }

    // dodajemy do grida widget sekcji
    grid->addWidget(rms_sec_w, 0, 1, 9, 5);

    // dodajemy zamykający button do głównego panelu

    // zapełniamy danymi
    rms_sec_w->fillWithData();

    // ustalamy szerokość kolumn
    grid->setColumnStretch(1,1);
    grid->setColumnStretch(2,2);
    grid->setColumnStretch(3,2);
    grid->setColumnStretch(4,2);
    grid->setColumnStretch(5,2);

    rms_section_opened = true;
    setCheckedProperButtons();
    // -- ustalamy visibilities --
    rms_sec_w->setVisible(true);

    updateBar();
}

void body::close_rms_section_slot()
{
    // ustalamy visibilities
    rms_sec_w->setVisible(false);

    // odpinamy od grida
    grid->removeWidget(rms_sec_w);

    // ustalamy wartość boola
    rms_section_opened = false;
    setCheckedProperButtons();

    updateBar();
}


//void body::autorange_plot(QCustomPlot * plot)
//{
//    plot->rescaleAxes();
//    double max_x, min_x, max_y, min_y;
//    max_x = plot->xAxis->range().upper;
//    min_x = plot->xAxis->range().lower;
//    max_y = plot->yAxis->range().upper;
//    min_y = plot->yAxis->range().lower;
//    double diffrence_x = max_x - min_x;
//    double diffrence_y = max_y - min_y;
//    plot->xAxis->setRange(min_x - (0.05 * diffrence_x), max_x + (0.05 * diffrence_x));
//    plot->yAxis->setRange(min_y - (0.05 * diffrence_y), max_y + (0.05 * diffrence_y));
//    plot->replot();
//}


void body::darkModeSlot()
{
    set_dark_mode(left_hand_list->DarthMode->isChecked());
    saveBooleanPreference("Appearance/darkMode", dark_mode_enabled);
}
void body::darkModeAction()
{
    set_dark_mode(darthModeA->isChecked());
    saveBooleanPreference("Appearance/darkMode", dark_mode_enabled);
}

void body::set_dark_mode(bool mode)
{
    dark_mode_enabled = mode;
    darthModeA->setChecked(mode);
    left_hand_list->DarthMode->setChecked(mode);
    this->darthMode(mode);
    dynspecWidget->darthMode(mode);
    ssWidget->darthMode(mode);
    rms_sec_w->darthMode(mode);
    left_hand_list->darthMode(mode);
    if (auto* branding = superMegaMenuBar->cornerWidget(Qt::TopRightCorner))
    {
        if (auto* label = branding->findChild<QLabel*>("universityBrandingText"))
        {
            const QString color = mode ? "#BDBDBD" : "#424242";

            label->setStyleSheet(QString(
                "QLabel#universityBrandingText {"
                " background: transparent;"
                " border: none;"
                " color: %1;"
                " font-size: 12px;"
                " font-family: silka;"
                "}"
            ).arg(color));

            QPalette palette = label->palette();
            palette.setColor(QPalette::WindowText, QColor(color));
            label->setPalette(palette);
        }
    }


}

void body::darthMode(bool mode){
    if (mode){
        this->customizeApperance();
    }
    else{
        this->customizeApperanceLight();
    }
}

// -----------------------------------------------------------------------------------
void body::openIntegrateSection()
{
    // jeśli dane nie są załadowane
    if (dataTable->loadedData == 0)
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();
    // jeśli otwarte jest widmo dynamiczne, ustal text edity na granice tegoż
    if(dynamic_spectrum_opened == 1)
    {
        intWidget->startingChannelInt->setValue(dynspecWidget->minRangeVelIndex+1);
        intWidget->endingChannelInt->setValue(dynspecWidget->maxRangeVelIndex+1);
    }

    // - ustawiamy boola, informującego o otwarciu sekcji -
    integrate_window_opened = 1;

    // - przypinamy do vboxa -
    //left_hand_list->appendWidget(intWidget);
    intWidget->setVisible(true);
}

// -----------------------------------------------------------------------------------
void body::closeIntegrateSection()
{
    // - znikamy widget -
    intWidget->setVisible(false);
    // - odpinamy od vboxa -
    //left_hand_list->deleteWidgetFromList(intWidget);
    // - ustalamy boola -
    integrate_window_opened = 0;
}

// -----------------------------------------------------------------------------------
void body::openAOVSection()
{
    // jeśli dane nie są załadowane
    if (dataTable->loadedData == 0)
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();
    // jeśli otwarte jest widmo dynamiczne, ustal text edity na granice tegoż
    if(dynamic_spectrum_opened == 1)
    {
        averOverVelocityWidget->startingChannelInt->setValue(dynspecWidget->yIndex+1-1);
        averOverVelocityWidget->endingChannelInt->setValue(dynspecWidget->yIndex+1+1);
    }

    // - ustawiamy boola, informującego o otwarciu sekcji -
    aver_over_velocity_window_opened = 1;

    // - przypinamy do vboxa -
    //left_hand_list->appendWidget(averOverVelocityWidget);

    // - pokazujemy -
    averOverVelocityWidget->setVisible(true);
}

// -----------------------------------------------------------------------------------
void body::closeAOVSection()
{
    // - znikamy widget -
    averOverVelocityWidget->setVisible(false);
    // - odpinamy od vboxa -
    //left_hand_list->deleteWidgetFromList(averOverVelocityWidget);
    // - ustalamy boola -
    aver_over_velocity_window_opened = 0;
}

// -----------------------------------------------------------------------------------
void body::openAOTSection()
{
    // jeśli dane nie są załadowane
    if (dataTable->loadedData == 0)
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();
    // jeśli otwarte jest widmo dynamiczne, ustal text edity na granice tegoż
    if(dynamic_spectrum_opened == 1)
    {
        averOverTimeWidget->startingChannelInt->setValue(dynspecWidget->minObsNumber+1);
        averOverTimeWidget->endingChannelInt->setValue(dynspecWidget->maxObsNumber+1);
    }

    // ustalamy boola
    aver_over_time_window_opened = 1;

    // - przypinamy do vboxa -
    //left_hand_list->appendWidget(averOverTimeWidget);

    // - pokazujemy -
    averOverTimeWidget->setVisible(true);
}

// -----------------------------------------------------------------------------------
void body::closeAOTSection()
{
    // - znikamy -
    averOverTimeWidget->setVisible(false);

    // - odpinamy od vboxa -
    //left_hand_list->deleteWidgetFromList(averOverTimeWidget);

    // - zmieniamy boola -
    aver_over_time_window_opened = 0;
}

// -- layout do liczenia VI FI i chi2red --

void body::openSPINDSection()
{
    if (!dataTable->loadedData)
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }

    closeOtherSections();

    // Set epoch range from the dynamic spectrum
    if (dynamic_spectrum_opened)
    {
        SpectralIndexWidget->startingChannelInt->setValue(
            static_cast<int>(dynspecWidget->minObsNumber + 1)
        );

        SpectralIndexWidget->endingChannelInt->setValue(
            static_cast<int>(dynspecWidget->maxObsNumber + 1)
        );
    }

    SpectralIndexWidget->setVisible(true);
    spind_window_opened = 1;
}


// -- zamyka layout do liczenia VI FI i chi2red --
void body::closeSPINDSection()
{
    // - znikamy widget -
    SpectralIndexWidget->setVisible(false);

    // - odpinamy od vboxa -
    //left_hand_list->deleteWidgetFromList(SpectralIndexWidget);

    // - usrtawiamy boola -
    spind_window_opened = 0;
}
void body::openWDSection()
{
    // jeśli dane nie są załadowane
    if (dataTable->loadedData == 0)
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();

    // dla otwarteg owidma dynczmicznego - zapełniamy text edity
    if(dynamic_spectrum_opened== 1)
    {
        exDynspWidget->startChannelSpinBox->setValue(dynspecWidget->minRangeVelIndex+1);
        exDynspWidget->endChannelSpinBox->setValue(dynspecWidget->maxRangeVelIndex+1);
        exDynspWidget->startEpochSpinBox->setValue(dynspecWidget->minObsNumber+1);
        exDynspWidget->endEpochSpinBox->setValue(dynspecWidget->maxObsNumber+1);
    }

    // przypinamy do vboxa
    //left_hand_list->appendWidget(exDynspWidget);
    // ustalamy visibility
    exDynspWidget->setVisible(true);

    // ustalamy boola
    wd_section_opened = 1;
}

void body::closeWDSection()
{
    // -- znikamy --
    exDynspWidget->setVisible(false);
    // -- odpinamy od vboxa --
    //left_hand_list->deleteWidgetFromList(exDynspWidget);
    // -- ustalamy boola --
    wd_section_opened = 0;
}

void body::openCALSection()
{
    // jeśli dane nie są załadowane
    if (dataTable->loadedData == 0)
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();
    // ------------------------------------------------------------
    // -- setujemy default na labele --
    if (caltabs_loaded == 0)
    {
        calibrateWidget->caltabL1LoadedLabel->setText(QString::fromStdString("Not loaded!"));
        calibrateWidget->caltabR1LoadedLabel->setText(QString::fromStdString("Not loaded!"));
    }
    else
    {
        calibrateWidget->caltabL1LoadedLabel->setText(QString::fromStdString("Loaded"));
        calibrateWidget->caltabR1LoadedLabel->setText(QString::fromStdString("Loaded"));
    }
    // ------------------------------------------------------------
    // -- ustawiamy napis na przycisku, w zależności od tego czy kalibrowaliśmy czy nie --
    if (calibration_done == 0)
    {
        calibrateWidget->make->setText("Calibrate");
        calibrateWidget->make->setDown(false);
    }
    else if (calibration_done == 1)
    {
        calibrateWidget->make->setText("Uncalibrate");
        calibrateWidget->make->setDown(true);
    }
    // ------------------------------------------------------------
    // -- dodajemy do vboxa --
    //left_hand_list->appendWidget(calibrateWidget);
    // -- ustawiamy visibility --
    calibrateWidget->setVisible(true);
    // -- ustawiamy boola --
    calibration_section_opened = 1;
}

void body::closeCALSection()
{
    // -- znikamy --
    calibrateWidget->setVisible(false);
    // -- odpinamy od vboxa --
    //left_hand_list->deleteWidgetFromList(calibrateWidget);
    // -- ustawiamy boola --
    calibration_section_opened = 0;
}

// -----------------------------------------------------------------------------------

std::vector<int> body::readMinMaxValuesFromChannels(
    QSpinBox& minChannel,
    QSpinBox& maxChannel)
{
    if (dataTable->spectraTableI.empty())
        return {-1, -1};

    const int channelCount =
        static_cast<int>(dataTable->spectraTableI[0].size());

    if (channelCount == 0)
        return {-1, -1};

    const int min = minChannel.value();
    const int max = std::min(maxChannel.value(), channelCount);

    if (min < 1 || min > channelCount || min > max)
    {
        popupMessage("Error!", "Invalid channel range!");
        return {-1, -1};
    }

    return {min, max};
}


// -----------------------------------------------------------------------------------

std::vector<int> body::readMinMaxValuesFromEpochs(
    QSpinBox& minEpoch,
    QSpinBox& maxEpoch)
{
    const int epochCount =
        static_cast<int>(dataTable->spectraTableI.size());

    if (epochCount == 0)
        return {-1, -1};

    const int min = minEpoch.value();
    const int max = std::min(maxEpoch.value(), epochCount);

    if (min < 1 || min > epochCount || min > max)
    {
        popupMessage("Error!", "Invalid epoch range!");
        return {-1, -1};
    }

    return {min, max};
}


// -----------------------------------------------------------------------------------
void body::connectSectionsToSlots()
{
    // integrate
    QObject::connect(intWidget->make, SIGNAL(clicked()), this, SLOT(integrate_time_series()));
    QObject::connect(intWidget->cancel, SIGNAL(clicked()), this, SLOT(closeIntegrateSection()));
    // AOV
    QObject::connect(averOverVelocityWidget->make, SIGNAL(clicked()), this, SLOT(calculate_aver_over_velocity()));
    QObject::connect(averOverVelocityWidget->cancel, SIGNAL(clicked()), this, SLOT(closeAOVSection()));
    // AOT
    QObject::connect(averOverTimeWidget->make, SIGNAL(clicked()), this, SLOT(calculate_aver_over_time()));
    QObject::connect(averOverTimeWidget->cancel, SIGNAL(clicked()), this, SLOT(closeAOTSection()));
    // SPIND
    QObject::connect(SpectralIndexWidget->make, SIGNAL(clicked()), this, SLOT(calculate_spectral_index()));
    QObject::connect(SpectralIndexWidget->cancel, SIGNAL(clicked()), this, SLOT(closeSPINDSection()));
    // WD
    QObject::connect(exDynspWidget->make, SIGNAL(clicked()), this, SLOT(export_file_for_dynamic_spectrum()));
    QObject::connect(exDynspWidget->cancel, SIGNAL(clicked()), this, SLOT(closeWDSection()));
    // CAL
    QObject::connect(calibrateWidget->make, SIGNAL(clicked()), this, SLOT(calibrate_button()));
    QObject::connect(calibrateWidget->cancel, SIGNAL(clicked()), this, SLOT(closeCALSection()));
    QObject::connect(calibrateWidget->loadCaltabL1, SIGNAL(clicked()), this, SLOT(load_l1_caltab_button()));
    QObject::connect(calibrateWidget->loadCaltabR1, SIGNAL(clicked()), this, SLOT(load_r1_caltab_button()));
}

// -----------------------------------------------------------------------------------
void body::closeOtherSections()
{
    if(wd_section_opened)
       closeWDSection();
    if (calibration_section_opened)
       closeCALSection();
    if (integrate_window_opened)
       closeIntegrateSection();
    if (aver_over_time_window_opened)
        closeAOTSection();
    if (spind_window_opened)
        closeSPINDSection();
    if (aver_over_velocity_window_opened)
        closeAOVSection();
}
// -- do przycisku --
void body::load_l1_caltab_button()
{
    string nazwa_pliku; // string z nazwa pliku
    QString fileName;// qstring z nazwa pliku
    // otwieramy file selectora
    fileName = QFileDialog::getOpenFileName(&window,tr("Select LHC caltab"), tr(""), tr("All Files (*)")); // qfile dialog
    // eksportujemy nazwę pliku do zmiennej string
    nazwa_pliku = fileName.toStdString();
    // ladujemy caltab
    dataTable->loadLHCCaltab(nazwa_pliku);
}

// -- do przycisku --
void body::load_r1_caltab_button()
{
    string nazwa_pliku; // string z nazwa pliku
    QString fileName;// qstring z nazwa pliku
    // otwieramy file selectora
    fileName = QFileDialog::getOpenFileName(&window,tr("Select RHC caltab"), tr(""), tr("All Files (*)")); // qfile dialog
    // eksportujemy nazwę pliku do zmiennej string
    nazwa_pliku = fileName.toStdString();
    // ladujemy caltab
    dataTable->loadRHCCaltab(nazwa_pliku);
}

void body::calibrate_button()
{
    dataTable->calibrateAll(true);
}

double body::readNumberFromQTextEdit(QTextEdit *box)
{
    /*
     * Prosta metoda, czytająca numer z QTextEdit i konwertująca go na double
     * Dodatkowo posiada kilka zabezpieczeń na wypadek nieprawidłowego wypełnienia
     */
    double returnedValue;
    QString bufor = box->toPlainText();
    if (bufor.toStdString() == "")
    {
        popupMessage("Error!", "Fill text editors with text!");
        return 0.0;
    }
    try
    {
        returnedValue = bufor.toDouble();
    }
    catch(...)
    {
        popupMessage("Error!", "Error while converting values");
        return 0.0;
    }
    return returnedValue;
}

void body::popupMessage(std::string message_type, std::string message_text)
{
    CustomMessageBox ee(
                QString::fromStdString(message_type),
                QString::fromStdString(message_text),
                nullptr,
                this->dark_mode_enabled);
    ee.exec();
}


void body::runLoading(
    const std::function<void(
        const spectral_container::ProgressCallback&
    )>& loader
)
{
    QProgressDialog dialog(this);
    dialog.setWindowTitle("Loading spectra");
    dialog.setLabelText("Preparing files...");
    dialog.setRange(0, 1);
    dialog.setValue(0);
    dialog.setCancelButton(nullptr);
    dialog.setMinimumDuration(0);
    dialog.setWindowModality(Qt::WindowModal);
    dialog.setAutoClose(false);
    dialog.setAutoReset(false);

    // -- own style --
    auto* bar = new QProgressBar(&dialog);
    bar->setTextVisible(true);
    bar->setStyleSheet(R"(
        QProgressBar {
            background-color: #303030;
            border: 1px solid #555555;
            border-radius: 4px;
            text-align: center;
            color: white;
            min-height: 20px;
        }
        QProgressBar::chunk {
            background-color: #C2185B;
            border-radius: 3px;
        }
    )");
    dialog.setBar(bar);

    dialog.show();
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    bool initialized = false;

    auto progress = [&dialog, &initialized](
        std::size_t current,
        std::size_t total)
    {
        if (!initialized) {
            dialog.setRange(0, static_cast<int>(total));
            initialized = true;
        }

        dialog.setLabelText(
            QString("Loading spectra: %1 / %2")
                .arg(current)
                .arg(total)
        );
        

        dialog.setValue(static_cast<int>(current));
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    };

    loader(progress);
    dialog.hide();
}


void body::loadSpectra(
    const std::vector<std::string>& filenames
)
{
    if (filenames.empty())
        return;

    runLoading([this, &filenames](const auto& progress)
    {
        dataTable->loadDataFromList(filenames, progress);
    });
}

void body::loadSpectra(const std::string& listFile)
{
    runLoading([this, &listFile](const auto& progress)
    {
        dataTable->loadDataFromList(listFile, progress);
    });
}

