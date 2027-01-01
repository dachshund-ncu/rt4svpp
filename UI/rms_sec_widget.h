#ifndef RMS_SEC_WIDGET_H
#define RMS_SEC_WIDGET_H
/*
 * Widget, przechowujący interfejs RMS_section
 * na którym wyświetlane są dane, dotyczące T_sys, RMS i integrated_flux_density
 */
#include <QObject>
#include <QWidget>
#include "UI/plot/chart.h"
#include "data/spectral_container.h"
#include "UI/custom_ui_elements.h"
#include <algorithm>
#include <QPushButton>
#include <QCheckBox>
#include <QSpinBox>
#include <QComboBox>
#include <QLineEdit>
#include <QTabWidget>
#include <QTimer>
#include <optional>

class Rms_sec_widget : public QWidget
{
    Q_OBJECT
public:
    spectral_container * dataTable;
    Rms_sec_widget(spectral_container * dataTable,rt4plot::ResourceManager* = nullptr,
                   const rt4plot::DatasetView* = nullptr, std::function<rt4plot::Range()> velocityViewport = {});
    ~Rms_sec_widget() override;
    void clearData();
    using ObservationIdentity=rt4plot::ObservationIdentity;
    using ObservationIndices=std::vector<std::size_t>;
    void bindObservationSelection(std::function<void(ObservationIdentity)> request);
    void showObservationSelection(std::optional<ObservationIdentity> selection);
    std::optional<ObservationIdentity> selectedObservation() const;
    void selectObservationNumber(int ordinal);
    // A compact ordered subset is optional. Dense series directly borrow the observation order.
    void setObservationSeries(rt4plot::Series&,std::function<double(std::size_t)> value,
                              std::shared_ptr<const ObservationIndices> epochs={});
    struct SelectionTiming {double hitMs=0,propagationMs=0,highlightMs=0;};
    SelectionTiming selectionTiming() const {return selectionTiming_;}
    void suspendIntegrationForExport(bool suspended);
    bool integrationBusy()const{return integrationTimer_.isActive();}
    std::shared_ptr<const spectral_container::IntegrationResult> displayedIntegration()const{return displayedIntegration_;}

    std::shared_ptr<const spectral_container::IntegrationResult> collectionResult() const;
    QPushButton* collectIntegration = new QPushButton(this);

    // -- buttony --
    QPushButton * recalculateIntegration = new QPushButton(this);
    QPushButton * exportRmsVsTme = new QPushButton(this);
    class heat_map_widget* timeSource = nullptr;
    QPushButton * exportTintVsTme = new QPushButton(this);
    QPushButton * exportTsysVsTme = new QPushButton(this);
    QPushButton * exportAllVSTme = new QPushButton(this);
    QPushButton * showSelectedSpectrum = new QPushButton(this);
    QPushButton * autoscaleGraphs = new QPushButton(this);
    // -- wykresy --
    customWidget * RmsVsTime_w = new customWidget(this);
    QVBoxLayout * RmsVsTime_layout = new QVBoxLayout(RmsVsTime_w);
    rt4plot::Chart * RmsVsTime=nullptr;
    customWidget * tsysVsTime_w = new customWidget(this);
    QVBoxLayout * tsysVsTime_layout = new QVBoxLayout(tsysVsTime_w);
    rt4plot::Chart * tsysVsTime=nullptr;
    customWidget * intVsTime_w = new customWidget(this);
    QVBoxLayout * intVsTime_layout = new QVBoxLayout(intVsTime_w);
    rt4plot::Chart * intVsTime=nullptr;
    std::array<rt4plot::ErrorSeries*,4> integralErrors_{};
    // -- crosshairs --
    rt4plot::LineAnnotation * RmsXAxisLine=nullptr;
    rt4plot::LineAnnotation * RmsYAxisLine=nullptr;
    rt4plot::LineAnnotation * tsysXAxisLine=nullptr;
    rt4plot::LineAnnotation * tsysYAxisLine=nullptr;
    rt4plot::LineAnnotation * tintXAxisLine=nullptr;
    rt4plot::LineAnnotation * tintYAxisLine=nullptr;
    rt4plot::TextAnnotationItem * rmsCshLabel=nullptr;
    rt4plot::TextAnnotationItem * tsysCshLabel=nullptr;
    rt4plot::TextAnnotationItem * tintCshLabel=nullptr;
    // -- checkboxy --
    QCheckBox * IOnRms = new QCheckBox("I", this);
    QCheckBox * VOnRms = new QCheckBox("V", this);
    QCheckBox * LHCOnRms = new QCheckBox("LHC", this);
    QCheckBox * RHCOnRms = new QCheckBox("RHC", this);
    QCheckBox * showPoints = new QCheckBox("Show points", this);
    QCheckBox * showLines = new QCheckBox("Show lines", this);
    QCheckBox * rectZoom = new QCheckBox("Rectangle zoom", this);
    QCheckBox * showCross = new QCheckBox("Show crosshair", this);
    // -- text edity --
    QComboBox* integrationMode = new QComboBox(this);
    QLineEdit* integrationLower = new QLineEdit(this);
    QLineEdit* integrationUpper = new QLineEdit(this);
    QLabel* activeIntegration = new QLabel(intVsTime_w);
    // -- grid --
    QGridLayout * grid = new QGridLayout(this);
    QVBoxLayout * exportVbox = new QVBoxLayout();
    // -- widget, przechowujący opcje etc. --
    QTabWidget * tabTools = new QTabWidget(this);
    QWidget * plotSettings = new QWidget(this);
    QGridLayout * plotSettingsGrid = new QGridLayout(plotSettings);
    QWidget * dataExport = new QWidget(this);
    QGridLayout * dataExportGrid = new QGridLayout(dataExport);
    QWidget * otherTools = new QWidget(this);
    QGridLayout * otherToolsGrid = new QGridLayout(otherTools);
    // -- labele --
    QLabel * stokesParams = new QLabel(this);
    QLabel * intParamsLabel = new QLabel(this);
    //QLabel * exportingSecLabel = new QLabel(this);
    QLabel * graphParamsLabel = new QLabel(this);
    QLabel * startIntegrateLabel = new QLabel(this);
    QLabel * endIntegrateLabel = new QLabel(this);
    // -- dekorator --

