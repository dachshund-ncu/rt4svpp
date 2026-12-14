#include "sidelobe_diagnostic.h"
#include "data/observation.h"
#include "data/velocity_grid.h"
#include <QElapsedTimer>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace sidelobe {
namespace {
QString stringCard(const Observation& o,const char* key,int hdu=1)
{
    const auto* v=o.metadataValue(key,hdu);
    if(v)if(const auto* s=std::get_if<std::string>(v))return QString::fromStdString(*s);
    return {};
}
std::optional<double> numberCard(const Observation& o,const char* key,int hdu=1)
{
    const auto* v=o.metadataValue(key,hdu);
    if(v)if(const auto* n=std::get_if<double>(v);n && std::isfinite(*n))return *n;
    return {};
}
Frame declaredConvention(QString value,std::optional<double> equinox)
{
    value=value.simplified().toUpper();
    if(value=="ICRS")return Frame::Icrs;
    if(equinox && *equinox!=2000.)return Frame::Unknown;
    if(value=="J2000" || value=="CATALOGUE J2000")return Frame::CatalogueJ2000;
    if(value=="FK5 J2000" || value=="FK5")return Frame::Fk5J2000;
    return Frame::Unknown;
}

QString frameOrigin(FrameSource source)
{
    switch(source){
    case FrameSource::Observation:return "observation";
    case FrameSource::Assumed:return "assumed";
    case FrameSource::Selected:return "user-selected";
    case FrameSource::Unspecified:return "unspecified";
    }
    return {};
}

std::optional<double> coordinate(QString input,bool hours)
{
    static const QRegularExpression sexagesimal(
        R"(^([+-]?\d+)[hHdD:\s]+(\d+)[mM:'\s]+(\d+(?:\.\d*)?)[sS"\s]*$)");
    const auto match=sexagesimal.match(input.trimmed());
    if(!match.hasMatch())return {};
    const auto a=match.captured(1), b=match.captured(2), c=match.captured(3);
    const double m=b.toDouble(), s=c.toDouble();
    if(m>=60. || s>=60.)return {};
    const double result=(std::abs(a.toDouble())+m/60.+s/3600.)*(hours?15.:1.);
    return a.startsWith(u'-')?-result:result;
}
QJsonValue json(std::optional<double> v)
{
    return v && std::isfinite(*v)?QJsonValue(*v):QJsonValue(QJsonValue::Null);
}
QJsonValue position(const std::optional<Direction>& d)
{
    return d?QJsonValue(QJsonObject{{"ra_deg",d->raDeg},{"dec_deg",d->decDeg},{"frame",frameName(d->frame)}}):
             QJsonValue(QJsonValue::Null);
}
QJsonValue db(std::optional<double> v)
{
    if(v && *v==0.)return "-Infinity";
    return v?json(relativeDb(*v)):json({});
}
QString modeName(Scenario::Mode mode)
{
    if(mode==Scenario::OnMinusOff)return "user-confirmed linear ON minus OFF";
    if(mode==Scenario::SalsaFold)return "user-confirmed SALSA (phase 1 minus phase 2)/2";
    return "unverified";
}
QString region(const Features& features,double angle)
{
    const auto j=std::upper_bound(features.nulls.begin(),features.nulls.end(),angle);
    const auto i=std::distance(features.nulls.begin(),j);
    return i?QString("Sidelobe %1").arg(i):QString("Main beam");
}
}

QString text(std::string_view s) {return QString::fromLatin1(s.data(),qsizetype(s.size()));}

