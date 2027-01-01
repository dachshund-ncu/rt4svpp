#ifndef LIGHT_CURVE_PANELS_H
#define LIGHT_CURVE_PANELS_H

#include "light_curve_plot.h"
#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

class CurveHeading;

// Presentation descriptors borrow the same immutable SeriesData accessors
// (including sorted-index maps) and renderer revisions as the Single chart.
class LightCurvePanels final : public QScrollArea {
public:
    using Chart = rt4plot::Chart;
    struct Trace {
        unsigned id;
        QString key, title, axis, unit, detailedName;
        int rank;
        rt4plot::Series* graph;
        rt4plot::ErrorSeries* errors;
        light_curve_plot::Bounds bounds;
        bool visible, selected;
        std::function<QString(std::size_t)> interval{};
    };
    LightCurvePanels(Chart* single, QVBoxLayout* layout, QComboBox* groups);
    void sync(QList<Trace> traces, bool dark, bool legend);
    bool multi() const;
    std::function<void(Chart*, QPointF)> pickPoint;
    std::function<void(unsigned)> selectSource;
    void updateSelection();
    void resetFigure();
    void resetCollection();
    bool saveFigure(const QString& path, bool white);
    static void theme(Chart*, bool dark, bool white=false);
private:
    struct Panel {
        QString key, title;
        QList<unsigned> ids;
        QWidget* card;
        Chart* chart;
        CurveHeading* heading;
        QWidget* cursor;
        bool enabled=true;
    };
    Chart* single_;
    CurveHeading* singleHeading_;
    QScrollArea* singleKey_;
    bool legend_=true;
    QString caption(QString title, const QList<unsigned>& ids, bool white, bool single, bool showKey, bool interactive=false, bool detailed=false) const;
    QComboBox *mode_, *groups_;
    QPushButton *manage_, *resetTime_, *export_;
    QGridLayout* grid_;
    QLabel* empty_;
    QList<Panel> panels_;
    QList<Trace> traces_;
    std::optional<rt4plot::Range> time_;
    bool syncing_=false, dark_=true;
    int columns(int count) const;
    const Trace& trace(unsigned id) const;
    Panel& create(QString title);
    void erase(int index);
    void assign();
    void automatic();
    void arrange();
    void updateTimeAxes();
    void refresh(Panel&);
    void shareTime(rt4plot::Range);
    void resetTime();
    void resetY(Panel&);
    void inspect(double mjd);
    void manage();
    void exportFigure();
    bool eventFilter(QObject*,QEvent*) override;
};
#endif
