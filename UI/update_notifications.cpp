#include "update_notifications.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QGridLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QTextEdit>
#include <QTextDocument>
#include <QtMath>
#include <QTimer>
#include <algorithm>
#include <vector>

namespace {

class UpdateDialog final : public QDialog
{
public:
    UpdateDialog(QWidget& parent, const QString& heading, const QString& text)
        : QDialog(&parent), layout_(new QVBoxLayout(this)), message_(new QTextEdit(this))
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(tr("RT4SV++ Updates"));
        setObjectName("updateNotice");
        layout_->setContentsMargins(18, 18, 18, 18);
        layout_->setSpacing(10);

        auto* title = new QLabel(heading, this);
        title->setObjectName("updateHeading");
        title->setTextFormat(Qt::PlainText);
        title->setProperty("textRole", "title");
        title->setWordWrap(true);
        layout_->addWidget(title);

        message_->setObjectName("updateMessage");
        message_->setReadOnly(true);
        message_->setFrameShape(QFrame::NoFrame);
        message_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        message_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        message_->document()->setDocumentMargin(0);
        message_->setPlainText(text);
        message_->setAccessibleName(heading);
        layout_->addWidget(message_);
    }

    QPushButton* addAction(const QString& text, const char* name, bool primary = false)
    {
        auto* button = new QPushButton(text, this);
        button->setObjectName(name);
        if (primary) button->setProperty("buttonRole", "primary");
        buttons_.push_back(button);
        return button;
    }

    void present(const QString& closeText)
    {
        auto* close = addAction(closeText, "updateClose");
        close->setDefault(true);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);

        // A message box can force styled buttons to a common undersized width.
        // Measure each after polishing and use one column when two cannot fit.
        const auto available = parentWidget()->screen()->availableGeometry().size();
        const int margins = layout_->contentsMargins().left() + layout_->contentsMargins().right();
        const int preferred = std::min({460, available.width() - 24, parentWidget()->width() - 20});
        int widest = 0;
        for (auto* button : buttons_) {
            button->ensurePolished();
            const int width = std::max(button->sizeHint().width(),
                                       button->fontMetrics().horizontalAdvance(button->text()) + 36);
            button->setMinimumWidth(width);
            widest = std::max(widest, width);
        }
        auto* actions = new QGridLayout;
        actions->setSpacing(8);
        const int columns = buttons_.size() > 1 && preferred - margins >= 2 * widest + actions->spacing() ? 2 : 1;
        const int width = std::max({preferred, widest + margins, 250});
        for (std::size_t i = 0; i < buttons_.size(); ++i)
            actions->addWidget(buttons_[i], int(i) / columns, int(i) % columns);
        for (int column = 0; column < columns; ++column) actions->setColumnStretch(column, 1);
        layout_->addLayout(actions);
        setTabOrder(message_, buttons_.front());
        for (std::size_t i = 1; i < buttons_.size(); ++i) setTabOrder(buttons_[i - 1], buttons_[i]);

        message_->ensurePolished();
        QTextDocument measurement;
        measurement.setDefaultFont(message_->font());
        measurement.setDefaultTextOption(message_->document()->defaultTextOption());
        measurement.setDocumentMargin(0);
        measurement.setPlainText(message_->toPlainText());
        measurement.setTextWidth(width - margins - 2);
        const int textHeight = qCeil(measurement.size().height()) + 4;
        message_->setFixedHeight(std::min(textHeight, std::max(80, available.height() / 3)));
        layout_->activate();
        resize(width, layout_->sizeHint().height());
        open();
        close->setFocus();
    }

private:
    QVBoxLayout* layout_;
    QTextEdit* message_;
    std::vector<QPushButton*> buttons_;
};

} // namespace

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
    auto* fallback = new UpdateDialog(window_, tr("Could not open release page"),
        tr("Copy the URL and open it manually.\n%1").arg(url.toString()));
    fallback->setObjectName("releaseUrlFallback");
    auto* copy = fallback->addAction(tr("Copy release URL"), "updateCopy", true);
    connect(copy, &QPushButton::clicked, fallback, [fallback, url] {
        QApplication::clipboard()->setText(url.toString());
        fallback->accept();
    });
    fallback->present(tr("Close"));
}

void UpdateNotifications::showResult(const UpdateResult& result)
{
    if (result.status == UpdateResult::Available && isSupportedReleaseUrl(result.releasePage)) {
        auto* dialog = new UpdateDialog(window_, tr("Update available"),
            tr("Installed version %1\nAvailable version %2").arg(installedVersion_, result.version));
        dialog->setObjectName("updateAvailable");
        auto* release = dialog->addAction(tr("Open release page"), "updateOpen", true);
        auto* copy = dialog->addAction(tr("Copy release URL"), "updateCopy");
        auto* skip = dialog->addAction(tr("Skip this release"), "updateSkip");
        connect(release, &QPushButton::clicked, dialog, [this, dialog, url = result.releasePage] {
            dialog->accept();
            QTimer::singleShot(0, this, [this, url] { openRelease(url); });
        });
        connect(copy, &QPushButton::clicked, dialog, [dialog, url = result.releasePage] {
            QApplication::clipboard()->setText(url.toString());
            dialog->accept();
        });
        connect(skip, &QPushButton::clicked, dialog, [this, dialog, version = result.version] {
            checker_.skipVersion(version);
            dialog->accept();
        });
        dialog->present(tr("Close"));
        return;
    }

    QString heading = tr("RT4SV++ Updates");
    QString message;
    switch (result.status) {
    case UpdateResult::Available:
        message = tr("Invalid or unsupported release URL.");
        break;
    case UpdateResult::UpToDate:
        heading = tr("RT4SV++ is up to date");
        message = tr("Installed version %1").arg(installedVersion_);
        break;
    case UpdateResult::NoStableRelease:
        message = tr("GitHub has no published stable release.");
        break;
    case UpdateResult::Failed:
        message = result.error;
        break;
    }
    auto* dialog = new UpdateDialog(window_, heading, message);
    dialog->present(tr("Close"));
}
