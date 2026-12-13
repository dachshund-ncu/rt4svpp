#ifndef RT4SV_SIDELOBE_ANALYSIS_WIDGET_H
#define RT4SV_SIDELOBE_ANALYSIS_WIDGET_H

#include "interface/sidelobe_diagnostic.h"
#include <QWidget>
#include <atomic>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QThread;
class QTimer;
struct Observation;
class spectral_container;
namespace rt4plot {class Chart;class ResourceManager;}

class SidelobeAnalysisWidget final : public QWidget {
    Q_OBJECT
public:
    SidelobeAnalysisWidget(const spectral_container&,rt4plot::ResourceManager&,QWidget* parent=nullptr);
    ~SidelobeAnalysisWidget() override;
    void activate(int epoch, unsigned polarization, QString workingDirectory);
    void clearDataset();
    void selectTarget(int epoch);
    void setDarkMode(bool dark);
public slots:
    void reloadCatalogue();
    void importFiles(const QStringList& paths,const QString& retrievedDate={},const QString& version={});
    void loadLocalSpectrum(const QString& path);
    bool writeDiagnostic(const QStringList& paths);
private:
    using Task=std::function<std::function<void()>()>;
    void run(Task, QLabel* errorLabel=nullptr);
    void openCatalogue();
    void readCatalogueFiles(QStringList paths, QString retrievedDate, QString version, QString expectedHash);
    void saveCatalogueConfiguration();
    void updateFrameText();
    void chooseCatalogue();
    void changeRequest();
    void prepare();
    void publish(sidelobe::Diagnostic);
    sidelobe::Request request() const;
    void selectCandidate();
    void showHistory();
    void useReference(bool);
    void showScenario();
    void updatePlots(bool reset);
    void updateSpectra();
    void selectSpectrum();
    void chooseExports();
    void updateCatalogueText();
    const sidelobe::Candidate* candidate() const;
    const Observation* target() const;

    const spectral_container& data_;
    QString directory_, cataloguePath_, catalogueHash_, catalogueDate_, catalogueVersion_, comparisonObject_;
    QStringList catalogueFiles_;
    QString frameDeclaration_;
    sidelobe::FrameSource frameSource_=sidelobe::FrameSource::Unspecified;
    std::shared_ptr<const sidelobe::Catalogue> catalogue_;
    std::unique_ptr<Observation> comparison_;
    std::shared_ptr<const sidelobe::Diagnostic> diagnostic_;
    std::atomic<std::uint64_t> revision_{0};
    QThread* worker_=nullptr;
    QTimer* timer_;
    bool pending_=false, openedCatalogue_=false, dark_=true;
    int epoch_=-1;
    sidelobe::BeamParameters beam_;
    sidelobe::Scenario scenario_;
    QHash<QString,QString> references_;
    QSpinBox* epochBox_;
    QComboBox *transition_,*frame_,*pol_;
    QLineEdit *ra_,*dec_,*frequency_,*radius_;
    QCheckBox* db_;
    QLabel *targetText_,*catalogueText_,*catalogueMessage_,*frameText_,*frameHint_,*status_,*beamText_,*historyText_,*spectrumText_;
    QPushButton *import_,*reload_,*loadSpectrum_,*export_,*reference_,*clearReference_;
    QTableWidget *candidates_,*history_;
    rt4plot::Chart *profile_,*sky_,*targetPlot_,*comparisonPlot_;
};
#endif
