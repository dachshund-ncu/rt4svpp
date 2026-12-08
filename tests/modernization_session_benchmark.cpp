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
    if (argc != 2) return 2;
    QSettings("NCU", "RT4SV++").setValue("Updates/automatic", false);
    QJsonObject result;
    {
        body window;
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
