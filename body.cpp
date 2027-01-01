#include "UI/export_destination.h"
#include "UI/spectrum_3d_widget.h"
#include "UI/sidelobe_analysis_widget.h"
#include "UI/rendering_diagnostics.h"
#include "interface/storage_settings.h"
#include "body.h"
#include "UI/update_notifications.h"
#include "interface/cli_runner.h"
#include <QScopedValueRollback>
#include <QObject>
#include <QApplication>
#include <QPushButton>
#include <QMainWindow>
#include <QStatusBar>
#include <QSizeGrip>
#include <QStyleFactory>
#include <QLabel>
#include <QtGui>
#include <iostream>
#include <fstream>
#include <exception>
#include <vector>
#include <string>
#include <QProgressDialog>
#include <QThread>
#include <atomic>
#include <memory>
#include <QMessageBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSignalBlocker>
#include <QScopeGuard>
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
#include <QStyle>
#include <QByteArray>
#include <QTimer>
#include <QEvent>
#include <QDebug>
#include <QFile>

namespace {
constexpr auto exportFormatKey = "Export/format";
constexpr auto csvSeparatorKey = "Export/csvSeparator";
constexpr auto includeIsoTimeKey = "Export/includeIsoTime";
constexpr auto dynamicLogScaleKey = "DynamicSpectrum/logScale";
constexpr auto dynamicColorGradientKey = "DynamicSpectrum/colorGradient";

QString readStyleSheet(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "Cannot read stylesheet:" << path << file.errorString();
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

void setDialogButtonRole(QPushButton* button, const char* role, bool darkMode)
{
    button->setProperty("buttonRole", role);
    if (!darkMode) {
        // QDialogButtonBox can resolve the style while laying out its standard buttons.
        button->style()->unpolish(button);
        button->style()->polish(button);
    }
}

void showInformationDialog(QDialog& dialog, QFormLayout& layout, bool darkMode,
                           int verticalSpacing = 10)
{
    QPalette palette = dialog.palette();
    palette.setColor(QPalette::Link, QColor(darkMode ? "#8CC9FF" : "#8E3D61"));
    dialog.setPalette(palette);

    layout.setContentsMargins(20, 20, 20, 20);
    layout.setHorizontalSpacing(16);
    layout.setVerticalSpacing(verticalSpacing);
    layout.setLabelAlignment(Qt::AlignLeft);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    setDialogButtonRole(buttons->button(QDialogButtonBox::Close), "secondary", darkMode);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout.addRow(buttons);
    dialog.exec();
}

void savePreference(const QString& key, const QVariant& value)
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
// -- konstruktor klasy programu --
body::body(
    QWidget* parent,
    const CliOptions& options
) : QMainWindow(parent)
{
    Q_INIT_RESOURCE(resources);
    window.setObjectName("workspace");
    window.setAttribute(Qt::WA_StyledBackground);
    setCentralWidget(&window);
    statusBar()->setSizeGripEnabled(true);
    // KDE's native style may leave QSizeGrip's CE_SizeGrip entirely unpainted
    // even in a resizable normal Wayland window. SSDDR uses Fusion; apply it
    // to the existing Qt-owned grip only, retaining native resize handling
    // and the application's own style and status-bar palette/geometry.
    if (auto* grip = statusBar()->findChild<QSizeGrip*>()) {
        if (auto* gripStyle = QStyleFactory::create(QStringLiteral("Fusion"))) {
            gripStyle->setParent(grip);
            grip->setStyle(gripStyle);
        }
    }
    for (auto* view : {static_cast<QWidget*>(dynspecWidget), static_cast<QWidget*>(ssWidget),
                       static_cast<QWidget*>(rms_sec_w), static_cast<QWidget*>(lightCurveWidget)}) {
        view->setParent(&window);
        view->hide();
    }
    startupFlaggedFile = options.flaggedFile;
    welcome = new WelcomeWidget(&window);
    welcome->hide();
    connect(welcome, &WelcomeWidget::openFits, this, &body::load_time_series_FITS);
    connect(welcome, &WelcomeWidget::openList, this, &body::openObservationList);
    connect(welcome, &WelcomeWidget::openPattern, this, &body::openDirectoryPattern);
    connect(welcome, &WelcomeWidget::resumeRequested, this, [this] {
        if (resumableView)
            showView(resumableView);
    });
    connect(welcome, &WelcomeWidget::sessionRequested, this, [this](const Session& session) {
        openSession(session);
    });

    QSettings settings("NCU", "RT4SV++");
    const auto exportFormat = settings.value(exportFormatKey).toString() == "csv"
        ? spectral_container::ExportFormat::Csv : spectral_container::ExportFormat::Text;
    const char csvSeparator = settings.value(csvSeparatorKey).toString() == ";" ? ';' : ',';
    dataTable.setExportFormat(exportFormat, csvSeparator);
    dataTable.setIncludeIsoTime(settings.value(includeIsoTimeKey, false).toBool());
    dataTable.setIncludeVelocityInfo(settings.value("Export/includeVelocityInfo", false).toBool());
    
    window.setVisible(false);
    // -- ustawiamy tytul okna --
    this->setWindowTitle("RT4SV++");
    // -- setting up SUPER MEGA MENU BAR --
    createMenuEntries();
    makeActions();
    updateBar();
    connectActionsInSuperBar();
    connectSomeButtons();
    logScale->setChecked(settings.value(dynamicLogScaleKey, false).toBool());
    dynspecWidget->setLogScale->setChecked(logScale->isChecked());
    dynspecWidget->setLogScale_slot();
    connect(dynspecWidget, &heat_map_widget::addSpectrumRequested, this,
            [this](int epoch, Polarization polarization) {
        ssWidget->addSpectrumToPlot(epoch, polarization);
    });
    rms_sec_w->timeSource = dynspecWidget;
    connect(dynspecWidget, &heat_map_widget::addLightCurveRequested, this,
        [this](double, Polarization polarization) {
            runDataAction(this, tr("Light curve error"), [&] {
                const auto epochs = CurveTimeRange::choose(dynspecWidget,this,tr("Add to Light Curve"));
                if (epochs) lightCurveWidget->addCurve(dynspecWidget->selectedLightCurve(epochs), polarization);
            });
        });
    extractionTime = new CurveTimeRange(dynspecWidget,lcsExtractorWidget);
    static_cast<QVBoxLayout*>(lcsExtractorWidget->layout())->insertWidget(2,extractionTime);
    connect(extractionTime,&CurveTimeRange::validityChanged,lcsExtractorWidget->make,&QPushButton::setEnabled);
    setupAovForm();
    setupIntegrationForm();
    // -- RMS SELECTION --
    connectButtonsOnRmsSelection();
    // --

    // -- University branding in the top-right corner of the menu bar --
    const QPixmap umkLogo(":/images/logo-umk-en.png");
    auto* brandingWidget = new QWidget(superMegaMenuBar);
    brandingWidget->setObjectName("universityBranding");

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
        "<b>NCU</b> | Institute of Astronomy",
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
    grid->setHorizontalSpacing(0);
    grid->addWidget(left_hand_list, 0, 0, 9, 1);
    connect(left_hand_list, &vbox_mainw::viewRequested, this, [this](vbox_mainw::View view) {
        if (dataTable.empty())
            left_hand_list->setActiveView(vbox_mainw::NoView);
        switch (view) {
        case vbox_mainw::DynamicSpectrum:
            display_dynamic_spectrum();
            break;
        case vbox_mainw::SingleSpectrum:
            display_single_spectrum();
            break;
        case vbox_mainw::RmsSection:
            open_rms_section_slot();
            break;
        case vbox_mainw::LightCurve:
            if (!dataTable.empty()) showView(lightCurveWidget);
            break;
        case vbox_mainw::Spectrum3D:
            displaySpectrum3D();
            break;
        case vbox_mainw::NoView:
            break;
        }
    });
    grid->setColumnStretch(0, 0);
    grid->setColumnStretch(1, 1);
    for (int column = 2; column <= 5; ++column)
        grid->setColumnStretch(column, 2);

    // -- setujemy widgety roznych sekcji --
    connectSectionsToSlots();

    set_dark_mode(settings.value("Appearance/darkMode", true).toBool());

    showWelcome();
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
    if (!options.inputFiles.empty()) {
        auto session = Session::fromArguments(options);
        QTimer::singleShot(0, this, [this, session = std::move(session)] {
            openSession(session, true);
        });
    }
}

QString body::sessionDirectory() const
{
    return currentSession ? currentSession->workingDirectory : QDir::currentPath();
}

void body::showWelcome()
{
    if (displayedView && displayedView != welcome)
        resumableView = displayedView;
    closeOtherSections();
    hideNormalizationWindow();
    hideExtractionWindow();
    selectorOfRMS->hide();
    if (rms_sec_w->popupWindowOpened)
        rms_sec_w->closePopupWindowSlot();
    welcome->refresh(!dataTable.empty());
    showView(welcome);
}

void body::closeSession()
{
    if (loading || dataTable.empty()) return;
    if (dataTable.hasEdits() && QMessageBox::question(this, tr("Unsaved spectrum edits"),
        tr("Discard spectrum edits and close the session?")) != QMessageBox::Yes) return;
    showWelcome();
    rms_sec_w->clearData();
    if(spectrum3D_)spectrum3D_->clearDataset();
    if(sidelobe_)sidelobe_->clearDataset();
    lastSampling->setEnabled(false);
    dynspecWidget->clearDataset();
    dataTable = dataTable.emptyWithCurrentSettings(true);
    currentSession.reset();
    resumableView = nullptr;
    ssWidget->reset();
    lightCurveWidget->reset();
    setWindowTitle("RT4SV++");
    statusBar()->clearMessage();
    closeSessionAction->setEnabled(false);
    welcome->refresh(false);
}

void body::openObservationList()
{
    const auto path = QFileDialog::getOpenFileName(this, tr("Open observation list"), sessionDirectory(),
                                                   tr("All files (*)"));
    if (path.isEmpty())
        return;
    CliOptions options;
    options.inputFiles = {path.toStdString()};
    options.flaggedFile = startupFlaggedFile;
    auto session = Session::fromArguments(options);
    session.inputType = Session::InputType::List;
    openSession(std::move(session));
}

void body::openDirectoryPattern()
{
    const auto directory = QFileDialog::getExistingDirectory(this, tr("Select observation directory"),
                                                              sessionDirectory());
    if (directory.isEmpty())
        return;
    CliOptions options;
    options.inputFiles = {QDir(directory).filePath("*.fits").toStdString()};
    options.flaggedFile = startupFlaggedFile;
    auto session = Session::fromArguments(options);
    session.inputType = Session::InputType::Pattern;
    welcome->editAndOpen(std::move(session));
}

void body::showView(QWidget* view)
{
    if (displayedView == view)
        return;

    if (displayedView) {
        displayedView->hide();
        grid->removeWidget(displayedView);
    }

    dynspecWidget->heatMapPlot->resources().trimInactiveSurfaces(view);
    displayedView = view;
    if (displayedView) {
        if (displayedView == welcome)
            grid->addWidget(displayedView, 0, 0, 9, 6);
        else
            grid->addWidget(displayedView, 0, 1, 9, 5);
    }

    left_hand_list->setVisible(displayedView != welcome);
    const bool showDataset = displayedView != welcome && !dataTable.empty();
    backToWelcome->setEnabled(showDataset);
    closeSessionAction->setEnabled(!dataTable.empty());
    reload->setEnabled(showDataset);
    openDynamicSpectrumA->setEnabled(showDataset);
    openSingleSpectrumA->setEnabled(showDataset);
    openRmsSectionA->setEnabled(showDataset);
    openLightCurveA->setEnabled(showDataset);
    openSpectrum3D_->setEnabled(showDataset);
    openSidelobe_->setEnabled(showDataset);
    auto tab = vbox_mainw::NoView;
    if (displayedView == dynspecWidget)
        tab = vbox_mainw::DynamicSpectrum;
    else if (displayedView == ssWidget)
        tab = vbox_mainw::SingleSpectrum;
    else if (displayedView == rms_sec_w)
        tab = vbox_mainw::RmsSection;
    else if (displayedView == lightCurveWidget)
        tab = vbox_mainw::LightCurve;
    else if (spectrum3D_ && displayedView == spectrum3D_)
        tab = vbox_mainw::Spectrum3D;
    left_hand_list->setActiveView(tab);
    updateBar();
    if (displayedView) {
        displayedView->show();
        grid->activate();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    }
}

void body::createMenuEntries()
{
    superMegaMenuBar->addMenu(filesM);
    superMegaMenuBar->addMenu(advancedM);
    superMegaMenuBar->addMenu(dynSpecM);
    superMegaMenuBar->addMenu(singSpecM);
    superMegaMenuBar->addMenu(rmsSecM);
    superMegaMenuBar->addMenu(lightCurveM);
    superMegaMenuBar->addMenu(helpM);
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
    filesM->addAction(tr("Open observation list…"), this, &body::openObservationList);
    filesM->addAction(tr("Open directory by pattern…"), this, &body::openDirectoryPattern);
    filesM->addAction(reload);
    backToWelcome = filesM->addAction(tr("Back to welcome screen"), this, &body::showWelcome);
    backToWelcome->setObjectName("backToWelcome");
    closeSessionAction = filesM->addAction(tr("Close current session"), this, &body::closeSession);
    closeSessionAction->setObjectName("closeCurrentSession");
    backToWelcome->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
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
    setRmsChannelsA->setText("Noise estimator and windows…");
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
    openSpectrum3D_=advancedM->addAction(tr("3D Spectrum"),this,&body::displaySpectrum3D);
    openSidelobe_=advancedM->addAction(tr("Sidelobe Analysis"),this,&body::displaySidelobe);
    openSidelobe_->setObjectName("openSidelobeAnalysis");
    openLightCurveA->setText(tr("Show light curve"));
    advancedM->addAction(openLightCurveA);
    connect(openLightCurveA, &QAction::triggered, this, [this] {
        if (!dataTable.empty()) showView(lightCurveWidget);
    });
    lightCurveM->addAction(tr("Remove last curve"), lightCurveWidget, &light_curve_widget::removeLast);
    lightCurveM->addAction(tr("Clear collection"), lightCurveWidget, &light_curve_widget::clear);
    lightCurveM->addAction(tr("Reset zoom"), lightCurveWidget, &light_curve_widget::resetZoom);
    lightCurveM->addAction(tr("Export collected curves"), lightCurveWidget, &light_curve_widget::exportCurves);
    advancedM->addAction(openRmsSectionA);
    advancedM->addSeparator();
    advancedM->addAction(openIntegrationA);
    lastSampling->setObjectName("lastIntegrationSampling");
    advancedM->addAction(lastSampling);
    lastSampling->setEnabled(false);
    advancedM->addAction(openAverOverVelA);
    advancedM->addAction(openAverOverTimeA);
    advancedM->addAction(openSpindicateA);
    advancedM->addAction(extractLCSA);
    advancedM->addAction(openExportDynSpectrumA);
    //advancedM->addAction(openCalibrateSectionA);
    advancedM->addSeparator();
    advancedM->addAction(darthModeA);
    auto* colors = new QMenu(tr("Color Scale"), dynSpecM);
    auto* colorChoices = new QActionGroup(colors);
    const auto savedColor = QSettings("NCU", "RT4SV++").value(dynamicColorGradientKey).toString();
    QAction* selectedColor = nullptr;
    QAction* defaultColor = nullptr;
    const struct {
        const char* name;
        rt4plot::Palette preset;
    } presets[] = {
        {"Jet", rt4plot::Palette::Jet},
        {"Grayscale", rt4plot::Palette::Grayscale},
        {"Thermal", rt4plot::Palette::Thermal},
        {"Polar", rt4plot::Palette::Polar},
        {"Hot", rt4plot::Palette::Hot},
        {"Cold", rt4plot::Palette::Cold}
    };
    for (const auto& choice : presets) {
        auto* action = colors->addAction(tr(choice.name));
        action->setCheckable(true);
        action->setData(int(choice.preset));
        colorChoices->addAction(action);
        if (choice.preset == rt4plot::Palette::Jet)
            defaultColor = action;
        if (savedColor == QLatin1String(choice.name))
            selectedColor = action;
        connect(action, &QAction::triggered, this, [this, choice] {
            dynspecWidget->setColorGradient(choice.preset);
            savePreference(dynamicColorGradientKey, QString::fromLatin1(choice.name));
        });
    }
    if (!selectedColor)
        selectedColor = defaultColor;
    selectedColor->setChecked(true);
    dynspecWidget->setColorGradient(static_cast<rt4plot::Palette>(selectedColor->data().toInt()));
    auto* exportSettingsAction = advancedM->addAction(tr("Export settings…"));
    connect(exportSettingsAction, &QAction::triggered, this, &body::showExportSettings);
    renderingControls=new RenderingControls(*this,*advancedM,plotResources,dataTable);
    advancedM->addSeparator();
    advancedM->addAction(setRmsChannelsA);
    advancedM->addSeparator();
    new UpdateNotifications(*this, *advancedM, QCoreApplication::applicationVersion());
    helpM->addAction(tr("Shortcuts"), this, &body::showShortcutHelp);
    helpM->addAction(tr("About"), this, &body::showAbout);
    // -----------------------
    showIonDS->setText("Show I on dynamic spectrum");
    showVonDS->setText("Show V on dynamic spectrum");
    showLHConDS->setText("Show LHC on dynamic spectrum");
    showRHConDS->setText("Show RHC on dynamic spectrum");
    rotatePlus->setText("Rotate +");
    rotateMinus->setText("Rotate -");
    save->setText("Save all edited files…");
    recalIVA->setText("Recalibrate I and V from L/RHC");
    flagA->setText("Flag");

    makeLCS->setText("Export light curve");
    makeSpectrumHMW->setText("Export spectrum");
    logScale->setText("Set log color scale");
    rotate_IVLR->setText("Rotate L/RHC together");
    resetDS->setText("Reset map and analysis range");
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
    dynSpecM->addAction(dynspecWidget->rotateRange);
    dynSpecM->addAction(dynspecWidget->rotationInfo);
    dynSpecM->addAction(dynspecWidget->undoRotation);
    dynSpecM->addAction(dynspecWidget->undoAllRotations);
    dynSpecM->addAction(dynspecWidget->saveCurrent);
    dynSpecM->addAction(save);
    dynSpecM->addAction(recalIVA);
    dynSpecM->addAction(rotate_IVLR);
    dynSpecM->addSeparator();
    dynSpecM->addAction(resetDS);
    dynSpecM->addSeparator();
    dynSpecM->addMenu(colors);
    dynSpecM->addAction(logScale);
    auto* observationGaps = dynSpecM->addAction(tr("Observation gaps…"));
    observationGaps->setObjectName("dynamicSpectrumObservationGaps");
    connect(observationGaps, &QAction::triggered, dynspecWidget, &heat_map_widget::configureObservationGaps);
    auto* exportMapImage = dynSpecM->addAction(tr("Export plot as PNG…"));
    exportMapImage->setObjectName("dynamicSpectrumExportPng");
    connect(exportMapImage, &QAction::triggered, this, [this] {
        if (dataTable.empty()) return;
        const auto suggested = (std::filesystem::u8path(working_directory) / "dynamic-spectrum.png").u8string();
        const auto destination = chooseExportPath(this, suggested);
        if (!destination) return;
        auto* chart = dynspecWidget->heatMapPlot;
        if (!chart->exportRaster(QString::fromStdString(*destination), chart->size(), chart->devicePixelRatioF()))
            QMessageBox::warning(this, tr("Export error"), tr("Could not save the Dynamic Spectrum PNG."));
        else if (automaticExportDestination()) popupMessage("Dynamic Spectrum exported", "Saved PNG to " + *destination);
    });
    dynSpecM->addSeparator();
    dynSpecM->addAction(normalize);
    dynSpecM->addAction(cancelNormalize);
    dynSpecM->addSeparator();
    dynSpecM->addAction(showCV);
    // -----------------------
    exportAllSpectraA->setText(tr("Export all observations…"));
    setDefaultRangeA->setText(tr("Reset plot range"));
    eraseLastGraphA->setText(tr("Remove last trace"));
    exportSpectraFromGraphA->setText(tr("Export plotted observations…"));
    // --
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
    exportRmsVsTimeA->setText("Export noise vs time");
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
    dynSpecM->menuAction()->setVisible(displayedView == dynspecWidget);
    singSpecM->menuAction()->setVisible(displayedView == ssWidget);
    rmsSecM->menuAction()->setVisible(displayedView == rms_sec_w);
    lightCurveM->menuAction()->setVisible(displayedView == lightCurveWidget);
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
    QObject::connect(setDefaultRangeA, SIGNAL(triggered()), ssWidget, SLOT(setDefaultRangeSlot()));
    QObject::connect(eraseLastGraphA, SIGNAL(triggered()), ssWidget, SLOT(pop()));
    QObject::connect(exportSpectraFromGraphA, SIGNAL(triggered()), ssWidget, SLOT(savePlotsOnSingleSpectrumSlot()));
    // -------
    QObject::connect(stokesIA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));
    QObject::connect(stokesVA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));
    QObject::connect(stokesLHCA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));
    QObject::connect(stokesRHCA, SIGNAL(triggered()), this, SLOT(checkboxPolRmsWrapperAction()));

    lightCurveWidget->bindSelection(dynspecWidget);
    ssWidget->bindSelection(dynspecWidget);
    // Collected curves and their periodograms are revision-bound snapshots.
    connect(dynspecWidget, &heat_map_widget::nativeSpectraChanged,
            lightCurveWidget, &light_curve_widget::reset);
    rms_sec_w->bindObservationSelection([this](auto identity){dynspecWidget->selectObservation(identity);});
    connect(dynspecWidget,&heat_map_widget::observationSelectionChanged,rms_sec_w,[this]{
        rms_sec_w->showObservationSelection(dynspecWidget->selectedObservation());
    });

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
    dialog.setWindowTitle(tr("Help — Sessions and keyboard shortcuts"));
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

    addHeading(tr("Welcome and recent sessions"));
    auto* sessions = new QLabel(tr(
        "From the welcome screen, open FITS files, an observation list or a directory by pattern. "
        "Double-click a recent session to read it again from its original working directory "
        "and rerun its saved averaging. Dynamic patterns include new matching observations. "
        "Observation lists use their current contents and fixed sessions use their recorded files. "
        "Right-click a session to edit its definition or change its input type."), &dialog);
    sessions->setWordWrap(true);
    sessions->setMaximumWidth(590);
    layout.addRow(sessions);
    auto* resume = new QLabel(tr(
        "Choose File → Back to welcome screen from any data view. "
        "Resume current session returns to that view with the in-memory data and edits. Close current session releases the dataset and collected curves."), &dialog);
    resume->setWordWrap(true);
    resume->setMaximumWidth(590);
    layout.addRow(resume);
    addShortcut(backToWelcome->shortcut(), tr("Back to welcome screen"));

    addHeading(tr("Dynamic spectrum"));
    addShortcut(dynspecWidget->prevEpochKey->key(), tr("Select the previous epoch"));
    addShortcut(dynspecWidget->nextEpochKey->key(), tr("Select the next epoch"));
    addShortcut(dynspecWidget->prevChanKey->key(), tr("Select the previous channel"));
    addShortcut(dynspecWidget->nextChanKey->key(), tr("Select the next channel"));
    addShortcut(dynspecWidget->xDownBorder_shrt->key(), tr("Set the first epoch to the selection"));
    addShortcut(dynspecWidget->xUpBorder_shrt->key(), tr("Set the last epoch to the selection"));
    addShortcut(dynspecWidget->yDownBorder_shrt->key(), tr("Set the lower velocity limit to the selection"));
    addShortcut(dynspecWidget->yUpBorder_shrt->key(), tr("Set the upper velocity limit to the selection"));
    addShortcut(dynspecWidget->heatMapReset->key(), tr("Reset map and analysis to all epochs and full native velocity coverage"));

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
        "RT4SV++ (RT4 Spectra Visualizer) visualizes and analyzes "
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
    const auto email = QStringLiteral("md@astro.umk.pl");
    addLink(tr("Contact"), QStringLiteral("mailto:") + email, email);
    addLink(tr("Project"), QStringLiteral("https://github.com/dachshund-ncu/rt4svpp"),
            QStringLiteral("github.com/dachshund-ncu/rt4svpp"));

    showInformationDialog(dialog, layout, dark_mode_enabled, 16);
}

