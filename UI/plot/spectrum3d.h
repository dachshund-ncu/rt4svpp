#ifndef RT4SV_PLOT_SPECTRUM3D_H
#define RT4SV_PLOT_SPECTRUM3D_H

#include "data/spectrum_mesh.h"
#include <QMatrix4x4>
#include <QPointF>
#include <QSize>
#include <QString>

class QPainter;
#include <memory>
#include <optional>

namespace rt4plot {
struct Scene;
struct Viewport;
struct SpectrumCamera {
    enum class Projection { Orthographic, Perspective };
    Projection projection = Projection::Orthographic;
    double azimuth = -41., elevation = 28., zoom = 1.;
    QPointF pan;
    double velocity = 1., time = .88, amplitude = .58, exaggeration = 1.;
    QMatrix4x4 matrix(double aspect) const;
};
struct Spectrum3DView {
    std::shared_ptr<const spectrum3d::Mesh> mesh, selection;
    spectrum3d::Domain bounds;
    SpectrumCamera camera;
    bool wireframe = false;
    bool curves = true;
    bool moving = false;
    struct Gap { float first, last; };
    std::vector<Gap> gaps;
    QString amplitudeLabel;
};

void paintSpectrumSoftware(QPainter&, const Scene&, const Viewport&, std::size_t scratch,
                           double* projectionMs = nullptr);
void paintSpectrumAxes(QPainter&, const Scene&, const Viewport&);
std::optional<spectrum3d::NativePoint> pickSpectrum(const Spectrum3DView&, QSize logical, QPointF);
} // namespace rt4plot
#endif
