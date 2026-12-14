#include "contentviewer.h"
#include <QApplication>
#include <QClipboard>
#include "data/observation.h"
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMenu>
#include <QScrollBar>
#include <QStringList>
#include <algorithm>
#include <QItemSelectionModel>

contentViewer::contentViewer(QWidget* parent) : customPopupWidget(parent)
{
    setWindowFlag(Qt::Window);
    setVisible(false);
    setWindowTitle(tr("Observation properties"));
    initializeLayout();
    resize(650, 492);
}

void contentViewer::initializeLayout()
{
    layout->addWidget(table);
    table->setObjectName("observationTable");
    table->setColumnCount(2);
    table->setHorizontalHeaderLabels({tr("Field"), tr("Value")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectItems);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 8);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->setTextElideMode(Qt::ElideMiddle);

    table->installEventFilter(this);

    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) {
        if (table->selectedItems().isEmpty()) {
            if (auto* item = table->itemAt(pos))
                table->setCurrentItem(item);
        }
        QMenu menu(table);
        auto* copyAction = menu.addAction(tr("Copy"));
        copyAction->setEnabled(!table->selectedItems().isEmpty());
        connect(copyAction, &QAction::triggered, this, &contentViewer::copySelection);
        auto* allAction = menu.addAction(tr("Select all"));
        connect(allAction, &QAction::triggered, table, &QTableWidget::selectAll);
        menu.exec(table->viewport()->mapToGlobal(pos));
    });
}

bool contentViewer::eventFilter(QObject* object, QEvent* event)
{
    if (object == table && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->matches(QKeySequence::Copy)) {
            if (event->type() == QEvent::KeyPress) copySelection();
            key->accept();
            return true;
        }
    }
    return customPopupWidget::eventFilter(object, event);
}

void contentViewer::setObservation(const Observation* observation)
{
    if (observation_ == observation) return;
    observation_ = observation;
    updatePending_ = true;
    if (isVisible() || !observation_) updateTable();
}

void contentViewer::showEvent(QShowEvent* event)
{
    customPopupWidget::showEvent(event);
    if (updatePending_) updateTable();
}

void contentViewer::updateTable()
{
    updatePending_ = false;
    const int scroll = table->verticalScrollBar()->value();
    table->setUpdatesEnabled(false);
    table->clearSpans();
    table->clearContents();
    table->setRowCount(0);

    if (observation_) {
        const auto groupName = [this](MetadataGroup group) {
            switch (group) {
            case MetadataGroup::Identity: return tr("Observation");
            case MetadataGroup::Time: return tr("Observation time");
            case MetadataGroup::Pointing: return tr("Source and pointing");
            case MetadataGroup::Spectral: return tr("Spectral configuration");
            case MetadataGroup::Instrument: return tr("Instrument and backend");
            case MetadataGroup::Polarization: return tr("Polarization and calibration");
            case MetadataGroup::Provenance: return tr("Data provenance");
            }
            return QString();
        };
        std::optional<MetadataGroup> group;
        for (const auto& property : observation_->propertyRows()) {
            if (group != property.group) {
                group = property.group;
                const int row = table->rowCount();
                table->insertRow(row);
                auto* title = new QTableWidgetItem(groupName(*group));
                auto font = title->font();
                font.setBold(true);
                title->setFont(font);
                title->setFlags(Qt::ItemIsEnabled);
                table->setItem(row, 0, title);
                table->setSpan(row, 0, 1, 2);
            }
            const int row = table->rowCount();
            table->insertRow(row);
            auto* key = new QTableWidgetItem(QString::fromStdString(property.label));
            auto* value = new QTableWidgetItem(QString::fromStdString(property.display));
            const auto exact = QString::fromStdString(property.exact);
            const auto provenance = QString::fromStdString(property.provenance);
            QString tooltip = exact.toHtmlEscaped();
            if (!provenance.isEmpty()) tooltip += "<br><br>" + provenance.toHtmlEscaped();
            value->setToolTip("<qt>" + tooltip.replace('\n', "<br>") + "</qt>");
            value->setData(Qt::UserRole, exact);
            table->setItem(row, 0, key);
            table->setItem(row, 1, value);
        }
        table->verticalScrollBar()->setValue(scroll);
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
            QString value;
            if (item && item->isSelected())
                value = col == 1 ? item->data(Qt::UserRole).toString() : item->text();
            cells << value;
        }
        rows << cells.join('\t');
    }
    QApplication::clipboard()->setText(rows.join('\n'));
}
