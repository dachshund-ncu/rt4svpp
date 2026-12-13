#ifndef RT4SV_SIDELOBE_DIAGNOSTIC_H
#define RT4SV_SIDELOBE_DIAGNOSTIC_H

#include "maser_catalogue.h"
#include <QVector>
#include <functional>
#include <cstdint>

struct Observation;
namespace sidelobe {

struct FrameDeclaration {
    QString keyword, value;
    int hdu;
};

enum class FrameSource { Unspecified, Observation, Assumed, Selected };

struct Target {
    QString name, path, epoch, originalRa, originalDec, coordinateProvenance, frequencyProvenance, scanType;
    double mjd=0.;
    std::uintmax_t fileSize=0;
    bool inMemoryEdits=false;
    std::optional<double> raDeg, decDeg, equinox, restMHz, fitsRestMHz, modelMHz, frequencyLow, frequencyHigh, velocityLow, velocityHigh;
    std::optional<double> azimuth, zenith, doppler;
    std::vector<FrameDeclaration> frameDeclarations;
    std::optional<Frame> declaredFrame;
    bool conflictingRest=false, conflictingTuning=false;
};
Target targetMetadata(const Observation&);
QString velocityAssessment(const Target&,const Measurement&);

struct Scenario {
    double offsetArcmin=0., positionAngleDeg=0., errorArcmin=0., switchThrowMHz=0.;
    bool errorEnabled=false;
    enum Mode { Undeclared, OnMinusOff, SalsaFold } mode=Undeclared;
    std::optional<Direction> off;
};

struct Request {
    Target target;
    Direction center{0.,0.,Frame::Unknown};
    QString transition;
    double modelMHz=0., radiusArcmin=5.;
    FrameSource frameSource=FrameSource::Unspecified;
    bool editedCoordinates=false, editedFrequency=false;
    BeamParameters parameters;
    Scenario scenario;
    QHash<QString,QString> references;
};
struct Candidate {
    QString objectId, name, velocityStatus, region;
    std::size_t positionRow=0;
    std::optional<std::size_t> reference;
    Geometry geometry{};
    std::optional<double> power, apparentJy, offsetPower, offPower, differentialJy;
    std::optional<ResponseRange> pointingRange;
};
struct Diagnostic {
    Request request;
    std::shared_ptr<const Catalogue> catalogue;
    Features features;
    double maxArcmin=0.;
    QVector<double> profileX, profileY;
    std::optional<Direction> displaced;
    std::vector<Candidate> candidates;
    QString status;
    bool incompatibleFrame=false;
    double beamMs=0., queryMs=0., candidateMs=0.;
};
Diagnostic evaluate(Request request,std::shared_ptr<const Catalogue> catalogue,
                    const std::function<bool()>& cancelled={});
QJsonObject report(const Diagnostic&);
QByteArray candidateCsv(const Diagnostic&,char separator);
QString text(std::string_view);

}
#endif