Target targetMetadata(const Observation& o)
{
    Target t;
    t.name=QString::fromStdString(o.source);t.path=QString::fromStdString(o.absolutePath);
    t.epoch=QString::fromStdString(o.isoTime);t.mjd=o.mjd;t.fileSize=o.fileSize;t.inMemoryEdits=o.dirty();
    t.originalRa=stringCard(o,"SRC_RA");t.originalDec=stringCard(o,"SRC_DEC");
    t.raDeg=coordinate(t.originalRa,true);t.decDeg=coordinate(t.originalDec,false);
    if(t.raDeg && t.decDeg && !Direction{*t.raDeg,*t.decDeg,Frame::Unknown}.valid()){
        t.raDeg.reset();t.decDeg.reset();
    }
    t.equinox=numberCard(o,"EQUINOX");
    if(!t.equinox)t.equinox=numberCard(o,"EQUINOX",0);
    for(const int hdu:{1,0}){
        auto equinox=numberCard(o,"EQUINOX",hdu);
        if(!equinox)equinox=t.equinox;
        for(const auto* key:{"RADESYS","RADECSYS"}){
            const auto value=stringCard(o,key,hdu).trimmed();
            if(value.isEmpty())continue;
            const auto convention=declaredConvention(value,equinox);
            t.frameDeclarations.push_back({QString::fromLatin1(key),value,hdu});
            if(!t.declaredFrame)t.declaredFrame=convention;
            else if(*t.declaredFrame!=convention)t.declaredFrame=Frame::Unknown;
        }
    }
    // A non-J2000 equinox is incompatible evidence even without a frame name.
    if(!t.declaredFrame && t.equinox && *t.equinox!=2000.)t.declaredFrame=Frame::Unknown;
    t.azimuth=numberCard(o,"AZ");t.zenith=numberCard(o,"Z");
    t.doppler=numberCard(o,"DOPP_VTO");t.scanType=stringCard(o,"SCAN_TYP");
    t.coordinateProvenance=o.format==ObservationFormat::Avr?"AVR record 2 source coordinates":"FITS HDU 2 SRC_RA / SRC_DEC";
    if(std::isfinite(o.restFrequencyMHz) && o.restFrequencyMHz>0.)t.restMHz=o.restFrequencyMHz;
    const auto first=numberCard(o,"FRQ_BEG"), last=numberCard(o,"FRQ_END");
    // AVR endpoints in Observation are synthetic display metadata, not measured tuning.
    if(o.format==ObservationFormat::Fits){
        const auto rest=numberCard(o,"RESTFRQ");
        if(rest && *rest>0.)t.fitsRestMHz=*rest/1.e6;
        t.conflictingRest=t.fitsRestMHz && t.restMHz && std::abs(*t.fitsRestMHz-*t.restMHz)>.05;
        if(first && last && *first>0. && *last>0.){
            t.frequencyLow=std::min(*first,*last);t.frequencyHigh=std::max(*first,*last);
        }
        const auto observing=numberCard(o,"OBSFREQ"), center=numberCard(o,"FRQ_MID");
        if(observing && *observing>0.){t.modelMHz=*observing/1.e6;t.frequencyProvenance="FITS OBSFREQ (Hz)";}
        else if(center && *center>0.){t.modelMHz=center;t.frequencyProvenance="FITS FRQ_MID (MHz)";}
        else if(t.frequencyLow){t.modelMHz=(*t.frequencyLow+*t.frequencyHigh)/2.;
            t.frequencyProvenance="Midpoint of FITS FRQ_BEG / FRQ_END (MHz)";}
        if(t.frequencyLow && t.modelMHz &&
           (*t.modelMHz<*t.frequencyLow || *t.modelMHz>*t.frequencyHigh))t.conflictingTuning=true;
    }
    const VelocityGrid grid(o.velocityKmPerSecond);
    if(grid.size()){
        t.velocityLow=grid.edge(0);
        t.velocityHigh=grid.edge(grid.size());
    }
    return t;
}

QString velocityAssessment(const Target& target,const Measurement& m)
{
    if(!target.velocityLow || !target.velocityHigh)return "Target native coverage unavailable";
    std::optional<double> lo=m.velocityLow, hi=m.velocityHigh;
    if(lo && hi && *lo>*hi)std::swap(lo,hi);
    if(!lo || !hi){lo=m.velocity;hi=m.velocity;}
    if(!lo || !hi)return "Catalogue velocity unavailable";
    // No target-versus-source tracking transformation is established.
    if(*hi<*target.velocityLow || *lo>*target.velocityHigh)return "Disjoint numerically · alignment unverified";
    return "Overlaps numerically · alignment unverified";
}

