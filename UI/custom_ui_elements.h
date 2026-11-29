#ifndef CUSTOM_UI_ELEMENTS_H
#define CUSTOM_UI_ELEMENTS_H

#include <exception>

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <QWidget>

class customWidget : public QWidget
{
public:
    explicit customWidget(QWidget* parent = nullptr) : QWidget(parent)
    {
        setAttribute(Qt::WA_StyledBackground);
        setProperty("appSurface", "panel");
    }
};

class spacer : public QWidget
{
public:
    spacer()
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
};

class CustomMessageBox : public QDialog
{
public:
    CustomMessageBox(const QString& title, const QString& text, QWidget* parent = nullptr)
        : QDialog(parent)
    {
        setWindowFlag(Qt::FramelessWindowHint);
        setMinimumSize(300, 150);
        setWindowTitle(title);

        auto* titleLabel = new QLabel(title, this);
        titleLabel->setProperty("textRole", "title");

        auto* messageLabel = new QLabel(text, this);
        messageLabel->setWordWrap(true);

        auto* okButton = new QPushButton(tr("OK"), this);
        okButton->setProperty("buttonRole", "primary");
        okButton->setDefault(true);
        connect(okButton, &QPushButton::clicked, this, &QDialog::accept);

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 20, 20, 16);
        layout->setSpacing(12);
        layout->addWidget(titleLabel);
        layout->addWidget(messageLabel, 1);
        layout->addWidget(okButton, 0, Qt::AlignRight);
    }
};

template <typename Action>
bool runDataAction(QWidget* parent, const QString& failureTitle, Action action)
{
    try {
        action();
        return true;
    } catch (const std::exception& error) {
        CustomMessageBox message(failureTitle, QString::fromUtf8(error.what()), parent);
        message.exec();
        return false;
    }
}

class customPopupWidget : public QWidget
{
public:
    explicit customPopupWidget(QWidget* parent = nullptr) : QWidget(parent)
    {
        setAttribute(Qt::WA_StyledBackground);
        setProperty("appSurface", "dialog");
    }
};

#endif // CUSTOM_UI_ELEMENTS_H
