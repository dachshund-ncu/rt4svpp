#ifndef RT4SV_SPECTRUM_3D_WIDGET_H
#define RT4SV_SPECTRUM_3D_WIDGET_H

#include "plot/renderer.h"
#include "plot/spectrum3d.h"
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QSpinBox;
class QThread;
class heat_map_widget;

class Spectrum3DWidget final : public QWidget {
    Q_OBJECT
public:
    Spectrum3DWidget(heat_map_widget&, rt4plot::ResourceManager&, QWidget* parent = nullptr);
    ~Spectrum3DWidget() override;
    void clearDataset();
    void refreshDataset();
    void gapConfigurationChanged();
    void rowsChanged();
    void selectNative(int observation, int channel);
    void setDarkMode(bool);
    bool exportPng(const QString& path);
    rt4plot::RenderHost* renderHost() const { return host_; }
    const rt4plot::Spectrum3DView& display() const { return display_; }
    const spectrum3d::Domain& physicalRanges() const { return domain_; }
    void setPhysicalRanges(spectrum3d::Domain);
    bool refinementPending() const;
    std::size_t workingBytes() const;
    std::uint64_t geometryJobsStarted() const {return geometryJobsStarted_;}

signals:
    void nativeSelected(int observation, int channel);
    void gapSettingsRequested();
    void pngRequested();

protected:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    struct Job;
    void invalidate(bool clearDisplay);
    void startGeometry();
    void finishGeometry();
    void stopGeometry();
    void updateSelection();
    void updateGapMarks();
    void updateStatus();
    void useDynamicViewport();
    void applyDomain(spectrum3d::Domain);
    void resetCamera();
    void cameraMoved();
    void panPhysicalAxis(int axis, double fraction);
    void configureAxes();
    void inspectObservation(int);
    bool input(QWidget*, QEvent*);
    Polarization polarization() const;
    spectrum3d::NativeRow row(std::size_t) const;
    spectrum3d::Plan plan() const;

    heat_map_widget& map_;
    const rt4plot::DatasetView& native_;
    rt4plot::Scene scene_;
    rt4plot::Spectrum3DView display_;
    rt4plot::RenderHost* host_;
    QComboBox *mode_, *pol_, *palette_, *projection_, *quality_, *wheelAxis_;
    QCheckBox *wire_, *synchronize_;
    QSpinBox* observation_;
    QLabel* status_;
    QTimer buildTimer_, motionTimer_;
    std::unique_ptr<QThread> worker_;
    std::shared_ptr<Job> job_;
    spectrum3d::Domain domain_;
    rt4plot::Id generation_=0, ticket_=0;
    GapDisplayMode gapMode_=GapDisplayMode::Disabled;
    double gapDays_=0.;
    bool pending_=false, software_=false;
    std::uint64_t geometryJobsStarted_=0;
    int selectedEpoch_=-1, selectedChannel_=-1;
    Qt::MouseButton drag_=Qt::NoButton;
    int physicalDragAxis_=-1;
    QPointF pressed_, previous_;
};
#endif
