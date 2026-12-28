#include "session.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>
#include <QDebug>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using InputType = Session::InputType;
using observation_io::SelectionKind;
constexpr auto historyKey = "Sessions/history";
constexpr int historyVersion = 1;
constexpr std::size_t historyLimit = 20;

class HistoryLock : public QLockFile {
public:
    HistoryLock() : QLockFile(lockPath()) {}

    bool acquire()
    {
        if (tryLock(1000))
            return true;
        qWarning() << "Cannot lock recent session history.";
        return false;
    }

private:
    static QString lockPath()
    {
        const QSettings settings("NCU", "RT4SV++");
        const auto key = QCryptographicHash::hash(settings.fileName().toUtf8(), QCryptographicHash::Sha256);
        return QDir::temp().filePath(QStringLiteral("rt4svpp-sessions-%1.lock").arg(QString::fromLatin1(key.toHex())));
    }
};

QString tr(const char* message)
{
    return QCoreApplication::translate("Session", message);
}

bool hasWildcard(const QString& filename)
{
    return filename.contains('*') || filename.contains('?') ||
           (filename.contains('[') && filename.contains(']'));
}

QString absoluteInput(const QString& directory, const QString& input)
{
    return QDir::cleanPath(QDir(directory).absoluteFilePath(input));
}

QStringList matchingFiles(const QString& path)
{
    const QFileInfo pattern(path);
    QDir directory(pattern.absolutePath());
    if (!directory.exists())
        throw std::runtime_error(tr("Cannot open pattern directory: %1").arg(directory.path()).toStdString());

    auto options = QRegularExpression::NoPatternOption;
#ifdef Q_OS_WIN
    options = QRegularExpression::CaseInsensitiveOption;
#endif
    const QRegularExpression matcher(
        QRegularExpression::wildcardToRegularExpression(pattern.fileName()), options);
    if (!matcher.isValid())
        throw std::runtime_error(tr("Invalid filename pattern: %1").arg(path).toStdString());

    QStringList matches;
    QDir::Filters filters = QDir::Files;
    if (pattern.fileName().startsWith('.'))
        filters |= QDir::Hidden;
    for (const auto& filename : directory.entryList(filters, QDir::Name)) {
        if (matcher.match(filename).hasMatch())
            matches.append(directory.filePath(filename));
    }
    return matches;
}

bool validPath(const QString& path)
{
    return !path.isEmpty() && !path.contains(QChar::Null);
}

bool validRange(const CliOptions::Range& range)
{
    const auto [first, last] = range;
    return (first == CliOptions::ALL && last == CliOptions::ALL) || (first >= 1 && last >= first);
}

QJsonArray encodeRanges(const std::vector<CliOptions::Range>& ranges)
{
    QJsonArray array;
    for (const auto& [first, last] : ranges) {
        if (first == CliOptions::ALL)
            array.append(QStringLiteral("all"));
        else
            array.append(QJsonArray{first, last});
    }
    return array;
}

std::vector<CliOptions::Range> decodeRanges(const QJsonValue& value)
{
    if (!value.isArray())
        throw std::invalid_argument("Missing operation ranges");
    std::vector<CliOptions::Range> ranges;
    for (const auto& item : value.toArray()) {
        if (item.toString() == "all") {
            ranges.emplace_back(CliOptions::ALL, CliOptions::ALL);
        } else {
            const auto pair = item.toArray();
            if (pair.size() != 2 || pair[0].toInt() < 1 || pair[1].toInt() < pair[0].toInt())
                throw std::invalid_argument("Invalid operation range");
            ranges.emplace_back(pair[0].toInt(), pair[1].toInt());
        }
    }
    return ranges;
}

QStringList decodePaths(const QJsonValue& value)
{
    if (!value.isArray())
        throw std::invalid_argument("Missing session paths");
    QStringList paths;
    for (const auto& item : value.toArray()) {
        if (!validPath(item.toString()))
            throw std::invalid_argument("Invalid session path");
        paths.append(item.toString());
    }
    return paths;
}

