#ifndef RT4SVPP_SESSION_H
#define RT4SVPP_SESSION_H

#include "cli.h"
#include "data/spectral_container.h"

#include <QDateTime>
#include <QString>

struct Session {
    enum class InputType { Automatic, Files, List, Pattern };

    QString id;
    QString name;
    QString source;
    QString workingDirectory;
    InputType inputType = InputType::Automatic;
    CliOptions options;
    std::optional<spectral_container::RmsWindows> noiseWindows;
    // A classification inferred from a complete directory selection. Keep the
    // arguments that were actually supplied in options.inputFiles.
    QString inferredPattern;
    QStringList resolvedFiles;
    QDateTime lastOpened;
    int observationCount = 0;

    static Session fromArguments(const CliOptions& options);
    void validate() const;
    void load(spectral_container& data, const spectral_container::ProgressCallback& progress = {},
              const spectral_container::CancelCallback& cancelled = {},
              const spectral_container::StorageNotice& storageNotice = {});
    QString inputTypeLabel() const;
    QString inputSummary() const;
    QString containingDirectory() const;
    QString completeFitsPattern() const;
    void useFixedFiles();
};

namespace session_history {
std::vector<Session> read();
Session record(Session session, bool inferPattern = false);
void update(const Session& session);
void remove(const QString& id);
void clear();
}

#endif
