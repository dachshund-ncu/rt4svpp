#include "welcome_widget.h"
#include "action_icon.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QUrl>

namespace {
using InputType = Session::InputType;

QLabel* title(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setProperty("textRole", "title");
    return label;
}

QString formatRanges(const std::vector<CliOptions::Range>& ranges)
{
    QStringList text;
    for (const auto& [first, last] : ranges) {
        text.append(first == CliOptions::ALL ? QStringLiteral("all") :
                    QStringLiteral("%1 %2").arg(first).arg(last));
    }
    return text.join(", ");
}

CliOptions parseRanges(const QString& aov, const QString& aot)
{
    std::vector<QByteArray> arguments{"rt4sv++", "input"};
    const auto append = [&](const char* option, const QString& text) {
        if (text.trimmed().isEmpty())
            return;
        for (const auto& range : text.split(',')) {
            arguments.emplace_back(option);
            for (const auto& field : range.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) {
                if (field.startsWith('-'))
                    throw std::invalid_argument("Use all or two positive bounds for each averaging range.");
                arguments.push_back(field.toUtf8());
            }
        }
    };
    append("--aov", aov);
    append("--aot", aot);
    std::vector<char*> argv;
    for (auto& argument : arguments)
        argv.push_back(argument.data());
    auto options = CliParser().parse(static_cast<int>(argv.size()), argv.data());
    if (options.inputFiles.size() != 1)
        throw std::invalid_argument("Separate averaging ranges with commas.");
    return options;
}
} // namespace

WelcomeWidget::WelcomeWidget(QWidget* parent) : QWidget(parent)
{
    setObjectName("welcomeScreen");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 18, 24, 24);
    layout->setSpacing(16);

    auto* intro = new QHBoxLayout;
    auto* icon = new QLabel(this);
    icon->setPixmap(QIcon(":/images/deathstaradder.svg").pixmap(46, 46));
    intro->addWidget(icon);
    auto* labels = new QVBoxLayout;
    labels->setSpacing(2);
    auto* product = new QLabel(tr("RT4SV++"), this);
    product->setObjectName("welcomeProductName");
    labels->addWidget(product);
    labels->addWidget(new QLabel(tr("RT4 Spectra Visualizer"), this));
    intro->addLayout(labels);
    intro->addStretch();
    resume_ = new QPushButton(tr("Resume current session"), this);
    resume_->setObjectName("resumeSession");
    resume_->setProperty("buttonRole", "primary");
    intro->addWidget(resume_);
    connect(resume_, &QPushButton::clicked, this, &WelcomeWidget::resumeRequested);
    layout->addLayout(intro);

    auto* getStarted = new QWidget(this);
    getStarted->setProperty("appSurface", "panel");
    auto* startLayout = new QVBoxLayout(getStarted);
    startLayout->setContentsMargins(18, 12, 18, 16);
    startLayout->addWidget(title(tr("Get started"), getStarted));
    auto* actions = new QHBoxLayout;
    const auto add = [&](const QString& label, auto signal) {
        auto* button = new QPushButton(label, getStarted);
        actions->addWidget(button);
        connect(button, &QPushButton::clicked, this, signal);
        return button;
    };
    openFits_ = add(tr("Open FITS files…"), &WelcomeWidget::openFits);
    openList_ = add(tr("Open observation list…"), &WelcomeWidget::openList);
    openPattern_ = add(tr("Open directory by pattern…"), &WelcomeWidget::openPattern);
    actions->addStretch();
    startLayout->addLayout(actions);
    layout->addWidget(getStarted);

    auto* recent = new QWidget(this);
    recent->setProperty("appSurface", "panel");
    auto* recentLayout = new QVBoxLayout(recent);
    recentLayout->setContentsMargins(18, 12, 18, 16);
    auto* heading = new QHBoxLayout;
    heading->addWidget(title(tr("Recent sessions"), recent));
    heading->addStretch();
    clear_ = new QPushButton(tr("Clear history…"), recent);
    clear_->setProperty("buttonRole", "secondary");
    heading->addWidget(clear_);
    recentLayout->addLayout(heading);

    historyView_ = new QTreeWidget(recent);
    historyView_->setObjectName("recentSessions");
    historyView_->setRootIsDecorated(false);
    historyView_->setItemsExpandable(false);
    historyView_->setUniformRowHeights(true);
    historyView_->setAlternatingRowColors(true);
    historyView_->setAllColumnsShowFocus(true);
    historyView_->setContextMenuPolicy(Qt::CustomContextMenu);
    historyView_->setHeaderLabels({tr("Session"), tr("Input type"), tr("Working directory"),
                                   tr("Input definition"), tr("Obs."), tr("Last opened")});
    auto* header = historyView_->header();
    header->setSectionsMovable(false);
    header->setStretchLastSection(false);
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(0, QHeaderView::Interactive);
    header->resizeSection(0, 180);
    header->setSectionResizeMode(2, QHeaderView::Stretch);
    header->setSectionResizeMode(3, QHeaderView::Stretch);
    recentLayout->addWidget(historyView_);

    auto* emptyLabel = new QLabel(tr("Successfully opened datasets will appear here."), recent);
    emptyLabel->setAlignment(Qt::AlignCenter);
    empty_ = emptyLabel;
    recentLayout->addWidget(empty_, 1);
    layout->addWidget(recent, 1);

    connect(historyView_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem*, int) {
        if (const auto* session = selectedSession())
            emit sessionRequested(*session);
    });
    connect(historyView_, &QTreeWidget::customContextMenuRequested, this, &WelcomeWidget::showSessionMenu);
    connect(clear_, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("Clear session history"),
                                  tr("Remove all recent sessions?")) == QMessageBox::Yes) {
            session_history::clear();
            refresh(resume_->isVisible());
        }
    });
}

