#ifndef HEAT_MAP_WIDGET_H
#define HEAT_MAP_WIDGET_H
/*
   Klasa, porzechowująca interfejs do dynamic spectrum (heat map)
   Ma dostęp do spectral_container (dataTable)
*/
#include <QtGui>
#include <QWidget>
#include <QCheckBox>
#include <QSpinBox>
#include <QToolButton>
#include <limits>
#include "data/spectral_container.h"
#include "UI/contentviewer.h"
#include "UI/plot/renderer.h"
#include "UI/plot/chart.h"
#include <QRubberBand>
#include "UI/custom_ui_elements.h"
// -- definiujemy klasę, która będzie używana późneij --

class heat_map_widget : public QWidget
{
    Q_OBJECT

public:
    void configureObservationGaps();
    void setObservationGapDisplay(GapDisplayMode mode, double days);
    // wskaźnik na kontener z danymi
    spectral_container* dataTable;
    // konstruktor
    explicit heat_map_widget(spectral_container* dataTable,
                             rt4plot::ResourceManager* resources = nullptr);
    ~heat_map_widget() override;
    void displayMetadataChanged();
    void rowsChanged(std::size_t epoch, unsigned mask);
    void allRowsChanged();
    rt4plot::RenderHost* renderHost() const { return renderHost_; }
    rt4plot::ColorScaleWidget* nativeColorScale() const { return nativeColorScale_; }
    rt4plot::ColorMapping& colorMapping() { return colorMapping_; }
    const rt4plot::DatasetView& nativeView() const { return nativeView_; }
    // Velocity first, then time, matching the physical axes of 3D Spectrum.
    std::optional<rt4plot::Range> analysisVelocity;
    std::array<rt4plot::Range,2> physicalViewport() const;
    void setPhysicalViewport(rt4plot::Range velocity,rt4plot::Range time);
    double previewPreparationMs()const{return previewPreparationMs_;}
    void resetPreviewPreparationTiming(){previewPreparationMs_=0;}
    bool homogeneous() const { return homogeneous_; }

    // główne miejsca
    // grid
    QGridLayout * grid = new QGridLayout(this);
    // checkboxy
    //QVBoxLayout * checkboxesOnDynspec = new QVBoxLayout();
    QCheckBox * setLogScale = new QCheckBox("Log scale", this);
    QCheckBox * rotateAllPols = new QCheckBox("Rotate IVLR", this);
    // buttony

    //-
    QShortcut * yDownBorder_shrt = new QShortcut(this);
    QShortcut * yUpBorder_shrt = new QShortcut(this);
    QShortcut * xDownBorder_shrt = new QShortcut(this);
    QShortcut * xUpBorder_shrt = new QShortcut(this);
    QShortcut * heatMapReset = new QShortcut(this);
    QShortcut * nextEpochKey = new QShortcut(this);
    QShortcut * prevEpochKey = new QShortcut(this);
    QShortcut * nextChanKey = new QShortcut(this);
    QShortcut * prevChanKey = new QShortcut(this);
    // -- toolbar: bottom --
    QWidget * spectrumTools = new QWidget(this);
    // -- polaryzacje --
    QAction * Ibut = new QAction(this);
    QAction * Vbut = new QAction(this);
    QAction * LHCbut = new QAction(this);
    QAction * RHCbut = new QAction(this);
    // -- bordery --
    QAction * yDownBorder = new QAction(this);
    QAction * yUpBorder = new QAction(this);
    QAction * xDownBorder = new QAction(this);
    QAction * xUpBorder = new QAction(this);
    // -- pozostałe opcje --
    QAction * flag = new QAction(this);
    QAction * makeLcsButton = new QAction(this);
    QAction * makeSpectrumButton = new QAction(this);
    QAction * recreateIButton = new QAction(this);
    // -- rotacja widm --
    QAction * rotate = new QAction(this);
    QAction * rotate_minus = new QAction(this);
    QSpinBox* numberOfRotatedChannelsSpinBox = new QSpinBox(this);
    QToolButton* rotationTools = new QToolButton(this);
    QAction* rotationInfo = new QAction(this);
    QAction* rotateRange = new QAction(tr("Rotate epoch range…"), this);
    QAction* undoRotation = new QAction(tr("Undo rotation"), this);
    QAction* undoAllRotations = new QAction(tr("Undo all rotations…"), this);
    QAction* saveCurrent = new QAction(this);
    QAction * saveEdition = new QAction(this);
    // -- labele --
    QLabel * leftLabel = new QLabel(this);
    QLabel * rightLabel = new QLabel(this);

