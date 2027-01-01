#ifndef RT4SV_LIGHT_CURVE_WIDGET_H
#define RT4SV_LIGHT_CURVE_WIDGET_H

#include "data/spectral_container.h"
#include "UI/plot/chart.h"
#include <QWidget>
#include <QComboBox>
#include <QMap>
#include <QCheckBox>
#include <QListWidget>
#include <QTabWidget>
#include <QThreadPool>
#include "time_series_widget.h"
#include "light_curve_panels.h"

class heat_map_widget;

class light_curve_widget : public QWidget
{
    Q_OBJECT
public:
    explicit light_curve_widget(spectral_container* dataset,rt4plot::ResourceManager* resources=nullptr);
    ~light_curve_widget() override;
    void bindSelection(heat_map_widget* map);
    void cancelAnalyses();
    TimeSeriesWidget* openAnalysis();
    QTabWidget* tabs;
    QListWidget* curveList;
    void addCurve(spectral_container::VelocityAverage result, Polarization polarization);
    void changeIntegralModel(IntegralModel model);
    void addSnapshot(light_curve::Snapshot result);
    void reset();
    void darthMode(bool enabled);

    rt4plot::Chart* plot;
    LightCurvePanels* panels;
    QCheckBox* legend;
    QCheckBox* connected;
    QCheckBox* markers;
    std::size_t curveCount() const { return curves.size(); }

public slots:
    void removeLast();
    void clear();
    void resetZoom();
    void exportCurves();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class SessionTests;
    heat_map_widget* map_ = nullptr;
    void updateSelection();
    bool panning = false;
    QPointF lastPan;
    struct Curve {
        std::shared_ptr<const light_curve::Snapshot> result;
        QString group, detailedName, detailedDescription;
        rt4plot::Series* graph;
        rt4plot::ErrorSeries* errors;
        AmplitudeUnitSummary units;
        light_curve_plot::Bounds bounds;
        std::shared_ptr<const std::vector<std::size_t>> order;
    };
    spectral_container* dataset;
    std::vector<Curve> curves;
    bool dark = true;
    QThreadPool analysisPool_;
    unsigned nextAnalysis_=1, nextCurve_=1;
    QWidget* collectionPage_;
    QWidget* curveViewport_;
    struct Camera { rt4plot::Range x, y; int precision; };
    QMap<QString,Camera> cameras_;
    QComboBox* groups_;
    QString group_;
    void displayGroup(const QString& name);
    void style();
    void removeSelected();
    void removeCurve(int index);
    void closeAnalyses();
    void requestIntervals();
    void applyIntervals(int row, std::shared_ptr<const profile_error::Batch> result);
    void showCurveMenu(const QPoint& global);
    void exportOne(std::shared_ptr<const light_curve::Snapshot> source);
    QString measurementTip(const QPoint& position) const;
};

#endif
