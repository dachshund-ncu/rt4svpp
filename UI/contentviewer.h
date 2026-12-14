#ifndef CONTENTVIEWER_H
#define CONTENTVIEWER_H

#include <QTableWidget>
#include <QVBoxLayout>
#include <UI/custom_ui_elements.h>

struct Observation;

class contentViewer : public customPopupWidget
{
public:
    explicit contentViewer(QWidget* parent = nullptr);
    void setObservation(const Observation* observation);

private:
    bool eventFilter(QObject* object, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void initializeLayout();
    void copySelection();
    void updateTable();
    // The Dynamic Spectrum clears this borrow before dataset replacement.
    const Observation* observation_ = nullptr;
    bool updatePending_ = false;
    QVBoxLayout* layout = new QVBoxLayout(this);
    QTableWidget* table = new QTableWidget(this);
};

#endif // CONTENTVIEWER_H