void WelcomeWidget::setDarkMode(bool darkMode)
{
    openFits_->setIcon(actionIcon("files", darkMode));
    openList_->setIcon(actionIcon("file-text", darkMode));
    openPattern_->setIcon(actionIcon("folder-open", darkMode));
}

void WelcomeWidget::refresh(bool hasActiveSession)
{
    resume_->setVisible(hasActiveSession);
    const auto selectedId = historyView_->currentItem()
        ? historyView_->currentItem()->data(0, Qt::UserRole).toString() : QString{};
    historyView_->clear();
    history_ = session_history::read();
    for (const auto& session : history_) {
        const auto displayName = !session.name.isEmpty() ? session.name :
            (!session.source.isEmpty() ? session.source : tr("Observations"));
        auto* item = new QTreeWidgetItem(historyView_, {
            displayName, session.inputTypeLabel(), QDir::toNativeSeparators(session.workingDirectory),
            session.inputSummary(), QString::number(session.observationCount),
            QLocale().toString(session.lastOpened.toLocalTime(), QLocale::ShortFormat)
        });
        item->setData(0, Qt::UserRole, session.id);
        item->setToolTip(0, displayName);
        item->setToolTip(2, session.workingDirectory);
        item->setToolTip(3, session.inputSummary() + tr("\nRight-click to view or edit the full definition."));
        item->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
        if (session.id == selectedId)
            historyView_->setCurrentItem(item);
    }
    historyView_->setVisible(!history_.empty());
    empty_->setVisible(history_.empty());
    clear_->setEnabled(!history_.empty());
}

Session* WelcomeWidget::selectedSession()
{
    const int row = historyView_->indexOfTopLevelItem(historyView_->currentItem());
    return row >= 0 ? &history_.at(row) : nullptr;
}

