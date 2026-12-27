#ifndef SINGLE_SPEC_WIDGET_H
#define SINGLE_SPEC_WIDGET_H

#include "UI/spectrum_workspace_models.h"
#include <QTimer>
#include <QWidget>

class heat_map_widget;
class QAction;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;

class single_spec_widget : public QWidget
{
    Q_OBJECT
public:
    explicit single_spec_widget(spectral_container* data, const rt4plot::DatasetView& native,
                                rt4plot::ResourceManager* = nullptr);
    ~single_spec_widget() override;

    rt4plot::Chart* SingleSpectrumWidget;
    void darthMode(bool enabled = false);
    void reset();
    void addSpectrumToPlot(int epoch, Polarization pol = StokesI);
    void bindSelection(heat_map_widget*);

public slots:
    void pop();
    void setDefaultRangeSlot();
    void savePlotsOnSingleSpectrumSlot();
    void saveAllSpectraToGnuplotSlot();

private:
    heat_map_widget* map_ = nullptr;
    bool selectionPending_ = false;
    void showSelection();
    void showEvent(QShowEvent*) override;
    void buildWorkspace();
    void configurePlot();
    void selectTrace(int row);
    void removeSelected();
    void removeRows(std::vector<int> rows);
    void clearTraces();
    void updateTraceActions();
    void updatePlotLabels();
    void updateComparison();
    void setReference(std::optional<double> velocity);
    void readReference();
    void plotClicked(QPointF coordinate);
    void emphasize(rt4plot::Series* graph);
    void styleSpectrum(const SpectrumTrace& trace) const;
    void queuePlotRefresh();
    void rescaleGraph();

    spectral_container* dataTable;
    const rt4plot::DatasetView& native_;
    SpectrumTraceModel* traces_;
    SpectrumComparisonModel* comparison_;
    QTableView* traceList_ = nullptr;
    QLineEdit* reference_ = nullptr;
    QLabel* comparisonWarning_ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QPushButton* removeLast_ = nullptr;
    QPushButton* clearButton_ = nullptr;
    QCheckBox* showLegend_ = nullptr;
    QAction* exportPlotted_ = nullptr;
    rt4plot::Series* current_ = nullptr;
    rt4plot::StraightLineAnnotation* velocityLine_ = nullptr;
    rt4plot::StraightLineAnnotation* referenceLine_ = nullptr;
    rt4plot::Series* emphasized_ = nullptr;
    QTimer repaint_;
    std::optional<double> referenceVelocity_;
    rt4plot::Id comparisonRevision_ = 0;
    std::size_t nextStyle_ = 0;
    bool darkMode_ = true, fitPending_ = false, refreshPending_ = true;
    bool updatingTraceSelection_ = false;
};

#endif
