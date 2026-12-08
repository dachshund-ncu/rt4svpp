#ifndef RT4SV_LIGHT_CURVE_WIDGET_H
#define RT4SV_LIGHT_CURVE_WIDGET_H

#include "data/spectral_container.h"
#include "libs/qcustomplot.h"
#include <QWidget>
#include <QCheckBox>

class light_curve_widget : public QWidget
{
    Q_OBJECT
public:
    explicit light_curve_widget(spectral_container* dataset);
    void addCurve(spectral_container::VelocityAverage result, Polarization polarization, bool aov,
                  std::optional<double> nativeVelocity = {});
    void reset();
    void darthMode(bool enabled);

    QCustomPlot* plot;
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
        spectral_container::VelocityAverage result;
        QCPGraph* graph;
        QCPErrorBars* errors;
    };
    spectral_container* dataset;
    std::vector<Curve> curves;
    bool dark = true;
    void style();
};

#endif