void body::showExportSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Export settings"));
    dialog.setObjectName("exportSettings");

    auto* format = new QComboBox(&dialog);
    format->addItem(tr("Plain text (.txt)"));
    format->addItem(tr("CSV (.csv)"));
    format->setCurrentIndex(dataTable.getExportFormat() == spectral_container::ExportFormat::Csv ? 1 : 0);

    auto* separator = new QComboBox(&dialog);
    separator->addItem(tr("Comma (,)"));
    separator->addItem(tr("Semicolon (;)"));
    separator->setCurrentIndex(dataTable.getCsvSeparator() == ';' ? 1 : 0);
    separator->setEnabled(format->currentIndex() == 1);
    connect(format, &QComboBox::currentIndexChanged, separator, [separator](int index) {
        separator->setEnabled(index == 1);
    });

    auto* automatic = new QCheckBox(tr("Automatic export destination"), &dialog);
    automatic->setObjectName("automaticExportDestination");
    automatic->setChecked(automaticExportDestination());
    auto* isoTime = new QCheckBox(tr("Include &ISO time"), &dialog);
    isoTime->setChecked(dataTable.includesIsoTime());

    auto* velocityInfo = new QCheckBox(tr("Include velocity information"), &dialog);
    velocityInfo->setObjectName("includeVelocityInfo");
    velocityInfo->setChecked(dataTable.includesVelocityInfo());
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    setDialogButtonRole(buttons->button(QDialogButtonBox::Save), "primary", dark_mode_enabled);
    buttons->button(QDialogButtonBox::Save)->setDefault(true);
    setDialogButtonRole(buttons->button(QDialogButtonBox::Cancel), "secondary", dark_mode_enabled);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto* layout = new QFormLayout(&dialog);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setHorizontalSpacing(16);
    layout->setVerticalSpacing(12);
    layout->addRow(tr("File &format"), format);
    layout->addRow(tr("CSV &separator"), separator);
    layout->addRow(isoTime);
    layout->addRow(velocityInfo);
    layout->addRow(automatic);
    layout->addRow(buttons);

    if (dialog.exec() != QDialog::Accepted)
        return;

    const bool useCsv = format->currentIndex() == 1;
    const auto exportFormat = useCsv ? spectral_container::ExportFormat::Csv : spectral_container::ExportFormat::Text;
    const char csvSeparator = separator->currentIndex() == 1 ? ';' : ',';
    dataTable.setExportFormat(exportFormat, csvSeparator);
    dataTable.setIncludeIsoTime(isoTime->isChecked());
    dataTable.setIncludeVelocityInfo(velocityInfo->isChecked());

    QSettings settings("NCU", "RT4SV++");
    settings.setValue(exportFormatKey, useCsv ? QStringLiteral("csv") : QStringLiteral("txt"));
    settings.setValue(csvSeparatorKey, QString(QChar::fromLatin1(csvSeparator)));
    settings.setValue(includeIsoTimeKey, isoTime->isChecked());
    settings.setValue("Export/includeVelocityInfo", velocityInfo->isChecked());
    settings.setValue("Export/automaticDestination", automatic->isChecked());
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
    setLogScaleForAction();
}
void body::setLogScaleForAction()
{
    dynspecWidget->setLogScale->setChecked(logScale->isChecked());
    dynspecWidget->setLogScale_slot();
    savePreference(dynamicLogScaleKey, logScale->isChecked());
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
    const bool noiseChanged = selectorOfRMS->estimator() != dataTable.noiseEstimator() ||
                              selectorOfRMS->getValuesFromBoxes() != dataTable.rmsWindows();
    if (!runDataAction(this, "Noise estimation error", [this] {
            const auto windows = selectorOfRMS->getValuesFromBoxes();
            dataTable.setNoiseConfiguration(windows, selectorOfRMS->estimator(), windows != dataTable.rmsWindows());
        }))
        return;
    if (selectorOfRMS->model() != dataTable.integralModel()) {
        dataTable.setIntegralModel(selectorOfRMS->model());
        lightCurveWidget->changeIntegralModel(dataTable.integralModel());
    }
    selectorOfRMS->setVisible(false);
    if (currentSession) {
        currentSession->options.integralModel = dataTable.integralModel();
        currentSession->options.noiseEstimator = dataTable.noiseEstimator();
        currentSession->noiseWindows = dataTable.customRmsWindows();
        session_history::update(*currentSession);
    }
    if (noiseChanged) {
        dynspecWidget->displayMetadataChanged();
        dynspecWidget->updateHeatMap();
    }
    if (displayedView == rms_sec_w)
    {
        rms_sec_w->fillWithData();
    }
}