void WelcomeWidget::showSessionMenu(const QPoint& position)
{
    auto* item = historyView_->itemAt(position);
    if (!item)
        return;
    historyView_->setCurrentItem(item);
    const auto session = *selectedSession();

    QMenu menu(this);
    auto* open = menu.addAction(tr("Open session"));
    auto* directory = menu.addAction(tr("Open containing directory"));
    auto* rename = menu.addAction(tr("Rename session…"));
    auto* edit = menu.addAction(tr("Edit and open…"));
    QAction* reclassify = nullptr;
    const auto completePattern = session.completeFitsPattern();
    if (session.inputType == InputType::Pattern)
        reclassify = menu.addAction(tr("Keep the last resolved files fixed"));
    else if (!completePattern.isEmpty())
        reclassify = menu.addAction(tr("Use *.fits as a dynamic pattern"));
    menu.addSeparator();
    auto* remove = menu.addAction(tr("Remove from history"));
    const auto* chosen = menu.exec(historyView_->viewport()->mapToGlobal(position));
    if (!chosen)
        return;

    if (chosen == open) {
        emit sessionRequested(session);
    } else if (chosen == directory) {
        const auto path = session.containingDirectory();
        if (!QDir(path).exists() || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            QMessageBox::warning(this, tr("Cannot open directory"), path);
    } else if (chosen == rename) {
        QInputDialog dialog(this);
        dialog.setObjectName("sessionDialog");
        dialog.setWindowTitle(tr("Rename session"));
        dialog.setLabelText(tr("Session name"));
        dialog.setTextValue(session.name.isEmpty() ? session.source : session.name);
        if (dialog.exec() == QDialog::Accepted) {
            auto renamed = session;
            renamed.name = dialog.textValue().trimmed();
            session_history::update(renamed);
        }
    } else if (chosen == edit) {
        editAndOpen(session);
    } else if (chosen == reclassify) {
        auto changed = session;
        if (session.inputType == InputType::Pattern) {
            changed.useFixedFiles();
        } else {
            changed.inputType = InputType::Pattern;
            changed.inferredPattern = completePattern;
        }
        session_history::update(changed);
    } else if (chosen == remove) {
        session_history::remove(session.id);
    }
    if (isVisible())
        refresh(resume_->isVisible());
}

void WelcomeWidget::editAndOpen(Session session)
{
    QDialog dialog(this);
    dialog.setObjectName("sessionDialog");
    dialog.setWindowTitle(session.id.isEmpty() ? tr("Open directory by pattern") : tr("Edit session"));
    auto* form = new QFormLayout(&dialog);
    auto* workingDirectory = new QLineEdit(session.workingDirectory, &dialog);
    workingDirectory->setMinimumWidth(420);
    form->addRow(tr("Working directory"), workingDirectory);

    auto* kind = new QComboBox(&dialog);
    for (const auto inputType : {InputType::Pattern, InputType::List, InputType::Files}) {
        Session sample;
        sample.inputType = inputType;
        kind->addItem(sample.inputTypeLabel(), static_cast<int>(inputType));
    }
    kind->setCurrentIndex(kind->findData(static_cast<int>(session.inputType)));
    form->addRow(tr("Input type"), kind);

    QStringList definitions;
    for (const auto& input : session.options.inputFiles)
        definitions.append(QString::fromStdString(input));
    if (!session.inferredPattern.isEmpty())
        definitions = {session.inferredPattern};
    auto* inputs = new QPlainTextEdit(definitions.join('\n'), &dialog);
    inputs->setPlaceholderText(tr("Enter one path or filename pattern per line"));
    inputs->setMaximumHeight(112);
    form->addRow(tr("Input definition"), inputs);
    connect(kind, &QComboBox::currentIndexChanged, &dialog, [&, original = inputs->toPlainText()] {
        if (static_cast<InputType>(kind->currentData().toInt()) == InputType::Files &&
            session.inputType != InputType::Files && inputs->toPlainText() == original &&
            !session.resolvedFiles.isEmpty())
            inputs->setPlainText(session.resolvedFiles.join('\n'));
    });

    auto* flagged = new QLineEdit(QString::fromStdString(session.options.flaggedFile), &dialog);
    form->addRow(tr("Flag file"), flagged);

    auto* aov = new QLineEdit(formatRanges(session.options.aovOperations), &dialog);
    auto* aot = new QLineEdit(formatRanges(session.options.aotOperations), &dialog);
    const auto example = tr("e.g. 100 300, all");
    aov->setPlaceholderText(example);
    aot->setPlaceholderText(example);
    form->addRow(tr("Velocity averaging"), aov);
    form->addRow(tr("Time averaging"), aot);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        try {
            auto edited = session;
            edited.workingDirectory = QDir::fromNativeSeparators(workingDirectory->text());
            if (QDir::isAbsolutePath(edited.workingDirectory))
                edited.workingDirectory = QDir::cleanPath(edited.workingDirectory);
            edited.inputType = static_cast<InputType>(kind->currentData().toInt());
            if (edited.inputType != session.inputType || inputs->toPlainText() != definitions.join('\n')) {
                edited.options.inputFiles.clear();
                edited.inferredPattern.clear();
                for (const auto& input : inputs->toPlainText().split('\n', Qt::SkipEmptyParts))
                    edited.options.inputFiles.push_back(input.toStdString());
            }
            const auto operations = parseRanges(aov->text(), aot->text());
            edited.options.aovOperations = operations.aovOperations;
            edited.options.aotOperations = operations.aotOperations;
            edited.options.flaggedFile = flagged->text().toStdString();
            edited.validate();
            session = std::move(edited);
            dialog.accept();
        } catch (const std::exception& error) {
            QMessageBox::warning(&dialog, tr("Invalid session definition"), QString::fromUtf8(error.what()));
        }
    });
    if (dialog.exec() == QDialog::Accepted)
        emit sessionRequested(session);
}
