#include "update_notifications.h"

#include <QDesktopServices>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>

UpdateNotifications::UpdateNotifications(QWidget& window, QMenu& menu, const QString& installedVersion)
    : QObject(&window), window_(window), installedVersion_(installedVersion),
      checker_(installedVersion, network_, settings_)
{
    auto* automatic = menu.addAction(tr("Automatically check for updates"));
    automatic->setCheckable(true);
    automatic->setChecked(checker_.automaticEnabled());
    connect(automatic, &QAction::toggled, &checker_, &UpdateChecker::setAutomaticEnabled);
    menu.addAction(tr("Check for updates…"), &checker_, &UpdateChecker::checkManually);
    connect(&checker_, &UpdateChecker::resultReady, this, &UpdateNotifications::showResult);
    QTimer::singleShot(0, &checker_, &UpdateChecker::checkAutomatically);
}

void UpdateNotifications::showResult(const UpdateResult& result)
{
    auto* dialog = new QMessageBox(&window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("RT4SV++ Updates"));
    dialog->setTextFormat(Qt::PlainText);

    switch (result.status) {
    case UpdateResult::Available: {
        dialog->setIcon(QMessageBox::Information);
        dialog->setText(tr("RT4SV++ %1 is available. You have %2 installed.")
                        .arg(result.version, installedVersion_));
        auto* release = dialog->addButton(tr("Open release page"), QMessageBox::ActionRole);
        auto* skip = dialog->addButton(tr("Skip this release"), QMessageBox::ActionRole);
        auto* close = dialog->addButton(tr("Close"), QMessageBox::RejectRole);
        dialog->setDefaultButton(close);
        dialog->setEscapeButton(close);
        connect(dialog, &QMessageBox::buttonClicked, this,
                [this, release, skip, result](QAbstractButton* button) {
            if (button == skip)
                checker_.skipVersion(result.version);
            if (button == release && !QDesktopServices::openUrl(result.releasePage))
                showResult({UpdateResult::Failed, {}, {},
                            tr("Could not open the release page in your browser.\n%1")
                                .arg(result.releasePage.toString())});
        });
        break;
    }
    case UpdateResult::UpToDate:
        dialog->setIcon(QMessageBox::Information);
        dialog->setText(tr("RT4SV++ %1 is up to date.").arg(installedVersion_));
        break;
    case UpdateResult::NoStableRelease:
        dialog->setIcon(QMessageBox::Information);
        dialog->setText(tr("GitHub has no published stable release."));
        break;
    case UpdateResult::Failed:
        dialog->setIcon(QMessageBox::Warning);
        dialog->setText(result.error);
        break;
    }
    dialog->open();
}