Diagnostic evaluate(Request request,std::shared_ptr<const Catalogue> catalogue,const std::function<bool()>& cancelled)
{
    Diagnostic result;
    result.request=std::move(request);result.catalogue=std::move(catalogue);
    const auto& r=result.request;
    result.incompatibleFrame=result.catalogue
        ? !result.catalogue->supportsFrame(r.transition,r.center.frame)
        : r.center.frame!=Frame::CatalogueJ2000;
    const auto stale=[&]{return cancelled && cancelled();};
    const auto selected=std::find_if(transitions().begin(),transitions().end(),
        [&](const auto& t){return text(t.id)==r.transition;});
    if(selected==transitions().end() || !(r.modelMHz>0.) || !std::isfinite(r.modelMHz)){
        result.status="Select a transition and enter an observing frequency in MHz.";
        return result;
    }
    QElapsedTimer timer;
    timer.start();
    const Beam beam(r.parameters,r.modelMHz);
    result.features=beam.features();
    result.maxArcmin=beam.maxAngle()*arcminutes;
    const double profileRadius=std::min(result.maxArcmin,std::max(r.radiusArcmin,
        result.features.fwhm?*result.features.fwhm*arcminutes:0.));
    const auto append=[&](double angle,double power){
        result.profileX.append(angle*arcminutes);result.profileY.append(power);
    };
    constexpr int samples=640;
    std::vector<Lobe> profile;
    for(int i=0;i<=samples;++i){
        if(stale())return result;
        const double theta=std::min(beam.maxAngle(),profileRadius*i/(samples*arcminutes));
        if(const auto power=beam.power(theta))profile.push_back({theta,*power});
    }
    for(double theta:result.features.nulls)if(theta*arcminutes<=profileRadius)profile.push_back({theta,0.});
    for(const auto peak:result.features.peaks)if(peak.theta*arcminutes<=profileRadius)profile.push_back(peak);
    for(const auto minimum:result.features.minima)if(minimum.theta*arcminutes<=profileRadius)profile.push_back(minimum);
    if(result.features.fwhm)profile.push_back({*result.features.fwhm/2.,.5});
    std::stable_sort(profile.begin(),profile.end(),[](auto a,auto b){return a.theta<b.theta;});
    for(const auto& p:profile)append(p.theta,p.power);
    result.beamMs=timer.nsecsElapsed()/1.e6;
    if(stale())return result;
    if(result.incompatibleFrame)return result;
    if(!r.center.valid()){
        result.status="Enter valid target right ascension and declination.";
        return result;
    }
    if(!result.catalogue){result.status="Import a local catalogue to find candidates.";return result;}
    if(r.target.conflictingRest || r.target.conflictingTuning){
        result.status="FITS rest frequency or tuning declarations conflict. Candidate compatibility is unavailable for this product.";
        return result;
    }
    if(r.target.restMHz && transitionAt(*r.target.restMHz)!=&*selected){
        result.status="Selected transition is incompatible with the loaded observation’s declared rest frequency.";
        return result;
    }
    if(!r.target.restMHz){
        result.status="Target rest frequency unavailable · selected transition is a user scenario.";
    }else if(!r.target.modelMHz){
        result.status="Recorded observing frequency unavailable · selected model frequency is a user scenario.";
    }
    timer.restart();
    const auto points=result.catalogue->nearby(r.transition,r.center,r.radiusArcmin/arcminutes);
    result.queryMs=timer.nsecsElapsed()/1.e6;
    timer.restart();
    if(r.scenario.offsetArcmin>0. && std::abs(r.center.decDeg)<90.)
        result.displaced=offset(r.center,r.scenario.offsetArcmin/arcminutes,r.scenario.positionAngleDeg*radians);
    QHash<QString,std::size_t> groups;
    for(const auto i:points){
        if(stale())return result;
        const auto& m=result.catalogue->measurement(i);
        const auto g=geometry(r.center,*m.direction);
        if(!g)continue;
        if(!groups.contains(m.objectId)){
            groups.insert(m.objectId,result.candidates.size());
            Candidate c;
            c.objectId=m.objectId;c.name=result.catalogue->object(m.objectId).name;
            c.positionRow=i;c.geometry=*g;
            result.candidates.push_back(std::move(c));
        }
        auto& c=result.candidates[groups.value(m.objectId)];
        if(m.id==r.references.value(m.objectId) && m.peakJy)c.reference=i;
        if(g->separation<c.geometry.separation){c.geometry=*g;c.positionRow=i;}
    }
    for(auto& c:result.candidates){
        if(stale())return result;
        if(c.reference){
            c.positionRow=*c.reference;
            c.geometry=*geometry(r.center,*result.catalogue->measurement(c.positionRow).direction);
        }
        const auto& m=result.catalogue->measurement(c.positionRow);
        c.velocityStatus=velocityAssessment(r.target,m);
        c.power=beam.power(c.geometry.separation);
        c.region=c.power?region(result.features,c.geometry.separation):"Beyond model domain";
        if(c.reference && c.power)c.apparentJy=*m.peakJy**c.power;
        if(result.displaced)if(const auto g=geometry(*result.displaced,*m.direction))c.offsetPower=beam.power(g->separation);
        if(r.scenario.errorEnabled)c.pointingRange=beam.pointingRange(c.geometry.separation,
            r.scenario.errorArcmin/arcminutes,result.features);
        if(r.scenario.mode==Scenario::OnMinusOff && r.scenario.off){
            if(const auto g=geometry(*r.scenario.off,*m.direction))c.offPower=beam.power(g->separation);
            if(c.reference && c.power && c.offPower)c.differentialJy=*m.peakJy*(*c.power-*c.offPower);
        }
    }
    std::stable_sort(result.candidates.begin(),result.candidates.end(),[](const auto& a,const auto& b){
        if(a.apparentJy!=b.apparentJy)return a.apparentJy>b.apparentJy;
        return a.geometry.separation<b.geometry.separation;
    });
    result.candidateMs=timer.nsecsElapsed()/1.e6;
    return result;
}

