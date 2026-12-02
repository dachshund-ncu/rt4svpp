#ifndef UPDATE_NOTIFICATIONS_H
#define UPDATE_NOTIFICATIONS_H

#include "interface/update_checker.h"

#include <QNetworkAccessManager>
#include <QSettings>

class QMenu;
class QWidget;

class UpdateNotifications : public QObject
{
    Q_OBJECT

public:
    UpdateNotifications(QWidget& window, QMenu& menu, const QString& installedVersion);

private:
    void showResult(const UpdateResult& result);

    QWidget& window_;
    QString installedVersion_;
    QNetworkAccessManager network_;
    QSettings settings_{"NCU", "RT4SV++"};
    UpdateChecker checker_;
};

#endif
