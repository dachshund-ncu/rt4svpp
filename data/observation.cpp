#include "observation.h"

#include <iomanip>
#include <locale>
#include <sstream>

std::string Observation::properties() const
{
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::fixed << std::setprecision(6)
           << "FILE NAME = " << filename << '\n'
           << "OBJECT = " << source << '\n'
           << "EQUINOX = " << equinox << '\n'
           << "SRC_RA = " << rightAscension << '\n'
           << "SRC_DEC = " << declination << '\n'
           << "DATE-OBS = " << isoTime << '\n'
           << "FREQ = " << restFrequencyMHz << '\n'
           << "FRQ_BEG = " << frequencyBeginMHz << '\n'
           << "FRQ_END = " << frequencyEndMHz << '\n'
           << "FRQ_RANG = " << bandwidthMHz << '\n'
           << "VSYS = " << systemicVelocityKmPerSecond << '\n'
           << "DOPP_VSU = " << dopplerSunKmPerSecond << '\n'
           << "DOPP_VOB = " << dopplerObserverKmPerSecond << '\n'
           << "DOPP_VTO = " << dopplerTotalKmPerSecond << '\n'
           << "MOLECULE = " << molecule << '\n'
           << "AZ = " << azimuth << '\n'
           << "Z = " << zenithDistance << '\n'
           << "TSYS = " << systemTemperature << '\n'
           << "Intensity unit = " << (unitSummary().empty() ? "Undeclared" : unitSummary()) << '\n';
    if (unitDiagnostic().mixed())
        output << "LHC unit = " << displayUnit(Lhc) << '\n'
               << "RHC unit = " << displayUnit(Rhc) << '\n'
               << "Stokes I/V unit = " << displayUnit(StokesI) << '\n'
               << "Amplitude unit warning = " << unitDiagnostic().warning() << '\n';
    return output.str();
}
