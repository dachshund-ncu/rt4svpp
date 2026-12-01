#ifndef RT4SVPP_WELCOME_WIDGET_H
#define RT4SVPP_WELCOME_WIDGET_H

#include "interface/session.h"

#include <QWidget>

class QPushButton;
class QTreeWidget;

class WelcomeWidget : public QWidget
{
    Q_OBJECT

public:
    explicit WelcomeWidget(QWidget* parent);
    void refresh(bool hasActiveSession);
    void setDarkMode(bool darkMode);
    void editAndOpen(Session session);

signals:
    void openFits();
    void openList();
    void openPattern();
    void resumeRequested();
    void sessionRequested(const Session& session);

private:
    void showSessionMenu(const QPoint& position);
    Session* selectedSession();

    QTreeWidget* historyView_;
    QPushButton* openFits_;
    QPushButton* openList_;
    QPushButton* openPattern_;
    QPushButton* resume_;
    QPushButton* clear_;
    QWidget* empty_;
    std::vector<Session> history_;
};

#endif
