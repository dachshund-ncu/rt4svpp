#include "maser_catalogue.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sidelobe {
namespace {
constexpr int schema=1;
constexpr std::size_t maxFiles=16;
constexpr qsizetype maxInputBytes=32*1024*1024, maxSnapshotBytes=46*1024*1024;
void fail(const QString& message) {throw std::runtime_error(message.toStdString());}

QString digest(const QByteArray& bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
}

void checkpoint(const Catalogue::Cancel& cancel)
{
    if(cancel && cancel())fail("Catalogue operation cancelled.");
}

struct SnapshotInput {
    std::vector<CatalogueInput> files;
    QString hash, revision;
};

SnapshotInput readSnapshot(const QString& path,const Catalogue::Cancel& cancel)
{
    checkpoint(cancel);
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly) || file.size()>maxSnapshotBytes)
        fail("Could not open bounded local catalogue: "+path);
    const auto payload=file.read(maxSnapshotBytes+1);
    if(file.error()!=QFile::NoError || payload.size()>maxSnapshotBytes)
        fail("Could not read bounded local catalogue: "+path);
    const auto document=QJsonDocument::fromJson(payload).object();
    const auto files=document.value("files").toArray();
    if(document.value("schema").toInt()!=schema || !document.value("files").isArray() ||
        files.size()>qsizetype(maxFiles))fail("Unsupported catalogue snapshot.");
    SnapshotInput snapshot;
    snapshot.hash=document.value("snapshot_sha256").toString();
    snapshot.revision=digest(payload);
    qsizetype remaining=maxInputBytes;
    for(const auto& value:files){
        checkpoint(cancel);
        const auto data=value.toObject();
        auto bytes=QByteArray::fromBase64(data.value("data").toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
        if(bytes.isEmpty() || digest(bytes)!=data.value("sha256").toString())fail("Catalogue source digest mismatch.");
        remaining-=bytes.size();
        if(remaining<0)fail("Catalogue inputs exceed the 32 MiB snapshot limit.");
        snapshot.files.push_back({data.value("name").toString(),data.value("url").toString(),
            data.value("retrieved_date").toString(),data.value("version").toString(),std::move(bytes),
            data.value("original_path").toString()});
    }
    return snapshot;
}

QByteArray readSource(const QString& path)
{
    QFile file(path);
    if(path.isEmpty() || !file.open(QIODevice::ReadOnly))
        fail("Catalogue source is unavailable: "+path);
    if(file.size()>maxInputBytes)fail("Catalogue inputs exceed the 32 MiB snapshot limit.");
    auto bytes=file.read(maxInputBytes+1);
    if(file.error()!=QFile::NoError)fail("Could not read catalogue source: "+path);
    if(bytes.size()>maxInputBytes)fail("Catalogue inputs exceed the 32 MiB snapshot limit.");
    return bytes;
}

void lockSnapshot(QLockFile& lock,const QString& path)
{
    if(!QDir().mkpath(QFileInfo(path).absolutePath()))fail("Could not create the local catalogue directory.");
    if(!lock.tryLock(0))fail("Could not lock the catalogue snapshot. Check the directory or try again.");
}

bool split(const QString& line,QStringList& fields)
{
    fields.clear();
    QString field;
    bool quoted=false, closed=false;
    for(qsizetype i=0;i<line.size();++i) {
        const auto c=line[i];
        if(quoted && c==u'"'){
            if(i+1<line.size() && line[i+1]==u'"'){field+=c;++i;}
            else {quoted=false;closed=true;}
        }else if(!quoted && c==u','){
            fields.append(field.trimmed());
            field.clear();
            closed=false;
        }else if(!quoted && c==u'"' && field.isEmpty() && !closed)quoted=true;
        else if(closed && !c.isSpace())return false;
        else if(!closed)field+=c;
    }
    if(quoted)return false;
    fields.append(field.trimmed());
    return true;
}

std::optional<double> number(const QString& value)
{
    bool valid=false;
    const double n=value.toDouble(&valid);
    if(valid && std::isfinite(n))return n;
    return {};
}

std::optional<double> measured(const QString& text)
{
    // One reported value with an optional parenthesized uncertainty.
    static const QRegularExpression single(R"(^([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)(?:\s*\([\d.]+\))?$)");
    return number(single.match(text).captured(1));
}