QStringList inputsOf(const Session& session)
{
    QStringList inputs;
    for (const auto& input : session.options.inputFiles)
        inputs.append(QString::fromStdString(input));
    return inputs;
}

QJsonObject encode(const Session& session)
{
    QJsonObject encoded{
        {"id", session.id}, {"name", session.name}, {"source", session.source},
        {"workingDirectory", session.workingDirectory}, {"inputType", static_cast<int>(session.inputType)},
        {"inputs", QJsonArray::fromStringList(inputsOf(session))},
        {"inferredPattern", session.inferredPattern},
        {"resolvedFiles", QJsonArray::fromStringList(session.resolvedFiles)},
        {"flaggedFile", QString::fromStdString(session.options.flaggedFile)},
        {"aov", encodeRanges(session.options.aovOperations)}, {"aot", encodeRanges(session.options.aotOperations)},
        {"exportFormat", QString::fromStdString(session.options.exportFormat)},
        {"delimiter", QString::fromStdString(session.options.delimiter)},
        {"includeIsoTime", session.options.includeIsoTime},
        {"includeVelocityInfo", session.options.includeVelocityInfo},
        {"integralModel", QString::fromLatin1(integralId(session.options.integralModel))},
        {"noiseEstimator", QString::fromLatin1(noiseEstimatorId(session.options.noiseEstimator).data())},
        {"lastOpened", session.lastOpened.toString(Qt::ISODateWithMs)}, {"observationCount", session.observationCount}
    };
    if (session.noiseWindows) {
        QJsonArray windows;
        for (const int bound : *session.noiseWindows)
            windows.append(bound);
        encoded.insert("noiseWindows", windows);
    }
    return encoded;
}

Session decode(const QJsonObject& object)
{
    Session session;
    session.id = object.value("id").toString();
    session.name = object.value("name").toString();
    session.source = object.value("source").toString();
    session.workingDirectory = object.value("workingDirectory").toString();
    const int type = object.value("inputType").toInt();
    if (type <= static_cast<int>(InputType::Automatic) || type > static_cast<int>(InputType::Pattern))
        throw std::invalid_argument("Unknown input type");
    session.inputType = static_cast<InputType>(type);
    for (const auto& path : decodePaths(object.value("inputs")))
        session.options.inputFiles.push_back(path.toStdString());
    session.inferredPattern = object.value("inferredPattern").toString();
    session.resolvedFiles = decodePaths(object.value("resolvedFiles"));
    session.options.flaggedFile = object.value("flaggedFile").toString().toStdString();
    session.options.aovOperations = decodeRanges(object.value("aov"));
    session.options.aotOperations = decodeRanges(object.value("aot"));
    // Version 1 entries written before CLI export options default to DAT.
    const auto readString = [&](const char* key, std::string& target) {
        if (!object.contains(key)) return;
        if (!object.value(key).isString())
            throw std::invalid_argument("Invalid session export option");
        target = object.value(key).toString().toStdString();
    };
    const auto readBool = [&](const char* key, bool& target) {
        if (!object.contains(key)) return;
        if (!object.value(key).isBool())
            throw std::invalid_argument("Invalid session export option");
        target = object.value(key).toBool();
    };
    readString("exportFormat", session.options.exportFormat);
    readString("delimiter", session.options.delimiter);
    readBool("includeIsoTime", session.options.includeIsoTime);
    readBool("includeVelocityInfo", session.options.includeVelocityInfo);
    std::string estimator(noiseEstimatorId(NoiseEstimator::LegacyRms));
    std::string integral(integralId(IntegralModel::Independent));
    readString("integralModel", integral);
    session.options.integralModel = parseIntegralModel(integral);
    readString("noiseEstimator", estimator);
    session.options.noiseEstimator = parseNoiseEstimator(estimator);
    if (object.contains("noiseWindows")) {
        const auto bounds = object.value("noiseWindows").toArray();
        if (bounds.size() != 4)
            throw std::invalid_argument("Invalid session noise windows");
        spectral_container::RmsWindows windows;
        for (int i = 0; i < bounds.size(); ++i)
            windows[i] = bounds[i].toInt();
        spectral_analysis::validateRmsWindows(windows, std::numeric_limits<int>::max());
        session.noiseWindows = windows;
    }
    session.lastOpened = QDateTime::fromString(object.value("lastOpened").toString(), Qt::ISODateWithMs);
    session.observationCount = object.value("observationCount").toInt();
    if (session.id.isEmpty() || !session.lastOpened.isValid() || session.observationCount < 1 ||
        session.resolvedFiles.size() < session.observationCount ||
        std::any_of(session.resolvedFiles.begin(), session.resolvedFiles.end(),
                    [](const auto& path) { return !QDir::isAbsolutePath(path); }))
        throw std::invalid_argument("Incomplete session history entry");
    session.validate();
    return session;
}

