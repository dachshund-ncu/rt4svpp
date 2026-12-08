#ifndef RT4SV_SCIENTIFIC_COLOR_MAP_H
#define RT4SV_SCIENTIFIC_COLOR_MAP_H

#include "libs/qcustomplot.h"
#include "data/spectral_container.h"
#include "data/velocity_grid.h"

// QCPColorMap is used only for its native palette/color-scale contract.
// The regular matrix and full-size map image are not used.
class ScientificColorMap final : public QCPColorMap
{
public:
    ScientificColorMap(QCPAxis* key, QCPAxis* value, const spectral_container* dataset);
    void prepareGeometry();
    void clearGeometry();
    void setSamples(Polarization pol, bool normalized);
    void invalidateSamples() { mMapImageInvalidated = true; statisticsValid_ = false; }
    bool ascendingVelocity() const { return ascending_; }
    const std::vector<double>& timeCenters() const { return times_; }
    const std::vector<double>& velocityCenters() const { return velocities_; }
    const std::vector<double>& timeEdges() const { return timeEdges_; }
    const std::vector<double>& velocityEdges() const { return velocityEdges_; }
    QCPRange temporalCellRange(std::size_t epoch) const;
    QCPRange fullTimeRange() const;
    QCPRange fullVelocityRange() const;
    std::size_t rowForChannel(std::size_t channel) const;
    std::size_t channelForRow(std::size_t row) const;
    int epochAt(double time) const;
    int channelAt(double velocity) const { return channelAt(0,velocity); }
    int channelAt(std::size_t epoch, double velocity) const;
    QCPRange nativeCellRange(std::size_t epoch, std::size_t channel) const;
    bool homogeneous() const { return homogeneous_; }
    std::size_t geometryBytes() const {
        return sizeof(double)*(times_.capacity()+timeEdges_.capacity()+velocities_.capacity()+velocityEdges_.capacity()) +
            sizeof(std::size_t)*(representatives_.capacity()+epochCells_.capacity());
    }
    const QImage& viewportRaster() const { return mMapImage; }
    double sample(std::size_t epoch, std::size_t channel) const;
    QCPRange visibleColorRange(const QCPRange& times, const QCPRange& velocities,
                               bool logarithmic) const;
    QCPRange getKeyRange(bool& found, QCP::SignDomain domain = QCP::sdBoth) const override;
    QCPRange getValueRange(bool& found, QCP::SignDomain domain = QCP::sdBoth,
                          const QCPRange& keys = {}) const override;

    static std::vector<double> edges(const std::vector<double>& centers);
    static int bin(const std::vector<double>& edges, double coordinate);

protected:
    void draw(QCPPainter* painter) override;

private:
    const spectral_container* dataset_;
    bool ascending_ = true, normalized_ = false, homogeneous_ = true;
    QCPRange unionVelocity_;
    Polarization pol_ = StokesI;
    std::vector<double> times_, velocities_, timeEdges_, velocityEdges_;
    std::vector<std::size_t> representatives_, epochCells_;
    QCPRange renderedX_, renderedY_;
    QSize renderedSize_;
    mutable bool statisticsValid_ = false, hasFiniteSamples_ = false;
    mutable QCPRange statisticsX_, statisticsY_;
    mutable double noiseFloor_ = 0, percentile_ = 0;
};
#endif
