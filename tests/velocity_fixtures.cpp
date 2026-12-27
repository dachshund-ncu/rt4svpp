// Disposable analytical FITS fixtures for native velocity-grid regression.
#include "data/spectral_container.h"
#include <fitsio.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <cstdio>

namespace fs = std::filesystem;
constexpr double c = 299792.458;
constexpr double rest = 6668.51807;
void check(int status)
{
    if (status) {
        char message[FLEN_STATUS];
        fits_get_errstatus(status, message);
        throw std::runtime_error(message);
    }
}
struct Grid { std::string name; int count; double spacing, centre; std::string date; bool wide; };
int main(int argc, char** argv)
{
    if (argc != 2 && argc != 3 && argc != 4) return 2;
    const bool edges=argc==3 && std::string(argv[2])=="edges";
    const bool benchmark=argc>=3 && !edges;
    const bool stress=argc==4&&std::string(argv[3])=="stress";
    const fs::path dir = fs::absolute(argv[1]);
    fs::create_directories(dir);
    std::vector<Grid> grids = {
        {"identical-a", 128, .1, 0, "2024-01-01T00:00:00", false},
        {"identical-b", 128, .1, 0, "2024-01-02T00:00:00", true},
        {"subchannel", 128, .1, .025, "2024-01-02T00:00:00", false},
        {"one-channel", 128, .1, .1, "2024-01-05T00:00:00", true},
        {"fine", 256, .05, 0, "2024-01-09T00:00:00", false},
        {"partial", 96, .2, 9, "2024-01-20T00:00:00", true},
        {"disjoint", 80, .1, 30, "2024-02-03T00:00:00", false},
        {"missing", 128, .1, 0, "2024-02-04T00:00:00", false}
    };
    if (edges) {
        grids.clear();
        for (int n : {49, 1024, 2048, 4096})
            grids.push_back({"mask-"+std::to_string(n), n, .01, 0, "2024-01-01T00:00:00", true});
    }
    if(benchmark) {
        grids.clear();
        for(int i=0;i<std::stoi(argv[2]);++i) {
            char name[32], date[32];
            std::snprintf(name,sizeof(name),"epoch-%05d",i);
            const int t=i*7;
            std::snprintf(date,sizeof(date),"2024-01-01T%02d:%02d:%02d",t/3600,t/60%60,t%60);
            const int stressWidths[]={1024,2048,8192,22000};
            const int width=stress?stressWidths[i%4]:i%5==0 ? 1024 : i%5==1 ? 3072 : 2048;
            const double center=i%17==0 ? 40 : (i%31)*.013;
            const double span=stress&&width>=8192 ? (width==22000?100.:50.)*c/rest : 12.8;
            grids.push_back({name,width,span/width,center,date,i%7==0});
        }
    }
    std::ofstream list(dir/("list-"+std::to_string(grids.size()))), expected(dir/(benchmark?"grids.tsv":"native.tsv"));
    expected << std::setprecision(17) << (benchmark ? "file\tcount\tspacing\tcentre\n" : "file\tchannel\tvelocity\tLHC\tRHC\n");
    for (const auto& g : grids) {
        const auto path = dir/(std::string(g.name)+".fits");
        const bool missing = std::string(g.name) == "missing";
        int status = 0;
        fitsfile* f = nullptr;
        fits_create_file(&f, path.string().c_str(), &status);
        fits_create_img(f, BYTE_IMG, 0, nullptr, &status);
        char left[] = "Pol 1", right[] = "Pol 2", e[] = "1E", d[] = "1D", k[] = "K";
        char* names[] = {left, right}, *forms[] = {g.wide ? d : e, g.wide ? d : e}, *units[] = {k,k};
        fits_create_tbl(f, BINARY_TBL, g.count, 2, names, forms, units, nullptr, &status);
        auto number = [&](const char* key, double v) { fits_update_key(f,TDOUBLE,key,&v,nullptr,&status); };
        auto string = [&](const char* key, const char* v) { fits_update_key(f,TSTRING,key,const_cast<char*>(v),nullptr,&status); };
        // Invert the relativistic tracking convention to achieve a prescribed
        // centre in the reader's radio velocity coordinates.
        const double ratio = 1 - g.centre/c;
        const double tracking = c*(1-ratio*ratio)/(1+ratio*ratio);
        const double bw = g.spacing*g.count*rest/c;
        number("FREQ",rest*1e6); number("FRQ_RANG",bw);
        number("VSYS",tracking); number("DOPP_VTO",0);
        number("FRQ_BEG",rest*ratio-bw/2); number("FRQ_END",rest*ratio+bw/2);
        number("DOPP_VSU",0); number("DOPP_VOB",0); number("EQUINOX",2000);
        number("TSYS",50); string("OBJECT","VelocityFixture"); string("DATE-OBS",g.date.c_str());
        string("SRC_RA","00:00:00"); string("SRC_DEC","+00:00:00"); string("MOLECULE","test");
        std::vector<double> l(g.count), r(g.count);
        for (int j=0;j<g.count;++j) {
            const double v = g.centre + (j-g.count/2)*g.spacing;
            const double value = 1 + 12*std::exp(-std::pow((v-1.2)/.4,2));
            l[g.count-1-j]=g.wide ? value : static_cast<float>(value);
            r[g.count-1-j]=g.wide ? value+2 : static_cast<float>(value+2);
        }
        fits_write_col(f,TDOUBLE,1,1,1,g.count,l.data(),&status);
        fits_write_col(f,TDOUBLE,2,1,1,g.count,r.data(),&status);
        if (missing) fits_write_col_null(f,1,g.count/2,1,1,&status);
        fits_close_file(f,&status); check(status);
        
        auto obs=observation_io::read(path);
        if (obs.velocityKmPerSecond.size()!=static_cast<std::size_t>(g.count)) throw std::runtime_error("count mismatch");
        for (int j=0;j<g.count;++j) {
            const double v=g.centre+(j-g.count/2)*g.spacing;
            const bool edge=j<24 || j>=g.count-24;
            const bool null=missing && j==g.count-g.count/2;
            if (std::abs(obs.velocityKmPerSecond[j]-v)>1e-8 ||
                (null ? !std::isnan(obs.flux[Lhc][j]) : obs.flux[Lhc][j]!=(edge?0:l[g.count-1-j])) ||
                obs.flux[Rhc][j]!=(edge?0:r[g.count-1-j]))
                throw std::runtime_error("Native sample/coordinate mismatch: "+path.string());
            if (edges && (obs.flux[StokesI][j] != (edge ? 0. : (l[g.count-1-j]+r[g.count-1-j])/2) ||
                          obs.flux[StokesV][j] != (edge ? 0. : (r[g.count-1-j]-l[g.count-1-j])/2)))
                throw std::runtime_error("Derived Stokes mask mismatch");
            if(!benchmark) expected << g.name << '\t' << j+1 << '\t' << obs.velocityKmPerSecond[j] << '\t'
                     << obs.flux[Lhc][j] << '\t' << obs.flux[Rhc][j] << '\n';
        }
        if(benchmark) expected<<g.name<<'\t'<<g.count<<'\t'<<g.spacing<<'\t'<<g.centre<<'\n';
        list << path.filename().string() << '\n';
    }
}