void writeHistory(const std::vector<Session>& history)
{
    QJsonArray entries;
    for (const auto& session : history)
        entries.append(encode(session));
    const QJsonObject root{{"version", historyVersion}, {"entries", entries}};
    QSettings settings("NCU", "RT4SV++");
    settings.setValue(historyKey, QJsonDocument(root).toJson(QJsonDocument::Compact));
    settings.sync();
    if (settings.status() != QSettings::NoError)
        qWarning() << "Cannot save session history to" << settings.fileName();
}

QStringList effectiveInputs(const Session& session)
{
    const auto inputs = session.inferredPattern.isEmpty() ? inputsOf(session)
                                                        : QStringList{session.inferredPattern};
    QStringList absolute;
    for (const auto& input : inputs)
        absolute.append(absoluteInput(session.workingDirectory, input));
    return absolute;
}

bool sameDefinition(const Session& left, const Session& right)
{
    const auto flagPath = [](const Session& session) {
        const auto flag = QString::fromStdString(session.options.flaggedFile);
        return flag == "flagged_obs.dat" ? QString{} : absoluteInput(session.workingDirectory, flag);
    };
    return left.inputType == right.inputType && left.workingDirectory == right.workingDirectory &&
           left.options.aovOperations == right.options.aovOperations &&
           left.options.aotOperations == right.options.aotOperations && flagPath(left) == flagPath(right) &&
           left.options.exportFormat == right.options.exportFormat &&
           left.options.csvSeparator() == right.options.csvSeparator() &&
           left.options.includeIsoTime == right.options.includeIsoTime &&
           left.options.includeVelocityInfo == right.options.includeVelocityInfo &&
           left.options.integralModel == right.options.integralModel &&
           left.options.noiseEstimator == right.options.noiseEstimator && left.noiseWindows == right.noiseWindows &&
           effectiveInputs(left) == effectiveInputs(right);
}
} // namespace

Session Session::fromArguments(const CliOptions& options)
{
    Session session;
    session.workingDirectory = QDir::currentPath();
    session.options = options;
    return session;
}