Frame frame(QString text)
{
    text=text.trimmed().toUpper();
    if(text=="J2000" || text=="CATALOGUE J2000")return Frame::CatalogueJ2000;
    if(text=="ICRS")return Frame::Icrs;
    if(text=="FK5 J2000")return Frame::Fk5J2000;
    return Frame::Unknown;
}

std::optional<Direction> coordinate(const QString& ra,const QString& dec,Frame reference)
{
    const auto a=number(ra),b=number(dec);
    if(!a || !b)return {};
    const Direction d{*a,*b,reference};
    return d.valid()?std::optional<Direction>(d):std::nullopt;
}

QDate date(const QString& text)
{
    auto d=QDate::fromString(text,Qt::ISODate);
    if(!d.isValid() && text.size()>10 && text[10]==u'T')d=QDate::fromString(text.left(10),Qt::ISODate);
    for(const auto& mask:{QStringLiteral("yyyy MMM d"),QStringLiteral("yyyy MMMM d")})
        if(!d.isValid())d=QLocale::c().toDate(text,mask);
    return d;
}

QJsonValue value(std::optional<double> v)
{
    return v?QJsonValue(*v):QJsonValue(QJsonValue::Null);
}
QJsonValue position(const std::optional<Direction>& d)
{
    return d?QJsonValue(QJsonObject{{"ra_deg",d->raDeg},{"dec_deg",d->decDeg},{"frame",frameName(d->frame)}})
            :QJsonValue(QJsonValue::Null);
}
QString defaultSource(const QStringList& header)
{
    if(header.contains("grpv")){
        const auto molecule=header.contains("peak_num_all")?"H2O":"MET2";
        return QString("https://maserdb.net/download.pl?action=download&entire=true&molecule=%1").arg(molecule);
    }
    if(header.contains("group_name")){
        const auto molecule=header.contains("peak_22")?"h2o":"met2";
        return QString("https://maserdb.net/objects.pl?step=get_objects&%1_obs=1&download=1").arg(molecule);
    }
    return {};
}
}

QString frameName(Frame f)
{
    switch(f){
    case Frame::CatalogueJ2000:return "Catalogue J2000";
    case Frame::Icrs:return "ICRS";
    case Frame::Fk5J2000:return "FK5 J2000";
    case Frame::Unknown:return "Undeclared";
    }
    return {};
}

QJsonObject measurementJson(const Measurement& m)
{
    QJsonArray rows;
    for(auto line:m.sourceRows)rows.append(qint64(line));
    return {{"id",m.id},{"object",m.objectId},{"catalogue_group",m.originalGroup},{"source",m.source},{"alias",m.alias},
        {"transition",m.transition},{"reference_rest_mhz",m.restMHz},{"declared_rest_mhz",value(m.declaredRestMHz)},{"catalogue_ref",m.reference},{"telescope",m.telescope},
        {"epoch_original",m.epochText},{"date",m.date.isValid()?QJsonValue(m.date.toString(Qt::ISODate)):QJsonValue(QJsonValue::Null)},
        {"emission_or_catalogue_position",position(m.direction)},{"position_source",m.positionSource},{"catalogue_pointing",position(m.pointing)},
        {"frame_original",m.frameText},{"coordinate_epoch",m.coordinateEpoch},{"position_accuracy_arcsec",value(m.accuracyArcsec)},
        {"angular_resolution_arcsec",value(m.beamArcsec)},{"detected",m.detected},{"thermal",m.thermal},
        {"measurement_type",m.type==MeasurementType::SingleDish?"single dish":m.type==MeasurementType::Interferometric?"interferometric":"undeclared"},
        {"peak_original",m.rawPeak},{"peak_numeric",value(m.peak)},{"original_amplitude_unit",m.unit},{"compatible_peak_jy",value(m.peakJy)},
        {"integrated_original_unit_kms",value(m.integrated)},{"velocity_kms",value(m.velocity)},{"velocity_low_kms",value(m.velocityLow)},
        {"velocity_high_kms",value(m.velocityHigh)},{"velocity_frame",m.velocityFrame},{"velocity_convention",m.velocityConvention},
        {"file_sha256",m.fileHash},{"original_lines",rows}};
}

