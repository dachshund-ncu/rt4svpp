// End-to-end main-window benchmark; compatible with the original and modernized source.
#include "body.h"
#include "interface/session.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTimer>
#include <QProgressBar>
#include <QPushButton>
#include <iostream>

namespace {
qint64 rss(const QByteArray& key)
{
    QFile file("/proc/self/status");
    if (!file.open(QIODevice::ReadOnly)) return -1;
    for (const auto& line : file.readAll().split('\n'))
        if (line.startsWith(key + ':'))
            return line.mid(key.size()+1).simplified().split(' ').front().toLongLong();
    return -1;
}

void settle()
{
    for (int i = 0; i < 2; ++i) {
        QCoreApplication::sendPostedEvents();
        QCoreApplication::processEvents();
    }
}
}

int main(int argc, char** argv)
{
    QElapsedTimer clock;
    clock.start();
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    if (argc != 2 && argc != 4 && argc != 5) return 2;
    QSettings("NCU", "RT4SV++").setValue("Updates/automatic", false);
    QJsonObject result;
    {
        body window;
        if (argc >= 4) window.dynspecWidget->dataTable->setLoadConfiguration({std::stoul(argv[2]),std::stoul(argv[3])});
        window.resize(1440, 900);
        settle();
        result["startup_welcome_ms"] = clock.nsecsElapsed()/1e6;
        result["welcome_rss_kib"] = rss("VmRSS");
        auto* welcome = window.findChild<WelcomeWidget*>();
        if (!welcome || !welcome->isVisible()) return 3;
        const QFileInfo list(QString::fromLocal8Bit(argv[1]));
        Session session;
        session.inputType = Session::InputType::List;
        session.workingDirectory = list.absolutePath();
        session.options.inputFiles = {list.absoluteFilePath().toStdString()};
        if (argc == 5) {
            const std::string mode = argv[4];
            if (mode != "cancel" && mode != "shutdown") return 2;
            // Establish an active workspace, then cancel/quit during a real replacement.
            Session initial = session;
            initial.options.inputFiles = {(list.absolutePath()+"/list-5").toStdString()};
            emit welcome->sessionRequested(initial);
            settle();
            auto* data = window.dynspecWidget->dataTable;
            if (data->size() != 5) return 5;
            const auto oldPath = data->observation(0).absolutePath;
            bool requested = false, monotonic = true;
            int last = -1;
            QElapsedTimer cancelClock;
            QTimer poll;
            poll.setInterval(1);
            QObject::connect(&poll, &QTimer::timeout, &window, [&] {
                auto* dialog = window.findChild<QDialog*>("observationLoading");
                if (!dialog) return;
                auto* bar = dialog->findChild<QProgressBar*>();
                if (!bar || bar->maximum() < 1) return;
                if (last >= 0 && bar->value() < last) monotonic = false;
                last = bar->value();
                if (last <= 0 || last >= bar->maximum() || requested) return;
                requested = true;
                cancelClock.start();
                poll.stop();
                if (mode == "shutdown")
                    QCoreApplication::quit();
                else
                    dialog->findChild<QPushButton*>("cancelObservationLoading")->click();
            });
            auto replace = [&] {
                poll.start();
                emit welcome->sessionRequested(session);
                poll.stop();
            };
            if (mode == "shutdown") {
                QTimer::singleShot(0, &window, replace);
                app.exec();
            } else {
                replace();
            }
            if (!requested || !monotonic || data->size() != 5 ||
                data->observation(0).absolutePath != oldPath ||
                window.findChild<QDialog*>("observationLoading")) return 6;
            result["cancel_request_to_return_ms"] = cancelClock.nsecsElapsed()/1e6;
            result["progress_at_request"] = last;
            result["previous_workspace_preserved"] = true;
            result["mode"] = QString::fromStdString(mode);
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        auto load = [&](const char* prefix) {
            QElapsedTimer elapsed;
            qint64 previous = 0, maximumGap = 0;
            int events = 0;
            QTimer heartbeat;
            heartbeat.setTimerType(Qt::PreciseTimer);
            heartbeat.setInterval(5);
            QObject::connect(&heartbeat, &QTimer::timeout, &window, [&] {
                const qint64 now = elapsed.nsecsElapsed();
                maximumGap = std::max(maximumGap, now-previous);
                previous = now;
                ++events;
            });
            elapsed.start();
            heartbeat.start();
            emit welcome->sessionRequested(session);
            settle();
            heartbeat.stop();
            const auto total = elapsed.nsecsElapsed();
            maximumGap = std::max(maximumGap, total-previous);
            result[QString(prefix)+"_ms"] = total/1e6;
            result[QString(prefix)+"_heartbeat_count"] = events;
            result[QString(prefix)+"_max_heartbeat_gap_ms"] = maximumGap/1e6;
            result[QString(prefix)+"_rss_kib"] = rss("VmRSS");
        };
        load("first_usable_workspace");
        if (!window.dynspecWidget->isVisible() || window.dynspecWidget->dataTable->empty()) return 4;
        result["observations"] = static_cast<int>(window.dynspecWidget->dataTable->size());
        const auto metrics = window.dynspecWidget->dataTable->lastLoadMetrics();
        result["workers"] = static_cast<int>(metrics.workers);
        result["batch"] = static_cast<int>(metrics.batchSize);
        result["scientific_load_ms"] = metrics.totalMs;
        result["workspace_and_session_overhead_ms"] = result["first_usable_workspace_ms"].toDouble() - metrics.totalMs;
        load("replacement");
        if (auto* close = window.filesM->findChild<QAction*>("closeCurrentSession")) {
            close->trigger();
            settle();
            result["closed_session_rss_kib"] = rss("VmRSS");
            result["closed_session_empty"] = window.dynspecWidget->dataTable->empty();
        }
    }
    settle();
    result["destroyed_window_rss_kib"] = rss("VmRSS");
    result["peak_rss_kib"] = rss("VmHWM");
    std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
}
