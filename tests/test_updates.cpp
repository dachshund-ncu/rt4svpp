#include "../interface/update_checker.h"

#include <QDateTime>
#include <QLockFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cstring>

namespace {
QByteArray release(const QString& tag, bool draft = false, bool prerelease = false)
{
    return QJsonDocument(QJsonObject{
        {"tag_name", tag}, {"draft", draft}, {"prerelease", prerelease},
        {"published_at", "2026-01-01T10:00:00Z"},
        {"html_url", "https://github.com/dachshund-ncu/rt4svpp/releases/tag/" + tag}
    }).toJson();
}

class MockReply : public QNetworkReply
{
public:
    MockReply(const QNetworkRequest& request, QObject* parent) : QNetworkReply(parent)
    {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly);
    }

    void complete(const QByteArray& response = {}, int status = 200,
                  NetworkError error = NoError)
    {
        if (status)
            setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (error != NoError)
            setError(error, "Mock network error");
        payload_ = response;
        if (!payload_.isEmpty())
            emit readyRead();
        if (!isFinished()) {
            setFinished(true);
            emit finished();
        }
    }

    using QNetworkReply::setRawHeader;

    void abort() override
    {
        complete({}, 0, OperationCanceledError);
    }

    qint64 bytesAvailable() const override
    {
        return payload_.size() + QNetworkReply::bytesAvailable();
    }

protected:
    qint64 readData(char* data, qint64 maxSize) override
    {
        if (payload_.isEmpty())
            return -1;
        const auto count = qMin<qint64>(maxSize, payload_.size());
        std::memcpy(data, payload_.constData(), count);
        payload_.remove(0, count);
        return count;
    }

private:
    QByteArray payload_;
};

class MockNetwork : public QNetworkAccessManager
{
public:
    int requests = 0;
    MockReply* reply = nullptr;

protected:
    QNetworkReply* createRequest(Operation operation, const QNetworkRequest& request,
                                 QIODevice*) override
    {
        Q_ASSERT(operation == GetOperation);
        ++requests;
        reply = new MockReply(request, this);
        return reply;
    }
};
}

Q_DECLARE_METATYPE(UpdateResult)

class UpdateTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(settingsDirectory_.isValid());
        qRegisterMetaType<UpdateResult>();
    }

    void init()
    {
        settings_.clear();
        settings_.sync();
        QCOMPARE(settings_.status(), QSettings::NoError);
    }

    void manualResults_data()
    {
        QTest::addColumn<QString>("installed");
        QTest::addColumn<QByteArray>("payload");
        QTest::addColumn<int>("httpStatus");
        QTest::addColumn<int>("networkError");
        QTest::addColumn<int>("expected");
        QTest::addColumn<QString>("available");

        const auto add = [](const char* name, const char* installed, const QByteArray& payload,
                            UpdateResult::Status result, const char* available = "", int http = 200,
                            QNetworkReply::NetworkError error = QNetworkReply::NoError) {
            QTest::newRow(name) << QString::fromLatin1(installed) << payload << http
                               << int(error) << int(result) << QString::fromLatin1(available);
        };
        add("numeric comparison", "1.9", release("v1.10"), UpdateResult::Available, "1.10");
        add("optional prefix and patch", "1.10", release("1.10.1"), UpdateResult::Available, "1.10.1");
        add("equal zero patch", "1.10", release("v1.10.0"), UpdateResult::UpToDate);
        add("zero version", "0.0", release("v0.0.0"), UpdateResult::UpToDate);
        add("older", "1.10", release("v1.9.9"), UpdateResult::UpToDate);
        add("draft", "1.9", release("v1.10", true), UpdateResult::NoStableRelease);
        add("prerelease", "1.9", release("v1.10-rc1", false, true), UpdateResult::NoStableRelease);
        add("missing stable release", "1.9", "{}", UpdateResult::NoStableRelease, "", 404,
            QNetworkReply::ContentNotFoundError);
        add("invalid tag", "1.9", release("v1.10-rc1"), UpdateResult::Failed);
        add("overflowing tag", "1.9", release("v2147483648.10"), UpdateResult::Failed);
        add("invalid JSON", "1.9", "{", UpdateResult::Failed);
        add("missing fields", "1.9", R"({"tag_name":"v1.10"})", UpdateResult::Failed);
        add("missing publication date", "1.9",
            R"({"tag_name":"v1.10","draft":false,"prerelease":false})", UpdateResult::Failed);
        auto withUrl=[](const QString& url){
            auto obj=QJsonDocument::fromJson(release("v1.10")).object();
            obj["html_url"]=url;return QJsonDocument(obj).toJson();
        };
        add("untrusted release URL", "1.9", withUrl("https://example.com/untrusted"), UpdateResult::Failed);
        add("unsupported protocol", "1.9", withUrl("file:///tmp/release"), UpdateResult::Failed);
        add("wrong release tag", "1.9", withUrl("https://github.com/dachshund-ncu/rt4svpp/releases/tag/v1.11"), UpdateResult::Failed);
        add("missing release URL", "1.9", withUrl(""), UpdateResult::Failed);
        add("untrusted redirect", "1.9", {}, UpdateResult::Failed, "", 302);
        add("network failure", "1.9", {}, UpdateResult::Failed, "", 0, QNetworkReply::HostNotFoundError);
        add("server failure", "1.9", {}, UpdateResult::Failed, "", 500);
    }

    void manualResults()
    {
        QFETCH(QString, installed);
        QFETCH(QByteArray, payload);
        QFETCH(int, httpStatus);
        QFETCH(int, networkError);
        QFETCH(int, expected);
        QFETCH(QString, available);
        MockNetwork network;
        UpdateChecker checker(installed, network, settings_);
        QSignalSpy results(&checker, &UpdateChecker::resultReady);

        checker.checkManually();
        QCOMPARE(network.requests, 1);
        QUrl endpoint("https://api.github.com/repos/dachshund-ncu/rt4svpp/releases/latest");
        QCOMPARE(network.reply->url(), endpoint);
        QCOMPARE(network.reply->request().rawHeader("Accept"), "application/vnd.github+json");
        QVERIFY(network.reply->request().hasRawHeader("User-Agent"));
        QVERIFY(network.reply->request().hasRawHeader("X-GitHub-Api-Version"));
        QVERIFY(results.isEmpty());
        network.reply->complete(payload, httpStatus, QNetworkReply::NetworkError(networkError));

        QCOMPARE(results.size(), 1);
        QVERIFY(results.first().at(1).toBool());
        const auto result = results.first().at(0).value<UpdateResult>();
        QCOMPARE(int(result.status), expected);
        QCOMPARE(result.version, available);
        if (result.status == UpdateResult::Available) {
            const auto tag = QJsonDocument::fromJson(payload).object().value("tag_name").toString();
            QCOMPARE(result.releasePage, QUrl("https://github.com/dachshund-ncu/rt4svpp/releases/tag/" + tag));
        }
        QCOMPARE(result.error.isEmpty(), result.status != UpdateResult::Failed);
    }

    void automaticPreferenceAndInterval()
    {
        MockNetwork network;
        UpdateChecker checker("1.9", network, settings_);
        QSignalSpy results(&checker, &UpdateChecker::resultReady);
        QVERIFY(checker.automaticEnabled());
        checker.checkAutomatically();
        QCOMPARE(network.requests, 1);
        network.reply->complete({}, 0, QNetworkReply::HostNotFoundError);
        QVERIFY(results.isEmpty());

        QSettings settings(settings_.fileName(), QSettings::IniFormat);
        UpdateChecker restarted("1.9", network, settings);
        restarted.checkAutomatically();
        QCOMPARE(network.requests, 1);

        const auto now = QDateTime::currentDateTimeUtc();
        settings.setValue("Updates/lastAttemptUtc", now.addSecs(-23 * 3600));
        checker.checkAutomatically();
        QCOMPARE(network.requests, 1);
        settings.setValue("Updates/lastAttemptUtc", now.addSecs(-25 * 3600));
        checker.setAutomaticEnabled(false);
        QVERIFY(!restarted.automaticEnabled());
        restarted.checkAutomatically();
        QCOMPARE(network.requests, 1);
        restarted.setAutomaticEnabled(true);
        checker.checkAutomatically();
        QCOMPARE(network.requests, 2);
        network.reply->complete(release("v1.10"));
        QCOMPARE(results.size(), 1);
        QVERIFY(!results.first().at(1).toBool());
    }

    void skippedReleaseAndManualOverride()
    {
        MockNetwork network;
        UpdateChecker("1.9", network, settings_).skipVersion("1.10");
        settings_.sync();
        QSettings settings(settings_.fileName(), QSettings::IniFormat);
        UpdateChecker checker("1.9", network, settings);
        QSignalSpy results(&checker, &UpdateChecker::resultReady);
        checker.checkAutomatically();
        QCOMPARE(network.requests, 1);
        network.reply->complete(release("v1.10"));
        QVERIFY(results.isEmpty());

        checker.setAutomaticEnabled(false);
        checker.checkManually();
        QCOMPARE(network.requests, 2);
        network.reply->complete(release("v1.10"));
        QCOMPARE(results.size(), 1);
        QVERIFY(results.takeFirst().at(1).toBool());

        checker.setAutomaticEnabled(true);
        settings.remove("Updates/lastAttemptUtc");
        checker.checkAutomatically();
        QCOMPARE(network.requests, 3);
        network.reply->complete(release("v1.11"));
        QCOMPARE(results.size(), 1);
        QVERIFY(!results.first().at(1).toBool());
    }

    void simultaneousStartup()
    {
        MockNetwork network;
        UpdateChecker checker("1.9", network, settings_);
        QLockFile lock(settings_.fileName() + ".update-check.lock");
        QVERIFY(lock.tryLock(0));
        checker.checkAutomatically();
        QCOMPARE(network.requests, 0);
        lock.unlock();
        checker.checkAutomatically();
        QCOMPARE(network.requests, 1);
        network.reply->complete(release("v1.9"));
    }

    void timeoutAndDuplicateRequests()
    {
        MockNetwork network;
        UpdateChecker checker("1.9", network, settings_, 30);
        QSignalSpy results(&checker, &UpdateChecker::resultReady);
        checker.checkAutomatically();
        checker.checkManually();
        checker.checkManually();
        QCOMPARE(network.requests, 1);
        QTRY_COMPARE(results.size(), 1);
        const auto completed = results.takeFirst();
        QVERIFY(completed.at(1).toBool());
        QVERIFY(completed.at(0).value<UpdateResult>().error.contains("timed out"));

        UpdateChecker restarted("1.9", network, settings_);
        restarted.checkAutomatically();
        QCOMPARE(network.requests, 1);
        checker.checkManually();
        network.reply->complete(release("v1.10"));
        QCOMPARE(results.size(), 1);
    }

    void rateLimits()
    {
        MockNetwork network;
        UpdateChecker checker("1.9", network, settings_);
        QSignalSpy results(&checker, &UpdateChecker::resultReady);
        checker.checkAutomatically();
        QCOMPARE(network.requests, 1);
        const auto reset = QDateTime::currentSecsSinceEpoch() + 120;
        network.reply->setRawHeader("X-RateLimit-Reset", QByteArray::number(reset));
        network.reply->setRawHeader("X-RateLimit-Remaining", "0");
        network.reply->complete({}, 403, QNetworkReply::ContentAccessDenied);
        QVERIFY(results.isEmpty());

        QCOMPARE(settings_.value("Updates/retryAfterUtc").toDateTime().toSecsSinceEpoch(), reset);
        checker.checkManually();
        QCOMPARE(network.requests, 1);
        QCOMPARE(results.size(), 1);
        QVERIFY(results.takeFirst().at(0).value<UpdateResult>().error.contains("limited"));

        settings_.setValue("Updates/retryAfterUtc", QDateTime::currentDateTimeUtc().addSecs(-1));
        checker.checkManually();
        QCOMPARE(network.requests, 2);
        network.reply->setRawHeader("Retry-After", "90");
        const auto before = QDateTime::currentSecsSinceEpoch();
        network.reply->complete({}, 429);
        QVERIFY(settings_.value("Updates/retryAfterUtc").toDateTime().toSecsSinceEpoch() >= before + 90);
        QCOMPARE(results.size(), 1);
        QCOMPARE(results.first().at(0).value<UpdateResult>().status, UpdateResult::Failed);
    }

private:
    QTemporaryDir settingsDirectory_;
    QSettings settings_{settingsDirectory_.filePath("settings.ini"), QSettings::IniFormat};
};

QTEST_GUILESS_MAIN(UpdateTests)
#include "test_updates.moc"
