#include "export_destination.h"
#include "data/spectral_container.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSet>
#include <QStatusBar>
#include <QTimer>
#include <utility>
#include <algorithm>
#include <filesystem>

namespace {

std::pair<QWidget*, QLineEdit*> directoryField(QDialog& dialog, const QString& initial)
{
    auto* row = new QWidget(&dialog);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* directory = new QLineEdit(initial, row);
    directory->setObjectName("outputDirectory");
    auto* browse = new QPushButton(QObject::tr("Browse…"), row);
    layout->addWidget(directory, 1);
    layout->addWidget(browse);
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&dialog, directory] {
        const auto selected = QFileDialog::getExistingDirectory(&dialog, QObject::tr("Output directory"), directory->text());
        if (!selected.isEmpty()) directory->setText(selected);
    });
    return {row, directory};
}

bool validFilename(const QString& name)
{
    return !name.isEmpty() && name == name.trimmed() && name != "." && name != ".." &&
        std::none_of(name.begin(), name.end(), [](QChar ch) {
            return ch.unicode() < 32 || QStringLiteral("/\\:*?\"<>|").contains(ch);
        });
}

QString invalidDestinations(const std::vector<std::string>& paths)
{
    QStringList identities;
    for (const auto& path : paths) {
        const QFileInfo file(QString::fromStdString(path));
        const QFileInfo directory(file.absolutePath());
        const bool present = file.exists() || file.isSymLink();
        if (!directory.isDir() || !directory.isWritable() ||
            (present && (!file.isFile() || !file.isWritable())))
            return QObject::tr("Choose a writable output file and directory for %1.").arg(file.fileName());
        const auto identity = present ? file.canonicalFilePath() :
            QDir(directory.canonicalFilePath()).filePath(file.fileName());
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        constexpr auto caseSensitivity = Qt::CaseInsensitive;
#else
        constexpr auto caseSensitivity = Qt::CaseSensitive;
#endif
        if (identities.contains(identity, caseSensitivity) ||
            (present && std::any_of(identities.begin(), identities.end(), [&](const QString& other) {
                std::error_code error;
                return std::filesystem::equivalent(std::filesystem::u8path(identity.toStdString()),
                                                   std::filesystem::u8path(other.toStdString()), error);
            })))
            return QObject::tr("Choose a different destination for each output file.");
        identities.append(identity);
    }
    return {};
}

QStringList displayPaths(const std::vector<std::string>& paths)
{
    QStringList result;
    for (const auto& path : paths) result.push_back(QDir::toNativeSeparators(QString::fromStdString(path)));
    return result;
}

}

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
    const auto field = directoryField(dialog, QFileInfo(QString::fromStdString(paths.front())).absolutePath());
    auto* directory = field.second;
    auto* prefix = new QLineEdit(&dialog);
    prefix->setObjectName("filenamePrefix");
    prefix->setPlaceholderText(QObject::tr("No extra prefix"));
    form.addRow(QObject::tr("Output directory"), field.first);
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

