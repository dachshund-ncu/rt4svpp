#include "export_destination.h"
#include "light_curve_widget.h"
#include "custom_ui_elements.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QDir>
#include <QSet>
#include <algorithm>
#include <cmath>

light_curve_widget::light_curve_widget(spectral_container* dataset)
    : plot(new QCustomPlot(this)), legend(new QCheckBox(tr("Show legend"), this)),
      connected(new QCheckBox(tr("Connected points"), this)),
      markers(new QCheckBox(tr("Show markers"), this)), dataset(dataset)
{
    setAttribute(Qt::WA_StyledBackground);
    setProperty("appSurface", "view");
    auto* layout = new QHBoxLayout(this);
    auto* panel = new customWidget(this);
    auto* plotLayout = new QVBoxLayout(panel);
    plotLayout->addWidget(plot);
    layout->addWidget(panel, 1);
    auto* controls = new customWidget(this);
    auto* buttons = new QVBoxLayout(controls);
    auto button = [&](const QString& label, auto slot) {
        auto* b = new QPushButton(label, controls);
        buttons->addWidget(b);
        connect(b, &QPushButton::clicked, this, slot);
    };
    button(tr("Export collected curves"), &light_curve_widget::exportCurves);
    button(tr("Reset zoom"), &light_curve_widget::resetZoom);
    button(tr("Remove last curve"), &light_curve_widget::removeLast);
    button(tr("Clear collection"), &light_curve_widget::clear);
    for (auto* check : {legend, connected, markers}) {
        buttons->addWidget(check);
        check->setChecked(true);
        connect(check, &QCheckBox::toggled, this, &light_curve_widget::style);
    }
    auto* hint = new QLabel(tr("Add a selected channel from the Dynamic Spectrum context menu, or add an Averaging Over Velocity result."), controls);
    hint->setWordWrap(true);
    buttons->addWidget(hint);
    buttons->addStretch();
    controls->setMaximumWidth(250);
    layout->addWidget(controls);
    plot->xAxis->setLabel(tr("MJD"));
    plot->setInteractions(QCP::iRangeZoom | QCP::iRangeDrag);
    plot->axisRect()->setRangeDrag(Qt::Horizontal | Qt::Vertical);
    plot->axisRect()->setRangeZoom(Qt::Horizontal | Qt::Vertical);
    plot->setSelectionRectMode(QCP::srmZoom);
    plot->setCursor(Qt::CrossCursor);
    plot->installEventFilter(this);
    plot->setPlottingHint(QCP::phFastPolylines);
    darthMode(true);
}