void Session::validate() const
{
    options.validateExportOptions();
    if (!validPath(workingDirectory) || !QDir::isAbsolutePath(workingDirectory))
        throw std::invalid_argument("The session needs an absolute working directory.");
    const auto inputs = inputsOf(*this);
    if (inputs.isEmpty() || std::any_of(inputs.begin(), inputs.end(),
                                       [](const auto& path) { return !validPath(path); }))
        throw std::invalid_argument("The session needs valid input paths.");
    if (inputType == InputType::List && inputs.size() != 1)
        throw std::invalid_argument("Select exactly one observation list.");
    if (!inferredPattern.isEmpty() &&
        (inputType != InputType::Pattern || !validPath(inferredPattern) ||
         !hasWildcard(QFileInfo(inferredPattern).fileName())))
        throw std::invalid_argument("Invalid inferred filename pattern.");
    if (inputType == InputType::Pattern && inferredPattern.isEmpty() &&
        std::none_of(inputs.begin(), inputs.end(), [](const auto& path) {
            return hasWildcard(QFileInfo(path).fileName());
        }))
        throw std::invalid_argument("Enter a filename pattern such as *.fits.");
    const auto flag = QString::fromStdString(options.flaggedFile);
    if (!validPath(flag) || flag.contains(QRegularExpression(QStringLiteral("[*?\\[\\]]"))))
        throw std::invalid_argument("Enter a valid flag filename.");
    if (!std::all_of(options.aovOperations.begin(), options.aovOperations.end(), validRange) ||
        !std::all_of(options.aotOperations.begin(), options.aotOperations.end(), validRange))
        throw std::invalid_argument("Invalid averaging range. Use all or two ordered positive bounds.");
}

void Session::load(spectral_container& data, const spectral_container::ProgressCallback& progress,
                   const spectral_container::CancelCallback& cancelled,
                   const spectral_container::StorageNotice& storageNotice)
{
    validate();
    const auto cwd = fs::u8path(workingDirectory.toStdString());
    if (!fs::is_directory(cwd))
        throw std::runtime_error(tr("Cannot open working directory: %1").arg(workingDirectory).toStdString());

    auto type = inputType;
    std::vector<std::string> paths;
    for (const auto& path : effectiveInputs(*this)) {
        if (cancelled && cancelled()) throw std::runtime_error("Observation loading cancelled");
        const QFileInfo input(path);
        const bool pattern = inputType == InputType::Pattern ||
                             (inputType == InputType::Automatic && !input.isFile());
        if (pattern && hasWildcard(input.fileName())) {
            const auto matches = matchingFiles(path);
            if (matches.isEmpty())
                throw std::runtime_error(tr("No files match the pattern: %1").arg(path).toStdString());
            for (const auto& file : matches)
                paths.push_back(file.toStdString());
            type = InputType::Pattern;
        } else {
            paths.push_back(path.toStdString());
        }
    }
    if (type == InputType::Automatic) {
        type = paths.size() == 1 && observation_io::selectionKind(fs::u8path(paths.front())) == SelectionKind::List
            ? InputType::List : InputType::Files;
    }

    if (options.storageMode) data.setStoragePreference(*options.storageMode);
    data.load(paths, cwd, options.flaggedFile,
              type == InputType::List ? SelectionKind::List : SelectionKind::Files, progress, cancelled,
              options.noiseEstimator, noiseWindows, storageNotice);
    data.setIntegralModel(options.integralModel);
    noiseWindows = data.customRmsWindows();
    QStringList resolved;
    for (const auto& path : data.resolvedInputs())
        resolved.append(QString::fromStdString(path.u8string()));
    resolvedFiles = resolved;
    inputType = type;
    source = QString::fromStdString(data.sourceName());
    observationCount = static_cast<int>(data.size());
}

QString Session::inputTypeLabel() const
{
    switch (inputType) {
    case InputType::Files: return tr("Fixed files");
    case InputType::List: return tr("Observation list");
    case InputType::Pattern: return tr("Dynamic pattern");
    case InputType::Automatic: return tr("Automatic");
    }
    return {};
}

QString Session::inputSummary() const
{
    if (!inferredPattern.isEmpty())
        return inferredPattern;
    const auto inputs = inputsOf(*this);
    if (inputs.size() <= 1)
        return inputs.value(0);
    if (inputType == InputType::Pattern)
        return inputs.join(", ");
    return tr("%1 and %2 more").arg(inputs.front()).arg(inputs.size() - 1);
}

QString Session::containingDirectory() const
{
    if (inputType == InputType::List || inputType == InputType::Pattern)
        return QFileInfo(effectiveInputs(*this).front()).absolutePath();
    return QFileInfo(resolvedFiles.value(0)).absolutePath();
}

