#pragma once
#include "data/spectral_container.h"
#include <QtGlobal>
#include <cmath>
#include <map>
#include <stdexcept>
namespace gpu_test {
struct Random {std::uint64_t s;double unit(){s^=s>>12;s^=s<<25;s^=s>>27;return ((s*2685821657736338717ULL)>>11)*(1./9007199254740992.);}};
inline spectral_container synthetic(int n,int width,bool heterogeneous,quint64 seed,int duplicateGroup=0,bool boundedWidths=false){
    if(n<=0||width<2)throw std::runtime_error("Invalid synthetic dimensions");
    std::vector<Observation> records;records.reserve(n);
    std::map<std::pair<int,int>,std::pair<SharedAxis,SharedAxis>> grids;
    Random random{seed?seed:1};
    const int widths[]={1024,2048,8192,16384,22000};
    double time=60000.;
    for(int i=0;i<n;++i){
        int count=heterogeneous?(boundedWidths?std::max(2,width*(i%5+2)/4):widths[i%5]):width;
        int variant=heterogeneous?i%31:0;
        auto key=std::make_pair(count,variant);
        auto it=grids.find(key);
        if(it==grids.end()){
            std::vector<double> velocity(count),channels(count);
            double offset=variant==30?200:variant*.31-variant%3*6;
            double span=heterogeneous?70+variant*3:100.;
            for(int j=0;j<count;++j){double f=double(j)/(count-1);if(heterogeneous&&variant%3==0)f=1-f;velocity[j]=offset+span*(f-.5+.01*std::sin(f*6.));channels[j]=j+1.;}
            it=grids.emplace(key,std::make_pair(SharedAxis(std::move(velocity)),SharedAxis(std::move(channels)))).first;
        }
        Observation o;o.velocityKmPerSecond=it->second.first;o.channels=it->second.second;o.source="Synthetic G.1";o.filename="epoch-"+std::to_string(i);
        if(duplicateGroup?i%duplicateGroup==0:(i%17!=0||i==0))time+=.013+.002*random.unit();
        o.mjd=time;o.jd=time+2400000.5;o.intensityUnit="K";
        std::vector<float> left(count),right(count);std::vector<double> I(count),V(count);
        double intensity=4+2*std::sin(i*.017)+.4*std::cos(i*.3);
        for(int j=0;j<count;++j){
            double v=o.velocityKmPerSecond[j],a=(v-2.4-.4*std::sin(i*.03))/.24,b=(v+7.1)/.65;
            // Deterministic broadband noise and narrow, time-variable peaks.
            double base=.3+intensity*std::exp(-a*a)+1.5*std::exp(-b*b)+.24*(random.unit()+random.unit()+random.unit()-1.5);
            double circular=.07*(random.unit()-.5)+.1*std::exp(-a*a);
            float l=float(base-circular),r=float(base+circular);
            if(j<24||j>=count-24){l=0;r=0;}
            if(heterogeneous&&i%13==0&&j==count/2){l=r=std::numeric_limits<float>::quiet_NaN();}
            left[j]=l;right[j]=r;I[j]=(double(l)+double(r))/2.;V[j]=(double(r)-double(l))/2.;
        }
        o.flux={SampleRow(std::move(I)),SampleRow(std::move(V)),SampleRow(std::move(left)),SampleRow(std::move(right))};
        o.rms={.13,.03,.14,.14};records.push_back(std::move(o));
    }
    return spectral_container(std::move(records));
}
}
