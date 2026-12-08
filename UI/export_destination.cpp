#include "export_destination.h"
#include "data/spectral_container.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSet>
#include <algorithm>

bool automaticExportDestination()
{
    return QSettings("NCU", "RT4SV++").value("Export/automaticDestination", false).toBool();
}

std::optional<std::string> chooseExportPath(QWidget* parent, const std::string& defaultPath)
{
    if (automaticExportDestination())
        return defaultPath;
    const QFileInfo initial(QString::fromStdString(defaultPath));
    const auto suffix = initial.suffix();
    const auto filter = suffix.compare("csv", Qt::CaseInsensitive) == 0 ?
        QObject::tr("CSV files (*.csv)") : suffix.compare("png",Qt::CaseInsensitive)==0 ? QObject::tr("PNG images (*.png)") : QObject::tr("Text files (*.%1)").arg(suffix);
    QFileDialog dialog(parent, QObject::tr("Save scientific export"), initial.absoluteFilePath(), filter);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.setDefaultSuffix(suffix);
    dialog.selectFile(initial.absoluteFilePath());
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().empty())
        return std::nullopt;
    const auto path = dialog.selectedFiles().front();
    if (QFileInfo(path).suffix().compare(suffix, Qt::CaseInsensitive) != 0) {
        QMessageBox::warning(parent, QObject::tr("Invalid export extension"),
            QObject::tr("Use the .%1 extension for this export.").arg(suffix));
        return std::nullopt;
    }
    return path.toStdString();
}

std::optional<std::vector<std::string>> chooseSpectrumDestinations(
    QWidget* parent, const spectral_container& data, const std::vector<int>& epochs)
{
    if (epochs.empty()) return std::nullopt;
    std::vector<std::string> paths;
    paths.reserve(epochs.size());
    for (int epoch : epochs)
        paths.push_back(data.getFileNameForAsciiSave(epoch));
    if (automaticExportDestination())
        return paths;
    QDialog dialog(parent);
    dialog.setObjectName("spectrumExportDestination");
    dialog.setWindowTitle(QObject::tr("Export spectra"));
    QFormLayout form(&dialog);
    auto* row = new QWidget(&dialog);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0,0,0,0);
    auto* directory = new QLineEdit(QFileInfo(QString::fromStdString(paths.front())).absolutePath(), row);
    directory->setObjectName("outputDirectory");
    auto* browse = new QPushButton(QObject::tr("Browse…"), row);
    rowLayout->addWidget(directory, 1);
    rowLayout->addWidget(browse);
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        const auto selected = QFileDialog::getExistingDirectory(&dialog, QObject::tr("Output directory"), directory->text());
        if (!selected.isEmpty()) directory->setText(selected);
    });
    auto* prefix = new QLineEdit(&dialog);
    prefix->setObjectName("filenamePrefix");
    prefix->setPlaceholderText(QObject::tr("No extra prefix"));
    form.addRow(QObject::tr("Output directory"), row);
    form.addRow(QObject::tr("Filename prefix"), prefix);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form.addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const QFileInfo info(directory->text());
        const auto value = prefix->text();
        const bool invalid = std::any_of(value.begin(), value.end(), [](QChar ch) {
            return ch.unicode() < 32 || QStringLiteral("/\\:*?\"<>|").contains(ch);
        });
        if (!info.isDir() || !info.isWritable() || invalid || value == "." || value == "..") {
            QMessageBox::warning(&dialog, QObject::tr("Invalid destination"),
                QObject::tr("Choose a writable directory and a filename prefix without path separators or reserved characters."));
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted)
        return std::nullopt;
    QSet<QString> used;
    for (auto& path : paths) {
        const QFileInfo base(QString::fromStdString(path));
        auto relative = prefix->text() + base.fileName();
        auto candidate = QDir(directory->text()).absoluteFilePath(relative);
        int number = 2;
        while (used.contains(candidate)) {
            relative = prefix->text() + base.completeBaseName() + "_" + QString::number(number++) + "." + base.suffix();
            candidate = QDir(directory->text()).absoluteFilePath(relative);
        }
        used.insert(candidate);
        path = candidate.toStdString();
    }
    if (std::any_of(paths.begin(), paths.end(), [](const auto& path) { return QFileInfo::exists(QString::fromStdString(path)); }) &&
        QMessageBox::question(parent, QObject::tr("Overwrite exports?"), QObject::tr("Replace existing output files?")) != QMessageBox::Yes)
        return std::nullopt;
    return paths;
}