bool light_curve_widget::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == plot) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::MiddleButton && plot->axisRect()->rect().contains(mouse->position().toPoint())) {
                panning = true;
                lastPan = mouse->position();
                plot->setCursor(Qt::ClosedHandCursor);
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && panning) {
            const auto pos = static_cast<QMouseEvent*>(event)->position();
            plot->xAxis->moveRange(plot->xAxis->pixelToCoord(lastPan.x())-plot->xAxis->pixelToCoord(pos.x()));
            plot->yAxis->moveRange(plot->yAxis->pixelToCoord(lastPan.y())-plot->yAxis->pixelToCoord(pos.y()));
            lastPan = pos;
            plot->replot(QCustomPlot::rpQueuedReplot);
            return true;
        } else if ((event->type() == QEvent::MouseButtonRelease &&
                    static_cast<QMouseEvent*>(event)->button() == Qt::MiddleButton && panning) ||
                   event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse) {
            const bool wasPanning = panning;
            panning = false;
            plot->setCursor(Qt::CrossCursor);
            if (event->type() == QEvent::MouseButtonRelease) return wasPanning;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void light_curve_widget::addCurve(spectral_container::VelocityAverage result, Polarization polarization, bool aov,
                                  std::optional<double> nativeVelocity)
{
    if (result.epochs.empty())
        return;
    QVector<double> x, y, rms;
    x.reserve(result.epochs.size()); y.reserve(result.epochs.size()); rms.reserve(result.epochs.size());
    // Use actual MJD for science, distinct ordered positions when epochs coincide.
    const bool ordinal = std::adjacent_find(result.epochs.begin(), result.epochs.end(),
        [](const auto& a, const auto& b) { return a.mjd == b.mjd; }) != result.epochs.end();
    plot->xAxis->setLabel(ordinal ? tr("Observation number (duplicate MJD)") : tr("MJD"));
    if (ordinal) {
        auto ticker = QSharedPointer<QCPAxisTickerFixed>::create();
        ticker->setTickStep(1);
        ticker->setScaleStrategy(QCPAxisTickerFixed::ssMultiples);
        plot->xAxis->setTicker(ticker);
        plot->xAxis->setNumberFormat("g");
    } else {
        plot->xAxis->setTicker(QSharedPointer<QCPAxisTicker>::create());
        plot->xAxis->setNumberFormat("f");
        const double span = result.epochs.back().mjd - result.epochs.front().mjd;
        const int precision = span > 0 ? std::clamp(static_cast<int>(std::ceil(-std::log10(span))) + 2, 1, 9) : 4;
        plot->xAxis->setNumberPrecision(precision);
    }
    for (const auto& epoch : result.epochs) {
        x.push_back(ordinal ? x.size() + 1 : epoch.mjd);
        y.push_back(epoch.flux[polarization]);
        rms.push_back(epoch.rms[polarization]);
    }
    auto* graph = plot->addGraph();
    graph->setData(x, y, true);
    static constexpr const char* names[] = {"I", "V", "LHC", "RHC"};
    graph->setName(aov ? tr("AOV · Ch %1–%2 · %3–%4 km/s · %5")
        .arg(result.first).arg(result.last).arg(result.lowerVelocity, 0, 'f', 3)
        .arg(result.upperVelocity, 0, 'f', 3).arg(names[polarization]) :
        tr("Channel %1 · %2 km/s · %3").arg(result.first)
        .arg(nativeVelocity.value_or(result.centralVelocity), 0, 'f', 3).arg(names[polarization]));
    auto* errors = new QCPErrorBars(plot->xAxis, plot->yAxis);
    errors->setDataPlottable(graph);
    errors->setData(rms);
    errors->removeFromLegend();
    errors->setWhiskerWidth(3);
    curves.push_back({std::move(result), graph, errors});
    style();
    if (curves.size() == 1)
        resetZoom();
}

void light_curve_widget::removeLast()
{
    if (curves.empty()) return;
    plot->removePlottable(curves.back().errors);
    plot->removeGraph(curves.back().graph);
    curves.pop_back();
    style();
}

void light_curve_widget::clear()
{
    while (!curves.empty()) {
        plot->removePlottable(curves.back().errors);
        plot->removeGraph(curves.back().graph);
        curves.pop_back();
    }
    style();
}

void light_curve_widget::reset()
{
    clear();
    const auto unit = QString::fromStdString(dataset->intensityUnit());
    plot->yAxis->setLabel(unit.isEmpty() ? tr("Amplitude (undeclared)") : tr("Amplitude (%1)").arg(unit));
    plot->xAxis->setLabel(tr("MJD"));
    plot->xAxis->setRange(0, 1);
    plot->yAxis->setRange(0, 1);
}

void light_curve_widget::resetZoom()
{
    if (curves.empty()) return;
    plot->rescaleAxes(true);
    plot->xAxis->scaleRange(1.1);
    plot->yAxis->scaleRange(1.1);
    plot->replot(QCustomPlot::rpQueuedReplot);
}

void light_curve_widget::style()
{
    static constexpr QRgb light[] = {0xFF1764B7,0xFFBC4B00,0xFF137B65,0xFF9B378B,0xFF967000,0xFF306D86,0xFFB23548,0xFF5849AC};
    static constexpr QRgb night[] = {0xFF68AFFF,0xFFFFAD65,0xFF55D4AE,0xFFE292CF,0xFFE4C453,0xFF72C7E6,0xFFFF8294,0xFFAA9AF8};
    for (std::size_t i = 0; i < curves.size(); ++i) {
        auto& curve = curves[i];
        QColor color = QColor::fromRgb((dark ? night : light)[i % 8]);
        curve.graph->setPen(QPen(color));
        curve.graph->setLineStyle(connected->isChecked() ? QCPGraph::lsLine : QCPGraph::lsNone);
        curve.graph->setScatterStyle(markers->isChecked() ? QCPScatterStyle(QCPScatterStyle::ssDisc, color, 5) : QCPScatterStyle());
        color.setAlpha(90);
        curve.errors->setPen(QPen(color));
    }
    plot->legend->setVisible(legend->isChecked() && !curves.empty());
    plot->replot(QCustomPlot::rpQueuedReplot);
}

void light_curve_widget::darthMode(bool enabled)
{
    dark = enabled;
    const QColor foreground = dark ? Qt::white : QColor("#514349");
    plot->setBackground(Qt::transparent);
    plot->axisRect()->setBackground(Qt::transparent);
    for (auto* axis : {plot->xAxis, plot->yAxis}) {
        axis->setBasePen(QPen(foreground));
        axis->setTickPen(QPen(foreground));
        axis->setSubTickPen(QPen(foreground));
        axis->setLabelColor(foreground);
        axis->setTickLabelColor(foreground);
        axis->grid()->setPen(QPen(dark ? QColor("#454545") : QColor("#DDDDDD")));
    }
    plot->legend->setTextColor(foreground);
    plot->legend->setBorderPen(QPen(dark ? QColor("#505050") : QColor("#D6C4CC")));
    plot->legend->setBrush(dark ? QColor("#E6222222") : QColor("#FBF0F3"));
    style();
}

void light_curve_widget::exportCurves()
{
    if (curves.empty()) return;
    const auto initial = QString::fromStdString(dataset->getAverOverVelFileName(curves.front().result.first, curves.front().result.last));
    if (curves.size() == 1) {
        const auto path = chooseExportPath(this, initial.toStdString());
        if (path) runDataAction(this, tr("Light curve export error"), [&] {
            dataset->exportVelocityAverage(curves.front().result, dataset->includesIsoTime(), *path);
        });
        return;
    }
    const auto directory = automaticExportDestination() ? QFileInfo(initial).absolutePath() :
        QFileDialog::getExistingDirectory(this, tr("Export collected light curves"), QFileInfo(initial).absolutePath());
    if (directory.isEmpty()) return;
    QSet<QString> used;
    std::vector<std::string> paths;
    for (const auto& curve : curves) {
        const QFileInfo base(QString::fromStdString(dataset->getAverOverVelFileName(curve.result.first, curve.result.last)));
        auto path = QDir(directory).filePath(base.fileName());
        int number = 2;
        while (used.contains(path))
            path = QDir(directory).filePath(base.completeBaseName() + "_" + QString::number(number++) + "." + base.suffix());
        used.insert(path);
        paths.push_back(path.toStdString());
    }
    if (std::any_of(paths.begin(), paths.end(), [](const auto& path) { return QFileInfo::exists(QString::fromStdString(path)); }) &&
        QMessageBox::question(this, tr("Overwrite exports?"), tr("Replace existing files with the collected results?")) != QMessageBox::Yes)
        return;
    runDataAction(this, tr("Light curve export error"), [&] {
        for (std::size_t i = 0; i < curves.size(); ++i)
            dataset->exportVelocityAverage(curves[i].result, dataset->includesIsoTime(), paths[i]);
    });
}
