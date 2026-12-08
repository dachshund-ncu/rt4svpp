// Controlled desktop science and GUI benchmark. Run in a disposable fixture directory.
#include "UI/heat_map_widget.h"
#include "data/observation_io.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QTextStream>

#include <fstream>
#include <iomanip>
#include <iostream>
#include <ctime>

namespace {
qint64 memoryKiB(const QString& key)
{
    QFile status("/proc/self/status");
    if (!status.open(QIODevice::ReadOnly))
        return -1;
    for (const auto& bytes : status.readAll().split('\n')) {
        const auto line = QString::fromLatin1(bytes);
        if (line.startsWith(key + ':'))
            return line.section(':', 1).simplified().section(' ', 0, 0).toLongLong();
    }
    return -1;
}

void settle()
{
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents();
    QCoreApplication::processEvents();
}

template<typename F>
void measure(QJsonObject& result, const char* name, F action)
{
    QElapsedTimer timer;
    timer.start();
    action();
    settle();
    result[name] = timer.nsecsElapsed() / 1e6;
}

void science(spectral_container& data)
{
    std::ofstream exact("native.tsv");
    exact << std::setprecision(17) << "epoch\tchannel\tmjd\tvelocity\tI\tV\tLHC\tRHC\trmsI\trmsV\trmsLHC\trmsRHC\n";
    std::ofstream properties("properties.txt");
    for (std::size_t epoch = 0; epoch < data.size(); ++epoch) {
        const auto& record = data.observation(epoch);
        properties << record.properties() << '\n';
        for (std::size_t channel = 0; channel < record.channels.size(); ++channel) {
            exact << epoch + 1 << '\t' << record.channels[channel] << '\t' << record.mjd
                  << '\t' << record.velocityKmPerSecond[channel];
            for (const auto& row : record.flux)
                exact << '\t' << row[channel];
            for (double rms : record.rms)
                exact << '\t' << rms;
            exact << '\n';
        }
    }
    for (auto format : {spectral_container::ExportFormat::Legacy,
                        spectral_container::ExportFormat::Text,
                        spectral_container::ExportFormat::Csv}) {
        data.setExportFormat(format, ',');
        data.saveAllSpectra();
        data.averageOverVelocity4Pols(100, 110, true);
        data.averageOverVelocity4Pols(900, 1100, true);
        data.averageOverVelocity4Pols(1024, 1024, true);
        data.averOverTime4Pols(1, static_cast<int>(data.size()));
        data.integrate4Pols(900, 1100, true);
        data.integrate4Pols(1024, 1024, true);
        data.extractLCS4Pol(900, 1100, true);
        data.exportRmsData();
        data.exportTsysData();
        data.saveDynamicSpectrumToFile(1, static_cast<int>(data.size()), 100, 110, true);
        data.spectralIndex4Pol(1, static_cast<int>(data.size()), 0.1);
    }
}
}

