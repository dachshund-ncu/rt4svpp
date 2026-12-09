#ifndef RT4SV_RENDERING_DIAGNOSTICS_H
#define RT4SV_RENDERING_DIAGNOSTICS_H
#include "plot/renderer.h"
#include <QObject>
#include <QJsonObject>
class QMainWindow;
class QMenu;
class QComboBox;
class QToolButton;
class QDialog;
class QPlainTextEdit;
class QCheckBox;
class RenderingControls final : public QObject {
public:
    RenderingControls(QMainWindow&,QMenu&,rt4plot::ResourceManager&);
    ~RenderingControls() override;
    QJsonObject diagnosticReport() const;
private:
    void applyMode(int);
    void refresh();
    void open();
    void exportReport();
    QMainWindow& window_;
    rt4plot::ResourceManager& manager_;
    QComboBox* selector_;
    QToolButton* status_;
    QDialog* dialog_=nullptr;
    QPlainTextEdit *summary_=nullptr,*plots_=nullptr,*history_=nullptr;
    QCheckBox* profiling_=nullptr;
    rt4plot::BackendChoice requested_;
};
#endif
