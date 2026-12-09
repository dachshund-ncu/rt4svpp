#ifndef SINGLE_SPEC_WIDGET_H
#define SINGLE_SPEC_WIDGET_H
/*
 * Klasa, której zadaniem będzie wyświetlanie pojedynczego widma, wybieranego z listy
 * po prawej stronie
 * Utworzona 17.01.2022
 * Autor: Michał Durjasz
 * W argumentach powinna dostawać wskaźnik na kontener z danymi (spectral_container *)
*/
#include <QObject>
#include <QWidget>
#include <QGridLayout>
#include "data/spectral_container.h"
#include "libs/qcustomplot.h"
#include <QCheckBox>
#include <QListWidget>
#include <QListWidgetItem>
#include <vector>
#include <string>
#include "UI/custom_ui_elements.h"
class single_spec_widget : public QWidget
{
    Q_OBJECT
public:
    // -- wskaźnik na obiekt, przechowujący dane --
    spectral_container * dataTable;
    explicit single_spec_widget(spectral_container * dataTable);

    // -- grid --
    QGridLayout * grid = new QGridLayout(this);
    // -- buttony --
    QPushButton * savePlotsOnSingleSpectrum = new QPushButton(this);
    QPushButton * displayPlotOnSingleSpectrum = new QPushButton(this);
    QPushButton * setDefaultRangeButton = new QPushButton(this);
    QPushButton * eraseLastGraph = new QPushButton(this);
    QPushButton * saveAllSpectraToGnuplot = new QPushButton(this);
    // -- lista --
    QListWidget * listOfObservations = new QListWidget(this);
    // -- ploty --
    customWidget * singleSpectrumWidget_w = new customWidget(this);
    QVBoxLayout * singleSpectrumWidget__layout = new QVBoxLayout(singleSpectrumWidget_w);
    QCustomPlot * SingleSpectrumWidget;
private:
    void showEvent(QShowEvent* event) override;
    void queuePlotRefresh();
    void setUpButtons();
    void placeEverythingTogether();
    void connectEv();
    void setUpGraphs();
    void rescaleGraph(QCustomPlot * plot);
    void fillListWithObservations();
    void updateObservationHighlight(int epoch);
    void updateLegendVisibility();
    void styleSpectrum(QCPGraph* graph, std::size_t index) const;

    QCheckBox* showLegend = new QCheckBox(tr("Show legend"), this);
    std::vector<int> epochsPlotted;
    std::vector<AmplitudeUnitSummary> plottedUnits;
    bool darkMode = true;
    bool refreshPending = true;
    bool fitPending = false;
    void colorSpines(QCustomPlot * plot, QPen pendulum);
public:
    void darthMode(bool enabled = false);
    void reset();
    void addSpectrumToPlot(int epochNo, Polarization polarization = StokesI);

public slots:
     void add();
     void pop();
     void setDefaultRangeSlot();
     void savePlotsOnSingleSpectrumSlot();
     void saveAllSpectraToGnuplotSlot();

};

#endif // SINGLE_SPEC_WIDGET_H
