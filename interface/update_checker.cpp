#include "update_checker.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>

namespace {
constexpr char automaticKey[] = "Updates/automatic";
constexpr char lastAttemptKey[] = "Updates/lastAttemptUtc";
constexpr char retryAfterKey[] = "Updates/retryAfterUtc";
constexpr char skippedVersionKey[] = "Updates/skippedVersion";
constexpr qint64 checkIntervalSeconds = 24 * 60 * 60;
constexpr qint64 maxReplyBytes = 1024 * 1024;
constexpr char releasePath[] = "/dachshund-ncu/rt4svpp/releases/tag/";

QVersionNumber releaseVersion(const QString& tag)
{
    static const QRegularExpression pattern(QStringLiteral("\\Av?([0-9]+\\.[0-9]+(?:\\.[0-9]+)?)\\z"));
    const auto match = pattern.match(tag);
    if (!match.hasMatch())
        return {};
    const auto number = match.captured(1);
    const auto version = QVersionNumber::fromString(number);
    if (version.segmentCount() != number.count('.') + 1)
        return {};
    return QVersionNumber(version.majorVersion(), version.minorVersion(), version.microVersion());
}

UpdateResult failure(const QString& message)
{
    return {UpdateResult::Failed, {}, {}, message};
}
}

bool isSupportedReleaseUrl(const QUrl& url)
{
    const auto path=url.path();
    const auto prefix=QString::fromLatin1(releasePath);
    return url.isValid() && url.scheme()=="https" && url.host()=="github.com" &&
        url.port()==-1 && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment() &&
        path.startsWith(prefix) && !releaseVersion(path.mid(prefix.size())).isNull();
}

UpdateChecker::UpdateChecker(const QString& installedVersion, QNetworkAccessManager& network,
                             QSettings& settings, int timeoutMs)
    : installedVersion_(releaseVersion(installedVersion)), network_(network),
      settings_(settings), timeoutMs_(timeoutMs)
{
}

bool UpdateChecker::automaticEnabled() const
{
    return settings_.value(automaticKey, true).toBool();
}

void UpdateChecker::setAutomaticEnabled(bool enabled)
{
    settings_.setValue(automaticKey, enabled);
}

void UpdateChecker::skipVersion(const QString& version)
{
    settings_.setValue(skippedVersionKey, version);
}

void UpdateChecker::checkAutomatically()
{
    check(false);
}

void UpdateChecker::checkManually()
{
    check(true);
}

void UpdateChecker::check(bool manual)
{
    if (reply_) {
        manualRequested_ |= manual;
        return;
    }

    if (!manual && !automaticEnabled())
        return;

    // Reserve the check across simultaneous launches. Use a file path even
    // where the native settings store is a registry or preferences database.
    const auto settingsFile = settings_.format() == QSettings::IniFormat ? settings_.fileName()
        : QSettings(QSettings::IniFormat, settings_.scope(), settings_.organizationName(),
                    settings_.applicationName()).fileName();
    const auto lockPath = settingsFile + ".update-check.lock";
    QLockFile attemptLock(lockPath);
    QDir().mkpath(QFileInfo(lockPath).absolutePath());
    if (!attemptLock.tryLock(0) && (!manual || attemptLock.error() == QLockFile::LockFailedError)) {
        if (manual)
            emit resultReady(failure(tr("Another RT4SV++ window is starting an update check. Please try again.")), true);
        return;
    }

    settings_.sync();
    const auto now = QDateTime::currentDateTimeUtc();
    const auto lastAttempt = settings_.value(lastAttemptKey).toDateTime();
    if (!manual && (!automaticEnabled()
                    || (lastAttempt.isValid() && now < lastAttempt.addSecs(checkIntervalSeconds))))
        return;

    const auto retryAfter = settings_.value(retryAfterKey).toDateTime();
    if (retryAfter.isValid() && now < retryAfter) {
        if (manual)
            emit resultReady(failure(tr("GitHub has limited update checks. Please try again later.")), true);
        return;
    }

    settings_.setValue(lastAttemptKey, now);
    settings_.sync();
    attemptLock.unlock();
    if (!manual && settings_.status() != QSettings::NoError)
        return;
    manualRequested_ = manual;

    QNetworkRequest request(QUrl(QStringLiteral(
        "https://api.github.com/repos/dachshund-ncu/rt4svpp/releases/latest")));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", "RT4SV++");
    request.setRawHeader("X-GitHub-Api-Version", "2026-03-10");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    auto* reply = network_.get(request);
    reply_ = reply;
    reply->setReadBufferSize(maxReplyBytes);
    connect(reply, &QIODevice::readyRead, this, [reply] {
        if (reply->bytesAvailable() >= maxReplyBytes)
            reply->abort();
    });

    // Bound the entire request, including DNS, TLS and slow responses.
    auto* deadline = new QTimer(reply);
    deadline->setSingleShot(true);
    deadline->setTimerType(Qt::PreciseTimer);
    connect(deadline, &QTimer::timeout, reply, &QNetworkReply::abort);
    connect(reply, &QNetworkReply::finished, this, [this, reply, deadline] {
        const auto result = readResult(*reply, !deadline->isActive());
        deadline->stop();
        reply->deleteLater();
        reply_ = nullptr;

        const bool manual = manualRequested_;
        if (manual || (automaticEnabled() && result.status == UpdateResult::Available
                       && result.version != settings_.value(skippedVersionKey).toString()))
            emit resultReady(result, manual);
    });
    deadline->start(timeoutMs_);
}

