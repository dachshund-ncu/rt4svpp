#include "data/spectral_container.h"
#include "data/velocity_grid.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <sstream>
#include <iterator>
#include <fitsio.h>
#include <map>

namespace {
void require(bool value,const char* description)
{
    if(!value) throw std::runtime_error(description);
}
bool equal(double a,double b) { return a==b || (std::isnan(a)&&std::isnan(b)); }
template<class F> void rejected(F f)
{
    bool yes=false;
    try {f();} catch(const std::invalid_argument&) {yes=true;}
    require(yes,"Incompatible operation accepted");
}
std::string contents(const std::filesystem::path& path)
{
    std::ifstream input(path);
    return {std::istreambuf_iterator<char>(input),{}};
}
}
int main(int argc,char** argv)
{
    if(argc!=2) return 2;
    const auto directory=std::filesystem::absolute(argv[1]);
    const SharedAxis ascending{-4,-2,1,7},descending{7,1,-2,-4},singleton{1};
    VelocityGrid a(ascending),d(descending),s(singleton);
    require(a.edge(0)==-5 && a.edge(4)==10 && a.nearest(-.5)==2 && d.nearest(-.5)==1,"Nonuniform midpoint");
    require(a.nearest(-5)==0 && a.nearest(10)==3 && a.nearest(10.1)==-1 && d.nearest(-5)==3,"Outer coverage");
    require(s.nearest(.5)==0 && s.nearest(1.5)==0 && s.nearest(.49)==-1,"Singleton");
    require(a.overlap(-9,-3)==std::make_pair(std::size_t(0),std::size_t(1)) &&
            a.overlap(-3,4)==std::make_pair(std::size_t(1),std::size_t(3)) &&
            d.centers(-2,1)==std::make_pair(2,3) && a.centers(-1,0)==std::make_pair(0,0),"Interval geometry");
    Observation reverse;
    reverse.source="descending";reverse.channels={1,2,3,4};reverse.velocityKmPerSecond=descending;
    for(auto& row:reverse.flux) row={7,1,-2,-4};
    reverse.rms.fill(.5);
    auto forward=reverse;
    forward.velocityKmPerSecond=ascending;
    for(auto& row:forward.flux)row={-4,-2,1,7};
    spectral_container descendingData({reverse,forward});
    auto descendingResult=descendingData.averageReferenceChannels(1,2,3);
    require(descendingResult.epochs[0].native.first==2 &&
        descendingResult.epochs[0].native.minimum==-2 && descendingResult.epochs[0].native.maximum==1 &&
        descendingResult.epochs[0].flux[StokesI]==-.5 && descendingResult.epochs[1].flux[StokesI]==-.5,
        "Descending AOV selected wrong samples");
    for (int epoch : {1,2}) {
        const auto initial=descendingData.observation(epoch-1);
        descendingData.rotate(epoch,5);
        const auto& shifted=descendingData.observation(epoch-1);
        require(initial.velocityKmPerSecond==shifted.velocityKmPerSecond,"Axis changed");
        for (int channel=0;channel<4;++channel)
            require(shifted.flux[Lhc][channel]==initial.flux[Lhc][(channel+1)%4],"Axis-dependent rotation");
        descendingData.rotate(epoch,5,false);
        require(shifted.flux[Lhc]==initial.flux[Lhc],"Axis-dependent inverse");
    }
    auto invalid=reverse;
    invalid.velocityKmPerSecond={-1e308,-1e307,1e307,1e308}; // first and last are finite
    invalid.velocityKmPerSecond={-1.7e308,-1e308,1e308,1.7e308};
    rejected([&]{spectral_container invalidData({invalid});});
    spectral_container data;
    data.setLoadConfiguration({4,1});
    data.load({(directory/"list-8").string()});
    require(data.size()==8 && data.intensityUnit()=="K" && data.observation(1).mjd==data.observation(2).mjd,"Fixture membership/unit/date");
    require(data.observation(0).flux[Lhc].compact()&&!data.observation(1).flux[Lhc].compact(),"Native E/D");
    auto checkCurve=[&](double reference) {
        auto result=data.lightCurveAtVelocity(reference);
        for(std::size_t i=0;i<data.size();++i) {
            const auto& obs=data.observation(i); const auto& axis=obs.velocityKmPerSecond;
            int channel=-1;
            double distance=std::numeric_limits<double>::infinity();
            const double low=axis.front()-(axis[1]-axis[0])/2,high=axis.back()+(axis.back()-axis[axis.size()-2])/2;
            if(reference>=low&&reference<=high) {
                for(std::size_t j=0;j<axis.size();++j) {
                    const double delta=std::abs(reference-axis[j]);
                    if(delta<=distance) {distance=delta;channel=j;}
                }
            }
            const auto& row=result.epochs[i];
            require(row.observationPath==obs.absolutePath && row.observationNumber==i+1 && row.mjd==obs.mjd,"Identity lost");
            require(row.native.first==channel+1 && row.native.count==(channel>=0?1:0),"Nearest channel mismatch");
            for(std::size_t pol=0;pol<polarizationCount;++pol)
                if(channel<0) require(std::isnan(row.flux[pol])&&equal(row.rms[pol],obs.rms[pol]),"Missing coverage clamped");
                else require(equal(row.flux[pol],obs.flux[pol][channel]) && equal(row.rms[pol],obs.rms[pol]) && row.native.mean==axis[channel],"Native sample mismatch");
        }
    };
    checkCurve(1.2);
    checkCurve(data.observation(7).velocityKmPerSecond[64]); // actual FITS null, retain missing polarization
    checkCurve(30);
    auto verifyInterval=[&](double low,double high,const auto& result) {
        for(std::size_t i=0;i<data.size();++i) {
            const auto& obs=data.observation(i);
            int first=0,last=0,count=0; double sum=0;
            std::array<double,polarizationCount> flux{};
            for(std::size_t j=0;j<obs.channels.size();++j) {
                const double v=obs.velocityKmPerSecond[j];
                if(v<low||v>high) continue;
                if(!first) first=j+1;
                last=j+1; ++count;sum+=v;
                for(std::size_t pol=0;pol<polarizationCount;++pol) flux[pol]+=obs.flux[pol][j];
            }
            const auto& row=result.epochs[i];
            require(row.native.first==first&&row.native.last==last&&row.native.count==count,"Native interval indices");
            if(count) {
                require(row.native.minimum==obs.velocityKmPerSecond[first-1] && row.native.maximum==obs.velocityKmPerSecond[last-1] && row.native.mean==sum/count,"Native interval velocities");
                for(std::size_t pol=0;pol<polarizationCount;++pol)
                    require(equal(row.flux[pol],flux[pol]/count)&&equal(row.rms[pol],obs.rms[pol]),"Native interval arithmetic/RMS");
            } else {
                for(auto value:row.flux) require(std::isnan(value),"Empty interval clamped");
            }
        }
    };
    for(auto bounds:{std::pair<double,double>{.95,1.35},{5,11},{30,30.2},{100,101},{.1,.1}}) {
        auto result=data.averageVelocityInterval(bounds.first,bounds.second);
        verifyInterval(bounds.first,bounds.second,result);
    }
    auto reference=data.averageReferenceChannels(1,73,75);
    verifyInterval(reference.lowerVelocity,reference.upperVelocity,reference);
    require(reference.referencePath==data.observation(0).absolutePath&&reference.first==73&&reference.last==75,"Reference provenance lost");
    require(data.getVelocityAverageFileName(reference).find("_averaged_velocity_")!=std::string::npos,"Heterogeneous AOV mislabelled as fixed channel selection");
    require(data.getVelocityAverageFileName(data.lightCurveAtVelocity(data.observation(0).velocityKmPerSecond[75],1,76)).find("_lc_at_velocity_")!=std::string::npos,"Heterogeneous light curve mislabelled as fixed channel");
    data.setExportFormat(spectral_container::ExportFormat::Csv,';');
    data.setIncludeVelocityInfo(true);
    const auto path=directory/"velocity-provenance.csv";
    data.exportVelocityAverage(reference,true,path.string());
    const auto csv=contents(path);
    require(csv.find("native_channel_count")!=std::string::npos&&csv.find("sampled_mean (km/s)")!=std::string::npos&&csv.find("disjoint.fits")!=std::string::npos&&csv.find("nan")!=std::string::npos,"CSV provenance");
    std::istringstream stream(csv);
    std::string line;
    auto fields=[](const std::string& row) {
        std::vector<std::string> result;std::istringstream split(row);std::string value;
        while(std::getline(split,value,';')) result.push_back(value);
        return result;
    };
    std::getline(stream,line);
    const auto headings=fields(line);
    std::map<std::string,std::size_t> columns;
    for(std::size_t i=0;i<headings.size();++i) columns[headings[i]]=i;
    for(const auto& epoch:reference.epochs) {
        require(static_cast<bool>(std::getline(stream,line)),"Missing CSV epoch");
        const auto row=fields(line);
        auto value=[&](const std::string& label){return row.at(columns.at(label));};
        require(std::stoi(value("observation_number"))==static_cast<int>(epoch.observationNumber) &&
            std::stoi(value("native_first_channel"))==epoch.native.first &&
            std::stoi(value("native_last_channel"))==epoch.native.last &&
            std::stoi(value("native_channel_count"))==epoch.native.count &&
            equal(std::stod(value("sampled_mean (km/s)")),epoch.native.mean) &&
            std::stod(value("reference_or_requested_min (km/s)"))==reference.lowerVelocity,
            "Exported per-epoch provenance mismatch");
    }
    data.setExportFormat(spectral_container::ExportFormat::Text,',');
    data.exportVelocityAverage(reference,true,(directory/"velocity-provenance.txt").string());
    require(contents(directory/"velocity-provenance.txt").find("reference_path")!=std::string::npos,"TXT provenance");
    rejected([&]{data.averOverTime4Pols(1,8);});
    rejected([&]{data.spectralIndex4Pol(1,8);});
    rejected([&]{data.getIntegrate(25,30);});
    rejected([&]{data.extractLCS4Pol(25,30,false);});
    rejected([&]{data.saveDynamicSpectrumToFile(1,8,1,30,false);});
    rejected([&]{data.averageVelocityInterval(1,-1);});
    rejected([&]{data.rotate(8);});
    rejected([&]{data.rotateRange(1,8,8195,15);});
    require(!data.hasEdits() && data.undoAllRotations().empty(), "Failed range left history");
    const auto before=data.observations();
    data.rotateRange(1,7,-8195,15);
    data.undoRotation(2);
    require(!data.observation(1).dirty() && data.observation(2).dirty(),"Tied MJD undo");
    data.undoAllRotations();
    for(int i=0;i<7;++i) require(data.observation(i).flux==before[i].flux,"Native-grid undo");
    require(!data.hasEdits(),"Native-grid dirty state");
    for (int epoch=1;epoch<=7;++epoch) {
        const auto initial=data.observation(epoch-1);
        data.rotate(epoch,8195);
        const auto& shifted=data.observation(epoch-1);
        for (std::size_t channel=0;channel<initial.channels.size();++channel)
            require(shifted.flux[Lhc][channel]==initial.flux[Lhc][(channel+8195)%initial.channels.size()],
                    "Rotation did not follow native coverage");
        data.rotate(epoch,8195,false);
        require(initial.flux==shifted.flux,"Mixed grid inverse");
    }
    std::ofstream flags(directory/"flags.txt");flags<<"disjoint.fits\n";flags.close();
    data.load({(directory/"list-8").string()},directory,"flags.txt",observation_io::SelectionKind::Automatic);
    require(data.size()==7 && reference.epochs.size()==8 && reference.epochs[6].observationPath.find("disjoint")!=std::string::npos,"Snapshot/flags");
    for(const auto* unit:{"Jy",""}) {
        auto unitDir=directory/(std::string("unit-")+(*unit?unit:"unknown"));
        std::filesystem::create_directories(unitDir);
        for(const auto* file:{"identical-a.fits","subchannel.fits"}) {
            const auto dest=unitDir/file;
            std::filesystem::copy_file(directory/file,dest,std::filesystem::copy_options::overwrite_existing);
            fitsfile* f=nullptr;int status=0;
            fits_open_diskfile(&f,dest.string().c_str(),READWRITE,&status);
            fits_movabs_hdu(f,2,nullptr,&status);
            for(auto key:{"TUNIT1","TUNIT2"}) fits_update_key(f,TSTRING,key,const_cast<char*>(unit),nullptr,&status);
            fits_close_file(f,&status);require(status==0,"Setting disposable FITS unit");
        }
        spectral_container unitData;
        unitData.load({(unitDir/"identical-a.fits").string(),(unitDir/"subchannel.fits").string()});
        require(unitData.lightCurveAtVelocity(1.2).intensityUnit==unit && unitData.averageVelocityInterval(1,2).intensityUnit==unit,
                "Heterogeneous result unit lost");
    }
    std::cout<<"Velocity-aware numerical checks passed\n";
}
