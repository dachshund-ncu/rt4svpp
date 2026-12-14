#ifndef RT4SV_MASER_CATALOGUE_H
#define RT4SV_MASER_CATALOGUE_H

#include "data/sidelobe_analysis.h"
#include <QByteArray>
#include <QDate>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace sidelobe {
struct CatalogueInput {
    QString name, url, retrievedDate, version;
    QByteArray csv;
    QString originalPath={};
};
struct MaserObject {
    QString identity, name;
    QStringList aliases;
    std::optional<Direction> position;
};
struct Reference { QString title, bibcode; };
enum class MeasurementType { Unknown, SingleDish, Interferometric };
struct Measurement {
    QString id, objectId, originalGroup, source, alias, transition, reference, telescope, epochText, rawPeak, unit;
    QString frameText, coordinateEpoch, velocityFrame, velocityConvention;
    QString fileHash, positionSource;
    double restMHz=0.;
    std::vector<std::size_t> sourceRows;
    std::optional<Direction> direction, pointing;
    std::optional<double> declaredRestMHz, peak, peakJy, integrated, velocity, velocityLow, velocityHigh, beamArcsec, accuracyArcsec;
    MeasurementType type=MeasurementType::Unknown;
    QDate date;
    bool detected=false, thermal=false;
};
struct CatalogueStats {
    std::size_t rows=0, accepted=0, rejected=0, ignored=0, duplicates=0;
};
struct CatalogueSource {
    enum class Type { MaserDbObservations, SupplementaryObservations, GroupedObjects, Bibliography };
    QString name, originalPath, url, retrievedDate, version, sha256;
    Type type;
    QStringList transitions;
    CatalogueStats stats;
    qsizetype provenanceIndex=0;
};
struct CatalogueEdit {
    QStringList paths;
    QString retrievedDate, version;
    std::optional<std::size_t> selected;
};
class Catalogue;
struct CatalogueUpdate {
    std::shared_ptr<const Catalogue> catalogue;
    QStringList duplicates;
};
class Catalogue {
public:
    using Cancel = std::function<bool()>;
    static std::shared_ptr<const Catalogue> import(std::vector<CatalogueInput>, const QString& destination,
                                                   const QString& expectedHash={}, const Cancel& cancel={});
    static std::shared_ptr<const Catalogue> open(const QString& path, const QStringList& legacyPaths={},
                                                const QString& legacyHash={}, const Cancel& cancel={});
    static CatalogueUpdate update(std::shared_ptr<const Catalogue>, const QString& destination,
                                  const CatalogueEdit&, const Cancel& cancel={});
    static std::shared_ptr<const Catalogue> reload(const std::vector<CatalogueSource>&,
        const QString& destination, const QString& expectedHash, const Cancel& cancel={});
    bool supportsFrame(const QString& transition, Frame) const;
    std::vector<std::size_t> nearby(const QString& transition, Direction target, double radius) const;
    const std::vector<std::size_t>& history(const QString& transition, const QString& object) const;
    const Measurement& measurement(std::size_t i) const {return measurements_.at(i);}
    std::size_t size() const {return measurements_.size();}
    MaserObject object(const QString& key) const {return objects_.value(key);}
    Reference reference(const QString& id) const {return references_.value(id);}
    const QString& hash() const {return hash_;}
    const QJsonArray& provenance() const {return provenance_;}
    const CatalogueStats& stats() const {return stats_;}
    const std::vector<CatalogueSource>& sources() const {return sources_;}
private:
    static std::shared_ptr<Catalogue> parse(std::vector<CatalogueInput>&, const Cancel&);
    void save(const std::vector<CatalogueInput>&, const QString& path, const Cancel&);
    std::vector<CatalogueSource> sources_;
    std::vector<Measurement> measurements_;
    QHash<QString,MaserObject> objects_;
    QHash<QString,Reference> references_;
    QHash<QString,std::vector<std::size_t>> index_, history_;
    QJsonArray provenance_;
    QString hash_, snapshotRevision_;
    CatalogueStats stats_;
};
QString frameName(Frame);
QJsonObject measurementJson(const Measurement&);
}
#endif
