#include "contentviewer.h"
#include <QApplication>
#include <QClipboard>
#include <QFileInfo>
#include <QHeaderView>
#include <QKeySequence>
#include <QMenu>
#include <QShortcut>
#include <QStringList>
#include <algorithm>
#include <QItemSelectionModel>

contentViewer::contentViewer(customWidget* parent)
{
    // Preserve the original independent popup behaviour.
    Q_UNUSED(parent);
    setVisible(false);
    setWindowTitle("Obs. properties");
    initializeLayout();
    resize(620, 560);
}

void contentViewer::initializeLayout()
{
    layout->addWidget(table);
    table->setColumnCount(2);
    table->setHorizontalHeaderLabels({"Parameter", "Value"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectItems);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(true);
    table->setWordWrap(false);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(26);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->setTextElideMode(Qt::ElideMiddle);

    auto* copy = new QShortcut(QKeySequence::Copy, table);
    copy->setContext(Qt::WidgetWithChildrenShortcut);
    connect(copy, &QShortcut::activated, this, &contentViewer::copySelection);

    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) {
        if (table->selectedItems().isEmpty()) {
            if (auto* item = table->itemAt(pos))
                table->setCurrentItem(item);
        }
        QMenu menu(table);
        auto* copyAction = menu.addAction("Copy");
        copyAction->setEnabled(!table->selectedItems().isEmpty());
        connect(copyAction, &QAction::triggered, this, &contentViewer::copySelection);
        auto* allAction = menu.addAction("Select all");
        connect(allAction, &QAction::triggered, table, &QTableWidget::selectAll);
        menu.exec(table->viewport()->mapToGlobal(pos));
    });
    applyTableTheme(true);
}

void contentViewer::setContent(std::string text, const std::string& fileName)
{
    table->setUpdatesEnabled(false);
    table->clearContents();
    table->setRowCount(0);

    auto addRow = [this](const QString& parameter, const QString& value) {
        const int row = table->rowCount();
        table->insertRow(row);
        auto* key = new QTableWidgetItem(parameter);
        auto* val = new QTableWidgetItem(value);
        val->setToolTip(value);
        table->setItem(row, 0, key);
        table->setItem(row, 1, val);
    };

    if (!fileName.empty()) {
        const QFileInfo info(QString::fromStdString(fileName));
        addRow("FILE NAME", info.fileName());
        addRow("FILE PATH", info.absoluteFilePath());
    }

    const auto lines = QString::fromStdString(text).split('\n', Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const int separator = line.indexOf('=');
        if (separator >= 0)
            addRow(line.left(separator).trimmed(), line.mid(separator + 1).trimmed());
        else if (!line.trimmed().isEmpty())
            addRow(line.trimmed(), QString());
    }
    table->setUpdatesEnabled(true);
}

void contentViewer::copySelection()
{
    const auto indexes = table->selectionModel()->selectedIndexes();
    if (indexes.isEmpty()) return;

    int top = indexes.first().row(), bottom = top;
    int left = indexes.first().column(), right = left;
    for (const auto& index : indexes) {
        top = std::min(top, index.row());
        bottom = std::max(bottom, index.row());
        left = std::min(left, index.column());
        right = std::max(right, index.column());
    }
    QStringList rows;
    for (int row = top; row <= bottom; ++row) {
        QStringList cells;
        for (int col = left; col <= right; ++col) {
            auto* item = table->item(row, col);
            cells << (item && item->isSelected() ? item->text() : QString());
        }
        rows << cells.join('\t');
    }
    QApplication::clipboard()->setText(rows.join('\n'));
}

void contentViewer::show()
{
    setVisible(true);
}

void contentViewer::setDarkModeW()
{
    customPopupWidget::setDarkModeW();
    applyTableTheme(true);
}

void contentViewer::setLightModeW()
{
    customPopupWidget::setLightModeW();
    applyTableTheme(false);
}

void contentViewer::applyTableTheme(bool dark)
{
    table->setStyleSheet(QString(R"(
        QTableWidget {
            background-color: %1;
            alternate-background-color: %2;
            color: %3;
            gridline-color: %4;
            border: 1px solid %4;
            border-radius: 0px;
            selection-background-color: #C2185B;
            selection-color: white;
            font-family: silka;
            font-size: 13px;
        }
        QTableWidget::item { padding: 3px 6px; border-radius: 0px; }
        QHeaderView::section {
            background-color: %5;
            color: %3;
            border: none;
            border-right: 1px solid %4;
            border-bottom: 1px solid %4;
            border-radius: 0px;
            padding: 6px;
            font-weight: bold;
        }
    )").arg(dark ? "#1C1C1C" : "#F5F7F8",
            dark ? "#222222" : "#E9EDF0",
            dark ? "#EEEEEE" : "#202124",
            dark ? "#393939" : "#C5CCD0",
            dark ? "#2A2A2A" : "#DEE4E7"));
}
