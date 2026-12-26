// Feed synthetic FITS paths from rt4-docs/docs/rt4-054/scripts/compare.py.
#include "data/observation_io.h"
#include "data/spectral_container.h"
#include <iomanip>
#include <iostream>

int main()
{
    std::vector<Observation> rows;
    std::string path;
    while (std::getline(std::cin, path))
        rows.push_back(observation_io::read(path));
    spectral_container data(std::move(rows));
    std::cout << std::setprecision(17);
    for (std::size_t i = 0; i < data.size(); ++i) {
        const auto& row = data.observation(i);
        std::cout << row.isoTime << ',' << row.mjd << ',' << row.decimalYear << '\n';
    }
    data.setExportFormat(spectral_container::ExportFormat::Csv, ',');
    data.averageOverVelocity4Pols(538, 538, true, "desktop.csv");
    data.integrate4Pols(1205, 1252, true, "integral.csv");
    data.saveDynamicSpectrumToFile(1, data.size(), 537, 539, true, "dynamic.csv");
    data.exportRmsData("rms.csv");
    data.exportTsysData("tsys.csv");
}
