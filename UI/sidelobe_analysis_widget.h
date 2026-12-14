#ifndef RT4SV_SIDELOBE_ANALYSIS_WIDGET_H
#define RT4SV_SIDELOBE_ANALYSIS_WIDGET_H

#include "interface/sidelobe_diagnostic.h"
#include <QVariant>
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
signals:
    void catalogueStateChanged();
private:
    using Task=std::function<std::function<void()>()>;
    void run(Task, QLabel* errorLabel=nullptr, bool catalogueWork=false);
    void openCatalogue();
    void editCatalogue(sidelobe::CatalogueEdit);
    void publishCatalogue(std::shared_ptr<const sidelobe::Catalogue>, const QString& status);
    void saveCatalogueConfiguration();
    void updateFrameText();
    void manageCatalogues();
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
    QString directory_, cataloguePath_, comparisonObject_;
    QVariantMap catalogueConfiguration_;
    QString frameDeclaration_;
    sidelobe::FrameSource frameSource_=sidelobe::FrameSource::Unspecified;
    std::shared_ptr<const sidelobe::Catalogue> catalogue_;
    std::unique_ptr<Observation> comparison_;
    std::shared_ptr<const sidelobe::Diagnostic> diagnostic_;
    std::atomic<std::uint64_t> revision_{0};
    QThread* worker_=nullptr;
    QTimer* timer_;
    bool pending_=false, openedCatalogue_=false, catalogueWorking_=false, choosingCatalogueFiles_=false, dark_=true;
    int epoch_=-1;
    sidelobe::BeamParameters beam_;
    sidelobe::Scenario scenario_;
    QHash<QString,QString> references_;
    QSpinBox* epochBox_;
    QComboBox *transition_,*frame_,*pol_;
    QLineEdit *ra_,*dec_,*frequency_,*radius_;
    QCheckBox* db_;
    QLabel *targetText_,*catalogueText_,*catalogueMessage_,*frameText_,*frameHint_,*status_,*beamText_,*historyText_,*spectrumText_;
    QPushButton *manage_,*reload_,*loadSpectrum_,*export_,*reference_,*clearReference_;
    QTableWidget *candidates_,*history_;
    rt4plot::Chart *profile_,*sky_,*targetPlot_,*comparisonPlot_;
};
#endif
