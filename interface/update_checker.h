#ifndef UPDATE_CHECKER_H
#define UPDATE_CHECKER_H

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVersionNumber>

class QNetworkAccessManager;
class QNetworkReply;
class QSettings;

struct UpdateResult
{
    enum Status { Available, UpToDate, NoStableRelease, Failed };
    Status status;
    QString version;
    QUrl releasePage;
    QString error;
};

// Accept only release pages for this project, not arbitrary desktop protocols.
bool isSupportedReleaseUrl(const QUrl& url);

class UpdateChecker : public QObject
{
    Q_OBJECT

public:
    UpdateChecker(const QString& installedVersion, QNetworkAccessManager& network,
                  QSettings& settings, int timeoutMs = 10000);

    bool automaticEnabled() const;
    void setAutomaticEnabled(bool enabled);
    void skipVersion(const QString& version);

    void checkAutomatically();
    void checkManually();

signals:
    void resultReady(const UpdateResult& result, bool manual);

private:
    void check(bool manual);
    UpdateResult readResult(QNetworkReply& reply, bool timedOut);

    QVersionNumber installedVersion_;
    QNetworkAccessManager& network_;
    QSettings& settings_;
    int timeoutMs_;
    QNetworkReply* reply_ = nullptr;
    bool manualRequested_ = false;
};

#endif