QJsonObject report(const Diagnostic& result)
{
    const auto& r=result.request;
    const auto& t=r.target;
    QJsonArray peaks,nulls,minima,candidates,frameDeclarations;
    for(const auto& declaration:t.frameDeclarations)frameDeclarations.append(QJsonObject{
        {"keyword",declaration.keyword},{"value",declaration.value},{"fits_hdu",declaration.hdu+1}});
    const auto frameValue=[](bool include,Frame frame){
        return include && frame!=Frame::Unknown?QJsonValue(frameName(frame)):QJsonValue(QJsonValue::Null);
    };
    for(const auto p:result.features.peaks)peaks.append(QJsonObject{{"radius_arcmin",p.theta*arcminutes},{"power",p.power},{"db",db(p.power)}});
    for(const auto n:result.features.nulls)nulls.append(n*arcminutes);
    for(const auto m:result.features.minima)minima.append(QJsonObject{{"radius_arcmin",m.theta*arcminutes},{"power",m.power}});
    double rest=0.;
    for(const auto& item:transitions())if(text(item.id)==r.transition)rest=item.restMHz;
    if(result.catalogue)for(const auto& c:result.candidates){
        const auto object=result.catalogue->object(c.objectId);
        QJsonArray history;
        for(auto i:result.catalogue->history(r.transition,c.objectId)){
            const auto& m=result.catalogue->measurement(i);
            auto record=measurementJson(m);
            const auto ref=result.catalogue->reference(m.reference);
            record.insert("bibcode",ref.bibcode);
            record.insert("publication_title",ref.title);
            history.append(record);
        }
        candidates.append(QJsonObject{{"object_id",c.objectId},{"source",c.name},{"aliases",QJsonArray::fromStringList(object.aliases)},
            {"geometry_measurement",result.catalogue->measurement(c.positionRow).id},
            {"reference_measurement",c.reference?QJsonValue(result.catalogue->measurement(*c.reference).id):QJsonValue(QJsonValue::Null)},
            {"separation_arcmin",c.geometry.separation*arcminutes},
            {"position_angle_east_of_north_deg",c.geometry.positionAngle?json(*c.geometry.positionAngle/radians):json({})},
            {"region",c.region},{"nominal_power",json(c.power)},{"attenuation_db",db(c.power)},
            {"conditional_apparent_jy",json(c.apparentJy)},{"velocity_assessment",c.velocityStatus},
            {"offset_power",json(c.offsetPower)},
            {"conditional_offset_jy",c.reference && c.offsetPower?json(*result.catalogue->measurement(*c.reference).peakJy**c.offsetPower):json({})},{"off_power",json(c.offPower)},{"conditional_on_minus_off_jy",json(c.differentialJy)},
            {"pointing_min_power",c.pointingRange?json(c.pointingRange->minimum):json({})},
            {"pointing_max_power",c.pointingRange?json(c.pointingRange->maximum):json({})},{"original_measurements",history}});
    }
    return {{"schema",1},{"diagnostic","theoretical point-source coupling"},{"status",result.status},
        {"target",QJsonObject{{"designation",t.name},{"path",t.path},{"utc",t.epoch},{"mjd",t.mjd},{"file_size_bytes",qint64(t.fileSize)},
             {"in_memory_edits",t.inMemoryEdits},
             {"raw_ra",t.originalRa},{"raw_dec",t.originalDec},{"equinox_declaration",json(t.equinox)},
             {"coordinate_provenance",t.coordinateProvenance},{"explicit_coordinate_override",r.editedCoordinates},
             {"coordinate_frame_declarations",frameDeclarations},
             {"declared_coordinate_frame",frameValue(t.declaredFrame.has_value(),t.declaredFrame.value_or(Frame::Unknown))},
             {"coordinate_frame_source",frameOrigin(r.frameSource)},
             {"assumed_coordinate_frame",frameValue(r.frameSource==FrameSource::Assumed,r.center.frame)},
             {"selected_coordinate_frame",frameValue(r.frameSource==FrameSource::Selected,r.center.frame)},
             {"coordinate_frame_compatible",!result.incompatibleFrame},
             {"coordinates_used",position(r.center)},{"azimuth_deg",json(t.azimuth)},{"zenith_deg",json(t.zenith)},
             {"declared_doppler_kms",json(t.doppler)},{"scan_type_declaration",t.scanType},
             {"native_velocity_low_kms",json(t.velocityLow)},{"native_velocity_high_kms",json(t.velocityHigh)},
             {"decoder_rest_mhz",json(t.restMHz)},{"fits_restfrq_mhz",json(t.fitsRestMHz)},
             {"conflicting_rest_frequency",t.conflictingRest},{"conflicting_tuning",t.conflictingTuning},{"recorded_model_frequency_mhz",json(t.modelMHz)},
             {"frequency_provenance",t.frequencyProvenance},{"frequency_low_mhz",json(t.frequencyLow)},
             {"frequency_high_mhz",json(t.frequencyHigh)}}},
        {"transition",r.transition},{"reference_rest_mhz",rest},{"model_frequency_mhz",r.modelMHz},
        {"explicit_frequency_override",r.editedFrequency},{"search_radius_arcmin",r.radiusArcmin},
        {"catalogue",QJsonObject{{"schema",1},{"sha256",result.catalogue?result.catalogue->hash():QString{}},
             {"files",result.catalogue?result.catalogue->provenance():QJsonArray{}},
             {"attribution","MaserDB and original publications, https://maserdb.net/acknowledgement.html"}}},
        {"beam",QJsonObject{{"id",text(modelId)},{"diameter_m",r.parameters.diameterM},{"obstruction_diameter_ratio",r.parameters.obstructionRatio},
             {"quadratic_amplitude_taper",r.parameters.taper},{"max_radius_arcmin",result.maxArcmin},
             {"fwhm_arcmin",result.features.fwhm?json(*result.features.fwhm*arcminutes):json({})},
             {"nulls_arcmin",nulls},{"sidelobe_peaks",peaks},{"nonzero_minima",minima},{"display_only_floor_db",-80}}},
        {"scenario",QJsonObject{{"mode",modeName(r.scenario.mode)},{"offset_arcmin",r.scenario.offsetArcmin},
             {"offset_east_of_north_deg",r.scenario.positionAngleDeg},{"offset_position",position(result.displaced)},
             {"radial_bound_arcmin",r.scenario.errorEnabled?json(r.scenario.errorArcmin):json({})},
             {"off_coordinates",position(r.scenario.off)},{"frequency_switch_throw_mhz",r.scenario.mode==Scenario::SalsaFold?json(r.scenario.switchThrowMHz):json({})}}},
        {"limitations",QJsonArray{"Ideal axisymmetric aperture and shared theoretical taper; empirical, asymmetric and far sidelobes are unavailable.",
             "Source coordinates and user scenarios do not establish measured pointing.",
             "Historical measurements are variable; estimates are conditional and assume point-source coupling.",
             "Catalogue, local and target recorded velocities are separate; direction-dependent alignment is unverified.",
             "Search is bounded by the selected radius and catalogue coverage."}},{"candidates",candidates}};
}