void body::showRmsSelector()
{
    if(dataTable.empty())
    {
        popupMessage("Error!", "Please, load data first!");
//        QMessageBox::information(&window, tr("Error!"), tr("Please, load data first!"));
        return;
    }
    selectorOfRMS->setValuesOfBoxes(dataTable.rmsWindows());
    selectorOfRMS->setEstimator(dataTable.noiseEstimator());
    selectorOfRMS->setModel(dataTable.integralModel());
    selectorOfRMS->show();
}

//-------------------------------------------------------------------------------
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
    const auto count=dataTable.commonChannelCount();
    if(!count) return;
    const auto channel=dynspecWidget->hasSelectedChannel() ? std::min<std::size_t>(dynspecWidget->yIndex,count-1) : 0;
    normalizationSelector->startingChannelInt->setValue(std::max<std::size_t>(1,channel));
    normalizationSelector->endingChannelInt->setValue(std::min(count,channel+2));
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
        dataTable.setNormalizationCoeffs(channels[0], channels[1]);
    } catch (const std::exception& error) {
        popupMessage("Normalization error", error.what());
        return;
    }
    dynspecWidget->normalizationB = true;
    dynspecWidget->displayMetadataChanged();
    cancelNormalize->setEnabled(true);
    // --
    hideNormalizationWindow();
    // --
    dynspecWidget->updateHeatMap();
}
void body::cancelNormalization()
{
    dataTable.clearNormalization();
    dynspecWidget->normalizationB = false;
    dynspecWidget->displayMetadataChanged();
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
    extractionTime->reset();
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
    const auto epochs = extractionTime->selection();
    if (!epochs) return;
    const auto destination = chooseExportPath(this, dataTable.epochPath(dataTable.getExtractedFileName(chns[0], chns[1]),*epochs));
    if (!destination) return;
    if (!runDataAction(this, "Light curve export error", [&] {
            dataTable.extractLCS4Pol(chns[0], chns[1], dataTable.includesIsoTime(), *destination, epochs);
        }))
        return;
    hideExtractionWindow();
    // -- message to the user --
    string message = "";
    message = "Extracted lifht curve from channels " + std::to_string(chns[0]) + " -> " + std::to_string(chns[1]) + "\n" + "Saved to " + *destination;
    if (automaticExportDestination()) popupMessage("Message to you", message);
}
//-------------------------------------------------------------------------------