QString Session::completeFitsPattern() const
{
    if (inputType != InputType::Files || resolvedFiles.isEmpty())
        return {};
    const auto directory = containingDirectory();
    const auto pattern = QDir(directory).filePath("*.fits");
    auto selected = resolvedFiles;
    try {
        auto matches = matchingFiles(pattern);
        selected.sort();
        matches.sort();
        if (selected == matches) {
            const auto relative = QDir(workingDirectory).relativeFilePath(pattern);
            return relative.startsWith("../") ? pattern : relative;
        }
    } catch (const std::exception&) {
        // The inference is optional. The fixed definition already loaded.
    }
    return {};
}

void Session::useFixedFiles()
{
    options.inputFiles.clear();
    for (const auto& path : resolvedFiles)
        options.inputFiles.push_back(path.toStdString());
    inputType = InputType::Files;
    inferredPattern.clear();
}

std::vector<Session> session_history::read()
{
    QSettings settings("NCU", "RT4SV++");
    settings.sync();
    const auto root = QJsonDocument::fromJson(settings.value(historyKey).toByteArray()).object();
    if (root.value("version").toInt() != historyVersion)
        return {};
    std::vector<Session> history;
    for (const auto& entry : root.value("entries").toArray()) {
        try {
            auto session = decode(entry.toObject());
            if (std::none_of(history.begin(), history.end(), [&](const auto& existing) {
                return existing.id == session.id || sameDefinition(existing, session);
            }))
                history.push_back(std::move(session));
            if (history.size() == historyLimit)
                break;
        } catch (const std::invalid_argument&) {
            // An invalid entry should not hide the rest of the history.
        }
    }
    return history;
}

Session session_history::record(Session session, bool inferPattern)
{
    HistoryLock lock;
    const bool locked = lock.acquire();
    auto history = read();
    auto existing = std::find_if(history.begin(), history.end(), [&](const auto& entry) {
        return entry.id == session.id || sameDefinition(entry, session);
    });
    if (existing == history.end() && inferPattern) {
        const auto pattern = session.completeFitsPattern();
        if (!pattern.isEmpty()) {
            session.inputType = InputType::Pattern;
            session.inferredPattern = pattern;
            existing = std::find_if(history.begin(), history.end(), [&](const auto& entry) {
                return sameDefinition(entry, session);
            });
        }
    }
    if (existing != history.end() && session.id.isEmpty()) {
        session.id = existing->id;
        session.name = existing->name;
    }
    if (session.id.isEmpty())
        session.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    session.lastOpened = QDateTime::currentDateTimeUtc();
    history.erase(std::remove_if(history.begin(), history.end(), [&](const auto& entry) {
        return entry.id == session.id || sameDefinition(entry, session);
    }), history.end());
    history.insert(history.begin(), session);
    if (history.size() > historyLimit)
        history.resize(historyLimit);
    if (locked)
        writeHistory(history);
    return session;
}

void session_history::update(const Session& session)
{
    HistoryLock lock;
    if (!lock.acquire())
        return;
    auto history = read();
    const auto position = std::find_if(history.begin(), history.end(), [&](const auto& entry) {
        return entry.id == session.id;
    });
    if (position == history.end())
        return;
    *position = session;
    history.erase(std::remove_if(history.begin(), history.end(), [&](const auto& entry) {
        return entry.id != session.id && sameDefinition(entry, session);
    }), history.end());
    writeHistory(history);
}

void session_history::remove(const QString& id)
{
    HistoryLock lock;
    if (!lock.acquire())
        return;
    auto history = read();
    history.erase(std::remove_if(history.begin(), history.end(), [&](const auto& entry) {
        return entry.id == id;
    }), history.end());
    writeHistory(history);
}

void session_history::clear()
{
    HistoryLock lock;
    if (lock.acquire())
        writeHistory({});
}
