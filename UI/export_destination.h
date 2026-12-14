#ifndef RT4SV_EXPORT_DESTINATION_H
#define RT4SV_EXPORT_DESTINATION_H
#include <optional>
#include <string>
#include <vector>
#include <functional>
#include <QString>

class QWidget;
class spectral_container;

bool automaticExportDestination();
std::optional<std::string> chooseExportPath(QWidget* parent, const std::string& defaultPath);
std::optional<std::vector<std::string>> chooseSpectrumDestinations(
    QWidget* parent, const spectral_container& data, const std::vector<int>& epochs);

struct ExportProduct {
    QString label;
    std::string suggestedPath;
};

std::optional<std::vector<std::string>> chooseGroupedExportPaths(
    QWidget* parent, const QString& title, const std::vector<ExportProduct>& products);
bool writeGroupedExports(QWidget* parent, const std::vector<std::string>& paths,
                         const std::function<void(std::size_t, const std::string&)>& write);
void showExportComplete(QWidget* parent, const std::vector<std::string>& paths);
#endif