void body::displaySidelobe()
{
    if(dataTable.empty())return;
    if(!sidelobe_){
        sidelobe_=new SidelobeAnalysisWidget(dataTable,plotResources,&window);
        sidelobe_->hide();
        sidelobe_->setDarkMode(darthModeA->isChecked());
    }
    sidelobe_->activate(int(dynspecWidget->xIndex),dynspecWidget->selectedPolarization(),
        QString::fromStdString(working_directory));
    showView(sidelobe_);
}

void body::displaySpectrum3D()
{
    if(dataTable.empty())return;
    if(!dynspecWidget->firstPlotDone)dynspecWidget->firstPlotOnDynamicSpectrum();
    if(!spectrum3D_){
        spectrum3D_=new Spectrum3DWidget(*dynspecWidget,plotResources,&window);
        spectrum3D_->hide();
        spectrum3D_->setDarkMode(darthModeA->isChecked());
        connect(dynspecWidget,&heat_map_widget::nativeSelectionChanged,spectrum3D_,&Spectrum3DWidget::selectNative);
        connect(dynspecWidget,&heat_map_widget::nativeSpectraChanged,spectrum3D_,&Spectrum3DWidget::rowsChanged);
        connect(dynspecWidget,&heat_map_widget::gapConfigurationChanged,spectrum3D_,&Spectrum3DWidget::gapConfigurationChanged);
        connect(spectrum3D_,&Spectrum3DWidget::nativeSelected,dynspecWidget,&heat_map_widget::setMapPressed);
        connect(spectrum3D_,&Spectrum3DWidget::gapSettingsRequested,dynspecWidget,&heat_map_widget::configureObservationGaps);
        connect(spectrum3D_,&Spectrum3DWidget::pngRequested,this,[this]{
            const auto suggested=(std::filesystem::u8path(working_directory)/"3d-spectrum.png").u8string();
            const auto destination=chooseExportPath(this,suggested);
            if(!destination)return;
            if(!spectrum3D_->exportPng(QString::fromStdString(*destination)))
                QMessageBox::warning(this,tr("Export error"),tr("Could not save the 3D Spectrum PNG."));
            else if(automaticExportDestination())popupMessage("3D Spectrum exported","Saved PNG to "+*destination);
        });
    }
    spectrum3D_->refreshDataset();
    spectrum3D_->selectNative(int(dynspecWidget->xIndex),dynspecWidget->hasSelectedChannel()?int(dynspecWidget->yIndex):-1);
    showView(spectrum3D_);
}

// - wyswietla w programie sekcje "single spectrum"
void body::display_single_spectrum()
{
    if (dataTable.empty()) {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    if (displayedView == ssWidget)
        return;

    showView(ssWidget);
}

void body::kill_single_spectrum()
{
    if (displayedView == ssWidget)
        showView(nullptr);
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

    CliOptions options;
    options.inputFiles = std::move(filenames);
    options.flaggedFile = startupFlaggedFile;
    auto session = Session::fromArguments(options);
    openSession(std::move(session));
}

// -- to samo robi, co read time series - ale po wcisnieciu przycisku --
void body::load_time_series_AVR()
{
    QFileDialog dialog(this, tr("Select AVR files"), sessionDirectory(), tr("AVR files (*AVR.DAT);;All Files (*);;FITS files(*fits)"));
    loadTimeSeriesWrapper(&dialog);
}

void body::load_time_series_FITS()
{
    QFileDialog dialog(this, tr("Select FITS files"), sessionDirectory(), tr("FITS files (*.fits *.fit *.fts *.fz);;All Files (*);;AVR files (*AVR.DAT)"));
//    dialog.setObjectName("loadFitsFiles");
    loadTimeSeriesWrapper(&dialog);
}


// -- liczy calke z wszystkich widm --
std::shared_ptr<const spectral_container::IntegrationResult> body::obtainIntegration(
    spectral_container::IntegrationSelection selection)
{
    auto result=rms_sec_w->displayedIntegration();
    if(!result||result->revision!=dataTable.dataRevision()||result->selection!=selection){
        rms_sec_w->suspendIntegrationForExport(true);
        const auto resume=qScopeGuard([&]{rms_sec_w->suspendIntegrationForExport(false);});
        dataTable.requestIntegration(selection);
        result=dataTable.pollIntegration(selection);
        if(!result){
            QProgressDialog progress(tr("Computing native integrated flux…"),tr("Cancel"),0,0,this);
            progress.setWindowTitle(tr("Integrated flux"));progress.setWindowModality(Qt::ApplicationModal);
            progress.setMinimumDuration(0);progress.setAutoClose(false);
            std::exception_ptr error;
            QTimer poll;poll.setInterval(5);
            connect(&poll,&QTimer::timeout,&progress,[&]{
                try{
                    result=dataTable.pollIntegration(selection);
                    if(result)progress.accept();
                    else if(!dataTable.integrationPending(selection))progress.reject();
                }catch(...){error=std::current_exception();progress.reject();}
            });
            connect(&progress,&QProgressDialog::canceled,&progress,&QDialog::reject);
            poll.start();progress.exec();poll.stop();
            if(!result){dataTable.cancelIntegration();if(error)std::rethrow_exception(error);return {};}
        }
    }
    return result;
}

bool body::collectProfiles(ProfileControls* controls,
                           std::shared_ptr<const spectral_container::IntegrationResult> displayed)
{
    if (loading || dataTable.empty() || !controls->add->isEnabled()) return false;
    const QScopedValueRollback guard(loading,true);
    try {
        const auto kinds=controls->selected();
        const auto pol=static_cast<Polarization>(controls->polarization->currentIndex());
        const auto epochs = controls->time->selection();
        if (!epochs) return false;
        const auto [first,last] = *epochs;
        dataTable.validateEpochRange(first,last);
        const auto revision=dataTable.dataRevision();
        if (displayed && displayed!=rms_sec_w->collectionResult()) return false;
        const auto selection=displayed ? displayed->selection : integrationExportSelection();
        const auto result=displayed ? displayed : obtainIntegration(selection);
        if (!result || revision!=dataTable.dataRevision() || result->selection!=selection) return false;
        std::vector<light_curve::Snapshot> curves;
        if (!runWithProgress([&](const auto& progress,const auto&) {
                curves=light_curve::collect(dataTable,*result,first,last,pol,kinds,progress);
            },nullptr,nullptr,tr("Collecting light curves…"))) return false;
        if (revision!=dataTable.dataRevision() ||
            (displayed ? displayed!=rms_sec_w->collectionResult() : selection!=integrationExportSelection())) return false;
        rememberSampling(selection,first,last);
        for (auto& curve : curves) lightCurveWidget->addSnapshot(std::move(curve));
        const auto message=tr("Added %1 to Light Curve (%2 total).").arg(curves.size()).arg(lightCurveWidget->curveCount());
        controls->status->setText(message);
        if (statusBar()->currentMessage().isEmpty() ||
            statusBar()->currentMessage()==statusBar()->property("collectionMessage").toString()) {
            statusBar()->setProperty("collectionMessage",message);
            statusBar()->showMessage(message,5000);
        }
        return true;
    } catch (const std::exception& e) {
        controls->status->setText(QString::fromUtf8(e.what()));
        return false;
    }
}

void body::collectDisplayedIntegration()
{
    const auto displayed=rms_sec_w->collectionResult();
    if (!displayed || loading) return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Add to Light Curve"));
    dialog.setProperty("appSurface","dialog");
    auto* layout=new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(rms_sec_w->activeIntegration->text(),&dialog));
    auto* time = new CurveTimeRange(dynspecWidget,&dialog);
    layout->addWidget(time);
    auto* controls=new ProfileControls(time,&dialog);
    controls->reset(dynspecWidget->selectedPolarization());
    layout->addWidget(controls);
    auto* cancel=new QPushButton(tr("Cancel"),&dialog);
    layout->addWidget(cancel);
    connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(controls->add,&QPushButton::clicked,&dialog,[&]{
        if (collectProfiles(controls,displayed)) dialog.accept();
        else if (!rms_sec_w->collectionResult()) dialog.reject();
    });
    dialog.exec();
}

void body::integrate_time_series()
{
    try {
        const auto selection=integrationExportSelection();
        dataTable.validateIntegrationSelection(selection);
        const auto epochs = integrationTime->selection();
        if (!epochs) return;
        const auto destination=chooseExportPath(this,dataTable.epochPath(dataTable.getIntegrationFileName(selection),*epochs));
        if(!destination)return;
        auto result=obtainIntegration(selection);
        if (!result) return;
        if (integrationDiagnostics->isChecked()) {
            if (!runStagedExport(*destination, [&](const auto& path, const auto& progress) {
                    dataTable.exportIntegration(*result, dataTable.includesIsoTime(), path, true, progress, epochs);
                    return true;
                })) return;
        } else {
            dataTable.exportIntegration(*result, dataTable.includesIsoTime(), *destination, false, {}, epochs);
        }
        rememberSampling(selection,epochs->first,epochs->last);
        closeIntegrateSection();
        if(automaticExportDestination())popupMessage("Message to you","Saved integrated flux to "+*destination);
    }catch(const std::exception& error){popupMessage("Integration error",error.what());}
}