int main(int argc, char** argv)
{
    QElapsedTimer startup;
    startup.start();
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    if (argc != 3 && argc != 5) {
        std::cerr << "usage: modernization-benchmark science|benchmark|velocity|load list-file [workers batch]\n";
        return 2;
    }
    QJsonObject result;
    result["qt_startup_ms"] = startup.nsecsElapsed() / 1e6;
    try {
        spectral_container data;
        const std::string list = argv[2];
        if (argc == 5) data.setLoadConfiguration({std::stoul(argv[3]), std::stoul(argv[4])});
        result["initial_rss_kib"] = memoryKiB("VmRSS");
        const auto cpu = std::clock();
        measure(result, "load_ms", [&] { data.load({list}); });
        result["load_cpu_ms"] = 1000.0 * (std::clock()-cpu) / CLOCKS_PER_SEC;
        auto addMetrics = [&](const QString& prefix) {
            const auto& metrics = data.lastLoadMetrics();
            result[prefix+"workers"] = static_cast<int>(metrics.workers);
            result[prefix+"batch"] = static_cast<int>(metrics.batchSize);
            result[prefix+"resolution_ms"] = metrics.resolutionMs;
            result[prefix+"decode_ms"] = metrics.decodeMs;
            result[prefix+"worker_elapsed_ms"] = metrics.workerElapsedMs;
            result[prefix+"launch_ms"] = metrics.launchMs;
            result[prefix+"merge_ms"] = metrics.mergeMs;
            result[prefix+"finalize_ms"] = metrics.finalizeMs;
        };
        addMetrics("");
        result["reentrant"] = observation_io::supportsParallelReads();
        result["observations"] = static_cast<int>(data.size());
        result["dataset_rss_kib"] = memoryKiB("VmRSS");
        if (std::string(argv[1]) == "science") {
            science(data);
            return 0;
        }
        if (std::string(argv[1]) == "load") {
            result["peak_rss_kib"] = memoryKiB("VmHWM");
            data = spectral_container{};
            result["closed_rss_kib"] = memoryKiB("VmRSS");
            std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
            return 0;
        }
        const bool stress=std::string(argv[1])=="stress";
        const bool velocityOnly=std::string(argv[1])=="velocity"||stress;
        // Decode one record at a time, without retaining arrays.
        if(!velocityOnly) measure(result, "decode_only_ms", [&] {
            for (const auto& path : data.resolvedInputs())
                (void)observation_io::read(path);
        });
        {
            heat_map_widget view(&data);
            view.resize(1440, 900);
            view.show();
            settle();
            measure(result, "initial_workspace_ms", [&] { view.firstPlotOnDynamicSpectrum(); });
            result["workspace_rss_kib"] = memoryKiB("VmRSS");
            result["geometry_bytes"]=static_cast<qint64>(view.heatMap->geometryBytes());
            if(stress) {
                if(view.heatMap->data()->keySize()!=0||view.heatMap->data()->valueSize()!=0)
                    throw std::runtime_error("Unexpected rectangular display matrix in native-grid renderer.");
                result["regular_matrix_cells"]=0;
                std::size_t payload=0;
                for(const auto& record:data.observations())for(const auto& row:record.flux)payload+=row.storageBytes();
                result["native_sample_payload_bytes"]=static_cast<qint64>(payload);
                result["viewport_raster_bytes"]=static_cast<qint64>(view.heatMap->viewportRaster().sizeInBytes());
                view.heatMap->invalidateSamples();
                QElapsedTimer timer;timer.start();
                auto range=view.heatMap->visibleColorRange(view.heatMapPlot->xAxis->range(),view.heatMapPlot->yAxis->range(),false);
                result["visible_statistics_ms"]=timer.nsecsElapsed()/1e6;
                result["visible_upper"]=range.upper;
            }
            measure(result, "polarization_ms", [&] { view.choosePolV(); });
            measure(result, "log_ms", [&] { view.setLogScale->setChecked(true); view.setLogScale_slot(); });
            measure(result, "palette_ms", [&] { view.setColorGradient(QCPColorGradient::gpThermal); });
            auto* plot = view.heatMapPlot;
            measure(result, "zoom_ms", [&] {
                plot->xAxis->scaleRange(0.5);
                plot->yAxis->scaleRange(0.5);
                plot->replot(QCustomPlot::rpQueuedReplot);
            });
            measure(result, "pan_ms", [&] {
                plot->xAxis->moveRange(plot->xAxis->range().size() * 0.1);
                plot->yAxis->moveRange(plot->yAxis->range().size() * 0.1);
                plot->replot(QCustomPlot::rpQueuedReplot);
            });
            const auto first=data.size()/2, next=std::min(first+1,data.size()-1);
            const auto channel=std::min<std::size_t>(1024,data.observation(first).channels.size()-1);
            const auto nextChannel=std::min<std::size_t>(1024,data.observation(next).channels.size()-1);
            measure(result, "selection_both_ms", [&] { view.setMapPressed(first,channel); });
            measure(result, "selection_epoch_ms", [&] { if(velocityOnly) view.nextEpoch(); else view.setMapPressed(next,nextChannel); });
            measure(result, "selection_channel_ms", [&] { view.setMapPressed(next,std::min(nextChannel+1,data.observation(next).channels.size()-1)); });
            measure(result, "velocity_curve_ms", [&] { auto curve=view.selectedLightCurve(); result["curve_rows"]=static_cast<int>(curve.epochs.size()); });
            measure(result, "velocity_aov_ms", [&] { auto curve=data.averageVelocityInterval(-.5,.5); result["aov_rows"]=static_cast<int>(curve.epochs.size()); });
            result["post_interaction_rss_kib"] = memoryKiB("VmRSS");
        }
        if(!velocityOnly) {
        measure(result, "aot_compute_ms", [&] {
            auto average = spectral_analysis::averageOverTime(data.observations(), 0, data.size());
            result["aot_check"] = average.flux[StokesI][1024];
        });
        measure(result, "aov_export_ms", [&] { data.averageOverVelocity4Pols(900, 1100, true); });
        measure(result, "integration_export_ms", [&] { data.integrate4Pols(900, 1100, true); });
        }
        measure(result, "replace_ms", [&] { data.load({list}); });
        addMetrics("replacement_");
        result["replacement_rss_kib"] = memoryKiB("VmRSS");
        measure(result,"close_ms",[&]{data = spectral_container{};});
        result["closed_rss_kib"] = memoryKiB("VmRSS");
        result["peak_rss_kib"] = memoryKiB("VmHWM");
        std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
