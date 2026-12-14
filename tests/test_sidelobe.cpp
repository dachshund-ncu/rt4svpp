#include "interface/sidelobe_diagnostic.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtCore/QDebug>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <iostream>

using namespace sidelobe;
namespace {
int checks=0;
void check(bool condition,const char* description)
{
    if(!condition)throw std::runtime_error(description);
    ++checks;
}
void close(double actual,double expected,double tolerance,const char* description)
{
    if(std::abs(actual-expected)>tolerance || !std::isfinite(actual)){
        std::cerr << description << " " << actual << " vs " << expected << " tolerance " << tolerance << "\n";
        check(false,description);
    }
    ++checks;
}
const auto frame=Frame::CatalogueJ2000;
const auto id=QStringLiteral("ch3oh-6668");
const QByteArray headings="detected,source_name,other_name,object_id,transition_id,ra,dec,frame,interf_ra,interf_dec,peak,"
    "units,is_interf,beam,telescope_ref,ref,date_txt,vlow,vup,vpeak,velocity_frame,velocity_convention\n";
const QByteArray rows=
    "1,near,Alias N,N,ch3oh-6668,0,0,J2000,,,1,Jy,0,40,A,R,2017-01-01,4,5,4.5,LSRK,radio\n"
    "1,near,Alias N,N,ch3oh-6668,0,0,J2000,,,1,Jy,0,40,A,R,2017-01-01,4,5,4.5,LSRK,radio\n"
    "0,near,Alias N,N,ch3oh-6668,0,0,J2000,,,0.2,Jy,0,40,A,R,2018-01-01,,,,,\n"
    "1,far,Alias F,F,ch3oh-6668,0.12,0,J2000,,,10000,Jy,0,40,A,R,2019-01-01,20,25,24,LSRK,radio\n"
    "1,far,Alias F,F,ch3oh-12178,0.12,0,J2000,0.5,0,500,mJy,0,40,A,R,2019-01-01,,,,,\n"
    "1,unknown,Alias F,U,ch3oh-6668,0.1,0,J2000,,,70,unverified,0,40,A,R,2019-01-01,,,,,\n"
    "1,unpositioned,,X,ch3oh-6668,,,J2000,,,5,Jy,0,40,A,R,,,,,,\n"
    "1,component,,C,ch3oh-6668,0.11,0,ICRS,,,10000,Jy,1,40,A,R,,,,,,\n"
    "1,other,,O,h2o-22235,0,0,J2000,,,10000,Jy,0,40,A,R,,,,,,\n"
    "can't write data\n";
const QByteArray bibliography="ref,bibcode,title\nR,2020Ref,Reference title\n";

void model()
{
    const Beam airy({32.,0.,0.},6668.5192), annular({32.,.31,0.},6668.5192), rt({},6668.5192);
    const auto j1=[](double x){
#ifdef _WIN32
        return _j1(x);
#else
        return std::cyl_bessel_j(1.,x);
#endif
    };
    for(int k=1;k<=400;++k){
        const double x=k/10.;
        close(airy.field(x),2.*j1(x)/x,2.e-14,"Airy");
        close(annular.field(x),2.*(j1(x)-.31*j1(.31*x))/(x*(1.-.31*.31)),2.e-14,"uniform annulus");
    }
    for(const auto& item:transitions()){
        const Beam b({},item.restMHz);
        const double factor=pi*32.*item.restMHz*1.e6/speedOfLight;
        const auto angle=[&](double x){return std::asin(x/factor);};
        const auto f=b.features();
        check(f.fwhm && f.nulls.size()==8 && f.peaks.size()>=7,"features through x=40");
        close(*b.power(0.),1.,0.,"boresight");
        close(*f.fwhm,2.*angle(1.8010157262688977),2.e-13,"half power and frequency scaling");
        close(f.nulls[0],angle(4.464799328974428),2.e-13,"first exact null");
        check(*b.power(f.nulls[0])<1.e-28,"deep null");
        close(f.peaks[0].power,.00774809313069661,2.e-12,"first sidelobe level");
        const auto p=b.pointingRange(angle(5.45),angle(1.05),f);
        check(p && p->minimum==0.,"interior null");
        close(p->maximum,f.peaks[0].power,2.e-12,"interior peak");
        const auto shallow=b.pointingRange(angle(21.5),angle(.7),f);
        check(shallow && shallow->minimum>0.,"nonzero interior minimum");
        close(shallow->minimum,2.588747619744087e-6,2.e-13,"nonzero interior extremum");
        check(!b.power(1.),"forward model domain");
    }
    close(rt.field(1.8070561123),.7053716154638959,2.e-12,"exact at handbook half power");
    close(rt.handbookField(1.8070561123),std::sqrt(.5),2.e-11,"handbook II.1 half power");
    close(rt.field(40.),.0030801288710404382,2.e-11,"high x quadrature");
}
void astrometry()
{
    const auto wrap=geometry({359.999,0,frame},{.001,0,frame});
    check(bool(wrap),"RA wrap");
    close(wrap->separation,.002*radians,1.e-15,"wrapped separation");
    close(*wrap->positionAngle,pi/2.,1.e-15,"east PA");
    const auto closePair=geometry({15,45,frame},{15.000000001,45,frame});
    close(closePair->separation,1.234134149955e-11,4.e-17,"small separation");
    const auto high=geometry({0,89.999,frame},{180,89.999,frame});
    close(high->separation,.002*radians,4.e-15,"high declination");
    const auto pole=geometry({0,90.,frame},{35,88.,frame});
    close(pole->separation,2.*radians,1.e-15,"pole");
    check(!pole->positionAngle && !geometry({5,5,frame},{5,5,frame})->positionAngle,"undefined PA");
    check(!geometry({5,5,frame},{5,5,Frame::Icrs}),"incompatible frame");
    const auto north=offset({24.,35.,frame},.01,0.);
    close(north.raDeg,24.,1.e-13,"north offset RA");
    close(north.decDeg,35.+.01/radians,1.e-13,"north offset Dec");
}
void catalogue()
{
    QTemporaryDir directory;
    const auto path=directory.filePath("snapshot");
    std::vector<CatalogueInput> files{{"synthetic.csv","file:synthetic","2026-12-13","synthetic",headings+rows},
                                     {"refs.csv",{}, {},{},bibliography}};
    const auto c=Catalogue::import(files,path);
    check(c->stats().duplicates==1 && c->stats().rejected==1,"duplicates and malformed data");
    check(c->history(id,"N").size()==2,"nondetection retained");
    check(c->object("F").aliases.contains("Alias F") && c->object("U").aliases.contains("Alias F"),"shared alias retained separately");
    check(c->reference("R").bibcode=="2020Ref","bibliographic metadata");
    check(c->measurement(c->history(id,"N").front()).sourceRows.size()==2,"original line identities");
    check(!c->measurement(c->history(id,"U").front()).peakJy,"unknown units");
    check(!c->measurement(c->history(id,"X").front()).direction,"missing coordinates");
    check(c->measurement(c->history("ch3oh-12178","F").front()).direction->raDeg==.5,"different transition position");
    check(c->measurement(c->history("ch3oh-12178","F").front()).peakJy==.5,"declared mJy conversion");
    check(c->nearby(id,{0,0,frame},.12*radians).size()==3,"inclusive search radius");
    check(c->nearby(id,{0,0,frame},.11999*radians).size()==2,"excluded beyond search radius");
    check(Catalogue::open(path)->hash()==c->hash(),"offline snapshot");
    bool rejected=false;
    try{Catalogue::import({{"bad",{}, {},{},"bad\n"}},path);}
    catch(const std::runtime_error&){rejected=true;}
    check(rejected && Catalogue::open(path)->hash()==c->hash(),"transaction rollback");
    std::reverse(files.begin(),files.end());
    check(Catalogue::import(files,{})->hash()==c->hash(),"deterministic snapshot identity");
    Request request;
    request.target.restMHz=6668.5192;request.target.modelMHz=6668.;
    request.target.velocityLow=2.;request.target.velocityHigh=10.;
    request.transition=id;request.modelMHz=6668.;request.radiusArcmin=12.;request.center={0.,0.,frame};
    auto d=evaluate(request,c);
    check(d.candidates.size()==3 && !d.candidates[0].apparentJy,"references are opt-in");
    for(const auto& candidate:d.candidates)
        request.references.insert(candidate.objectId,c->measurement(candidate.positionRow).id);
    request.scenario.off=Direction{.12,0.,frame};
    d=evaluate(request,c);
    check(d.candidates.front().objectId=="F" && d.candidates.front().apparentJy>d.candidates[1].apparentJy,"far bright source ranks higher");
    check(!d.candidates.front().offPower && !d.candidates.front().differentialJy,"unconfirmed OFF disabled");
    check(d.candidates.front().velocityStatus.contains("Disjoint") && d.candidates.front().velocityStatus.contains("unverified"),"velocity distinction");
    request.scenario.mode=Scenario::OnMinusOff;
    d=evaluate(request,c);
    close(*d.candidates.front().offPower,1.,1.e-15,"OFF boresight");
    check(*d.candidates.front().differentialJy<0.,"conditional signed OFF");
    check(report(d)["candidates"].toArray().size()==3 && candidateCsv(d,';').contains("conditional_apparent_jy"),"exports");
    request.transition="ch3oh-12178";
    check(evaluate(request,c).candidates.empty(),"declared rest frequency prevents cross-transition analysis");
    request.transition=id;request.target.conflictingRest=true;
    check(evaluate(request,c).candidates.empty(),"conflicting FITS declarations");
    request.target.conflictingRest=false;request.scenario.switchThrowMHz=2.;request.scenario.mode=Scenario::SalsaFold;
    check(!evaluate(request,c).candidates.front().offPower,"frequency-switch scenario stays separate");
}
void catalogueManagement()
{
    QTemporaryDir directory;
    check(directory.isValid(),"temporary catalogue directory");
    const auto write=[&](const QString& name,const QByteArray& bytes){
        const auto path=directory.filePath(name);
        QFile file(path);
        check(file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size(),"write catalogue fixture");
        return path;
    };
    const auto read=[](const QString& path){
        QFile file(path);
        check(file.open(QIODevice::ReadOnly),"read snapshot fixture");
        return file.readAll();
    };
    const auto rejects=[](const auto& operation){
        try{operation();}
        catch(const std::runtime_error&){return true;}
        return false;
    };
    const auto snapshot=directory.filePath("local.json");
    const auto methanolBytes=headings+rows.left(rows.indexOf("1,other,"));
    const auto methanol=write("methanol.csv",methanolBytes);
    const auto legacy=Catalogue::import({{"methanol.csv","file:met","2026-01-03","met-v1",methanolBytes}},snapshot);
    auto legacyDocument=QJsonDocument::fromJson(read(snapshot)).object();
    auto legacyFiles=legacyDocument["files"].toArray();
    auto oldFile=legacyFiles[0].toObject();
    oldFile.remove("original_path");
    legacyFiles[0]=oldFile;
    legacyDocument["files"]=legacyFiles;
    write("local.json",QJsonDocument(legacyDocument).toJson(QJsonDocument::Compact));
    check(QFile::remove(methanol),"external original can disappear");
    auto current=Catalogue::open(snapshot,{methanol},legacy->hash());
    check(current->size()==legacy->size() && current->hash()==legacy->hash() &&
          current->sources().front().originalPath==methanol &&
          current->sources().front().retrievedDate=="2026-01-03","E.7 snapshot and settings load offline");

    const QByteArray header="detected,source_name,object_id,transition_id,ra,dec,frame,units,ref\n";
    const auto waterBytes=header+"1,water,W,h2o-22235,0,0,J2000,Jy,WATER\n";
    const auto water=write("water.csv",waterBytes);
    current=Catalogue::update(current,snapshot,{{water},"2026-02-05","water-v2",{}}).catalogue;
    const auto waterHash=current->sources()[1].sha256;
    check(QFile::remove(water),"second external original can disappear");
    current=Catalogue::open(snapshot);
    check(current->sources().size()==2 && current->sources()[0].originalPath==methanol &&
          current->sources()[1].originalPath==water && current->sources()[1].version=="water-v2",
          "managed snapshot retains per-file provenance");
    check(current->nearby("h2o-22235",{0,0,frame},.01).size()==1 &&
          current->measurement(current->history("h2o-22235","W").front()).fileHash==waterHash,"water query and source identity");

    const auto copy=write("renamed-water.csv",waterBytes);
    const auto prior=read(snapshot);
    const auto duplicate=Catalogue::update(current,snapshot,{{copy},{},{},{}});
    check(duplicate.catalogue==current && duplicate.duplicates==QStringList{"renamed-water.csv"} &&
          read(snapshot)==prior,"duplicate file is skipped without rewriting");
    const auto other=write("supplement.csv",header+"1,near,N,ch3oh-6668,0,0,J2000,Jy,OTHER\n");
    const auto bad=write("bad.csv","bad heading\n");
    check(rejects([&]{Catalogue::update(current,snapshot,{{other,bad},{},{},{}});}) &&
          read(snapshot)==prior,"invalid member aborts a multi-file add");
    const auto trial=write("trial.json",prior);
    int totalCheckpoints=0, checkpoints=0;
    Catalogue::update(current,trial,{{other},{},{},{}},[&]{++totalCheckpoints; return false;});
    check(totalCheckpoints>0 &&
          rejects([&]{Catalogue::update(current,snapshot,{{other},{},{},{}},
              [&]{return ++checkpoints==totalCheckpoints;});}) &&
          read(snapshot)==prior,"cancelled reconstruction preserves snapshot bytes");

    const auto beforeChange=current;
    current=Catalogue::update(current,snapshot,{{copy,other},{},{},{}}).catalogue;
    check(current->sources().size()==3 && current->history(id,"N").size()==3,"coincident same-transition measurements kept");
    check(rejects([&]{Catalogue::update(beforeChange,snapshot,{{},{},{},0});}),"stale snapshot edit rejected");
    check(rejects([&]{Catalogue::update(current,snapshot,{{copy},{},{},0});}),"replacement matching a different source rejected");

    const auto newWater=write("updated-water.csv",header+"1,new water,Z,h2o-22235,0,0,J2000,Jy,NEW\n");
    current=Catalogue::update(current,snapshot,{{newWater},"2026-03-07","updated",1}).catalogue;
    check(current->history("h2o-22235","W").empty() &&
          current->history("h2o-22235","Z").size()==1 && current->sources()[1].version=="updated",
          "only selected water source replaced");
    check(current->history(id,"N").size()==3 && current->sources()[0].sha256==legacy->sources()[0].sha256,
          "replacement preserves both methanol sources");
    current=Catalogue::update(current,snapshot,{{},{},{},0}).catalogue;
    check(current->sources().size()==2 && current->history(id,"N").size()==1 &&
          current->sources()[0].originalPath==newWater,"only selected methanol file removed");

    QStringList extras;
    for(int i=0;i<14;++i)
        extras.append(write(QString("references-%1.csv").arg(i),QByteArray("ref,bibcode,title\nR")+
            QByteArray::number(i)+",Bib,Title\n"));
    current=Catalogue::update(current,snapshot,{extras,{},{},{}}).catalogue;
    const auto limit=read(snapshot);
    check(current->sources().size()==16 &&
          rejects([&]{Catalogue::update(current,snapshot,{{other,bad},{},{},{}});}) &&
          read(snapshot)==limit,"file limit keeps the full accepted snapshot");

    current=Catalogue::update(current,snapshot,{{},{},{},1}).catalogue;
    current=Catalogue::update(current,snapshot,{{},{},{},0}).catalogue;
    check(current->size()==0 && Catalogue::open(snapshot)->sources().size()==14,"bibliography remains without observations");
    while(!current->sources().empty())current=Catalogue::update(current,snapshot,{{},{},{},0}).catalogue;
    check(Catalogue::open(snapshot)->sources().empty(),"removing the last catalogue persists an empty snapshot");
}

void real(QStringList paths)
{
    std::vector<CatalogueInput> inputs;
    for(const auto& path:paths){
        QFile file(path);
        if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("real CSV missing");
        inputs.push_back({QFileInfo(file).fileName(),{},"2026-12-13",{},file.readAll()});
    }
    QTemporaryDir directory;
    const auto path=directory.filePath("catalogue.json");
    QElapsedTimer clock;
    clock.start();
    const auto catalogue=Catalogue::import(std::move(inputs),path);
    const double importMs=clock.nsecsElapsed()/1.e6;
    clock.restart();
    const auto opened=Catalogue::open(path);
    const double openMs=clock.nsecsElapsed()/1.e6;
    check(catalogue->hash()==opened->hash(),"real offline snapshot");
    QJsonObject counts;
    QJsonArray perf;
    for(const auto& t:transitions()){
        QSet<QString> sources, detections, spatial;
        int n=0,det=0,nondet=0,jy=0;
        for(std::size_t i=0;i<catalogue->size();++i){
            const auto& m=catalogue->measurement(i);
            if(m.transition!=text(t.id))continue;
            ++n;sources.insert(m.objectId);
            if(m.detected && !m.thermal){
                ++det;detections.insert(m.objectId);
                if(m.direction && m.direction->frame==frame)spatial.insert(m.objectId);
                if(m.peakJy)++jy;
            }
            if(!m.detected)++nondet;
        }
        check(n>100 && !spatial.isEmpty(),"real transition coverage");
        counts[text(t.id)]=QJsonObject{{"rows",n},{"positive_nonthermal_rows",det},{"non_detection_rows",nondet},
            {"object_ids",sources.size()},{"detection_object_ids",detections.size()},{"spatial_object_ids",spatial.size()},{"jy_rows",jy}};
        for(auto point:{Direction{344.075,62.0303,frame},Direction{280.26,-2.14,frame},Direction{266.4,-29.,frame}}){
            Request request;request.transition=text(t.id);request.center=point;request.modelMHz=t.restMHz;
            request.radiusArcmin=point.raDeg==266.4?120.:8.;
            request.target.restMHz=t.restMHz;request.target.modelMHz=t.restMHz;
            request.scenario.errorEnabled=true;request.scenario.errorArcmin=2.;
            request.scenario.offsetArcmin=1.;request.scenario.positionAngleDeg=45.;
            const auto d=evaluate(request,opened);
            perf.append(QJsonObject{{"transition",text(t.id)},{"ra_deg",point.raDeg},{"radius_arcmin",request.radiusArcmin},{"candidate_count",qint64(d.candidates.size())},
                {"profile_ms",d.beamMs},{"query_ms",d.queryMs},{"coupling_and_pointing_ms",d.candidateMs}});
        }
    }
    std::cout << QJsonDocument(QJsonObject{{"sha256",catalogue->hash()},{"sources",catalogue->provenance()},
          {"import_ms",importMs},{"offline_open_ms",openMs},{"counts",counts},{"queries",perf}}).toJson().toStdString();
}
}
int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    try{
        model();astrometry();catalogue();catalogueManagement();
        if(argc>1)real(app.arguments().mid(1));
        std::cout << checks << " sidelobe checks passed\n";
    }catch(const std::exception& e){std::cerr << e.what() << "\n";return 1;}
}
