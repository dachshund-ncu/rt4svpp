#include "body.h"
#include "interface/session.h"
#include "UI/export_destination.h"
#include <fitsio.h>
#include <QFileDialog>
#include <QProgressBar>
#include <thread>
#include <map>
#include <QToolTip>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QPushButton>

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QMenu>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTabBar>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

namespace {
const QString earlyFixture = "cepa_55006716_AVR.fits";
const QString nextFixture = "cepa_55008703_AVR.fits";
const QString lateFixture = "cepa_55009473_AVR.fits";
using InputType = Session::InputType;

bool put(const QString& path, const QByteArray& contents)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(contents) == contents.size();
}

QByteArray contents(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

Session definition(const QString& workingDirectory, InputType type,
                   std::vector<std::string> inputs)
{
    Session session;
    session.workingDirectory = workingDirectory;
    session.inputType = type;
    session.options.inputFiles = std::move(inputs);
    return session;
}

class AcknowledgeMessages {
public:
    explicit AcknowledgeMessages(QMessageBox::StandardButton answer = QMessageBox::Yes)
    {
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this, answer] {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            if (dialog->objectName() == "sessionLoadError") {
                lastError = dialog->text();
                dialog->button(QMessageBox::Ok)->click();
            } else if (dialog->windowTitle() == "Unsaved spectrum edits") {
                ++confirmations;
                dialog->button(answer)->click();
            }
        });
        timer_.start(5);
    }

    QString lastError;
    int confirmations = 0;

private:
    QTimer timer_;
};
} // namespace

class SessionTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        settings_ = std::make_unique<QTemporaryDir>();
        QVERIFY(settings_->isValid());
        qputenv("XDG_CONFIG_HOME", settings_->path().toUtf8());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_->path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings_->path() + "/system");
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        fixtures_ = qEnvironmentVariable("RT4SVPP_TEST_FIXTURES", "sample_data");
        QVERIFY2(QFileInfo::exists(QDir(fixtures_).filePath(earlyFixture)), qPrintable(fixtures_));
    }

    void init()
    {
        QSettings settings("NCU", "RT4SV++");
        settings.clear();
        settings.setValue("Updates/automatic", false);
    }

    void definitionsAndHistory()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto cwd = root.path();
        copyFixture(earlyFixture, root.filePath("z-early.fits"));
        copyFixture(nextFixture, root.filePath("a-next.fits"));

        spectral_container data;
        auto expanded = definition(cwd, InputType::Automatic, {"a-next.fits", "z-early.fits"});
        expanded.load(data);
        QCOMPARE(data.observation(0).filename, std::string("z-early.fits"));
        QCOMPARE(expanded.completeFitsPattern(), QString("*.fits"));
        expanded.options.aovOperations = {{1, 200}, {CliOptions::ALL, CliOptions::ALL}};
        expanded.options.aotOperations = {{CliOptions::ALL, CliOptions::ALL}};
        auto entry = session_history::record(expanded, true);
        QCOMPARE(entry.inputType, InputType::Pattern);
        QCOMPARE(entry.options.inputFiles, expanded.options.inputFiles);
        QCOMPARE(entry.inferredPattern, QString("*.fits"));

        auto history = session_history::read();
        QCOMPARE(history.size(), std::size_t(1));
        QCOMPARE(history.front().id, entry.id);
        QCOMPARE(history.front().workingDirectory, cwd);
        QCOMPARE(history.front().options.aovOperations, expanded.options.aovOperations);
        QCOMPARE(history.front().options.aotOperations, expanded.options.aotOperations);
        QCOMPARE(history.front().resolvedFiles, expanded.resolvedFiles);
        QVERIFY(history.front().lastOpened.isValid());
        entry.name = "Renamed";
        session_history::update(entry);
        QCOMPARE(session_history::record(expanded, true).id, entry.id);
        QCOMPARE(session_history::read().front().name, entry.name);

        auto fixed = history.front();
        fixed.useFixedFiles();
        copyFixture(lateFixture, root.filePath("m-late.fits"));
        auto subset = definition(cwd, InputType::Automatic, {"a-next.fits"});
        subset.load(data);
        QVERIFY(subset.completeFitsPattern().isEmpty());

        fixed.load(data);
        QCOMPARE(data.size(), std::size_t(2));
        entry.load(data);
        QCOMPARE(data.size(), std::size_t(3));
        QVERIFY(QFile::remove(root.filePath("a-next.fits")));
        entry.load(data);
        QCOMPARE(data.size(), std::size_t(2));
        QCOMPARE(data.observation(1).filename, std::string("m-late.fits"));
        QVERIFY_EXCEPTION_THROWN(fixed.load(data), std::runtime_error);
        QCOMPARE(data.size(), std::size_t(2));

        session_history::update(fixed);
        QCOMPARE(session_history::read().front().inputType, InputType::Files);
        session_history::remove(entry.id);
        QVERIFY(session_history::read().empty());
    }

    void updateMenuPreference()
    {
        const auto checkActions = [](body& window, bool expected) {
            QAction* automatic = nullptr;
            QAction* manual = nullptr;
            for (auto* action : window.advancedM->actions()) {
                if (action->text() == QStringLiteral("Automatically check for updates"))
                    automatic = action;
                if (action->text() == QStringLiteral("Check for updates…"))
                    manual = action;
            }
            QVERIFY(automatic);
            QVERIFY(automatic->isCheckable());
            QCOMPARE(automatic->isChecked(), expected);
            QVERIFY(manual);
            QVERIFY(manual->isEnabled());
            automatic->trigger();
        };
        {
            body window;
            checkActions(window, false);
        }
        {
            body window;
            checkActions(window, true);
        }
        QVERIFY(!QSettings("NCU", "RT4SV++").value("Updates/automatic").toBool());
    }

    void pathContextAndInvalidEntries()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(QDir(root.path()).mkdir("obs"));
        copyFixture(earlyFixture, root.filePath("obs/z-early.fits"));
        copyFixture(nextFixture, root.filePath("obs/a-next.fits"));
        QVERIFY(put(root.filePath("obs/list"), "a-next.fits\nz-early.fits\n"));
        QVERIFY(put(root.filePath("flags"), "a-next.fits\n"));

        auto session = definition(root.path(), InputType::List, {"obs/list"});
        session.options.flaggedFile = "flags";
        spectral_container data;
        session.load(data);
        QCOMPARE(data.size(), std::size_t(1));
        QCOMPARE(data.observation(0).filename, std::string("z-early.fits"));
        QCOMPARE(QFileInfo(QString::fromStdString(data.getAverOverTimeFileName(1, 1))).path(), root.path());
        QCOMPARE(QFileInfo(QString::fromStdString(data.getFileNameForAsciiSave(1))).path(), root.filePath("obs"));
        const auto entry = session_history::record(session);
        QCOMPARE(session_history::read().front().options.flaggedFile, std::string("flags"));
        data.flag(1);
        QVERIFY(contents(root.filePath("flags")).contains("z-early.fits\n"));

        QVERIFY(put(root.filePath("flags"), ""));
        QVERIFY(put(root.filePath("obs/list"), "a-next.fits\n"));
        session.load(data);
        QCOMPARE(data.observation(0).filename, std::string("a-next.fits"));
        auto missingContext = session;
        missingContext.workingDirectory = root.filePath("missing");
        QVERIFY_EXCEPTION_THROWN(missingContext.load(data), std::runtime_error);
        QVERIFY(QFile::remove(root.filePath("flags")));
        QVERIFY_EXCEPTION_THROWN(session.load(data), std::runtime_error);
        QVERIFY(QFile::remove(root.filePath("obs/list")));
        QVERIFY_EXCEPTION_THROWN(session.load(data), std::runtime_error);
        auto emptyGlob = definition(root.path(), InputType::Pattern, {"obs/unmatched*.fits"});
        QVERIFY_EXCEPTION_THROWN(emptyGlob.load(data), std::runtime_error);
        QCOMPARE(data.observation(0).filename, std::string("a-next.fits"));

        for (int index = 0; index < 21; ++index) {
            session.options.aovOperations = {{1, index + 1}};
            session_history::record(session);
        }
        QCOMPARE(session_history::read().size(), std::size_t(20));
        QSettings settings("NCU", "RT4SV++");
        const auto key = "Sessions/history";
        auto json = QJsonDocument::fromJson(settings.value(key).toByteArray()).object();
        auto entries = json["entries"].toArray();
        auto broken = entries[0].toObject();
        broken["aot"] = QJsonArray{QJsonArray{5, 2}};
        entries[0] = broken;
        json["entries"] = entries;
        settings.setValue(key, QJsonDocument(json).toJson());
        QCOMPARE(session_history::read().size(), std::size_t(19));
        json["version"] = 999;
        settings.setValue(key, QJsonDocument(json).toJson());
        QVERIFY(session_history::read().empty());
        settings.setValue(key, QByteArray("malformed"));
        QVERIFY(session_history::read().empty());
    }

    void welcomeResumeAndFailure()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("z-early.fits"));
        copyFixture(nextFixture, root.filePath("a-next.fits"));
        auto good = definition(root.path(), InputType::Pattern, {"*.fits"});
        spectral_container loaded;
        good.load(loaded);
        good = session_history::record(good);
        copyFixture(earlyFixture, root.filePath("bad.fits"));
        auto bad = definition(root.path(), InputType::Files, {"bad.fits"});
        bad.load(loaded);
        bad = session_history::record(bad);
        QVERIFY(put(root.filePath("bad.fits"), "broken FITS"));
        // The active definition uses two explicit paths so the corrupt FITS
        // belongs only to the failed restoration.
        CliOptions options;
        options.inputFiles = {root.filePath("z-early.fits").toStdString(),
                              root.filePath("a-next.fits").toStdString()};
        body window(nullptr, options);
        auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
        auto* back = window.filesM->findChild<QAction*>("backToWelcome");
        QVERIFY(welcome && back);
        auto* resume = welcome->findChild<QPushButton*>("resumeSession");
        QVERIFY(resume);
        QTRY_VERIFY(window.dynspecWidget->isVisible());
        QCOMPARE(window.dynspecWidget->maxObsNumber, 1UL);

        window.display_single_spectrum();
        window.ssWidget->addSpectrumToPlot(0);
        const auto traceCount = window.ssWidget->SingleSpectrumWidget->graphCount();
        QVERIFY(traceCount > 0);
        auto* velocityAxis = window.ssWidget->SingleSpectrumWidget->xAxis;
        velocityAxis->setRange(-20, -8);
        const auto velocityRange = velocityAxis->range();
        for (auto* view : {static_cast<QWidget*>(window.dynspecWidget), static_cast<QWidget*>(window.ssWidget),
                           static_cast<QWidget*>(window.rms_sec_w)}) {
            if (view == window.dynspecWidget)
                window.display_dynamic_spectrum();
            else if (view == window.ssWidget)
                window.display_single_spectrum();
            else
                window.open_rms_section_slot();
            QVERIFY(view->isVisible());
            back->trigger();
            QVERIFY(welcome->isVisible());
            QVERIFY(!view->isVisible());
            resume->click();
            QVERIFY(view->isVisible());
        }

        window.display_single_spectrum();
        window.dynspecWidget->rotatePlus();
        back->trigger();
        {
            AcknowledgeMessages response(QMessageBox::No);
            emit welcome->sessionRequested(bad);
            QCOMPARE(response.confirmations, 1);
            QVERIFY(response.lastError.isEmpty());
        }
        {
            AcknowledgeMessages response;
            emit welcome->sessionRequested(bad);
            QCOMPARE(response.confirmations, 1);
            QVERIFY(!response.lastError.isEmpty());
        }
        {
            auto invalidBatch = definition(root.path(), InputType::Files, {"a-next.fits", "z-early.fits"});
            invalidBatch.options.aovOperations = {{100, 110}};
            invalidBatch.options.aotOperations = {{1, 3}};
            AcknowledgeMessages response;
            emit welcome->sessionRequested(invalidBatch);
            QCOMPARE(response.confirmations, 1);
            QVERIFY(response.lastError.contains("--aot"));
            QVERIFY(QDir(root.path()).entryList({"*.dat"}, QDir::Files).isEmpty());
            QVERIFY(window.dynspecWidget->dataTable->hasEdits());
        }
        const auto unchanged = session_history::read();
        const auto failedEntry = std::find_if(unchanged.begin(), unchanged.end(), [&](const auto& entry) {
            return entry.id == bad.id;
        });
        QVERIFY(failedEntry != unchanged.end());
        QCOMPARE(failedEntry->lastOpened, bad.lastOpened);
        QVERIFY(QFile::remove(root.filePath("z-early.fits")));
        resume->click();
        QVERIFY(window.ssWidget->isVisible());
        QCOMPARE(window.ssWidget->SingleSpectrumWidget->graphCount(), traceCount);
        QCOMPARE(velocityAxis->range().lower, velocityRange.lower);
        QCOMPARE(velocityAxis->range().upper, velocityRange.upper);
        QCOMPARE(window.dynspecWidget->maxObsNumber, 1UL);
        // The dirty confirmation after the failed restoration checks that
        // the original in-memory edits are still present.
        back->trigger();
        {
            AcknowledgeMessages response(QMessageBox::No);
            emit welcome->sessionRequested(good);
            QCOMPARE(response.confirmations, 1);
        }
    }

    void cancelBackgroundLoad()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("early.fits"));
        copyFixture(nextFixture, root.filePath("next.fits"));
        body window;
        auto* welcome = window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(), InputType::Files, {"early.fits"}));
        QCOMPARE(window.dynspecWidget->dataTable->size(), std::size_t(1));
        auto* back = window.filesM->findChild<QAction*>("backToWelcome");
        back->trigger();
        window.dynspecWidget->dataTable->setLoadConfiguration({4,8});
        auto replacement = definition(root.path(), InputType::Files, std::vector<std::string>(4096, "next.fits"));
        bool observedDialog = false;
        int previousProgress = 0;
        bool monotonic = true;
        QTimer timer;
        connect(&timer, &QTimer::timeout, &window, [&] {
            if (auto* button = window.findChild<QPushButton*>("cancelObservationLoading")) {
                auto* dialog = window.findChild<QDialog*>("observationLoading");
                auto* bar = dialog ? dialog->findChild<QProgressBar*>() : nullptr;
                if (!bar || bar->maximum() == 0 || bar->value() <= 0) return;
                monotonic = monotonic && bar->value() >= previousProgress;
                previousProgress = bar->value();
                if (bar->value() >= bar->maximum()) return;
                observedDialog = true;
                button->click();
                timer.stop();
            }
        });
        timer.start(1);
        emit welcome->sessionRequested(replacement);
        QVERIFY(observedDialog && monotonic && previousProgress > 0);
        QCOMPARE(window.dynspecWidget->dataTable->size(), std::size_t(1));
        QCOMPARE(window.dynspecWidget->dataTable->observation(0).filename, std::string("early.fits"));
        QVERIFY(welcome->isVisible());
        QVERIFY(!window.findChild<QDialog*>("observationLoading"));
    }

    void parallelSavedBatchMatchesCli()
    {
        const auto executable = qEnvironmentVariable("RT4SVPP_TEST_EXECUTABLE");
        if (executable.isEmpty())
            QSKIP("Set RT4SVPP_TEST_EXECUTABLE for the CLI comparison");
#ifndef Q_OS_LINUX
        QSKIP("Subprocess history uses XDG_CONFIG_HOME");
#endif
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir cwd(root.path());
        copyFixture(earlyFixture,cwd.filePath("early.fits"));
        copyFixture(nextFixture,cwd.filePath("next.fits"));
        copyFixture(lateFixture,cwd.filePath("flagged.fits"));
        QByteArray list;
        for (int i = 0; i < 64; ++i) list += "next.fits\nearly.fits\nflagged.fits\n";
        QVERIFY(put(cwd.filePath("observations.txt"),list));
        QVERIFY(put(cwd.filePath("flags"),"flagged.fits\n"));
        QProcess process;
        process.setWorkingDirectory(root.path());
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(executable, {"--input","observations.txt","--aov","100","110","--aot","all","--flagged_files","flags"});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(),0);
        QVERIFY(process.readAll().contains("Loaded 128 epochs"));
        auto history = session_history::read();
        QCOMPARE(history.size(),std::size_t(1));
        QCOMPARE(history[0].observationCount,128);
        const auto paths = cwd.entryList({"*.dat"},QDir::Files);
        QCOMPARE(paths.size(),2);
        std::map<QString,QByteArray> reference;
        for (const auto& name : paths) {
            reference[name] = contents(cwd.filePath(name));
            QVERIFY(!reference[name].isEmpty());
            QVERIFY(QFile::remove(cwd.filePath(name)));
        }
        body window;
        auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
        QVERIFY(welcome);
        {
            AcknowledgeMessages response;
            emit welcome->sessionRequested(history[0]);
            QVERIFY(response.lastError.isEmpty());
        }
        auto* data = window.dynspecWidget->dataTable;
        QCOMPARE(data->size(),std::size_t(128));
        if (observation_io::supportsParallelReads() && std::thread::hardware_concurrency() >= 3)
            QVERIFY(data->lastLoadMetrics().workers > 1);
        else
            QCOMPARE(data->lastLoadMetrics().workers,std::size_t(1));
        for (const auto& [name, bytes] : reference)
            QCOMPARE(contents(cwd.filePath(name)),bytes);
    }

    void freshCliMatchesRestoredBatch()
    {
        const auto executable = qEnvironmentVariable("RT4SVPP_TEST_EXECUTABLE");
        if (executable.isEmpty())
            QSKIP("Set RT4SVPP_TEST_EXECUTABLE to the rt4sv++ binary for the CLI comparison.");
#ifndef Q_OS_LINUX
        QSKIP("The subprocess comparison uses QSettings NativeFormat with XDG_CONFIG_HOME.");
#endif
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir cwd(root.path());
        QVERIFY(cwd.mkdir("obs"));
        copyFixture(earlyFixture, cwd.filePath("obs/z-early.fits"));
        copyFixture(nextFixture, cwd.filePath("obs/a-next.fits"));
        QVERIFY(put(cwd.filePath("flags"), "a-next.fits\n"));
        const QStringList averaging{"--aov", "100", "110", "--aot", "all", "--flagged_files", "flags"};
        const auto run = [&](const QStringList& arguments) {
            QProcess process;
            process.setWorkingDirectory(root.path());
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(executable, arguments);
            if (!process.waitForFinished(15000) || process.exitStatus() != QProcess::NormalExit ||
                process.exitCode() != 0)
                return QByteArray{};
            return process.readAll();
        };
        QVERIFY(run(QStringList{"--input", "obs/a-next.fits", "obs/z-early.fits"} + averaging).contains("Loaded 1 epochs"));
        auto history = session_history::read();
        QCOMPARE(history.size(), std::size_t(1));
        QCOMPARE(history[0].inputType, InputType::Pattern);
        QCOMPARE(history[0].observationCount, 1);
        QCOMPARE(history[0].inferredPattern, QString("obs/*.fits"));
        QCOMPARE(history[0].options.flaggedFile, std::string("flags"));
        copyFixture(lateFixture, cwd.filePath("obs/m-late.fits"));

        body window;
        auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
        auto* historyView = welcome->findChild<QTreeWidget*>("recentSessions");
        QVERIFY(welcome->isVisible());
        QVERIFY(!welcome->findChild<QPushButton*>("resumeSession")->isVisible());
        QCOMPARE(historyView->topLevelItemCount(), 1);
        {
            AcknowledgeMessages response;
            activateFirst(historyView);
            QTRY_VERIFY(window.dynspecWidget->isVisible());
            QVERIFY(response.lastError.isEmpty());
        }
        QCOMPARE(window.dynspecWidget->maxObsNumber, 1UL);
        const auto paths = cwd.entryList({"*averaged*1_to_2.dat", "*averaged*100_to_110.dat"}, QDir::Files);
        QCOMPARE(paths.size(), 2);
        // Discover the AOV output by the same data API used by both entry points.
        spectral_container updated;
        auto restored = session_history::read().front();
        restored.load(updated);
        QCOMPARE(restored.observationCount, 2);
        QCOMPARE(updated.observation(0).filename, std::string("z-early.fits"));
        QCOMPARE(updated.observation(1).filename, std::string("m-late.fits"));
        const auto aovPath = QString::fromStdString(updated.getAverOverVelFileName(100, 110));
        const auto aotPath = QString::fromStdString(updated.getAverOverTimeFileName(1, 2));
        const auto aov = contents(aovPath);
        const auto aot = contents(aotPath);
        QVERIFY(!aov.isEmpty());
        QVERIFY(!aot.isEmpty());
        QVERIFY(QFile::remove(aovPath));
        QVERIFY(QFile::remove(aotPath));
        QVERIFY(run(QStringList{"--input", "obs/*.fits"} + averaging).contains("Loaded 2 epochs"));
        QCOMPARE(contents(aovPath), aov);
        QCOMPARE(contents(aotPath), aot);
        QCOMPARE(session_history::read().size(), std::size_t(1));

        auto* back = window.filesM->findChild<QAction*>("backToWelcome");
        QVERIFY(back);
        back->trigger();
        QCOMPARE(historyView->topLevelItem(0)->text(4), QString("2"));
        QCOMPARE(QDir::currentPath(), launchDirectory_);
    }

    void contextMenuClassification()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("first.fits"));
        copyFixture(nextFixture, root.filePath("next.fits"));
        auto session = definition(root.path(), InputType::Automatic, {"first.fits", "next.fits"});
        spectral_container loaded;
        session.load(loaded);
        session_history::record(session, true);

        body window;
        auto* tree = window.findChild<QTreeWidget*>("recentSessions");
        QVERIFY(tree);
        auto choose = [&](const QString& label) {
            QTimer::singleShot(0, tree, [label] {
                auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if (!menu)
                    return;
                for (auto* action : menu->actions()) {
                    if (action->text() == label) {
                        menu->setActiveAction(action);
                        QTest::keyClick(menu, Qt::Key_Return);
                        return;
                    }
                }
                menu->close();
            });
            emit tree->customContextMenuRequested(tree->visualItemRect(tree->topLevelItem(0)).center());
        };

        choose("Keep the last resolved files fixed");
        QCOMPARE(session_history::read().front().inputType, InputType::Files);
        QCOMPARE(tree->topLevelItem(0)->text(1), QString("Fixed files"));
        choose("Use *.fits as a dynamic pattern");
        QCOMPARE(session_history::read().front().inputType, InputType::Pattern);
        QCOMPARE(tree->topLevelItem(0)->text(1), QString("Dynamic pattern"));
    }

    void dynamicSpectrumNavigation_data()
    {
        QTest::addColumn<bool>("darkMode");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void dynamicSpectrumNavigation()
    {
        QFETCH(bool, darkMode);
        QSettings settings("NCU", "RT4SV++");
        settings.setValue("Appearance/darkMode", darkMode);
        settings.setValue("DynamicSpectrum/logScale", darkMode);
        body window;
        window.resize(1024, 600);
        const auto session = definition(QDir(fixtures_).absolutePath(), InputType::Files,
                                        {earlyFixture.toStdString(), nextFixture.toStdString(),
                                         lateFixture.toStdString()});
        emit window.findChild<WelcomeWidget*>()->sessionRequested(session);
        auto* view = window.dynspecWidget;
        view->choosePolLHC();
        view->dataTable->setNormalizationCoeffs(151, 175);
        view->normalizationB = true;
        view->updateHeatMap();
        QCoreApplication::processEvents();

        auto* plot = view->heatMapPlot;
        const auto epochs = view->heatMap->fullTimeRange();
        const auto velocities = view->heatMap->fullVelocityRange();
        const auto fullColors = view->heatMap->dataRange();
        view->setMapPressed(1, 150);
        view->setMinEpochOnHeatMap();
        view->setMinVelOnHeatMap();
        QCOMPARE(plot->xAxis->range().lower, view->heatMap->timeEdges()[1]);
        QCOMPARE(plot->yAxis->range().lower, view->heatMap->velocityEdges()[150]);
        view->setMapPressed(2, 1500);
        view->setMaxEpochOnHeatMap();
        view->setMaxVelOnHeatMap();
        QCOMPARE(plot->xAxis->range().upper, view->heatMap->timeEdges()[3]);
        QCOMPARE(plot->yAxis->range().upper, view->heatMap->velocityEdges()[1501]);
        const auto restricted = plot->xAxis->range();
        const auto restrictedVelocity = plot->yAxis->range();
        QCOMPARE(view->minObsNumber, 1UL);
        QCOMPARE(view->minRangeVelIndex, 150UL);
        const auto center = plot->axisRect()->rect().center();
        QWheelEvent out(center, plot->mapToGlobal(center), QPoint(), QPoint(0, -1200),
                        Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(plot, &out);
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        QCOMPARE(view->minObsNumber, 1UL); // navigation did not change analysis selection
        QCOMPARE(view->maxRangeVelIndex, 1500UL);

        // Pan a narrow camera toward the earlier observation outside analysis bounds.
        plot->xAxis->setRange(restricted.lower, restricted.lower + restricted.size()/3);
        plot->yAxis->setRange(restrictedVelocity.lower, restrictedVelocity.lower + restrictedVelocity.size()/3);
        plot->replot();
        const auto zoomedEpochs = plot->xAxis->range();
        const auto zoomedVelocities = plot->yAxis->range();
        const auto rect = plot->axisRect()->rect();
        const auto start = rect.center();
        const auto end = start + QPoint(rect.width(), -rect.height());
        QTest::mousePress(plot, Qt::MiddleButton, Qt::NoModifier, start);
        QCOMPARE(plot->cursor().shape(), Qt::ClosedHandCursor);
        QMouseEvent move(QEvent::MouseMove, end, plot->mapToGlobal(end), Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
        QCoreApplication::sendEvent(plot, &move);
        QVERIFY(plot->xAxis->range().lower < zoomedEpochs.lower);
        QVERIFY(plot->yAxis->range().lower < zoomedVelocities.lower);
        QTest::mouseRelease(plot, Qt::MiddleButton, Qt::NoModifier, end);
        QCOMPARE(plot->cursor().shape(), Qt::CrossCursor);
        QCOMPARE(view->xIndex, 2UL);
        QCOMPARE(view->yIndex, 1500UL);
        view->setMapPressed(0, 40);
        QCOMPARE(view->xIndex, 0UL);
        QCOMPARE(view->yIndex, 40UL);

        QToolButton* reset = nullptr;
        for (auto* button : view->spectrumTools->findChildren<QToolButton*>()) {
            if (button->text() == QStringLiteral("Reset zoom")) reset = button;
        }
        QVERIFY(reset);
        QVERIFY(!reset->icon().isNull());
        QTest::mouseClick(reset, Qt::LeftButton);
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        QTRY_COMPARE(view->heatMap->dataRange(), fullColors);
        QCOMPARE(view->minObsNumber, 0UL);
        QCOMPARE(view->minRangeVelIndex, 0UL);
        QCOMPARE(view->xIndex, 0UL);
        QCOMPARE(view->yIndex, 40UL);
        QVERIFY(view->polLHC);
        QVERIFY(view->normalizationB);
        const auto firstSample = QPoint(qRound(plot->xAxis->coordToPixel(view->heatMap->timeCenters()[0])),
                                        qRound(plot->yAxis->coordToPixel(view->heatMap->velocityCenters()[100])));
        QTest::mouseClick(plot, Qt::LeftButton, Qt::NoModifier, firstSample);
        QCOMPARE(view->xIndex, 0UL);
        QVERIFY(std::abs(int(view->yIndex)-100) < 15); // pixel quantization at wide view
        QWheelEvent wheel(center, plot->mapToGlobal(center), QPoint(), QPoint(0, 120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(plot, &wheel);
        QVERIFY(plot->xAxis->range().size() < epochs.size());
        QVERIFY(plot->yAxis->range().size() < velocities.size());
        QCoreApplication::processEvents();
        QCOMPARE(view->lcsPlot->xAxis->range(), plot->xAxis->range());
        QCOMPARE(view->spectrumPlot->xAxis->range(), plot->yAxis->range());
        view->resetHeatMap();
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        view->spectrumPlot->xAxis->setRange(-10, -5);
        view->lcsPlot->xAxis->setRange(epochs.lower, epochs.center());
        view->setMapPressed(view->xIndex, view->yIndex);
        QCOMPARE(view->spectrumPlot->xAxis->range(), velocities);
        QCOMPARE(view->lcsPlot->xAxis->range(), epochs);
        const auto bounds = plot->axisRect()->rect();
        const auto left = bounds.topLeft() + QPoint(bounds.width()/4,bounds.height()/4);
        const auto right = bounds.bottomRight() - QPoint(bounds.width()/4,bounds.height()/4);
        QTest::mousePress(plot, Qt::LeftButton, Qt::NoModifier, left);
        QTest::mouseMove(plot, right);
        QTest::keyClick(plot, Qt::Key_Escape);
        QTest::mouseRelease(plot, Qt::LeftButton, Qt::NoModifier, right);
        QCOMPARE(plot->xAxis->range(), epochs);
        QCOMPARE(plot->yAxis->range(), velocities);
        QTest::mousePress(plot, Qt::LeftButton, Qt::NoModifier, left);
        QTest::mouseMove(plot, right);
        QTest::mouseRelease(plot, Qt::LeftButton, Qt::NoModifier, right);
        QVERIFY(plot->xAxis->range().size() < epochs.size());
        QVERIFY(plot->yAxis->range().size() < velocities.size());
        view->resetHeatMap();
        const QPoint axisOnly(bounds.center().x(), bounds.bottom()+5);
        QWheelEvent onlyX(axisOnly, plot->mapToGlobal(axisOnly), QPoint(), QPoint(0,120),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(plot, &onlyX);
        QVERIFY(plot->xAxis->range().size() < epochs.size());
        QCOMPARE(plot->yAxis->range(), velocities);
    }

    void nonuniformGeometry()
    {
        std::vector<Observation> records(3);
        for (int i = 0; i < 3; ++i) {
            auto& record = records[i];
            record.source = "geometry";
            record.mjd = 55000 + (i == 2 ? 5 : i);
            record.channels = {1, 2, 3, 4};
            record.velocityKmPerSecond = {-4, -2, 1, 7};
            for (auto& row : record.flux) row = {1.0+i, 2.0+i, 3.0+i, 4.0+i};
            record.rms.fill(0.1);
        }
        auto duplicateRecords = records;
        spectral_container data(std::move(records));
        heat_map_widget view(&data);
        view.resize(1200, 750);
        view.show();
        view.firstPlotOnDynamicSpectrum();
        QCoreApplication::processEvents();
        auto* map = view.heatMap;
        QVERIFY(!map->ordinalTime());
        QVERIFY(map->timeEdges() == std::vector<double>({54999.5, 55000.5, 55003, 55007}));
        QVERIFY(map->velocityEdges() == std::vector<double>({-5,-3,-0.5,4,10}));
        QCOMPARE(map->epochAt(55000.5), 1);
        QCOMPARE(map->epochAt(55007), 2);
        QCOMPARE(map->epochAt(55007.01), -1);
        QCOMPARE(map->channelAt(-0.5), 2);
        QCOMPARE(map->channelAt(10), 3);
        QCOMPARE(map->sample(2, 3), 6.0);
        QCOMPARE(map->dataRange().upper, 6.);
        const auto range = view.heatMapPlot->xAxis->range();
        QVERIFY(range == map->fullTimeRange());
        // Check a rendered cell far from the crosshair and axes.
        view.setMapPressed(0,0);
        auto* plot = view.heatMapPlot;
        plot->replot();
        auto frame = plot->grab().toImage();
        const double dpr = plot->devicePixelRatioF();
        const QPoint pixel(qRound(plot->xAxis->coordToPixel(55005)*dpr),
                           qRound(plot->yAxis->coordToPixel(7)*dpr));
        auto gradient = map->gradient();
        QCOMPARE(frame.pixel(pixel), gradient.color(6., map->dataRange()));
        QTest::mouseClick(plot, Qt::LeftButton, Qt::NoModifier,
                          QPoint(qRound(plot->xAxis->coordToPixel(55005)), qRound(plot->yAxis->coordToPixel(7))));
        QCOMPARE(view.xIndex, 2UL);
        QCOMPARE(view.yIndex, 3UL);
        QCOMPARE(view.rectangle->topLeft->key(), 55003.);
        QCOMPARE(view.rectangle->bottomRight->value(), 4.);
        const auto hoverPoint = QPoint(qRound(plot->xAxis->coordToPixel(55000)),
                                      qRound(plot->yAxis->coordToPixel(-2)));
        QHelpEvent hover(QEvent::ToolTip, hoverPoint, plot->mapToGlobal(hoverPoint));
        QCoreApplication::sendEvent(plot, &hover);
        QVERIFY(QToolTip::text().contains("Observation 1"));
        QVERIFY(QToolTip::text().contains("Channel 2"));
        QCOMPARE(view.xIndex, 2UL);
        QCOMPARE(view.yIndex, 3UL);
        QToolTip::hideText();
        duplicateRecords[1].mjd = duplicateRecords[0].mjd;
        data = spectral_container(std::move(duplicateRecords));
        view.firstPlotOnDynamicSpectrum();
        QVERIFY(map->ordinalTime());
        QVERIFY(map->timeCenters() == std::vector<double>({1,2,3}));
        QCOMPARE(map->epochAt(2), 1);
        QCOMPARE(view.lcsPlot->graph(0)->data()->size(), 3);
        QCOMPARE(view.lcsPlot->graph(0)->data()->at(1)->key, 2.);
        QCOMPARE(data.observation(1).mjd, data.observation(0).mjd);
    }

    void exactVisiblePercentileAndMissing()
    {
        std::vector<Observation> records(3);
        for (int i = 0; i < 3; ++i) {
            auto& record = records[i];
            record.mjd = 55000 + i;
            record.source = "percentile";
            std::vector<double> channels(1001), velocities(1001), values(1001);
            for (int channel = 0; channel < 1001; ++channel) {
                channels[channel] = channel + 1;
                velocities[channel] = channel * 0.25;
                values[channel] = channel * 7 + i;
            }
            record.channels = SharedAxis(std::move(channels));
            record.velocityKmPerSecond = SharedAxis(std::move(velocities));
            for (auto& pol : record.flux) pol = SampleRow(values);
            record.rms.fill(i + 1);
        }
        spectral_container dataset(std::move(records));
        QCustomPlot plot;
        auto* map = new ScientificColorMap(plot.xAxis, plot.yAxis, &dataset);
        map->prepareGeometry();
        auto expected = [&](bool normalized, int firstEpoch) {
            std::vector<double> values;
            for (int epoch = firstEpoch; epoch < 3; ++epoch)
                for (int channel = 0; channel < 1001; ++channel)
                    values.push_back(dataset.observation(epoch).flux[StokesI][channel] /
                        (normalized ? dataset.observation(epoch).normalization[StokesI] : 1.));
            std::sort(values.begin(), values.end());
            return values[values.size()-1-values.size()/1000];
        };
        const auto fullTime = map->fullTimeRange();
        const auto fullVelocity = map->fullVelocityRange();
        auto range = map->visibleColorRange(fullTime, fullVelocity, false);
        QCOMPARE(range.lower, 4.);
        QCOMPARE(range.upper, expected(false,0));
        QCOMPARE(map->visibleColorRange(fullTime,fullVelocity,true), range);
        dataset.setNormalizationCoeffs(1,1);
        map->setSamples(StokesI, true);
        QVERIFY(std::isnan(map->sample(0, 10)));
        range = map->visibleColorRange(fullTime,fullVelocity,false);
        QCOMPARE(range.upper, expected(true,1));
        // A viewport touching only the left edge of epoch 1 must not
        // include it in the statistics.
        QCOMPARE(map->visibleColorRange(QCPRange(map->timeEdges()[1],fullTime.upper),fullVelocity,false), range);
    }

    void lightCurveCollectionAndUnits()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        for (auto name : {"a.fits", "b.fits", "c.fits"}) {
            const auto path = root.filePath(name);
            copyFixture(name[0] == 'c' ? nextFixture : earlyFixture, path);
            fitsfile* file = nullptr;
            int status = 0;
            fits_open_diskfile(&file, path.toUtf8().constData(), READWRITE, &status);
            fits_movabs_hdu(file, 2, nullptr, &status);
            fits_update_key(file, TSTRING, "TUNIT1", const_cast<char*>("K"), nullptr, &status);
            fits_update_key(file, TSTRING, "TUNIT2", const_cast<char*>("K"), nullptr, &status);
            fits_close_file(file, &status);
            QCOMPARE(status, 0);
        }
        body window;
        window.resize(1300, 800);
        auto* welcome = window.findChild<WelcomeWidget*>();
        auto session = definition(root.path(), InputType::Files, {"a.fits", "b.fits", "c.fits"});
        emit welcome->sessionRequested(session);
        auto* view = window.dynspecWidget;
        auto* collection = window.lightCurveWidget;
        QCOMPARE(collection->curveCount(), std::size_t(0));
        QVERIFY(view->heatMap->ordinalTime());
        QVERIFY(view->colorbar->label().contains("(K)"));
        QVERIFY(view->spectrumPlot->yAxis->label().contains("(K)"));
        QVERIFY(view->lcsPlot->yAxis->label().contains("(K)"));
        QVERIFY(window.ssWidget->SingleSpectrumWidget->yAxis->label().contains("(K)"));
        QVERIFY(collection->plot->yAxis->label().contains("(K)"));
        view->setMapPressed(1, 1000);
        view->choosePolV();
        QTimer::singleShot(0, &window, [] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu) return;
            for (auto* action : menu->actions()) {
                if (action->text() == "Add to Light Curve View") {
                    menu->setActiveAction(action);
                    QTest::keyClick(menu, Qt::Key_Return);
                    return;
                }
            }
            menu->close();
        });
        const auto pointer = QPoint(qRound(view->heatMapPlot->xAxis->coordToPixel(3)),
                                    qRound(view->heatMapPlot->yAxis->coordToPixel(view->heatMap->velocityCenters()[1400])));
        emit view->heatMapPlot->customContextMenuRequested(pointer);
        QCOMPARE(collection->curveCount(), std::size_t(1));
        QCOMPARE(view->xIndex, 1UL);
        QCOMPARE(view->yIndex, 1000UL);
        auto* graph = collection->plot->graph(0);
        QCOMPARE(graph->data()->at(1)->key, 2.);
        QCOMPARE(graph->data()->at(1)->value, view->dataTable->observation(1).flux[StokesV][1000]);
        QVERIFY(graph->name().contains("Channel 1001"));
        QVERIFY(graph->name().endsWith("V"));
        const auto firstValue = graph->data()->at(1)->value;
        collection->plot->xAxis->setRange(1.2, 2.4);
        collection->legend->setChecked(false);
        view->setMapPressed(2, 1300);
        view->choosePolLHC();
        QCOMPARE(graph->data()->at(1)->value, firstValue);
        QCOMPARE(collection->plot->xAxis->range(), QCPRange(1.2,2.4));
        QVERIFY(!collection->plot->legend->visible());

        window.openAOVSection();
        window.averOverVelocityWidget->startingChannelInt->setValue(100);
        window.averOverVelocityWidget->endingChannelInt->setValue(110);
        const auto expected = view->dataTable->averageOverVelocity(100,110);
        QPushButton* add = nullptr;
        for (auto* b : window.averOverVelocityWidget->findChildren<QPushButton*>())
            if (b->text() == "Add to Light Curve View") add = b;
        QVERIFY(add);
        add->click();
        QVERIFY(collection->isVisible());
        QCOMPARE(collection->curveCount(), std::size_t(2));
        QCOMPARE(collection->plot->graph(1)->data()->at(2)->value, expected.epochs[2].flux[Lhc]);
        QVERIFY(collection->plot->graph(1)->name().contains("AOV"));
        QCOMPARE(collection->plot->xAxis->range(), QCPRange(1.2,2.4));
        collection->legend->setChecked(true);
        collection->resetZoom();

        QSettings("NCU", "RT4SV++").setValue("Export/automaticDestination", true);
        collection->exportCurves();
        QVERIFY(QFileInfo::exists(QString::fromStdString(view->dataTable->getAverOverVelFileName(100,110))));
        QVERIFY(QFileInfo::exists(QString::fromStdString(view->dataTable->getAverOverVelFileName(1001,1001))));
        const auto screenshots = qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QVERIFY(QDir().mkpath(screenshots));
            for (bool dark : {false,true}) {
                window.set_dark_mode(dark);
                QCoreApplication::processEvents();
                QVERIFY(window.grab().save(QDir(screenshots).filePath(dark ? "light-curve-dark.png" : "light-curve-light.png")));
            }
        }
        collection->removeLast();
        QCOMPARE(collection->curveCount(), std::size_t(1));
        window.open_rms_section_slot();
        QVERIFY(window.rms_sec_w->RmsVsTime->yAxis->label().contains("(K)"));
        QVERIFY(window.rms_sec_w->intVsTime->yAxis->label().contains("K km/s"));
        QVERIFY(window.rms_sec_w->tsysVsTime->yAxis->label().contains("(K)"));
        window.filesM->findChild<QAction*>("backToWelcome")->trigger();
        emit welcome->sessionRequested(session);
        QCOMPARE(collection->curveCount(), std::size_t(0));
        auto* close = window.filesM->findChild<QAction*>("closeCurrentSession");
        QVERIFY(close);
        close->trigger();
        QVERIFY(view->dataTable->empty());
        QVERIFY(welcome->isVisible());
        QVERIFY(collection->curveCount() == 0);
        QVERIFY(view->heatMap->timeCenters().empty());
        const auto path = root.filePath("jy.fits");
        copyFixture(earlyFixture, path);
        fitsfile* file = nullptr;
        int status = 0;
        fits_open_diskfile(&file, path.toUtf8().constData(), READWRITE, &status);
        fits_movabs_hdu(file, 2, nullptr, &status);
        fits_update_key(file, TSTRING, "TUNIT1", const_cast<char*>("Jy"), nullptr, &status);
        fits_update_key(file, TSTRING, "TUNIT2", const_cast<char*>("Jy"), nullptr, &status);
        fits_close_file(file, &status);
        QCOMPARE(status, 0);
        emit welcome->sessionRequested(definition(root.path(), InputType::Files, {"jy.fits"}));
        QVERIFY(view->colorbar->label().contains("(Jy)"));
        QVERIFY(collection->plot->yAxis->label().contains("(Jy)"));
    }

    void manualExportDestinations()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        copyFixture(earlyFixture, root.filePath("epoch.fits"));
        QVERIFY(QDir(root.path()).mkdir("exports"));
        body window;
        auto* welcome = window.findChild<WelcomeWidget*>();
        emit welcome->sessionRequested(definition(root.path(), InputType::Files, {"epoch.fits"}));
        auto* data = window.dynspecWidget->dataTable;
        QVERIFY(!automaticExportDestination());
        const auto initial = QString::fromStdString(data->getAverOverVelFileName(1,1));
        bool dialogSeen = false, prefilled = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            dialogSeen = true;
            prefilled = dialog->selectedFiles().value(0) == initial && dialog->nameFilters().join(" ").contains("*.txt");
            dialog->reject();
        });
        window.dynspecWidget->makeLCS();
        QVERIFY(dialogSeen && prefilled);
        QVERIFY(!QFileInfo::exists(initial));
        const auto chosen = root.filePath("exports/renamed.txt");
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog) return;
            dialog->selectFile(chosen);
            QMetaObject::invokeMethod(dialog, "accept");
        });
        window.dynspecWidget->makeLCS();
        QVERIFY(QFileInfo::exists(chosen));
        QVERIFY(!QFileInfo::exists(initial));
        data->averageOverVelocity4Pols(1,1,data->includesIsoTime());
        QCOMPARE(contents(chosen), contents(initial));
        QVERIFY(put(chosen, "old export"));
        QTimer overwrite;
        connect(&overwrite, &QTimer::timeout, &window, [&] {
            if (auto* confirm = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                if (auto* yes = confirm->button(QMessageBox::Yes)) yes->click();
            }
        });
        overwrite.start(5);
        QTimer::singleShot(0, &window, [&] {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                dialog->selectFile(chosen);
                QMetaObject::invokeMethod(dialog, "accept");
            }
        });
        window.dynspecWidget->makeLCS();
        overwrite.stop();
        QCOMPARE(contents(chosen), contents(initial));
        data->setExportFormat(spectral_container::ExportFormat::Csv, ';');
        const auto csv = QString::fromStdString(data->getAverOverVelFileName(1,1));
        bool csvFilter = false;
        QTimer::singleShot(0, &window, [&] {
            if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                csvFilter = dialog->nameFilters().join(" ").contains("*.csv") && dialog->selectedFiles().value(0) == csv;
                dialog->reject();
            }
        });
        QVERIFY(!chooseExportPath(&window, csv.toStdString()));
        QVERIFY(csvFilter);

        QTimer::singleShot(0, &window, [&] {
            if (auto* dialog = window.findChild<QDialog*>("spectrumExportDestination")) dialog->reject();
        });
        window.ssWidget->saveAllSpectraToGnuplotSlot();
        QVERIFY(!QFileInfo::exists(QString::fromStdString(data->getFileNameForAsciiSave(1))));
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>("spectrumExportDestination");
            if (!dialog) return;
            dialog->findChild<QLineEdit*>("outputDirectory")->setText(root.filePath("exports"));
            dialog->findChild<QLineEdit*>("filenamePrefix")->setText("custom-");
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        window.ssWidget->saveAllSpectraToGnuplotSlot();
        QVERIFY(QFileInfo::exists(root.filePath("exports/custom-epoch_ascii.csv")));
        QVERIFY(!QFileInfo::exists(QString::fromStdString(data->getFileNameForAsciiSave(1))));
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>("exportSettings");
            if (!dialog) return;
            dialog->findChild<QCheckBox*>("automaticExportDestination")->setChecked(true);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        for (auto* action : window.advancedM->actions())
            if (action->text() == "Export settings…") action->trigger();
        QVERIFY(automaticExportDestination());
        QCOMPARE(chooseExportPath(&window, csv.toStdString()).value(), csv.toStdString());
        QTimer automatic;
        connect(&automatic, &QTimer::timeout, &window, [&] {
            if (auto* dialog = dynamic_cast<CustomMessageBox*>(QApplication::activeModalWidget()))
                dialog->accept();
        });
        automatic.start(5);
        window.dynspecWidget->makeLCS();
        automatic.stop();
        QVERIFY(QFileInfo::exists(QString::fromStdString(data->getAverOverVelFileName(1,1))));
    }

    void initialSpectrumGeometry_data()
    {
        QTest::addColumn<QSize>("windowSize");
        QTest::addColumn<bool>("logarithmic");
        QTest::newRow("compact-linear") << QSize(1024, 600) << false;
        QTest::newRow("wide-logarithmic") << QSize(1440, 900) << true;
    }

    void initialSpectrumGeometry()
    {
        QFETCH(QSize, windowSize);
        QFETCH(bool, logarithmic);
        QSettings("NCU", "RT4SV++").setValue("DynamicSpectrum/logScale", logarithmic);
        body window;
        window.resize(windowSize);
        QCoreApplication::processEvents();

        const auto session = definition(QDir(fixtures_).absolutePath(), InputType::Files,
                                        {earlyFixture.toStdString(), nextFixture.toStdString()});
        auto* welcome = window.findChild<WelcomeWidget*>();
        auto* view = window.dynspecWidget;
        auto* map = view->heatMapPlot;
        emit welcome->sessionRequested(session);

        const auto checkViewport = [](QCustomPlot* plot) {
            QVERIFY(plot->isVisible());
            QCOMPARE(plot->viewport(), plot->rect());
            QCOMPARE(plot->bufferDevicePixelRatio(), plot->devicePixelRatioF());
            if (plot->axisRectCount())
                QVERIFY2(plot->rect().contains(plot->axisRect()->rect()),
                         qPrintable(plot->xAxis->label()));
        };

        // Grab before draining queued replots to exercise the first paint.
        const auto firstMap = map->grab().toImage();
        QVERIFY(!firstMap.isNull());
        checkViewport(map);
        QVERIFY(view->heatMap->dataRange().upper > view->heatMap->dataRange().lower);
        QCOMPARE(view->heatMap->dataScaleType(),
                 logarithmic ? QCPAxis::stLogarithmic : QCPAxis::stLinear);
        QCoreApplication::processEvents();
        QCOMPARE(firstMap, map->grab().toImage());
        for (auto* plot : {view->colorbarWidget, view->spectrumPlot, view->lcsPlot})
            checkViewport(plot);

        const auto keyRange = map->xAxis->range();
        const auto velocityRange = map->yAxis->range();
        const auto colorRange = view->heatMap->dataRange();
        window.display_single_spectrum();
        auto* single = window.ssWidget->findChild<QCustomPlot*>();
        QVERIFY(single);
        single->grab();
        checkViewport(single);
        window.open_rms_section_slot();
        for (auto* plot : {window.rms_sec_w->RmsVsTime, window.rms_sec_w->tsysVsTime,
                           window.rms_sec_w->intVsTime}) {
            plot->grab();
            checkViewport(plot);
        }
        window.resize(windowSize + QSize(37, 43));
        QCoreApplication::processEvents();
        window.display_dynamic_spectrum();
        const auto returnedMap = map->grab().toImage();
        QVERIFY(!returnedMap.isNull());
        checkViewport(map);
        QVERIFY(map->xAxis->range() == keyRange);
        QVERIFY(map->yAxis->range() == velocityRange);
        QVERIFY(view->heatMap->dataRange() == colorRange);

        // Model a screen change between buffer preparation and the next paint.
        // The current frame must contain the map even when its buffers were invalidated.
        QCoreApplication::processEvents();
        const auto currentFrame = map->grab().toImage();
        map->setBufferDevicePixelRatio(map->devicePixelRatioF() + 0.5);
        QCOMPARE(map->grab().toImage(), currentFrame);
        checkViewport(map);
    }

    void singleSpectrumActivation_data()
    {
        QTest::addColumn<QSize>("windowSize");
        QTest::newRow("compact") << QSize(1024, 600);
        QTest::newRow("wide") << QSize(1440, 900);
    }

    void singleSpectrumActivation()
    {
        QFETCH(QSize, windowSize);
        body window;
        window.resize(windowSize);
        QCoreApplication::processEvents();

        const auto session = definition(QDir(fixtures_).absolutePath(), InputType::Files,
                                        {earlyFixture.toStdString(), nextFixture.toStdString()});
        emit window.findChild<WelcomeWidget*>()->sessionRequested(session);

        auto* view = window.ssWidget;
        auto* plot = view->SingleSpectrumWidget;
        QSignalSpy replots(plot, &QCustomPlot::afterReplot);
        emit window.dynspecWidget->addSpectrumRequested(0, Lhc);
        emit window.dynspecWidget->addSpectrumRequested(1, Rhc);
        QCoreApplication::processEvents();
        QVERIFY(!view->isVisible());
        QCOMPARE(replots.count(), 0);

        window.display_single_spectrum();
        QVERIFY(view->isVisible());
        QCOMPARE(replots.count(), 1);
        QCOMPARE(plot->viewport(), plot->rect());
        QVERIFY(plot->rect().contains(plot->axisRect()->rect()));
        QCOMPARE(plot->bufferDevicePixelRatio(), plot->devicePixelRatioF());
        QCOMPARE(plot->graphCount(), 2);
        QCOMPARE(plot->graph(0)->dataCount(), 2048);
        QVERIFY(plot->graph(0)->name().endsWith("LHC"));
        QVERIFY(plot->graph(1)->name().endsWith("RHC"));
        for (int i = 0; i < 2; ++i)
            QVERIFY(view->listOfObservations->item(i)->background().style() != Qt::NoBrush);
        const auto firstFrame = plot->grab().toImage();
        QCoreApplication::processEvents();
        QCOMPARE(replots.count(), 1);
        QCOMPARE(plot->grab().toImage(), firstFrame);

        const QCPRange selectedVelocity(-10, 10);
        const QCPRange selectedFlux(-1, 100);
        plot->xAxis->setRange(selectedVelocity);
        plot->yAxis->setRange(selectedFlux);
        view->listOfObservations->setCurrentRow(0);
        view->displayPlotOnSingleSpectrum->click();
        view->displayPlotOnSingleSpectrum->click();
        QCOMPARE(replots.count(), 1);
        QCoreApplication::processEvents();
        QCOMPARE(replots.count(), 2);
        QCOMPARE(plot->graphCount(), 4);
        QCOMPARE(plot->xAxis->range(), selectedVelocity);
        QCOMPARE(plot->yAxis->range(), selectedFlux);

        window.display_dynamic_spectrum();
        window.display_single_spectrum();
        QCOMPARE(replots.count(), 2);
        QCOMPARE(plot->xAxis->range(), selectedVelocity);
        QCOMPARE(plot->yAxis->range(), selectedFlux);
        QCOMPARE(view->listOfObservations->currentRow(), 0);

        window.display_dynamic_spectrum();
        window.resize(windowSize + QSize(37, 43));
        QCoreApplication::processEvents();
        QCOMPARE(replots.count(), 2);
        window.display_single_spectrum();
        QCOMPARE(replots.count(), 3);
        QCOMPARE(plot->viewport(), plot->rect());
        QVERIFY(plot->rect().contains(plot->axisRect()->rect()));
        QCOMPARE(plot->xAxis->range(), selectedVelocity);
        QCOMPARE(plot->yAxis->range(), selectedFlux);
        QCoreApplication::processEvents();
        QCOMPARE(replots.count(), 3);
    }

    void themesAndScreenshots()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir directory(root.path());
        QVERIFY(directory.mkdir("Cepheus A"));
        copyFixture(earlyFixture, root.filePath("Cepheus A/obs-01.fits"));
        copyFixture(nextFixture, root.filePath("Cepheus A/obs-02.fits"));
        copyFixture(lateFixture, root.filePath("Cepheus A/obs-03.fits"));
        QVERIFY(put(root.filePath("Cepheus A/observations.list"), "obs-01.fits\nobs-03.fits\n"));
        spectral_container data;
        auto fixed = definition(root.path(), InputType::Files, {"Cepheus A/obs-02.fits"});
        fixed.load(data);
        fixed.name = "Cepheus A — selected epoch";
        session_history::record(fixed);
        auto list = definition(root.path(), InputType::List, {"Cepheus A/observations.list"});
        list.load(data);
        list.name = "Cepheus A — observing list";
        session_history::record(list);
        auto dynamic = definition(root.path(), InputType::Pattern, {"Cepheus A/obs-*.fits"});
        dynamic.load(data);
        dynamic.name = "Cepheus A — full survey";
        session_history::record(dynamic);

        for (const bool dark : {true, false}) {
            QSettings("NCU", "RT4SV++").setValue("Appearance/darkMode", dark);
            body window;
            auto* welcome = window.findChild<WelcomeWidget*>("welcomeScreen");
            QVERIFY(welcome->isVisible());
            QCOMPARE(welcome->findChild<QTreeWidget*>()->topLevelItemCount(), 3);
            QCOMPARE(window.darthModeA->isChecked(), dark);
            const QColor neutral(dark ? "#F5EFF3" : "#34252D");
            const QColor accent(dark ? "#C2185B" : "#8E3D61");
            const auto verifyIcon = [](const QIcon& icon, const QColor& color,
                                       QIcon::Mode mode = QIcon::Normal,
                                       QIcon::State state = QIcon::Off) {
                for (const qreal scale : {1.0, 2.0}) {
                    const auto image = icon.pixmap(QSize(24, 24), scale, mode, state).toImage();
                    QCOMPARE(image.size(), QSize(24, 24) * scale);
                    int exactColorPixels = 0;
                    for (int y = 0; y < image.height(); ++y) {
                        for (int x = 0; x < image.width(); ++x) {
                            if (image.pixel(x, y) == color.rgb())
                                ++exactColorPixels;
                        }
                    }
                    QVERIFY(exactColorPixels > 0);
                }
            };
            int welcomeIcons = 0;
            for (const auto* button : welcome->findChildren<QPushButton*>()) {
                if (button->text().startsWith("Open ")) {
                    verifyIcon(button->icon(), neutral);
                    ++welcomeIcons;
                }
            }
            QCOMPARE(welcomeIcons, 3);

            const auto screenshotDirectory = qEnvironmentVariable("RT4SVPP_TEST_SCREENSHOTS");
            const auto capture = [&](const QString& name) {
                const auto theme = dark ? "dark" : "light";
                QVERIFY(QDir().mkpath(screenshotDirectory));
                QCoreApplication::processEvents();
                const auto filename = QStringLiteral("%1-%2.png").arg(name, theme);
                QVERIFY(window.grab().save(QDir(screenshotDirectory).filePath(filename)));
            };
            window.resize(1120, 620);
            if (!screenshotDirectory.isEmpty())
                capture("welcome");

            emit welcome->sessionRequested(dynamic);
            QVERIFY(window.dynspecWidget->isVisible());
            auto* tabs = window.left_hand_list->findChild<QTabBar*>("viewTabs");
            QVERIFY(tabs);
            const auto tabContainsColor = [tabs](int index, const QColor& color) {
                QRect iconRect(QPoint(), tabs->iconSize());
                iconRect.moveCenter(tabs->tabRect(index).center());
                const auto image = tabs->grab(iconRect).toImage();
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        if (image.pixel(x, y) == color.rgb())
                            return true;
                    }
                }
                return false;
            };
            for (int index = vbox_mainw::DynamicSpectrum; index <= vbox_mainw::LightCurve; ++index) {
                verifyIcon(tabs->tabIcon(index), neutral);
                verifyIcon(tabs->tabIcon(index), accent, QIcon::Selected, QIcon::On);
                window.left_hand_list->setActiveView(static_cast<vbox_mainw::View>(index));
                QVERIFY(tabContainsColor(index, accent));
                const int inactive = index == vbox_mainw::DynamicSpectrum
                    ? vbox_mainw::SingleSpectrum : vbox_mainw::DynamicSpectrum;
                QVERIFY(tabContainsColor(inactive, neutral));
                QVERIFY(!tabContainsColor(inactive, accent));
            }
            window.left_hand_list->setActiveView(vbox_mainw::DynamicSpectrum);
            const auto* plot = window.dynspecWidget;
            for (const auto* action : {plot->flag, plot->rotate, plot->rotate_minus,
                                       plot->xDownBorder, plot->xUpBorder, plot->yDownBorder, plot->yUpBorder,
                                       plot->saveEdition, plot->makeLcsButton, plot->makeSpectrumButton,
                                       plot->recreateIButton})
                verifyIcon(action->icon(), neutral);
            if (!screenshotDirectory.isEmpty()) {
                capture("dynamic-spectrum");
                window.display_single_spectrum();
                window.ssWidget->addSpectrumToPlot(0, StokesI);
                window.ssWidget->addSpectrumToPlot(1, Lhc);
                window.ssWidget->setDefaultRangeSlot();
                capture("single-spectrum");
                window.open_rms_section_slot();
                capture("rms");
            }
        }
        session_history::clear();
        body empty;
        QVERIFY(empty.findChild<WelcomeWidget*>()->isVisible());
        QCOMPARE(empty.findChild<QTreeWidget*>("recentSessions")->topLevelItemCount(), 0);
    }

private:
    void copyFixture(const QString& name, const QString& destination)
    {
        QVERIFY(QFile::copy(QDir(fixtures_).filePath(name), destination));
    }

    static void activateFirst(QTreeWidget* tree)
    {
        auto* item = tree->topLevelItem(0);
        QVERIFY(item);
        tree->setCurrentItem(item);
        QTest::keyClick(tree, Qt::Key_Return);
    }

    const QString launchDirectory_ = QDir::currentPath();
    std::unique_ptr<QTemporaryDir> settings_;
    QString fixtures_;
};

QTEST_MAIN(SessionTests)
#include "test_sessions.moc"