std::shared_ptr<Catalogue> Catalogue::parse(std::vector<CatalogueInput>& inputs,const Cancel& cancel)
{
    if(inputs.size()>maxFiles)fail("The snapshot can contain at most 16 catalogue CSV files.");
    qsizetype bytes=0;
    for(const auto& input:inputs)bytes+=input.csv.size();
    if(bytes>maxInputBytes)fail("Catalogue inputs exceed the 32 MiB snapshot limit.");
    auto result=std::make_shared<Catalogue>();
    result->sources_.resize(inputs.size());
    constexpr std::size_t maxRows=200000,maxMeasurements=120000;
    constexpr qsizetype maxLineBytes=64*1024;
    QHash<QString,std::size_t> unique;
    QStringList inputHashes;
    std::vector<std::pair<QString,std::size_t>> ordered;
    for(std::size_t i=0;i<inputs.size();++i){
        checkpoint(cancel);
        ordered.emplace_back(digest(inputs[i].csv),i);
    }
    std::sort(ordered.begin(),ordered.end());
    for(const auto& [fileHash,i]:ordered) {
        auto& input=inputs[i];
        if(!input.retrievedDate.isEmpty() && !QDate::fromString(input.retrievedDate,Qt::ISODate).isValid())
            fail("The optional catalogue retrieval date must use YYYY-MM-DD.");
        inputHashes.append(fileHash);
        qsizetype start=0,lineNumber=0;
        QStringList header, fields;
        QHash<QString,qsizetype> columns;
        CatalogueStats counts;
        std::size_t invalidUnits=0, repairedTuples=0, supported=0, unavailablePositions=0, coarseGroups=0;
        bool observations=false, objects=false, refs=false, maserdb=false, documentedJ2000=false;
        QJsonArray rejectedLines;
        QSet<QString> supportedTransitions;
        const auto reject=[&](const char* reason){
            ++counts.rejected;
            if(rejectedLines.size()<30)rejectedLines.append(QJsonObject{{"line",lineNumber},{"reason",reason}});
        };
        while(start<input.csv.size()) {
            if(lineNumber%256==0)checkpoint(cancel);
            auto end=input.csv.indexOf('\n',start);
            if(end<0)end=input.csv.size();
            if(end-start>maxLineBytes)fail(input.name+" contains a CSV line larger than 64 KiB.");
            if(result->stats_.rows+counts.rows>=maxRows)fail("Catalogue inputs exceed 200,000 source rows.");
            auto line=QString::fromUtf8(input.csv.constData()+start,end-start).trimmed();
            start=end+1;
            ++lineNumber;
            if(lineNumber==1 && line.startsWith(QChar(0xfeff)))line.remove(0,1);
            if(line.isEmpty())continue;
            if(header.isEmpty()){
                if(!split(line,header))fail(input.name+" has an invalid CSV header.");
                while(!header.isEmpty() && header.back().isEmpty())header.removeLast();
                for(qsizetype i=0;i<header.size();++i)if(!columns.contains(header[i]))columns.insert(header[i],i);
                observations=columns.contains("detected") && columns.contains("source_name") &&
                    columns.contains("ra") && columns.contains("dec") && columns.contains("units") &&
                    (columns.contains("line") || columns.contains("transition_id"));
                objects=columns.contains("group_name") && columns.contains("source_name") &&
                    columns.contains("ra") && columns.contains("dec");
                refs=columns.contains("ref") && columns.contains("bibcode") && columns.contains("title");
                maserdb=observations && columns.contains("grpv") && columns.contains("radec_interf");
                if(!observations && !objects && !refs)fail(input.name+" does not have a supported catalogue CSV schema.");
                if(input.url.isEmpty())input.url=defaultSource(header);
                continue;
            }
            if(!split(line,fields)) {++counts.rows;reject("invalid CSV quotes");continue;}
            if(maserdb && lineNumber==2 && fields.value(columns.value("ra")).contains("J2000") &&
               fields.value(columns.value("dec")).contains("J2000")){
                documentedJ2000=true;
                continue;
            }
            ++counts.rows;
            if(line.endsWith(u',') && fields.size()>header.size())fields.removeLast();
            const auto tuple=columns.value("radec_interf",-1);
            // The public exporter emits this calculated pair without CSV quotes.
            if(maserdb && fields.size()==header.size()+1 && fields.value(tuple).startsWith(u'(') &&
               fields.value(tuple+1).endsWith(u')')){
                fields[tuple]+=','+fields[tuple+1];
                fields.removeAt(tuple+1);
                ++repairedTuples;
            }
            if(fields.size()!=header.size()){reject("unexpected field count");continue;}
            const auto get=[&](const char* key){return fields.value(columns.value(QLatin1String(key),-1));};
            if(!maserdb && !objects){
                const auto declaration=[&](QString& target,QString value){
                    if(!value.isEmpty() && !target.isEmpty() && target!=value)
                        fail(input.name+" has conflicting catalogue provenance declarations.");
                    if(target.isEmpty())target=std::move(value);
                };
                declaration(input.url,get("source_url"));
                declaration(input.version,get("catalogue_version"));
                declaration(input.retrievedDate,get("retrieved_date"));
                if(!input.retrievedDate.isEmpty() && !QDate::fromString(input.retrievedDate,Qt::ISODate).isValid())
                    fail(input.name+" has an invalid retrieval date.");
            }
            if(refs){
                if(get("ref").isEmpty() || get("bibcode").isEmpty()){reject("missing, invalid or conflicting identity/status");continue;}
                const Reference ref{get("title"),get("bibcode")};
                const auto existing=result->references_.constFind(get("ref"));
                if(existing!=result->references_.cend() && existing->bibcode!=ref.bibcode){reject("missing, invalid or conflicting identity/status");continue;}
                result->references_.insert(get("ref"),ref);
                ++counts.accepted;
                continue;
            }
            if(objects){
                const auto key=get("group_name");
                if(key.isEmpty()){reject("missing, invalid or conflicting identity/status");continue;}
                auto& item=result->objects_[key];
                item.identity=key;
                if(item.name.isEmpty())item.name=get("source_name");
                if(!item.position)item.position=coordinate(get("ra"),get("dec"),Frame::CatalogueJ2000);
                if(!get("source_name").isEmpty() && !item.aliases.contains(get("source_name")))item.aliases+=get("source_name");
                ++counts.accepted;
                continue;
            }
            const auto status=get("detected");
            if(status!="0" && status!="1"){reject("missing, invalid or conflicting identity/status");continue;}
            const auto transitionCode=get("transition_id"), lineCode=get("line");
            const Transition* transition=nullptr;
            for(const auto& t:transitions()) {
                const auto code=QString::fromLatin1(t.catalogueLine.data(),qsizetype(t.catalogueLine.size()));
                if((!transitionCode.isEmpty() && transitionCode==QString::fromLatin1(t.id.data(),qsizetype(t.id.size()))) ||
                    (transitionCode.isEmpty() && lineCode==code))transition=&t;
            }
            if(!transition){++counts.ignored;continue;}
            if(get("source_name").isEmpty()){reject("missing, invalid or conflicting identity/status");continue;}
            Measurement m;
            const auto fieldHash=QString::fromLatin1(QCryptographicHash::hash(line.toUtf8(),QCryptographicHash::Sha256).toHex());
            const QString identity=fileHash+':'+fieldHash;
            const auto prior=unique.constFind(identity);
            if(prior!=unique.cend()){
                auto& measurement=result->measurements_[prior.value()];
                measurement.sourceRows.push_back(std::size_t(lineNumber));
                supportedTransitions.insert(measurement.transition);
                ++counts.duplicates;
                ++supported;
                continue;
            }
            unique.insert(identity,result->measurements_.size());
            m.id=identity;m.fileHash=fileHash;m.sourceRows.push_back(std::size_t(lineNumber));
            m.source=get("source_name");m.alias=get("other_name");
            m.transition=QString::fromLatin1(transition->id.data(),qsizetype(transition->id.size()));
            m.restMHz=transition->restMHz;
            m.declaredRestMHz=number(get("rest_frequency_mhz"));
            m.objectId=get("grpv");
            m.originalGroup=m.objectId.isEmpty()?get("grp"):m.objectId;
            if(m.objectId.isEmpty())m.objectId=get("object_id");
            if(m.objectId.isEmpty()){
                // The rounded group alone cannot distinguish nearby physical sites.
                m.objectId=m.originalGroup+':'+m.source+'@'+get("ra")+','+get("dec");
                if(!m.originalGroup.isEmpty())++coarseGroups;
            }
            m.reference=get("ref");m.telescope=get("telescope_ref");
            const auto configuration=get("telescope_conf");
            if(!configuration.isEmpty())m.telescope+=" "+configuration;
            m.epochText=get("date_txt");m.date=date(m.epochText);
            m.frameText=documentedJ2000?"J2000":get("frame");m.coordinateEpoch=get("coordinate_epoch");
            m.velocityFrame=get("velocity_frame");m.velocityConvention=get("velocity_convention");
            const auto coordinateFrame=frame(m.frameText);
            m.pointing=coordinate(get("ra"),get("dec"),coordinateFrame);
            m.direction=coordinate(get("interf_ra"),get("interf_dec"),coordinateFrame);
            if(m.direction)m.positionSource="interf_ra/interf_dec";
            else if(m.pointing){m.direction=m.pointing;m.positionSource="ra/dec";}
            if(!m.direction || coordinateFrame==Frame::Unknown)++unavailablePositions;
            if(m.declaredRestMHz && transitionAt(*m.declaredRestMHz)!=transition){
                unique.remove(identity);
                reject("declared rest frequency conflicts with transition identifier");
                continue;
            }
            m.accuracyArcsec=number(get("accuracy_arcsec"));
            m.beamArcsec=number(get("beam"));
            if(m.beamArcsec && *m.beamArcsec<=0.)m.beamArcsec.reset();
            m.velocity=measured(get("vpeak"));m.velocityLow=measured(get("vlow"));m.velocityHigh=measured(get("vup"));
            m.rawPeak=get("peak");m.peak=measured(m.rawPeak);m.unit=get("units");m.integrated=measured(get("int"));
            m.detected=status=="1";m.thermal=get("thermal")=="1";
            const auto instrument=get("is_interf");
            if(instrument=="0")m.type=MeasurementType::SingleDish;
            if(instrument=="1")m.type=MeasurementType::Interferometric;
            // Keep unknown/legacy unit codes and peak ranges for inspection.
            // A conflicting mJy flag cannot establish a calibrated Jy value.
            if(m.detected && !m.thermal && m.type==MeasurementType::SingleDish && m.peak && *m.peak>0.){
                if(m.unit=="Jy" && get("mjy_flag")!="1")m.peakJy=m.peak;
                else if(m.unit=="mJy")m.peakJy=*m.peak/1000.;
                else if(m.unit!="K")++invalidUnits;
            }
            auto& object=result->objects_[m.objectId];
            object.identity=m.objectId;
            if(object.name.isEmpty())object.name=m.source;
            for(const auto& alias:{m.source,m.alias})if(!alias.isEmpty() && !object.aliases.contains(alias))object.aliases+=alias;
            result->history_[m.transition+"|"+m.objectId].push_back(result->measurements_.size());
            if(m.detected && !m.thermal && m.direction && m.direction->frame!=Frame::Unknown)
                result->index_[m.transition].push_back(result->measurements_.size());
            if(result->measurements_.size()>=maxMeasurements)fail("Catalogue inputs exceed 120,000 distinct measurements.");
            result->measurements_.push_back(std::move(m));
            supportedTransitions.insert(result->measurements_.back().transition);
            ++supported;
            ++counts.accepted;
        }
        if(header.isEmpty() || (observations && !supported))
            fail(input.name+" contains no usable supported observations.");
        QStringList transitionIds;
        for(const auto& transition:transitions()){
            const auto id=QString::fromLatin1(transition.id.data(),qsizetype(transition.id.size()));
            if(supportedTransitions.contains(id))transitionIds.append(id);
        }
        using Type=CatalogueSource::Type;
        const auto type=refs?Type::Bibliography:objects?Type::GroupedObjects:
            maserdb?Type::MaserDbObservations:Type::SupplementaryObservations;
        result->sources_[i]={input.name,input.originalPath,input.url,input.retrievedDate,input.version,
                             fileHash,type,std::move(transitionIds),counts,result->provenance_.size()};
        result->stats_.rows+=counts.rows;result->stats_.accepted+=counts.accepted;
        result->stats_.rejected+=counts.rejected;result->stats_.ignored+=counts.ignored;result->stats_.duplicates+=counts.duplicates;
        result->provenance_.append(QJsonObject{{"file",input.name},{"url",input.url},{"retrieved_date",input.retrievedDate},
            {"version",input.version},{"sha256",fileHash},{"rows",qint64(counts.rows)},{"accepted",qint64(counts.accepted)},
            {"rejected",qint64(counts.rejected)},{"out_of_scope",qint64(counts.ignored)},{"duplicates",qint64(counts.duplicates)},
            {"rejected_line_examples",rejectedLines},{"unusable_peak_units",qint64(invalidUnits)},{"repaired_trailing_pairs",qint64(repairedTuples)},{"unavailable_or_unframed_positions",qint64(unavailablePositions)},
            {"ambiguous_coarse_groups_kept_separate",qint64(coarseGroups)}});
    }
    for(auto& indices:result->index_)
        std::stable_sort(indices.begin(),indices.end(),[&](auto a,auto b){
            return result->measurements_[a].direction->decDeg<result->measurements_[b].direction->decDeg;
        });
    result->hash_=digest(QByteArray::number(schema)+'\n'+inputHashes.join('\n').toLatin1());
    return result;
}

