#include "update_notifications.h"

#include <QDesktopServices>
#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>

UpdateNotifications::UpdateNotifications(QWidget& window, QMenu& menu, const QString& installedVersion, UrlOpener opener)
    : QObject(&window), opener_(opener ? std::move(opener) : UrlOpener(QDesktopServices::openUrl)),
      window_(window), installedVersion_(installedVersion),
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

void UpdateNotifications::openRelease(const QUrl& url)
{
    if (!isSupportedReleaseUrl(url)) {
        showResult({UpdateResult::Failed, {}, {}, tr("Invalid or unsupported release URL.")});
        return;
    }
    if (opener_(url)) return;
    auto* fallback = new QMessageBox(QMessageBox::Warning, tr("RT4SV++ Updates"),
        tr("Could not open the release page in your browser. Copy the URL and open it manually.\n%1").arg(url.toString()),
        QMessageBox::Close, &window_);
    fallback->setObjectName("releaseUrlFallback");
    fallback->setTextFormat(Qt::PlainText);
    fallback->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    fallback->setAttribute(Qt::WA_DeleteOnClose);
    auto* copy = fallback->addButton(tr("Copy release URL"), QMessageBox::ActionRole);
    connect(copy,&QPushButton::clicked,this,[url]{QApplication::clipboard()->setText(url.toString());});
    fallback->open();
}

void UpdateNotifications::showResult(const UpdateResult& result)
{
    auto* dialog = new QMessageBox(&window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("RT4SV++ Updates"));
    dialog->setTextFormat(Qt::PlainText);

    switch (result.status) {
    case UpdateResult::Available: {
        if (!isSupportedReleaseUrl(result.releasePage)) {
            dialog->setIcon(QMessageBox::Warning);
            dialog->setText(tr("Invalid or unsupported release URL."));
            break;
        }
        dialog->setIcon(QMessageBox::Information);
        dialog->setText(tr("RT4SV++ %1 is available. You have %2 installed.")
                        .arg(result.version, installedVersion_));
        auto* release = dialog->addButton(tr("Open release page"), QMessageBox::ActionRole);
        auto* copy = dialog->addButton(tr("Copy release URL"), QMessageBox::ActionRole);
        auto* skip = dialog->addButton(tr("Skip this release"), QMessageBox::ActionRole);
        auto* close = dialog->addButton(tr("Close"), QMessageBox::RejectRole);
        dialog->setDefaultButton(close);
        dialog->setEscapeButton(close);
        connect(dialog, &QMessageBox::buttonClicked, this,
                [this, release, copy, skip, result](QAbstractButton* button) {
            if (button == skip)
                checker_.skipVersion(result.version);
            if (button == copy) QApplication::clipboard()->setText(result.releasePage.toString());
            // Let the notification dismiss before requesting desktop activation.
            if (button == release)
                QTimer::singleShot(0,this,[this,url=result.releasePage]{openRelease(url);});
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
