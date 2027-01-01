#ifndef RT4SV_TIME_SERIES_WIDGET_H
#define RT4SV_TIME_SERIES_WIDGET_H

#include "data/time_series_analysis.h"
#include "UI/plot/chart.h"
#include <QWidget>
#include <QThreadPool>
#include <QLineEdit>
#include <QCheckBox>
#include <QSlider>
#include <QLabel>
#include <QPushButton>
#include <QProgressBar>
#include <QTableView>
#include <QRubberBand>
#include <QTimer>
#include <atomic>
#include <optional>

class heat_map_widget;

class TimeSeriesWidget : public QWidget
{
    Q_OBJECT
public:
    TimeSeriesWidget(std::shared_ptr<const time_series::Snapshot> source,
                     QString label, QString sourceLabel, spectral_container* dataset, QThreadPool* pool,
                     unsigned number, QWidget* parent = nullptr,rt4plot::ResourceManager* resources=nullptr);
    ~TimeSeriesWidget() override;
    void darthMode(bool dark);
    void bindSelection(heat_map_widget*);
    void cancelWork();
    const std::optional<time_series::Result>& result() const { return result_; }
    const std::shared_ptr<const time_series::Snapshot>& source() const { return source_; }
    Polarization polarization() const { return source_->polarization; }
    bool busy() const { return bool(job_); }
    bool currentResult() const { return result_ && !stale_; }
    rt4plot::Chart* periodogram;
    rt4plot::Chart* spectralWindow;
    rt4plot::Chart* phasePlot;
    QLineEdit *epochMin, *epochMax, *periodMin, *periodMax, *samplesPerPeak, *calibrationPercent, *selectedPeriod, *referenceMjd;
    QCheckBox *weighted, *calibration, *weightedWindow, *twoCycles, *markers, *errorBars, *modelOverlay, *logarithmicX;
    QCheckBox *normalizeEachCycle;
    QLabel *cycleSummary;
    QSlider *phaseOffset;
    QLabel *phaseOffsetLabel;
    QLabel *analysisTitle;
    QPushButton *resetPhaseOffset;
    QLabel *sampleStatistics, *gridInfo, *status, *peakInfo;
    QPushButton *computeButton, *cancelButton;
    QTableView* peakTable;
    QProgressBar* progressBar;
public slots:
    void compute();
    void resetZoom();
    void updateFold();
    void exportPeriodogram();
    void exportWindow();
    void exportFolded();
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
private:
    heat_map_widget* map_ = nullptr;
    QHash<std::size_t,int> phaseIndex_;
    void updateSelection();
    struct Job {
        std::atomic<bool> cancel{false},done{false};
        std::atomic<std::size_t> progress{0};
        std::optional<time_series::Result> result;
        std::string error;
        std::size_t count=0;
        bool superseded=false; // GUI only
    };
    std::shared_ptr<const time_series::Snapshot> source_;
    QString label_, sourceLabel_;
    spectral_container* dataset_;
    QThreadPool* pool_;
    unsigned number_;
    std::shared_ptr<Job> job_;
    std::optional<time_series::Result> result_;
    bool stale_=true, syncing_=false, dark_=true, foldValid_=false, referenceEdited_=false;
    QTimer poll_;
    double referenceAnchor_ = 0.;
    std::optional<time_series::CycleNormalization> normalized_;
    double modelPeriod_ = 0.;
    time_series::Model foldModel_;
    double foldSignificance_ = time_series::missing;
    void syncPhaseReference();
    void manualPhaseReference();
    // Last automatic phase envelope; distinguish it from manual zoom.
    std::optional<rt4plot::Range> phaseAutoY_;
    int fittedCycles_ = 0;
    bool forcePhaseYFit_ = false;
    rt4plot::ErrorSeries* errors_;
    rt4plot::StraightLineAnnotation *periodMarker_,*windowMarker_;
    std::array<rt4plot::StraightLineAnnotation*,3> levels_{};
    std::vector<time_series::Folded> plotted_;
    rt4plot::Chart* gesture_=nullptr;
    QPointF gestureStart_,lastPan_;
    bool panning_=false;
    QRubberBand* rubber_=nullptr;
    std::vector<QPushButton*> exports_;
    class Peaks;
    Peaks* peakModel_;
    time_series::Selection selection() const;
    void parametersChanged();
    void pollJob();
    void publish();
    void selectFrequency(double frequency);
    void updateWindow();
    void fitPeriodogramY();
    void fitWindowY();
    void fitPhaseY(bool force);
    const time_series::Trial* nearestPeriodTrial(double period) const;
    void updateButtons();
    void exportData(time_series::ExportKind kind);
    QString exportPath(const QString& suffix) const;
    void cancelGesture();
    void setLogarithmicX(bool enabled);
};
#endif