// -- wyswietla widmo dynamiczne --
void body::display_dynamic_spectrum()
{
    if (dataTable.empty()) {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    if (!dynspecWidget->firstPlotDone)
        dynspecWidget->firstPlotOnDynamicSpectrum();

    showView(dynspecWidget);
}

void body::kill_dynamic_spectrum()
{
    if (displayedView == dynspecWidget)
        showView(nullptr);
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
void body::rememberSampling(spectral_container::IntegrationSelection selection,int first,int last)
{
    // Resolve only the saved selection, never the current map camera or form.
    lastSampling->disconnect(this);
    lastSampling->setEnabled(true);
    connect(lastSampling,&QAction::triggered,this,[this,selection,first,last]{
        QStringList rows;
        for(int i=first;i<=last;++i) {
            const auto& obs=dataTable.observation(i-1);
            const auto [a,b]=selection.channelsFor(obs);
            const auto span=a ? tr("ch %1–%2 · %3 to %4 km/s").arg(a).arg(b)
                .arg(obs.velocityKmPerSecond[a-1],0,'g',17).arg(obs.velocityKmPerSecond[b-1],0,'g',17)
                : tr("No native centers");
            rows<<tr("E%1 · MJD %2 · %3").arg(i).arg(obs.mjd,0,'f',7).arg(span);
        }
        auto* report=new QMessageBox(QMessageBox::Information,tr("Last integration sampling"),
            tr("Native channel centers (one-based, inclusive) by epoch"),QMessageBox::Ok,this);
        report->setObjectName("integrationSamplingReport");
        report->setAttribute(Qt::WA_DeleteOnClose);
        const auto bounds=selection.mode==spectral_container::IntegrationSelection::Mode::VelocityInterval
            ? tr("Requested %1 to %2 km/s").arg(selection.lower,0,'g',17).arg(selection.upper,0,'g',17)
            : tr("Full native velocity range");
        report->setInformativeText(bounds+"\n"+rows.first());
        report->setDetailedText(rows.join("\n"));
        report->open();
    });
}

void body::setupIntegrationForm()
{
    auto* w=intWidget;
    w->setParent(this, Qt::Window);
    auto* layout=qobject_cast<QVBoxLayout*>(w->layout());
    auto* form=qobject_cast<QFormLayout*>(layout->itemAt(1)->layout());
    integrationExportMode=new QComboBox(w);
    integrationExportMode->setObjectName("integrationExportMode");
    integrationExportMode->addItems({tr("Full native velocity range"),tr("Velocity bounds (km/s)"),tr("Reference channels")});
    integrationReference=new QSpinBox(w);
    integrationReference->setObjectName("integrationReference");
    integrationReferenceLabel=new QLabel(w);
    integrationReferenceLabel->setWordWrap(true);
    integrationExportLower=new QLineEdit(w);integrationExportUpper=new QLineEdit(w);
    integrationExportLower->setObjectName("integrationExportLower");
    integrationExportUpper->setObjectName("integrationExportUpper");
    integrationExportInfo=new QLabel(w);integrationExportInfo->setWordWrap(true);integrationExportInfo->setProperty("textRole","secondary");
    form->insertRow(0,tr("Selection"),integrationExportMode);
    form->insertRow(1,tr("Reference epoch"),integrationReference);
    form->insertRow(2,integrationReferenceLabel);
    form->insertRow(3,tr("Lower (km/s)"),integrationExportLower);
    form->insertRow(4,tr("Upper (km/s)"),integrationExportUpper);
    auto* useViewport=new QPushButton(tr("Copy viewport velocity"),w);
    useViewport->setObjectName("integrationUseViewport");
    useViewport->setProperty("buttonRole","secondary");
    useViewport->setToolTip(tr("Copy the current Dynamic Spectrum velocity bounds."));
    form->insertRow(5,useViewport);
    connect(useViewport,&QPushButton::clicked,this,&body::useIntegrationViewport);
    layout->insertWidget(2,integrationExportInfo);
    integrationDiagnostics = new QCheckBox(tr("Include spectral feature diagnostics"), w);
    auto* warning = new QLabel(tr("(useless if multiple features integrated)"), w);
    warning->setObjectName("integrationFeatureWarning");
    warning->setProperty("textRole", "secondary");
    const auto tip = tr("For an isolated spectral feature, include the signed peak, peak velocity, FWHM "
                        "and flux-weighted centroid. Blended or multiple components can make linewidth "
                        "and centroid ambiguous.");
    integrationDiagnostics->setToolTip(tip);
    warning->setToolTip(tip);
    w->make->setText(tr("Export"));
    layout->setSpacing(8);
    auto* actions=new QHBoxLayout;
    auto* standalone=new QGroupBox(tr("Standalone export"),w);
    auto* exportLayout=new QVBoxLayout(standalone);
    exportLayout->addWidget(integrationDiagnostics);
    exportLayout->addWidget(warning);
    exportLayout->addStretch();
    auto* buttons=layout->takeAt(3)->layout();
    buttons->setParent(nullptr);
    exportLayout->addLayout(buttons);
    actions->addWidget(standalone);
    auto* collection=new QGroupBox(tr("Light Curve"),w);
    auto* content=new QVBoxLayout(collection);
    integrationTime = new CurveTimeRange(dynspecWidget,w);
    layout->addWidget(integrationTime);
    profileControls=new ProfileControls(integrationTime,collection);
    connect(integrationTime,&CurveTimeRange::validityChanged,this,&body::updateIntegrationForm);
    content->addWidget(profileControls);
    actions->addWidget(collection,1);
    layout->addLayout(actions);
    connect(profileControls->add,&QPushButton::clicked,this,[this]{collectProfiles(profileControls);});
    connect(rms_sec_w->collectIntegration,&QPushButton::clicked,this,&body::collectDisplayedIntegration);
    connect(integrationExportMode,qOverload<int>(&QComboBox::currentIndexChanged),this,[this]{updateIntegrationForm();});
    connect(integrationReference,qOverload<int>(&QSpinBox::valueChanged),this,[this]{updateIntegrationForm();});
    for(auto* spin:{w->startingChannelInt,w->endingChannelInt})
        connect(spin,qOverload<int>(&QSpinBox::valueChanged),this,[this]{updateIntegrationForm();});
    for(auto* edit:{integrationExportLower,integrationExportUpper})
        connect(edit,&QLineEdit::textChanged,this,[this]{updateIntegrationForm();});
    updateIntegrationForm();
}

void body::useIntegrationViewport()
{
    if(dataTable.empty())return;
    const auto velocity=dynspecWidget->heatMapPlot->yAxis->range();
    // Snapshot physical camera bounds, not native channel indices or MJD.
    // The copied interval stays independent of all subsequent navigation.
    const QSignalBlocker mode(integrationExportMode),lower(integrationExportLower),upper(integrationExportUpper);
    integrationExportMode->setCurrentIndex(1);
    integrationExportLower->setText(QString::number(std::min(velocity.lower, velocity.upper),'g',17));
    integrationExportUpper->setText(QString::number(std::max(velocity.lower, velocity.upper),'g',17));
    updateIntegrationForm();
}

spectral_container::IntegrationSelection body::integrationExportSelection() const
{
    using Selection=spectral_container::IntegrationSelection;
    if(integrationExportMode->currentIndex()==0)return Selection::full();
    if(integrationExportMode->currentIndex()==2){
        const auto& axis=dataTable.observation(integrationReference->value()-1).velocityKmPerSecond;
        const int first=intWidget->startingChannelInt->value(),last=intWidget->endingChannelInt->value();
        if(first<1||last<first||std::size_t(last)>axis.size())throw std::invalid_argument("Invalid reference channel interval.");
        return Selection::velocity(std::min(axis[first-1],axis[last-1]),std::max(axis[first-1],axis[last-1]));
    }
    bool a=false,b=false;
    const auto lo=QLocale::c().toDouble(integrationExportLower->text(),&a),hi=QLocale::c().toDouble(integrationExportUpper->text(),&b);
    if(!a||!b||!std::isfinite(lo)||!std::isfinite(hi)||lo>hi)throw std::invalid_argument("Enter finite, ordered velocity bounds (lower <= upper).");
    return Selection::velocity(lo,hi);
}

void body::updateIntegrationForm()
{
    auto* w=intWidget;
    auto* form=qobject_cast<QFormLayout*>(w->layout()->itemAt(1)->layout());
    const int mode=integrationExportMode->currentIndex();
    for(QWidget* field:{static_cast<QWidget*>(integrationReference),static_cast<QWidget*>(w->startingChannelInt),static_cast<QWidget*>(w->endingChannelInt)}) {
        field->setVisible(mode==2);
        if(auto* label=form->labelForField(field))label->setVisible(mode==2);
    }
    integrationReferenceLabel->setVisible(mode==2);
    for(auto* field:{integrationExportLower,integrationExportUpper}){
        field->setVisible(mode==1);
        if(auto* label=form->labelForField(field))label->setVisible(mode==1);
    }
    profileControls->setEnabled(false);
    if(dataTable.empty()) {w->make->setEnabled(false);return;}
    if(mode==2){
        const auto& epoch=dataTable.observation(integrationReference->value()-1);
        const QSignalBlocker a(w->startingChannelInt),b(w->endingChannelInt);
        const int n=static_cast<int>(epoch.velocityKmPerSecond.size());
        w->startingChannelInt->setRange(1,n);w->endingChannelInt->setRange(1,n);
        integrationReferenceLabel->setText(tr("%1 · MJD %2 · %3 channels").arg(QString::fromStdString(epoch.filename)).arg(epoch.mjd,0,'f',6).arg(n));
    }
    try{
        const auto selection=integrationExportSelection();
        dataTable.validateIntegrationSelection(selection);
        const auto range=mode==0?tr("Full native channel-center extent of every observation."):
            tr("Requested: %1 to %2 km/s (inclusive native centers).").arg(selection.lower,0,'g',17).arg(selection.upper,0,'g',17);
        integrationExportInfo->setText(range+"\n"+tr("Sampling varies by grid. See Advanced → Last integration sampling after export or collection.")+
            (mode==2 ? tr("\nReference channels are export only. Choose velocity bounds or full native range to collect.") : QString()));
        profileControls->setEnabled(mode!=2);
        w->make->setEnabled(integrationTime->selection().has_value());
    }catch(const std::exception& e){integrationExportInfo->setText(QString::fromUtf8(e.what()));w->make->setEnabled(false);}
}

void body::setupAovForm()
{
    auto* w=averOverVelocityWidget;
    auto* layout=qobject_cast<QVBoxLayout*>(w->layout());
    auto* form=qobject_cast<QFormLayout*>(layout->itemAt(1)->layout());
    aovMode=new QComboBox(w);
    aovMode->setObjectName("aovMode");
    aovMode->addItems({tr("Velocity bounds (km/s)"),tr("Reference channels")});
    aovReference=new QSpinBox(w);
    aovReference->setObjectName("aovReference");
    aovReferenceLabel=new QLabel(w);
    aovReferenceLabel->setWordWrap(true);
    aovLower=new QLineEdit(w); aovUpper=new QLineEdit(w);
    aovLower->setObjectName("aovLower"); aovUpper->setObjectName("aovUpper");
    form->insertRow(0,tr("Selection"),aovMode);
    form->insertRow(1,tr("Reference epoch"),aovReference);
    form->insertRow(2,aovReferenceLabel);
    form->insertRow(3,tr("Lower (km/s)"),aovLower);
    form->insertRow(4,tr("Upper (km/s)"),aovUpper);
    auto changeMode=[=](int mode) {
        const bool channels=mode==1;
        for(QWidget* field : {static_cast<QWidget*>(aovReference),static_cast<QWidget*>(w->startingChannelInt),static_cast<QWidget*>(w->endingChannelInt)}) {
            field->setVisible(channels);
            if(auto* label=form->labelForField(field)) label->setVisible(channels);
        }
        aovReferenceLabel->setVisible(channels);
        for(auto* field : {aovLower,aovUpper}) {
            field->setVisible(!channels);
            if(auto* label=form->labelForField(field)) label->setVisible(!channels);
        }
    };
    connect(aovMode,&QComboBox::currentIndexChanged,this,changeMode);
    connect(aovReference,qOverload<int>(&QSpinBox::valueChanged),this,[this]{updateAovReference();});
    changeMode(0);
    auto* intervalControls=new QHBoxLayout;
    auto* queue=new QPushButton(tr("Queue interval"),w);
    auto* clear=new QPushButton(tr("Clear queue"),w);
    intervalControls->addWidget(queue); intervalControls->addWidget(clear);
    layout->insertLayout(2,intervalControls);
    aovIntervals=new QListWidget(w); aovIntervals->setObjectName("aovIntervals");
    aovIntervals->setMaximumHeight(90);
    layout->insertWidget(3,aovIntervals);
    auto* hint=new QLabel(tr("Queue multiple intervals, or leave the queue empty to use the current bounds. Each interval produces a separate curve/export."),w);
    hint->setWordWrap(true);
    layout->insertWidget(4,hint);
    connect(queue,&QPushButton::clicked,this,[this] {
        runDataAction(this,tr("Velocity interval error"),[&]{
            const auto interval=currentAovInterval();
            pendingAovIntervals.push_back(interval);
            aovIntervals->addItem(tr("%1 to %2 km/s").arg(interval.lower,0,'g',12).arg(interval.upper,0,'g',12));
        });
    });
    connect(clear,&QPushButton::clicked,this,[this]{pendingAovIntervals.clear();aovIntervals->clear();});
    auto* add = new QPushButton(tr("Add to Light Curve View"),w);
    aovTime = new CurveTimeRange(dynspecWidget,w);
    layout->insertWidget(5,aovTime);
    layout->insertWidget(6,add);
    connect(aovTime,&CurveTimeRange::validityChanged,w->make,&QPushButton::setEnabled);
    connect(aovTime,&CurveTimeRange::validityChanged,add,&QPushButton::setEnabled);
    w->make->setText(tr("Export"));
    connect(add,&QPushButton::clicked,this,[this] {
        if(runDataAction(this,tr("Velocity average error"),[&] {
            auto results=aovResults();
            for(auto& result:results)
                lightCurveWidget->addCurve(std::move(result),dynspecWidget->selectedPolarization());
        })) {closeAOVSection();showView(lightCurveWidget);}
    });
}

void body::updateAovReference()
{
    if(dataTable.empty()) return;
    const auto& record=dataTable.observation(aovReference->value()-1);
    const int count=static_cast<int>(record.channels.size());
    averOverVelocityWidget->startingChannelInt->setMaximum(count);
    averOverVelocityWidget->endingChannelInt->setMaximum(count);
    aovReferenceLabel->setText(tr("%1 · MJD %2").arg(QString::fromStdString(record.filename)).arg(record.mjd,0,'f',6));
}

body::AovInterval body::currentAovInterval() const
{
    if(dataTable.empty()) throw std::invalid_argument("No observations loaded");
    if(aovMode->currentIndex()==1) {
        const int ref=aovReference->value(), first=averOverVelocityWidget->startingChannelInt->value(),last=averOverVelocityWidget->endingChannelInt->value();
        const auto& axis=dataTable.observation(ref-1).velocityKmPerSecond;
        spectral_analysis::validateChannels(first,last,axis.size());
        return {std::min(axis[first-1],axis[last-1]),std::max(axis[first-1],axis[last-1]),ref,first,last};
    }
    bool a=false,b=false;
    const double lower=QLocale::c().toDouble(aovLower->text(),&a),upper=QLocale::c().toDouble(aovUpper->text(),&b);
    if(!a || !b || !std::isfinite(lower) || !std::isfinite(upper) || lower>upper)
        throw std::invalid_argument("Enter finite lower and upper velocity bounds in km/s (lower <= upper).");
    return {lower,upper};
}

std::vector<spectral_container::VelocityAverage> body::aovResults() const
{
    const auto epochs = aovTime->selection();
    if (!epochs) throw std::invalid_argument("Choose a valid time range.");
    auto intervals=pendingAovIntervals;
    if(intervals.empty()) intervals.push_back(currentAovInterval());
    std::vector<spectral_container::VelocityAverage> results;
    for(const auto& interval:intervals)
        results.push_back(dataTable.averageVelocityInterval(interval.lower,interval.upper,interval.reference,interval.first,interval.last,epochs));
    return results;
}

void body::calculate_aver_over_velocity()
{
    if(!runDataAction(this,tr("Velocity average export error"),[&] {
        auto results=aovResults();
        std::vector<std::string> paths;
        for(const auto& result:results) {
            auto suggested=dataTable.getVelocityAverageFileName(result);
            const auto base=std::filesystem::u8path(suggested);
            int duplicate=2;
            while(std::find(paths.begin(),paths.end(),suggested)!=paths.end())
                suggested=(base.parent_path()/(base.stem().u8string()+"_"+std::to_string(duplicate++)+base.extension().u8string())).u8string();
            const auto path=chooseExportPath(this,suggested);
            if(!path) return;
            if(std::find(paths.begin(),paths.end(),*path)!=paths.end())
                throw std::invalid_argument("Select a distinct export path for each interval.");
            paths.push_back(*path);
        }
        for(std::size_t i=0;i<results.size();++i)
            dataTable.exportVelocityAverage(results[i],dataTable.includesIsoTime(),paths[i]);
        closeAOVSection();
        if(automaticExportDestination()) popupMessage("Velocity averages exported",std::to_string(paths.size())+" interval(s) exported.");
    })) return;
}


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
    const auto destination = chooseExportPath(this, dataTable.getAverOverTimeFileName(min, max));
    if (!destination) return;
    try {
        dataTable.averOverTime4Pols(min, max, *destination);
    } catch (const std::exception& error) {
        popupMessage("Time averaging error", error.what());
        return;
    }

    // wiadomość dla usera
    string message;
    message = "Averaged over epochs: " + to_string(min) + " " + " -> " + to_string(max) + "\n";
    message = message + "Saved to " + *destination;
    closeAOTSection();
    if (automaticExportDestination()) popupMessage("Message to you", message);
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
    using Product = spectral_container::VariabilityProduct;
    const std::array products{Product::VI, Product::FI, Product::ReducedChiSquared};
    const auto paths = chooseGroupedExportPaths(this, tr("Export variability spectra"), {
        {tr("Variability index (VI)"), dataTable.getVIFileName(min, max)},
        {tr("Fluctuation index (FI)"), dataTable.getFIFileName(min, max)},
        {tr("Reduced chi-squared"), dataTable.getChi2RedFileName(min, max)}
    });
    if (!paths) return;

    spectral_analysis::VariabilitySpectra result;
    if (!runDataAction(this, tr("Variability calculation error"), [&] {
            result = dataTable.variabilitySpectra(min, max, relativeError);
        })) return;
    if (writeGroupedExports(this, *paths, [&](std::size_t index, const std::string& path) {
        dataTable.exportVariabilitySpectrum(products[index], min, max, relativeError, result, path);
    })) closeSPINDSection();
}

void body::save_all_to_gnuplot_slot()
{
    ssWidget->saveAllSpectraToGnuplotSlot();
}

// -- przeładowuje obecnie załadowane dane --
void body::reload_slot()
{
    if (!currentSession) {
        popupMessage("Reload", "Please load observations first.");
        return;
    }
    openSession(*currentSession, false, true);
}

void body::export_file_for_dynamic_spectrum()
{
    if (loading || dataTable.empty()) return;
    using Selection = spectral_container::IntegrationSelection;
    try {
        const auto selection = exDynspWidget->selection();
        const int first = exDynspWidget->startEpochSpinBox->value();
        const int last = exDynspWidget->endEpochSpinBox->value();
        dataTable.validateEpochRange(first, last);
        const auto destination = chooseExportPath(this, dataTable.getDynSpecFileName(first, last));
        if (!destination) return;
        if (selection.mode == Selection::Mode::LegacyChannels) {
            dataTable.saveDynamicSpectrumToFile(first, last, selection.first, selection.last,
                                                dataTable.includesIsoTime(), *destination);
            closeWDSection();
            if (automaticExportDestination())
                popupMessage("Dynamic spectrum", "Saved channels " + std::to_string(selection.first) +
                             " to " + std::to_string(selection.last) + " in " + *destination);
            return;
        }

        spectral_container::DynamicExportSummary summary;
        if (!runStagedExport(*destination, [&](const auto& path, const auto& progress) {
                summary = dataTable.saveNativeDynamicSpectrum(first, last, selection,
                                                            dataTable.includesIsoTime(), path, progress);
                return summary.rows != 0;
            })) return;
        summary.destination = *destination;
        if (summary.rows) closeWDSection();
        auto* report = new QMessageBox(summary.rows ? QMessageBox::Information : QMessageBox::Warning,
            tr("Dynamic spectrum export"), summary.rows ? tr("Exported %1 native samples.").arg(summary.rows)
                : tr("No native channel centers in this interval. No file was written."), QMessageBox::Ok, this);
        report->setObjectName("dynamicExportSummary");
        report->setAttribute(Qt::WA_DeleteOnClose);
        report->setTextFormat(Qt::PlainText);
        const auto interval = selection.mode == Selection::Mode::FullNative ? tr("Full native velocity range")
            : tr("%1 to %2 km/s").arg(selection.lower, 0, 'g', 17).arg(selection.upper, 0, 'g', 17);
        report->setInformativeText(tr("%1\nSelected epochs: %2 · Contributing: %3\n"
                                      "Fully covered: %4 · Partial: %5 · Empty: %6\nDestination: %7")
            .arg(interval).arg(summary.selected).arg(summary.contributing).arg(summary.fullyCovered)
            .arg(summary.partial.size()).arg(summary.empty.size()).arg(QString::fromStdString(summary.destination)));
        QStringList details;
        auto append = [&](const auto& epochs, const QString& status) {
            for (const auto& epoch : epochs)
                details << tr("%1 — epoch %2, MJD %3").arg(status).arg(epoch.number).arg(epoch.mjd, 0, 'g', 17);
        };
        append(summary.partial, tr("Partial"));
        append(summary.empty, tr("Empty"));
        if (!details.isEmpty()) report->setDetailedText(details.join('\n'));
        report->open();
    } catch (const std::exception& error) {
        popupMessage("Dynamic spectrum export error", error.what());
    }
}

void body::open_rms_section_slot()
{
    if (dataTable.empty()) {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    if (displayedView == rms_sec_w)
        return;

    if (rms_sec_w->popupWindowOpened) {
        rms_sec_w->closePopupWindowSlot();
        rms_sec_w->popupWindowOpened = false;
    }
    showView(rms_sec_w);
}

void body::close_rms_section_slot()
{
    if (displayedView == rms_sec_w)
        showView(nullptr);
}

// Retired plot autorange helper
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


void body::darkModeAction()
{
    set_dark_mode(darthModeA->isChecked());
    savePreference("Appearance/darkMode", dark_mode_enabled);
}

void body::set_dark_mode(bool mode)
{
    dark_mode_enabled = mode;
    darthModeA->setChecked(mode);
    static const QString commonStyle = readStyleSheet(":/styles/material.qss");
    static const QString lightStyle = readStyleSheet(":/styles/light.qss");
    static const QString darkStyle = readStyleSheet(":/styles/dark.qss");
    qApp->setStyleSheet(commonStyle + (mode ? darkStyle : lightStyle));

    dynspecWidget->darthMode(mode);
    ssWidget->darthMode(mode);
    if(spectrum3D_)spectrum3D_->setDarkMode(mode);
    if(sidelobe_)sidelobe_->setDarkMode(mode);
    lightCurveWidget->darthMode(mode);
    rms_sec_w->darthMode(mode);
    left_hand_list->darthMode(mode);
    welcome->setDarkMode(mode);
}

// -----------------------------------------------------------------------------------
void body::openIntegrateSection()
{
    // jeśli dane nie są załadowane
    if (dataTable.empty())
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();
    profileControls->reset(dynspecWidget->selectedPolarization());
    integrationDiagnostics->setChecked(false);
    const auto bounds=dynspecWidget->analysisVelocity;
    const auto velocity=bounds.value_or(dynspecWidget->nativeView().velocityRange());
    integrationExportLower->setText(QString::number(velocity.lower,'g',17));
    integrationExportUpper->setText(QString::number(velocity.upper,'g',17));
    integrationExportMode->setCurrentIndex(bounds ? 1 : 0);
    integrationReference->setRange(1,static_cast<int>(dataTable.size()));
    integrationReference->setValue(1);
    const auto& axis=dataTable.observation(0).velocityKmPerSecond;
    intWidget->startingChannelInt->setRange(1,static_cast<int>(axis.size()));
    intWidget->endingChannelInt->setRange(1,static_cast<int>(axis.size()));
    const auto [first,last]=spectral_container::IntegrationSelection::velocity(velocity.lower,velocity.upper)
        .channelsFor(dataTable.observation(0));
    intWidget->startingChannelInt->setValue(first ? first : 1);
    intWidget->endingChannelInt->setValue(last ? last : static_cast<int>(axis.size()));
    updateIntegrationForm();

    // - ustawiamy boola, informującego o otwarciu sekcji -
    integrate_window_opened = 1;

    // - przypinamy do vboxa -
    //left_hand_list->appendWidget(intWidget);
    intWidget->adjustSize();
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
    if (dataTable.empty())
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();
    aovTime->reset();
    pendingAovIntervals.clear();
    aovIntervals->clear();
    aovMode->setCurrentIndex(0);
    const int epoch=static_cast<int>(dynspecWidget->xIndex)+1;
    aovReference->setRange(1,static_cast<int>(dataTable.size()));
    aovReference->setValue(epoch);
    updateAovReference();
    const auto& axis=dataTable.observation(epoch-1).velocityKmPerSecond;
    if(dynspecWidget->hasSelectedChannel()) {
        const int first=std::max(1,static_cast<int>(dynspecWidget->yIndex));
        const int last=std::min(static_cast<int>(axis.size()),static_cast<int>(dynspecWidget->yIndex)+2);
        averOverVelocityWidget->startingChannelInt->setValue(first);
        averOverVelocityWidget->endingChannelInt->setValue(last);
        aovLower->setText(QString::number(std::min(axis[first-1],axis[last-1]),'g',17));
        aovUpper->setText(QString::number(std::max(axis[first-1],axis[last-1]),'g',17));
    } else {
        aovLower->setText(QString::number(dynspecWidget->requestedVelocity(),'g',17));
        aovUpper->setText(aovLower->text());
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
    if (dataTable.empty())
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();
    // jeśli otwarte jest widmo dynamiczne, ustal text edity na granice tegoż
    if (displayedView == dynspecWidget)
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
    if (dataTable.empty())
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }

    closeOtherSections();

    // Set epoch range from the dynamic spectrum
    if (displayedView == dynspecWidget)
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
    if (dataTable.empty())
    {
        popupMessage("Error!", "Please, load data first!");
        return;
    }
    // zamykamy inne otwarte sekcje
    closeOtherSections();

    auto* form = exDynspWidget;
    const auto velocity = dynspecWidget->analysisVelocity.value_or(dynspecWidget->nativeView().velocityRange());
    form->mode->setCurrentIndex(0);
    form->lower->setText(QString::number(std::min(velocity.lower, velocity.upper), 'g', 17));
    form->upper->setText(QString::number(std::max(velocity.lower, velocity.upper), 'g', 17));

    const int count = static_cast<int>(dataTable.size());
    const int first = int(dynspecWidget->minObsNumber)+1;
    const int last = int(dynspecWidget->maxObsNumber)+1;
    for (auto* spin : {form->startEpochSpinBox, form->endEpochSpinBox}) spin->setRange(1, count);
    form->startEpochSpinBox->setValue(first);
    form->endEpochSpinBox->setValue(last);
    form->startChannelSpinBox->setValue(dynspecWidget->minRangeVelIndex + 1);
    form->endChannelSpinBox->setValue(dynspecWidget->homogeneous() ? dynspecWidget->maxRangeVelIndex + 1
                                                                  : dataTable.observation(first-1).channels.size());
    form->setVisible(true);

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
    if (dataTable.empty())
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
    if (dataTable.empty())
        return {-1, -1};

    const int channelCount =
        static_cast<int>(dataTable.commonChannelCount());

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
        static_cast<int>(dataTable.size());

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
    connect(exDynspWidget->useViewport,&QPushButton::clicked,this,[this]{
        const auto [velocity,time]=dynspecWidget->physicalViewport();
        auto* form=exDynspWidget;
        form->mode->setCurrentIndex(0);
        form->lower->setText(QString::number(velocity.lower,'g',17));
        form->upper->setText(QString::number(velocity.upper,'g',17));
        // Include all observations in the endpoint cells, including repeated MJDs.
        const auto& coverage=dynspecWidget->nativeView().temporalCoverage();
        const auto [begin,end]=coverage.overlapping({time.lower,time.upper});
        const auto& indices=coverage.representatives();
        form->startEpochSpinBox->setValue(begin<end ? int(indices[begin])+1 : 1);
        form->endEpochSpinBox->setValue(begin<end && end<indices.size() ? int(indices[end]) : int(dataTable.size()));
        if(begin==end) form->explanation->setText(tr("No visible observations. All epochs selected."));
    });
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
    fileName = QFileDialog::getOpenFileName(&window,tr("Select LHC caltab"), sessionDirectory(), tr("All Files (*)")); // qfile dialog
    // eksportujemy nazwę pliku do zmiennej string
    nazwa_pliku = fileName.toStdString();
    // ladujemy caltab
    if (!fileName.isEmpty())
        runDataAction(this, "Calibration table error", [&] { dataTable.loadLHCCaltab(nazwa_pliku); });
}

// -- do przycisku --
void body::load_r1_caltab_button()
{
    string nazwa_pliku; // string z nazwa pliku
    QString fileName;// qstring z nazwa pliku
    // otwieramy file selectora
    fileName = QFileDialog::getOpenFileName(&window,tr("Select RHC caltab"), sessionDirectory(), tr("All Files (*)")); // qfile dialog
    // eksportujemy nazwę pliku do zmiennej string
    nazwa_pliku = fileName.toStdString();
    // ladujemy caltab
    if (!fileName.isEmpty())
        runDataAction(this, "Calibration table error", [&] { dataTable.loadRHCCaltab(nazwa_pliku); });
}

void body::calibrate_button()
{
    if (runDataAction(this, "Calibration error", [&] { dataTable.calibrateAll(true); })) {
        dynspecWidget->allRowsChanged();
        dynspecWidget->updateHeatMap();
        if (displayedView == rms_sec_w)
            rms_sec_w->fillWithData();
    }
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
                QString::fromStdString(message_text));
    ee.exec();
}


bool body::runStagedExport(const std::string& destination,
    const std::function<bool(const std::string&, const spectral_container::ProgressCallback&)>& write)
{
    const QScopedValueRollback guard(loading, true);
    const QFileInfo target(QString::fromStdString(destination));
    if (target.isSymLink() || (target.exists() && (!target.isFile() || !target.isWritable())))
        throw std::runtime_error("Choose a writable regular file: " + destination);
    // Keep an existing destination intact on cancellation, empty coverage or
    // a failed flush. Rename only after the worker has closed the stream.
    QTemporaryDir staging(target.absolutePath() + "/.rt4svpp-XXXXXX");
    if (!staging.isValid()) throw std::runtime_error("Cannot stage export for " + destination);
    const auto path = staging.filePath("export").toStdString();
    bool written = false;
    if (!runWithProgress([&](const auto& progress, const auto&) {
            written = write(path, progress);
        })) return false;
    if (written) {
        std::error_code error;
        std::filesystem::rename(std::filesystem::u8path(path), std::filesystem::u8path(destination), error);
        if (error) throw std::runtime_error("Cannot save " + destination + ": " + error.message());
    }
    return true;
}

bool body::runWithProgress(
    const std::function<void(const spectral_container::ProgressCallback&,
                             const spectral_container::CancelCallback&)>& operation,
    const std::atomic<bool>* warnFull, bool* retryLazy, const QString& task)
{
    const bool exporting = !warnFull;
    // The main window remains alive throughout the nested GUI event loop.
    // An application-modal dialog prevents conflicting user mutations. Exports
    // borrow read-only data, loads operate on a separate staged dataset.
    std::atomic<bool> cancelled{false};
    std::atomic<std::size_t> current{0}, total{0};
    std::exception_ptr failure;
    class LoadingDialog final : public QDialog {
    public:
        using QDialog::QDialog;
        std::function<void()> cancel;
        void reject() override { if (cancel) cancel(); }
    protected:
        void closeEvent(QCloseEvent* event) override { reject(); event->ignore(); }
    };
    LoadingDialog dialog(this);
    dialog.setObjectName(exporting ? "scientificExport" : "observationLoading");
    dialog.setWindowTitle(exporting ? tr("Exporting spectra") : tr("Loading spectra"));
    if (!task.isEmpty()) { dialog.setObjectName("profileCollection"); dialog.setWindowTitle(task); }
    dialog.setWindowModality(Qt::ApplicationModal);
    auto* layout = new QVBoxLayout(&dialog);
    auto* label = new QLabel(exporting ? tr("Preparing export…") : tr("Preparing observation paths…"), &dialog);
    auto* bar = new QProgressBar(&dialog);
    bar->setRange(0, 0);
    auto* button = new QPushButton(tr("Cancel"), &dialog);
    button->setObjectName(exporting ? "cancelScientificExport" : "cancelObservationLoading");
    if (!task.isEmpty()) { label->setText(task); button->setObjectName("cancelProfileCollection"); }
    auto* storageWarning = new QLabel(tr("The estimated Exact Full load exceeds the available memory budget. You can cancel and choose Memory efficient storage."), &dialog);
    storageWarning->setWordWrap(true);
    storageWarning->setObjectName("storageLoadWarning");
    storageWarning->hide();
    layout->addWidget(label);
    layout->addWidget(storageWarning);
    layout->addWidget(bar);
    layout->addWidget(button, 0, Qt::AlignRight);
    dialog.setMinimumWidth(350);
    dialog.cancel = [&] {
        cancelled.store(true);
        label->setText(tr("Cancelling…"));
        button->setEnabled(false);
    };
    connect(button, &QPushButton::clicked, &dialog, [&] { dialog.reject(); });

    // Progress callbacks check cancellation between files or export chunks. No GUI object
    // is touched from the worker, including from the progress callback.
    std::unique_ptr<QThread> worker(QThread::create([&] {
        try {
            operation([&](std::size_t count, std::size_t maximum) {
                if (cancelled.load())
                    throw std::runtime_error("Operation cancelled");
                current.store(count);
                total.store(maximum);
            }, [&] { return cancelled.load(); });
        } catch (...) {
            failure = std::current_exception();
        }
    }));
    QEventLoop loop;
    bool finishedSignal = false;
    connect(worker.get(), &QThread::finished, &loop, [&] { finishedSignal = true; loop.quit(); });
    connect(qApp, &QCoreApplication::aboutToQuit, &dialog, [&] {
        dialog.reject();
        loop.quit();
    });
    // QApplication normally closes top-level widgets when handling Quit.
    // The loading dialog intentionally refuses close while workers are
    // active, so defer an application quit request until the pool is joined.
    class LoadingQuitFilter final : public QObject {
    public:
        std::function<void()> request;
    protected:
        bool eventFilter(QObject* watched, QEvent* event) override
        {
            if (watched == qApp && event->type() == QEvent::Quit) {
                request();
                return true;
            }
            return QObject::eventFilter(watched, event);
        }
    } quitFilter;
    bool quitRequested = false;
    quitFilter.request = [&] {
        quitRequested = true;
        dialog.reject();
        loop.quit();
    };
    qApp->installEventFilter(&quitFilter);
    QTimer progressTimer;
    connect(&progressTimer, &QTimer::timeout, &dialog, [&] {
        if (cancelled.load()) return;
        storageWarning->setVisible(warnFull && warnFull->load());
        const auto maximum = total.load();
        const auto count = current.load();
        if (!maximum) return;
        bar->setRange(0, static_cast<int>(maximum));
        bar->setValue(static_cast<int>(count));
        if (exporting) label->setText(task.isEmpty() ? tr("Exporting spectra…") : task);
        else label->setText(count >= maximum ? tr("Preparing dataset and saved operations…") :
            tr("Decoding observations: %1 / %2").arg(count).arg(maximum));
    });
    progressTimer.start(25);
    dialog.show();
    worker->start();
    loop.exec();
    // Even if the outer application is quitting, no stack references can
    // outlive the worker. Cancellation never publishes the staged dataset.
    if (!finishedSignal) cancelled.store(true);
    worker->wait();
    progressTimer.stop();
    qApp->removeEventFilter(&quitFilter);
    dialog.hide();
    if (quitRequested)
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
    if (cancelled.load()) return false;
    if (failure && exporting) std::rethrow_exception(failure);
    if (failure) {
        QString message = tr("Unknown observation loading error");
        bool canRetryLazy = false;
        try {
            std::rethrow_exception(failure);
        } catch (const StorageAllocationError& error) {
            message = QString::fromUtf8(error.what());
            canRetryLazy = retryLazy && error.attempted == ExactStorage::Full;
        } catch (const std::exception& error) {
            message = QString::fromUtf8(error.what());
        } catch (...) {}
        std::cerr << "Observation load error: " << message.toStdString() << '\n';
        QMessageBox errorDialog(QMessageBox::Warning, tr("Observation load error"),
                                message, QMessageBox::Ok, this);
        errorDialog.setObjectName("sessionLoadError");
        errorDialog.setTextFormat(Qt::PlainText);
        auto* retry = canRetryLazy ? errorDialog.addButton(tr("Retry with Memory efficient storage"), QMessageBox::ActionRole) : nullptr;
        errorDialog.exec();
        if (retry && errorDialog.clickedButton() == retry) *retryLazy = true;
        return false;
    }
    return true;
}

void body::openSession(Session session, bool inferPattern, bool keepView)
{
    if (loading)
        return;
    const QScopedValueRollback loadingGuard(loading, true);
    if (!confirmDiscardEdits())
        return;

    // A recorded session restores its own windows. Fresh interactive
    // sessions still inherit explicitly configured windows from the active dataset.
    auto staged = dataTable.emptyWithCurrentSettings(session.id.isEmpty() && !session.options.hasOperations());
    staged.setStoragePreference(configuredSpectralStorage());
    staged.setReplacementFootprint(dataTable.storagePayload().accounted());
    lightCurveWidget->cancelAnalyses();
    std::atomic<bool> warnFull{false};
    const auto load = [&](const auto& progress, const auto& cancelled) {
        session.load(staged, progress, cancelled, [&](const StorageDecision& decision) {
            warnFull.store(decision.warnFull);
            if (decision.warnFull) std::cerr << "Spectral storage warning: " << decision.reason << '\n';
        });
        if (session.options.hasOperations()) {
            const auto checkCancelled = [&] {
                progress(staged.resolvedInputs().size(), staged.resolvedInputs().size());
            };
            checkCancelled();
            CliRunner::process(staged, session.options, std::cout, checkCancelled);
        }
        progress(staged.resolvedInputs().size(), staged.resolvedInputs().size());
    };
    bool retryLazy = false;
    if (!runWithProgress(load, &warnFull, &retryLazy)) {
        if (!retryLazy) return;
        warnFull.store(false);
        session.options.storageMode = StoragePreference::ExactLazy;
        if (!runWithProgress(load, &warnFull)) return;
    }
    // A command-line override or a one-time retry applies to this load.
    session.options.storageMode.reset();

    closeOtherSections();
    hideNormalizationWindow();
    hideExtractionWindow();
    selectorOfRMS->hide();
    if (rms_sec_w->popupWindowOpened)
        rms_sec_w->closePopupWindowSlot();
    rms_sec_w->clearData();
    if(spectrum3D_)spectrum3D_->clearDataset();
    if(sidelobe_)sidelobe_->clearDataset();
    lastSampling->setEnabled(false);
    dynspecWidget->clearDataset();
    dataTable = std::move(staged);
    working_directory = session.workingDirectory.toStdString();
    currentSession = session_history::record(std::move(session), inferPattern);
    refreshLoadedDataset();
    if (!keepView || displayedView == welcome)
        showView(dynspecWidget);
    else if(displayedView==rms_sec_w)rms_sec_w->fillWithData();
    else if(sidelobe_ && displayedView==sidelobe_)displaySidelobe();
    resumableView = displayedView;
}

bool body::confirmDiscardEdits()
{
    return !dataTable.hasEdits() ||
           QMessageBox::question(this, tr("Unsaved spectrum edits"),
                                 tr("Discard spectrum edits and load observations?")) == QMessageBox::Yes;
}

void body::refreshLoadedDataset()
{
    dynspecWidget->normalizationB = false;
    cancelNormalize->setEnabled(false);
    dynspecWidget->xIndex = 0;
    dynspecWidget->yIndex = 0;
    ssWidget->reset();
    lightCurveWidget->reset();
    dynspecWidget->firstPlotOnDynamicSpectrum();
    if(spectrum3D_ && displayedView==spectrum3D_){
        spectrum3D_->refreshDataset();
        spectrum3D_->selectNative(int(dynspecWidget->xIndex),
            dynspecWidget->hasSelectedChannel()?int(dynspecWidget->yIndex):-1);
    }

    // Diagnostic data was cleared before publication, and is prepared only
    // when its view is activated.
    setWindowTitle(QString::fromStdString("RT4SV++: " + dataTable.sourceName()) +
        (dataTable.mixedUnits() ? QStringLiteral(" — ")+QString::fromStdString(dataTable.intensityUnit()) : QString{}));
    if (dataTable.mixedUnits())
        statusBar()->showMessage(QString::fromStdString(dataTable.unitDiagnostic().warning()));
    else
        statusBar()->clearMessage();
    selectorOfRMS->setMaximumValues(static_cast<int>(dataTable.commonChannelCount()));
    selectorOfRMS->setValuesOfBoxes(dataTable.rmsWindows());
}

body::~body()
{
    delete renderingControls;
    // Release borrowed renderer resources while the dataset and manager live.
    delete spectrum3D_;
    delete sidelobe_;
    delete lightCurveWidget;
    delete rms_sec_w;
    delete ssWidget;
    lastSampling->setEnabled(false);
    dynspecWidget->clearDataset();
    delete dynspecWidget;
}