void Catalogue::save(const std::vector<CatalogueInput>& inputs,const QString& path,const Cancel& cancel)
{
    QJsonArray files;
    for(std::size_t i=0;i<inputs.size();++i){
        checkpoint(cancel);
        const auto& input=inputs[i];
        files.append(QJsonObject{{"name",input.name},{"url",input.url},{"retrieved_date",input.retrievedDate},
            {"version",input.version},{"sha256",sources_[i].sha256},{"original_path",input.originalPath},
            {"data",QString::fromLatin1(input.csv.toBase64())}});
    }
    const auto payload=QJsonDocument(QJsonObject{{"schema",schema},{"snapshot_sha256",hash_},{"files",files}})
        .toJson(QJsonDocument::Compact);
    if(payload.size()>maxSnapshotBytes)fail("Catalogue inputs exceed the serialized snapshot limit.");
    snapshotRevision_=digest(payload);

    checkpoint(cancel);
    QSaveFile out(path);
    if(!out.open(QIODevice::WriteOnly) || out.write(payload)!=payload.size())
        fail("Could not save catalogue snapshot. "+out.errorString());
    checkpoint(cancel);
    if(!out.commit())fail("Could not save catalogue snapshot. "+out.errorString());
}

std::shared_ptr<const Catalogue> Catalogue::import(std::vector<CatalogueInput> inputs,const QString& destination,
                                                  const QString& expectedHash,const Cancel& cancel)
{
    auto parsed=parse(inputs,cancel);
    if(!expectedHash.isEmpty() && parsed->hash()!=expectedHash)
        fail("The original catalogue files have changed.");
    if(!destination.isEmpty()){
        QLockFile lock(destination+".lock");
        lockSnapshot(lock,destination);
        parsed->save(inputs,destination,cancel);
    }
    return parsed;
}

