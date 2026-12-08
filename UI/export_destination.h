#ifndef RT4SV_EXPORT_DESTINATION_H
#define RT4SV_EXPORT_DESTINATION_H
#include <optional>
#include <string>
#include <vector>

class QWidget;
class spectral_container;

bool automaticExportDestination();
std::optional<std::string> chooseExportPath(QWidget* parent, const std::string& defaultPath);
std::optional<std::vector<std::string>> chooseSpectrumDestinations(
    QWidget* parent, const spectral_container& data, const std::vector<int>& epochs);
#endif