std::optional<std::vector<std::string>> chooseGroupedExportPaths(
    QWidget* parent, const QString& title, const std::vector<ExportProduct>& products)
{
    if (products.empty()) return std::nullopt;
    std::vector<std::string> paths;
    if (automaticExportDestination()) {
        for (const auto& product : products) paths.push_back(product.suggestedPath);
        const auto error = invalidDestinations(paths);
        if (error.isEmpty()) return paths;
        QMessageBox::warning(parent, QObject::tr("Invalid destinations"), error);
        return std::nullopt;
    }

    QDialog dialog(parent);
    dialog.setObjectName("groupedExportDestinations");
    dialog.setWindowTitle(title);
    QFormLayout form(&dialog);
    form.setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto field =
        directoryField(dialog, QFileInfo(QString::fromStdString(products.front().suggestedPath)).absolutePath());
    auto* directory = field.second;
    form.addRow(QObject::tr("Output directory"), field.first);
    std::vector<QLineEdit*> filenames;
    QStringList suffixes;
    for (const auto& product : products) {
        const QFileInfo initial(QString::fromStdString(product.suggestedPath));
        auto* name = new QLineEdit(initial.fileName(), &dialog);
        name->setObjectName(QStringLiteral("exportFilename%1").arg(filenames.size()));
        filenames.push_back(name);
        suffixes.push_back(initial.suffix());
        form.addRow(product.label, name);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    form.addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        paths.clear();
        QString error;
        if (directory->text().trimmed().isEmpty()) error = QObject::tr("Choose an output directory.");
        for (std::size_t i = 0; i < filenames.size() && error.isEmpty(); ++i) {
            const auto name = filenames[i]->text();
            if (!validFilename(name) || QFileInfo(name).suffix().compare(suffixes.at(i), Qt::CaseInsensitive) != 0) {
                error = QObject::tr("Enter a filename ending in .%1 for %2 without path separators or reserved characters.")
                            .arg(suffixes.at(i), products[i].label);
                filenames[i]->setFocus();
            } else {
                paths.push_back(QDir(directory->text()).absoluteFilePath(name).toStdString());
            }
        }
        if (error.isEmpty()) error = invalidDestinations(paths);
        if (!error.isEmpty()) {
            QMessageBox::warning(&dialog, QObject::tr("Invalid destinations"), error);
            return;
        }
        QStringList existing;
        for (const auto& path : paths)
            if (QFileInfo::exists(QString::fromStdString(path))) existing.push_back(QDir::toNativeSeparators(QString::fromStdString(path)));
        if (!existing.isEmpty() &&
            QMessageBox::question(&dialog, QObject::tr("Overwrite exports?"),
                QObject::tr("Replace these existing files?\n%1").arg(existing.join('\n')),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
            dialog.reject();
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return paths;
}

void showExportComplete(QWidget* parent, const std::vector<std::string>& paths)
{
    const auto location = paths.size() == 1 ? displayPaths(paths).front() :
        QDir::toNativeSeparators(QFileInfo(QString::fromStdString(paths.front())).absolutePath());
    const auto summary = QObject::tr("Saved %n file(s) to %1", nullptr, static_cast<int>(paths.size())).arg(location);
    if (auto* window = parent ? qobject_cast<QMainWindow*>(parent->window()) : nullptr) {
        auto* bar = window->statusBar();
        auto* timer = bar->findChild<QTimer*>("exportFeedback");
        if (!timer) {
            timer = new QTimer(bar);
            timer->setObjectName("exportFeedback");
            timer->setSingleShot(true);
            QObject::connect(timer, &QTimer::timeout, bar, [bar, timer] {
                if (bar->currentMessage() == timer->property("exportMessage").toString())
                    bar->showMessage(timer->property("priorMessage").toString());
            });
        }
        // Keep a persistent amplitude-unit warning across successive exports.
        // Session replacement can update the status independently.
        if (!timer->isActive() || bar->currentMessage() != timer->property("exportMessage").toString())
            timer->setProperty("priorMessage", bar->currentMessage());
        timer->setProperty("exportMessage", summary);
        bar->showMessage(summary);
        timer->start(8000);
        return;
    }
    auto* message = new QMessageBox(QMessageBox::Information, QObject::tr("Export complete"),
        summary, QMessageBox::Ok, parent);
    message->setTextFormat(Qt::PlainText);
    message->setDetailedText(displayPaths(paths).join('\n'));
    message->setAttribute(Qt::WA_DeleteOnClose);
    message->open();
}

bool writeGroupedExports(QWidget* parent, const std::vector<std::string>& paths,
                         const std::function<void(std::size_t, const std::string&)>& write)
{
    std::size_t completed = 0;
    try {
        for (; completed < paths.size(); ++completed) write(completed, paths[completed]);
    } catch (const std::exception& error) {
        QMessageBox message(QMessageBox::Warning, QObject::tr("Export failed"),
            QObject::tr("Completed %1 of %2 files.\n%3\n%4")
                .arg(completed).arg(paths.size()).arg(QString::fromStdString(paths[completed]), QString::fromUtf8(error.what())),
            QMessageBox::Ok, parent);
        message.setTextFormat(Qt::PlainText);
        message.setDetailedText(displayPaths(std::vector<std::string>(paths.begin(), paths.begin() + completed)).join('\n'));
        message.exec();
        return false;
    }
    showExportComplete(parent, paths);
    return true;
}