UpdateResult UpdateChecker::readResult(QNetworkReply& reply, bool timedOut)
{
    if (timedOut || reply.error() == QNetworkReply::TimeoutError)
        return failure(tr("The update check timed out. Please try again."));
    if (reply.bytesAvailable() >= maxReplyBytes)
        return failure(tr("GitHub returned an unexpectedly large update response."));

    const int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto remaining = reply.rawHeader("X-RateLimit-Remaining");
    const auto retryAfter = reply.rawHeader("Retry-After");
    const auto response = reply.isOpen() ? QJsonDocument::fromJson(reply.readAll()).object() : QJsonObject{};
    if (status == 429 || (status == 403 && (remaining == "0" || !retryAfter.isEmpty()
        || response.value("message").toString().contains("rate limit", Qt::CaseInsensitive)))) {
        const auto now = QDateTime::currentDateTimeUtc();
        auto retryAt = now.addSecs(retryAfter.toLongLong());
        if (remaining == "0")
            retryAt = qMax(retryAt, QDateTime::fromSecsSinceEpoch(
                reply.rawHeader("X-RateLimit-Reset").toLongLong()));
        settings_.setValue(retryAfterKey, retryAt > now ? retryAt : now.addSecs(60));
        return failure(tr("GitHub has limited update checks. Please try again later."));
    }
    if (status == 404)
        return {UpdateResult::NoStableRelease, {}, {}, {}};
    if (reply.error() != QNetworkReply::NoError || status != 200)
        return failure(tr("Could not check for updates. Check your connection and try again."));

    const auto draft = response.value("draft");
    const auto prerelease = response.value("prerelease");
    if ((draft.isBool() && draft.toBool()) || (prerelease.isBool() && prerelease.toBool()))
        return {UpdateResult::NoStableRelease, {}, {}, {}};

    const auto tag = response.value("tag_name").toString();
    const auto version = releaseVersion(tag);
    if (!draft.isBool() || !prerelease.isBool() || version.isNull() || installedVersion_.isNull()
        || !QDateTime::fromString(response.value("published_at").toString(), Qt::ISODate).isValid())
        return failure(tr("GitHub returned an invalid release response."));

    if (version <= installedVersion_)
        return {UpdateResult::UpToDate, {}, {}, {}};

    const QUrl page(response.value("html_url").toString(), QUrl::StrictMode);
    if (!isSupportedReleaseUrl(page) || page.path() != QString::fromLatin1(releasePath) + tag)
        return failure(tr("GitHub returned an invalid or unsupported release URL."));
    return {UpdateResult::Available, tag.startsWith('v') ? tag.mid(1) : tag, page, {}};
}
