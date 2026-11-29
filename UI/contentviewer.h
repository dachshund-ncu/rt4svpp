#ifndef CONTENTVIEWER_H
#define CONTENTVIEWER_H

#include <QTableWidget>
#include <QVBoxLayout>
#include <string>
#include <UI/custom_ui_elements.h>

class contentViewer : public customPopupWidget
{
public:
    explicit contentViewer(QWidget* parent = nullptr);
    void setContent(std::string text, const std::string& fileName = {});
    void show();

private:
    void initializeLayout();
    void copySelection();
    QVBoxLayout* layout = new QVBoxLayout(this);
    QTableWidget* table = new QTableWidget(this);
};

#endif // CONTENTVIEWER_H
