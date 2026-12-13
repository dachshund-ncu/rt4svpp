#ifndef RT4SV_SPECTRUM_3D_WIDGET_H
#define RT4SV_SPECTRUM_3D_WIDGET_H

#include "plot/renderer.h"
#include "plot/spectrum3d.h"
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QThread;

class Spectrum3DWidget final : public QWidget {
    Q_OBJECT
public:
    Spectrum3DWidget(const rt4plot::DatasetView&, rt4plot::ResourceManager&, QWidget* parent = nullptr);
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
    bool refinementPending() const;
    double summaryMs() const { return summaryMs_; }
    std::size_t workingBytes() const;

signals:
    void nativeSelected(int observation, int channel);
    void gapSettingsRequested();
    void pngRequested();

protected:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    struct Job;
    void invalidate(bool clearDisplay);
    void startGeometry();
    void finishGeometry();
    void stopGeometry();
    void updateSelection();
    void updateGapMarks();
    void updateStatus();
    void updateLod();
    void configureAxes();
    bool input(QWidget*, QEvent*);
    Polarization polarization() const;
    spectrum3d::NativeRow row(std::size_t) const;
    spectrum3d::Plan plan(bool preview) const;

    const rt4plot::DatasetView& native_;
    rt4plot::ResourceManager& resources_;
    rt4plot::Scene scene_;
    rt4plot::Spectrum3DView display_;
    rt4plot::RenderHost* host_;
    QComboBox *mode_, *pol_, *palette_, *projection_, *quality_;
    QCheckBox* wire_;
    QLabel* status_;
    QTimer buildTimer_, lodTimer_;
    std::unique_ptr<QThread> worker_;
    std::shared_ptr<Job> job_;
    std::shared_ptr<const spectrum3d::Summaries> summaries_;
    rt4plot::Id generation_=0, profileGeneration_=0, profilePayload_=0, ticket_=0;
    Polarization profilePol_=StokesI;
    GapDisplayMode gapMode_=GapDisplayMode::Disabled;
    double gapDays_=0., summaryMs_=0.;
    bool pending_=false, previewBuilt_=false, software_=false;
    int selectedEpoch_=-1, selectedChannel_=-1, lodBand_=-1;
    Qt::MouseButton drag_=Qt::NoButton;
    QPointF pressed_, previous_;
};
#endif