    // boole

    // --------------------------
    // -- popup window --
    customPopupWidget * popupWindow = new customPopupWidget(this);
    QGridLayout * gridOfPopupWindow = new QGridLayout(popupWindow);
    customWidget * spectrumOnPopupWindow_w = new customWidget(popupWindow);
    QVBoxLayout * spectrumOnPopupWindow_layout = new QVBoxLayout(spectrumOnPopupWindow_w);
    rt4plot::Chart * spectrumOnPopupWindow=nullptr;
    QPushButton * flagOnPopupWindow = new QPushButton(popupWindow);
    QPushButton * closePopupWIndow = new QPushButton(popupWindow);
    QLabel * labelOnPopupWindow = new QLabel(popupWindow);
    bool popupWindowOpened = false;
    int indexOfTheSpectrum = 0;
    // --------------------------
    // -----------------------------------------------------
private:
    rt4plot::DatasetView localView_;
    const rt4plot::DatasetView* native_;
    void setUpButtons();
    void setUpLabels();
    void setUpPlottables();
    void placeOnGrid();
    void connectElementsToSlots();
    void autoscaleGraph(rt4plot::Chart * plot);
    using Revision=spectral_container::DataRevision;
    using IntegrationResult=spectral_container::IntegrationResult;
    std::optional<Revision> preparedRevision_,requestedRevision_;
    std::shared_ptr<const IntegrationResult> displayedIntegration_;
    using Selection=spectral_container::IntegrationSelection;
    enum IntegrationMode { FullNative, ManualVelocity, ViewportSnapshot };
    Selection requestedSelection_;
    std::function<rt4plot::Range()> velocityViewport_;
    std::optional<rt4plot::Range> capturedViewport_;
    QPushButton* captureViewport_ = new QPushButton(this);
    void captureIntegrationViewport();
    void showCapturedBounds();
    Selection selectedIntegration() const;
    void integrationControlsChanged();
    QString integralLabel_;
    bool integrationFailed_=false,syncReplotPending_=false,integrationSuspended_=false;
    QTimer integrationTimer_;
    void startIntegration(bool retry=false);
    void pollIntegration();
    void stopIntegration();
    void publishIntegration(std::shared_ptr<const IntegrationResult>);
    void integrationError(const QString&);
    void updateIntegrationMetrics();
    void fitY(rt4plot::Chart*);
protected:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
private:
    void colorCanvas(QPen background, QPen spines);
    void colorSpines(rt4plot::Chart *plot, QPen pendulum);
    void setDarkMode();
    void setLightMode();
    void setCrosshairPen(QPen pen);
    struct ObservationRows {
        rt4plot::Id generation, revision;
        std::shared_ptr<const ObservationIndices> epochs;
        std::size_t epoch(std::size_t point) const {return epochs?(*epochs)[point]:point;}
        std::optional<std::size_t> point(std::size_t epoch) const;
    };
    QHash<const rt4plot::Series*,ObservationRows> observationRows_;
    std::optional<ObservationIdentity> selected_;
    std::function<void(ObservationIdentity)> requestObservation_;
    QPushButton* chooseObservation_=new QPushButton(this);
    QPushButton* goToObservation_=new QPushButton(this);
    std::array<rt4plot::LineAnnotation*,3> selectionLines_{};
    QColor selectionColor_="#C2185B";
    SelectionTiming selectionTiming_;
    const ObservationRows* rows(const rt4plot::Series&) const;
    void pickObservation(rt4plot::Chart&, QPointF pixel);
    void requestObservation(ObservationIdentity);
    void updateObservationHighlights();
    void chooseObservation();
    void goToSelectedObservation();
    void setUpPopupWindow();
    void fillPopupWindowWithData(int index);
    void setLabelOnPopupWindow(int index);
    void autoscaleTimeAxes();

private slots:
    void changeInteractions();
    void showPointsSlot();
    void showLinesSlot();


    // cross-hair
    void crossHairRmsVsTime(QMouseEvent* event);
    void crossHairTsysVsTime(QMouseEvent* event);
    void crossHairTintVsTime(QMouseEvent* event);
    void exportRmsVsTimeSlot();
    void exportTsysVsTimeSlot();
    void exportTintVsTimeSlot();
    void exportAllAboveSlot();
    void recalculateIntegrationSlot();
    void showPopupWindowSlot();
    void rescaleGraphs();
    void flagActualEpoch();
    void showCrosshairSlot();

public:
    void darthMode(bool darthModeEnabled);
    void replotGraphs();

public slots:
    void closePopupWindowSlot();
    void fillWithData();
    void showIVLR();
};

#endif // RMS_SEC_WIDGET_H
