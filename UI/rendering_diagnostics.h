#ifndef RT4SV_RENDERING_DIAGNOSTICS_H
#define RT4SV_RENDERING_DIAGNOSTICS_H
#include "plot/renderer.h"
#include <QObject>
#include <QJsonObject>
#include <QElapsedTimer>
#include <deque>
class QMainWindow;
class QMenu;
class QComboBox;
class QToolButton;
class QDialog;
class QPlainTextEdit;
class QCheckBox;
class QLabel;
class QTimer;
class RenderingControls final : public QObject {
public:
    RenderingControls(QMainWindow&,QMenu&,rt4plot::ResourceManager&, const spectral_container&);
    ~RenderingControls() override;
    QJsonObject diagnosticReport() const;
private:
    void applyMode(int);
    void refresh();
    void refreshFps();
    void setFpsEnabled(bool);
    void open();
    void exportReport();
    void openStorageSettings();
    QJsonObject storageReport() const;
    QString storageSummary() const;
    QMainWindow& window_;
    rt4plot::ResourceManager& manager_;
    const spectral_container& dataset_;
    QComboBox* selector_;
    QToolButton* status_;
    QLabel* fps_=nullptr;
    QTimer* fpsTimer_=nullptr;
    QElapsedTimer fpsClock_;
    rt4plot::FrameActivity fpsSurface_;
    std::deque<std::pair<qint64,std::uint64_t>> fpsSamples_;
    QDialog* dialog_=nullptr;
    QPlainTextEdit *summary_=nullptr,*plots_=nullptr,*history_=nullptr,*storage_=nullptr;
    QCheckBox* profiling_=nullptr;
    rt4plot::BackendChoice requested_;
};
#endif