    // -- independent native plotting components --
    // - heat map -
    customWidget * heatMapWidget_w = new customWidget(this);
    QVBoxLayout * heatMapLayout = new QVBoxLayout(heatMapWidget_w);
    rt4plot::Chart* heatMapPlot=nullptr;
    customWidget * colorbarWidget_w = new customWidget(this);
    QVBoxLayout * colorbarLayout = new QVBoxLayout(colorbarWidget_w);
    // - widmo -
    customWidget * spectrum_w = new customWidget(this);
    QVBoxLayout * spectrumLayout = new QVBoxLayout(spectrum_w);
    rt4plot::Chart* spectrumPlot=nullptr;
    rt4plot::LineAnnotation* spectrumVline=nullptr;
    // - krzywa blasku -
    customWidget * lcs_w = new customWidget(this);
    QVBoxLayout * lcsLayout = new QVBoxLayout(lcs_w);
    rt4plot::Chart* lcsPlot=nullptr;
    rt4plot::ErrorSeries* errorBars=nullptr;
    rt4plot::LineAnnotation* lcsVline=nullptr;

    // -- zestawy parametrów --
    unsigned long int minRangeVelIndex = 0;
    unsigned long int minObsNumber = 0;
    unsigned long int maxRangeVelIndex = 0;
    unsigned long int maxObsNumber = 0;
    unsigned long int rozmiarY = 0;
    unsigned long int rozmiarX = 0;
    unsigned long int xIndex = 0;
    unsigned long int yIndex = 0;
    // -- boole polaryzacji --
    bool polI = true;
    bool polV = false;
    bool polLHC = false;
    bool polRHC = false;
    // -- inne --
    bool firstPlotDone = false;
    bool normalizationB = false;