std::shared_ptr<const Catalogue> Catalogue::open(const QString& path,const QStringList& legacyPaths,
                                                const QString& legacyHash,const Cancel& cancel)
{
    auto snapshot=readSnapshot(path,cancel);
    if(!legacyHash.isEmpty() && snapshot.hash==legacyHash && legacyPaths.size()==qsizetype(snapshot.files.size())){
        for(std::size_t i=0;i<snapshot.files.size();++i){
            auto& input=snapshot.files[i];
            const auto& legacyPath=legacyPaths[qsizetype(i)];
            if(input.originalPath.isEmpty() && QFileInfo(legacyPath).fileName()==input.name)
                input.originalPath=legacyPath;
        }
    }
    auto parsed=parse(snapshot.files,cancel);
    if(parsed->hash()!=snapshot.hash)fail("Catalogue snapshot digest mismatch.");
    parsed->snapshotRevision_=std::move(snapshot.revision);
    checkpoint(cancel);
    return parsed;
}

CatalogueUpdate Catalogue::update(std::shared_ptr<const Catalogue> current,const QString& destination,
                                  const CatalogueEdit& edit,const Cancel& cancel)
{
    if(edit.paths.size()>qsizetype(maxFiles))fail("Select at most 16 catalogue CSV files at a time.");
    if(edit.selected && (!current || *edit.selected>=current->sources().size() || edit.paths.size()>1))
        fail("Select a single imported catalogue to remove or replace.");

    QLockFile lock(destination+".lock");
    lockSnapshot(lock,destination);
    std::vector<CatalogueInput> inputs;
    if(current){
        auto saved=readSnapshot(destination,cancel);
        if(saved.revision!=current->snapshotRevision_)
            fail("The local catalogue changed. Reload the snapshot before making another edit.");
        inputs=std::move(saved.files);
        for(std::size_t i=0;i<inputs.size();++i)
            inputs[i].originalPath=current->sources_[i].originalPath;
    }else if(QFile::exists(destination)){
        fail("Open the existing catalogue snapshot before making changes.");
    }

    QSet<QString> hashes;
    qsizetype inputBytes=0;
    for(std::size_t i=0;i<inputs.size();++i){
        if(edit.selected==i)continue;
        hashes.insert(current->sources_[i].sha256);
        inputBytes+=inputs[i].csv.size();
    }
    if(edit.selected)inputs.erase(inputs.begin()+*edit.selected);
    CatalogueUpdate result{current,{}};
    bool changed=edit.selected.has_value();
    for(const auto& path:edit.paths){
        checkpoint(cancel);
        const QFileInfo original(path);
        auto bytes=readSource(original.absoluteFilePath());
        const auto hash=digest(bytes);
        if(hashes.contains(hash)){
            if(edit.selected)fail("The replacement is identical to another imported catalogue.");
            result.duplicates.append(original.fileName());
            continue;
        }
        if(inputs.size()>=maxFiles)fail("The snapshot can contain at most 16 catalogue CSV files.");
        inputBytes+=bytes.size();
        if(inputBytes>maxInputBytes)fail("Catalogue inputs exceed the 32 MiB snapshot limit.");
        hashes.insert(hash);
        auto position=edit.selected?inputs.begin()+*edit.selected:inputs.end();
        inputs.insert(position,{original.fileName(),{},edit.retrievedDate,edit.version,std::move(bytes),original.absoluteFilePath()});
        changed=true;
    }
    checkpoint(cancel);
    if(changed){
        auto parsed=parse(inputs,cancel);
        parsed->save(inputs,destination,cancel);
        result.catalogue=std::move(parsed);
    }
    return result;
}