QByteArray candidateCsv(const Diagnostic& d,char separator)
{
    QString out;
    const auto row=[&](const QStringList& items){
        QStringList quoted;
        for(auto item:items){item.replace(u'"',"\"\"");quoted.append(u'"'+item+u'"');}
        out+=quoted.join(QLatin1Char(separator))+u'\n';
    };
    const auto n=[](std::optional<double> v){return v?QString::number(*v,'g',17):QString{};};
    row({"object","name","transition","separation_arcmin","pa_deg_east_of_north","power","db","region",
         "reference_peak_jy","conditional_apparent_jy","reference_epoch","catalogue_velocity_kms","velocity_assessment",
         "geometry_measurement","reference_measurement","publication_ref","offset_power","radial_min_power",
         "radial_max_power","off_power","conditional_on_minus_off_jy","coordinate_frame_source",
         "declared_coordinate_frame","assumed_coordinate_frame","selected_coordinate_frame"});
    const auto& r=d.request;
    const auto declared=r.target.declaredFrame?frameName(*r.target.declaredFrame):QString{};
    const auto assumed=r.frameSource==FrameSource::Assumed?frameName(r.center.frame):QString{};
    const auto selected=r.frameSource==FrameSource::Selected?frameName(r.center.frame):QString{};
    if(d.catalogue)for(const auto& c:d.candidates){
        const auto& m=d.catalogue->measurement(c.positionRow);
        row({c.objectId,c.name,d.request.transition,n(c.geometry.separation*arcminutes),
             c.geometry.positionAngle?n(*c.geometry.positionAngle/radians):QString{},n(c.power),
             c.power?n(relativeDb(*c.power)):QString{},c.region,c.reference?n(m.peakJy):QString{},n(c.apparentJy),
             c.reference?m.epochText:QString{},n(m.velocity),c.velocityStatus,m.id,c.reference?m.id:QString{},m.reference,
             n(c.offsetPower),c.pointingRange?n(c.pointingRange->minimum):QString{},c.pointingRange?n(c.pointingRange->maximum):QString{},
             n(c.offPower),n(c.differentialJy),frameOrigin(r.frameSource),declared,assumed,selected});
    }
    return out.toUtf8();
}
}
