#ifndef UPDATE_NOTIFICATIONS_H
#define UPDATE_NOTIFICATIONS_H

#include "interface/update_checker.h"

#include <QNetworkAccessManager>
#include <QSettings>
#include <functional>

class QMenu;
class QWidget;

class UpdateNotifications : public QObject
{
    Q_OBJECT

public:
    using UrlOpener = std::function<bool(const QUrl&)>;
    UpdateNotifications(QWidget& window, QMenu& menu, const QString& installedVersion, UrlOpener opener = {});

public slots:
    void showResult(const UpdateResult& result);

    private:
    void openRelease(const QUrl& url);
    UrlOpener opener_;
    QWidget& window_;
    QString installedVersion_;
    QNetworkAccessManager network_;
    QSettings settings_{"NCU", "RT4SV++"};
    UpdateChecker checker_;
};

#endif