std::shared_ptr<const Catalogue> Catalogue::reload(const std::vector<CatalogueSource>& sources,
    const QString& destination,const QString& expectedHash,const Cancel& cancel)
{
    if(sources.size()>maxFiles)fail("The snapshot can contain at most 16 catalogue CSV files.");
    QLockFile lock(destination+".lock");
    lockSnapshot(lock,destination);
    if(QFile::exists(destination))return open(destination,{}, {},cancel);
    std::vector<CatalogueInput> inputs;
    qsizetype remaining=maxInputBytes;
    for(const auto& source:sources){
        checkpoint(cancel);
        if(source.originalPath.isEmpty())fail("The original path was not recorded for "+source.name+".");
        auto bytes=readSource(source.originalPath);
        remaining-=bytes.size();
        if(remaining<0)fail("Catalogue inputs exceed the 32 MiB snapshot limit.");
        if(!source.sha256.isEmpty() && digest(bytes)!=source.sha256)
            fail("The original catalogue files have changed. Use Manage catalogues to replace the affected file.");
        inputs.push_back({source.name,source.url,source.retrievedDate,source.version,std::move(bytes),source.originalPath});
    }
    auto parsed=parse(inputs,cancel);
    if(parsed->hash()!=expectedHash)
        fail("The original catalogue files have changed. Use Manage catalogues to replace the affected file.");
    parsed->save(inputs,destination,cancel);
    return parsed;
}

