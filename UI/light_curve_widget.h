#ifndef RT4SV_LIGHT_CURVE_WIDGET_H
#define RT4SV_LIGHT_CURVE_WIDGET_H

#include "data/spectral_container.h"
#include "UI/plot/chart.h"
#include <QWidget>
#include <QCheckBox>
#include <QListWidget>
#include <QTabWidget>
#include <QThreadPool>
#include "time_series_widget.h"

class light_curve_widget : public QWidget
{
    Q_OBJECT
public:
    explicit light_curve_widget(spectral_container* dataset,rt4plot::ResourceManager* resources=nullptr);
    ~light_curve_widget() override;
    void cancelAnalyses();
    TimeSeriesWidget* openAnalysis();
    QTabWidget* tabs;
    QListWidget* curveList;
    void addCurve(spectral_container::VelocityAverage result, Polarization polarization, bool aov,
                  std::optional<double> nativeVelocity = {});
    void reset();
    void darthMode(bool enabled);

    rt4plot::Chart* plot;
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
    bool panning = false;
    QPointF lastPan;
    struct Curve {
        std::shared_ptr<const spectral_container::VelocityAverage> result;
        Polarization polarization;
        unsigned id;
        rt4plot::Series* graph;
        rt4plot::ErrorSeries* errors;
    };
    spectral_container* dataset;
    std::vector<Curve> curves;
    bool dark = true;
    QThreadPool analysisPool_;
    unsigned nextAnalysis_=1, nextCurve_=1;
    QWidget* collectionPage_;
    QWidget* curveViewport_;
    void style();
    void removeSelected();
    void removeCurve(int index);
    void closeAnalyses();
    void showCurveMenu(const QPoint& global);
};

#endif
