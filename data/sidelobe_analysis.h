#ifndef RT4SV_SIDELOBE_ANALYSIS_H
#define RT4SV_SIDELOBE_ANALYSIS_H

#include <optional>
#include <string_view>
#include <vector>

namespace sidelobe {
inline constexpr double pi = 3.1415926535897932384626433832795;
inline constexpr double radians = pi/180.;
inline constexpr double arcminutes = 60./radians;
inline constexpr double speedOfLight = 299792458.;

struct Transition {
    std::string_view id, label, catalogueLine;
    double restMHz;
};
const std::vector<Transition>& transitions();
const Transition* transitionAt(double declaredRestMHz);

enum class Frame { Unknown, CatalogueJ2000, Icrs, Fk5J2000 };
struct Direction {
    double raDeg, decDeg;
    Frame frame;
    bool valid() const;
};
struct Geometry {
    double separation;
    std::optional<double> positionAngle;
};
std::optional<Geometry> geometry(Direction center, Direction source);
Direction offset(Direction center, double radius, double positionAngle);

struct BeamParameters {
    double diameterM = 32., obstructionRatio = .1, taper = .75;
};
struct Lobe { double theta, power; };
struct Features {
    std::optional<double> fwhm;
    std::vector<double> nulls;
    std::vector<Lobe> peaks, minima;
};
struct ResponseRange { double minimum, maximum; };
inline constexpr std::string_view modelId = "rt4-annular-quadratic-gl48-v1";

class Beam {
public:
    Beam(BeamParameters parameters, double frequencyMHz);
    double maxAngle() const;
    double field(double x) const;
    double handbookField(double x) const;
    std::optional<double> power(double theta) const;
    Features features() const;
    std::optional<ResponseRange> pointingRange(double nominal, double radius, const Features& features) const;
private:
    double angle(double x) const;
    double derivative(double x) const;
    BeamParameters parameters_;
    double factor_;
    std::vector<Lobe> quadrature_;
};
double relativeDb(double power);
}
#endif