    // -- custom widgets --
    contentViewer * cv = new contentViewer(this);

public:
    void darthMode(bool enabled = false);
    void firstPlotOnDynamicSpectrum();
    void clearDataset();
    std::optional<rt4plot::ObservationIdentity> selectedObservation() const;
    void selectVelocity(double velocity);
    void selectObservation(rt4plot::ObservationIdentity);
    void setMapPressed(unsigned long int x, unsigned long int y);
    Polarization selectedPolarization() const;
    double requestedVelocity() const { return requestedVelocity_; }
    bool hasSelectedChannel() const { return selectedChannelAvailable_; }
    spectral_container::VelocityAverage selectedLightCurve() const;
    void setColorGradient(rt4plot::Palette preset);

signals:
    void observationSelectionChanged();
    void nativeSelectionChanged(int observation,int channel);
    void nativeSpectraChanged();
    void gapConfigurationChanged();
    void physicalViewportChanged();
    void addSpectrumRequested(int epochIndex, Polarization polarization);
    void addLightCurveRequested(double velocity, Polarization polarization);

public slots:
    void resetHeatMap();
    void resetAnalysisRange();
    void updateHeatMap();
        void setMinVelOnHeatMap();
        void setMaxVelOnHeatMap();
        void setMinEpochOnHeatMap();
        void setMaxEpochOnHeatMap();  
        void choosePolI();
        void choosePolV();
        void choosePolLHC();
        void choosePolRHC();
    void rotatePlus();
    void rotateMinus();
    void saveEditedSpectra();
    void recal();
    void makeLCS();
    void makeSpectrum();
    void setLogScale_slot();
    void pressMap(QMouseEvent * event);
    void flagActualEpoch();
    void nextEpoch();
    void prevEpoch();
    void nextChan();
    void prevChan();
    //void updateDynamicSpectrum();
    //void onClick();
    //void setClickedPoint(unsigned long int x, unsigned long int y);


private:
    std::unique_ptr<rt4plot::ResourceManager> standaloneResources_;
    rt4plot::DatasetView nativeView_;
    rt4plot::Scene scene_;
    rt4plot::ColorMapping colorMapping_;
    rt4plot::ColorScaleWidget* nativeColorScale_ = nullptr;
    QMargins colorScaleMargins_;
    double previewPreparationMs_=0;
    bool homogeneous_=true,hiddenRebuildPending_=false;
    bool viewportNotificationPending_=false;
    std::array<rt4plot::Range,2> notifiedViewport_;
    void showEvent(QShowEvent*) override;
    rt4plot::Range nativeCellRange(std::size_t epoch,std::size_t channel) const;
    double displayedSample(std::size_t epoch,std::size_t channel)const{return nativeView_.sample(epoch,channel,selectedPolarization(),normalizationB);}
    rt4plot::RenderHost* renderHost_ = nullptr;
    void requestMapFrame();
    void prepareMapFrame();
    void setupRenderer(rt4plot::ResourceManager&);
    QRect activePlotRect() const;
    QPointF nativeCoordinate(QPointF pixel) const;
    QWidget* activeCanvas() const;
    bool eventFilter(QObject* watched, QEvent* event) override;
    QAction* resetAnalysis = new QAction(this);
    void showAnalysisRange();
    void resetZoom();
    QAction* resetZoomAction = new QAction(this);
    bool panning = false;
    bool selecting = false;
    QPointF boxStart;
    QRubberBand* selectionBand=nullptr;
    QPointF lastPanPosition;
    void setButtonsProperties();
    void processTextEdits();
    void placeWidgets();
    void managePlottables();
    void setLabelTexts();
    void connectAllSlots();
    void connectForAxis();
    void addGraphs();
    // klikanie widma dynamicznego
    void selectMapPosition(unsigned long epoch, double velocity, int channel);
        void setCrosshair(unsigned long int x, unsigned long int y);
        void plotSingleSpectrum(unsigned long int x, unsigned long int y, bool refreshData, bool residentOnly);
        void plotLCS(unsigned long x, unsigned long y, bool refreshData);
        void setLabelClicked(unsigned long int x, unsigned long int y);
    // ogólne do skalowania wykresu etc.
    void setDownPolButtons();
    // rotacja widma
    void rotateSpectrum(bool direction);
    void rotateEpochRange();
    unsigned rotationMask() const;
    void countRotations();
    void updateRotationTools();
    QString undoAllPrompt() const;
    void publishRotations(const spectral_container::ChangedEpochs&);
    void saveFiles(std::optional<int> onlyEpoch);
    std::size_t rotatedCount_ = 0, editedCount_ = 0;
    void rebuildHeatMap(bool resetAxes);
    void fitLinkedPreviews(bool force = true);
    rt4plot::Range fittedTime, fittedVelocity;
    struct PreviewFit {rt4plot::Id revision=0;rt4plot::Range x;std::optional<rt4plot::Range> y;};
    PreviewFit spectrumFit_,lightFit_;
    void applyBoundary(bool time, bool lower);
    void applyNativeSelection(unsigned long epoch, int channel, bool force);
    bool refreshSelection(unsigned long x, unsigned long y, bool refreshData, bool availabilityChanged);
    void selectVelocityAtEpoch(unsigned long epoch, bool force = false);
    bool showObservationGap(const QPoint& position, const QPoint& globalPosition);
    void paintObservationGaps(QPainter&, const rt4plot::Camera&, const rt4plot::Viewport&) const;
    double requestedVelocity_ = 0;
    bool selectedChannelAvailable_ = true;
    unsigned long referenceEpoch_ = 0, referenceChannel_ = 0;
    bool velocityChanged_ = true;
    bool referenceChannelAvailable_ = true;
    void showSpectrumMenu(const QPoint& position);
    bool previewsDirty = false;
    bool colorRangeDirty = true;
    void setDarkMode();
    void setLightMode();
    void colorGraphs(QPen dataPen, QPen errorPen, QPen dotPen);
    void colorCanvas(QPen background, QPen spines);
    void colorSpines(rt4plot::Chart * plot, QPen pendulum);
    void setToolbarIcons(bool darkMode);
};

#endif // HEAT_MAP_WIDGET_H