const std::vector<std::size_t>& Catalogue::history(const QString& transition,const QString& object) const
{
    static const std::vector<std::size_t> empty;
    const auto found=history_.constFind(transition+"|"+object);
    return found==history_.cend()?empty:found.value();
}

bool Catalogue::supportsFrame(const QString& transition,Frame frame) const
{
    const auto found=index_.constFind(transition);
    if(found==index_.cend())return frame==Frame::CatalogueJ2000;
    return std::any_of(found->cbegin(),found->cend(),[&](auto index){
        return measurements_[index].direction->frame==frame;
    });
}

std::vector<std::size_t> Catalogue::nearby(const QString& transition,Direction target,double radius) const
{
    std::vector<std::size_t> result;
    if(!target.valid() || !(radius>=0. && radius<=pi))return result;
    const auto found=index_.constFind(transition);
    if(found==index_.cend())return result;
    const auto& indices=found.value();
    const auto first=std::lower_bound(indices.begin(),indices.end(),target.decDeg-radius/radians-1.e-12,
        [&](auto i,double dec){return measurements_[i].direction->decDeg<dec;});
    for(auto it=first;it!=indices.end();++it){
        const auto& direction=*measurements_[*it].direction;
        if(direction.decDeg>target.decDeg+radius/radians+1.e-12)break;
        const auto g=geometry(target,direction);
        if(g && g->separation<=std::nextafter(radius,INFINITY))result.push_back(*it);
    }
    return result;
}
}
