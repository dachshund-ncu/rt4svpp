// Independent native-cell raster regression. The oracle builds midpoint bins
// from authoritative science records and evaluates the frozen rank reference;
// it does not use the production hit or viewport transform implementation.
#include "UI/plot/plot.h"
#include "UI/plot/software_strokes.h"
#include "g1_statistics_reference.h"
#include <QApplication>
#include <iostream>
#include <stdexcept>
using namespace rt4plot;
namespace {
std::vector<double> edges(const std::vector<double>& centers) {
    std::vector<double> out(centers.size()+1);
    if(centers.empty())return {};
    if(centers.size()==1)return {centers[0]-.5,centers[0]+.5};
    out.front()=centers.front()-(centers[1]-centers[0])/2;
    for(std::size_t i=1;i<centers.size();++i)out[i]=centers[i-1]+(centers[i]-centers[i-1])/2;
    out.back()=centers.back()+(centers.back()-centers[centers.size()-2])/2;
    return out;
}
int bin(const std::vector<double>& e,double value){
    if(e.empty()||!(value>=e.front()&&value<=e.back()))return -1;
    return std::min<int>(e.size()-2,std::upper_bound(e.begin(),e.end(),value)-e.begin()-1);
}
int paletteIndex(double value,Range range,bool log){
    if(!std::isfinite(value))return -1;
    if(value<=range.lower)return 0;
    if(value>=range.upper)return 349;
    // Match the published discrete 350-bin mapping without calling colorIndex.
    const double fraction=log?std::log(value/range.lower)*(349./std::log(range.upper/range.lower)):(value-range.lower)*(349./(range.upper-range.lower));
    return std::clamp(int(fraction),0,349);
}
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}

QImage renderStrokes(const Scene& scene,const Viewport& viewport,std::size_t budget)
{
    QImage output(viewport.framebuffer(),QImage::Format_ARGB32_Premultiplied);
    output.setDevicePixelRatio(viewport.dpr);
    output.fill(Qt::black);
    QPainter painter(&output);
    require(paintNativeStrokeBand(painter,scene,viewport,budget,scene.traces.data(),
                                  scene.traces.data()+scene.traces.size()),"software stroke band");
    painter.end();
    return output;
}

void verifySoftwareStrokes()
{
    auto makeRow=[](bool descending){
        Observation row;
        const double missing=std::numeric_limits<double>::quiet_NaN();
        row.mjd=descending?60001.:60000.;
        row.channels={1,2,3,4,5};
        row.velocityKmPerSecond=descending?SharedAxis{60,50,43,35,4}:SharedAxis{4,13,22,32,60};
        for(auto& pol:row.flux){
            pol=descending?SampleRow{-3,-3,-3,-3,-3}:SampleRow{0,0,missing,0,0};
        }
        row.rms.fill(.1);
        return row;
    };
    spectral_container analytic({makeRow(false),makeRow(true)});
    DatasetView view;
    view.publish(analytic);
    Scene scene;
    scene.source=&view;
    scene.map=scene.axes=false;
    scene.camera={{Range(0,64),false},{Range(-8,8),false}};
    scene.traces={{0,StokesI,Qt::white,0,0,Qt::SolidLine,1.5},
                  {1,StokesI,Qt::white,0,0,Qt::DashDotLine,2.5}};
    for(double dpr:{1.,1.25,1.5,1.75,2.}){
        const auto viewport=Viewport::layout({64,48},dpr,false);
        const auto image=renderStrokes(scene,viewport,1024*1024);
        const auto at=[&](double x,double y){return qRed(image.pixel(int(x*dpr),int(y*dpr)));};
        require(at(9,24)>=190&&at(9,21)==0,"logical stroke thickness and antialiasing");
        require(at(22,24)==0&&at(28,24)==0&&at(38,24)>=190,"missing sample breaks native stroke");
        require(at(58,33)>200&&at(55,33)<100&&at(53.5,33)>100,"descending dash-dot marks and gaps");
        const auto tiled=renderStrokes(scene,viewport,3*image.bytesPerLine()+512);
        require(tiled==image,"software tile boundaries preserve coverage");
    }

    Observation dense;
    auto channels=std::vector<double>(4096),axis=channels,samples=channels;
    for(std::size_t i=0;i<axis.size();++i){
        channels[i]=i+1;
        axis[i]=double(i)/64.;
        samples[i]=2*std::sin(double(i)*.012)+.12*std::cos(double(i)*1.3);
    }
    samples[1536]=NAN;
    dense.channels=std::move(channels);
    dense.velocityKmPerSecond=std::move(axis);
    for(auto& pol:dense.flux)pol=samples;
    dense.rms.fill(.1);
    spectral_container denseData({std::move(dense)});
    view.publish(denseData);
    scene.traces.resize(1);
    scene.traces.front().style=Qt::DashLine;
    const auto viewport=Viewport::layout({340,193},2.,false);
    const auto parallel=renderStrokes(scene,viewport,2*1024*1024);
    // Force the direct single-stripe route by suppressing the dash-phase
    // scratch budget. Compare it with the partitioned path.
    const auto serial=renderStrokes(scene,viewport,4*std::size_t(parallel.bytesPerLine()));
    for(int y=0;y<parallel.height();++y)
        for(int x=0;x<parallel.width();++x)
            require(std::abs(qRed(parallel.pixel(x,y))-qRed(serial.pixel(x,y)))<=4,
                    "software stripe boundaries preserve dash phase and alpha");

    Scene connected;
    connected.map=connected.axes=false;
    connected.background=Qt::black;
    connected.camera=scene.camera;
    Polyline line;
    line.count=5;
    line.sorted=true;
    line.width=1.5;
    line.color=Qt::white;
    const std::array<double,5> x{4,13,22,32,60};
    line.point=[&](std::size_t i){return QPointF(x[i],i==2?NAN:0.);};
    connected.polylines.push_back(line);
    line.width=2.5;
    line.point=[](std::size_t i){return QPointF(4.+14.*i,-3.);};
    connected.polylines.push_back(line);
    const auto genericViewport=Viewport::layout({64,48},2.,false);
    QImage generic(genericViewport.framebuffer(),QImage::Format_ARGB32_Premultiplied);
    generic.setDevicePixelRatio(genericViewport.dpr);
    QPainter painter(&generic);
    paintSoftware(painter,connected,genericViewport,connected.fixedColor,1024*1024);
    painter.end();
    require(qRed(generic.pixel(18,48))>200&&qRed(generic.pixel(44,48))==0&&
            qRed(generic.pixel(76,66))>200,"connected polylines preserve width and gaps");

    connected.polylines.front().markerRadius=3.;
    connected.polylines.front().markerColor=Qt::red;
    connected.polylines.back().color=Qt::blue;
    connected.polylines.back().point=[](std::size_t i){return QPointF(16.*i,0.);};
    painter.begin(&generic);
    paintSoftware(painter,connected,genericViewport,connected.fixedColor,1024*1024);
    painter.end();
    require(qBlue(generic.pixel(26,48))>200&&qRed(generic.pixel(26,44))>200,
            "connected strokes keep marker and line draw order");
    std::cout<<"Software strokes passed at five DPRs with bounded tiles and stripe continuity\n";
}
}
int main(int argc,char**argv){
    QApplication app(argc,argv);if(argc<2)return 2;
    try{
        verifySoftwareStrokes();
        spectral_container data;data.load(std::vector<std::string>(argv+1,argv+argc));DatasetView view;view.publish(data);
        std::vector<double> centers;std::vector<std::size_t> representative;
        struct Grid{std::vector<double> edges;bool ascending;};std::vector<Grid> grids;
        for(std::size_t i=0;i<data.size();++i){
            const auto& o=data.observation(i);
            if(centers.empty()||o.mjd!=centers.back()){centers.push_back(o.mjd);representative.push_back(i);}
            std::vector<double> ordered(o.velocityKmPerSecond.begin(),o.velocityKmPerSecond.end());
            const bool ascending=ordered.size()<2||ordered.front()<ordered.back();
            if(!ascending)std::reverse(ordered.begin(),ordered.end());
            grids.push_back({edges(ordered),ascending});
        }
        const auto timeEdges=edges(centers);
        const auto time=view.timeRange(),velocity=view.velocityRange();
        require(time.lower==timeEdges.front()&&time.upper==timeEdges.back(),"time extent");
        std::size_t pixels=0,comparisons=0;
        for(int normalized=0;normalized<2;++normalized){
            if(normalized){data.setNormalizationCoeffs(26,30);view.displayChanged();}
            for(unsigned pol=0;pol<4;++pol)for(int camera=0;camera<3;++camera){
                Range tx=time,vy=velocity;
                if(camera==1){tx={time.lower+time.span()*.12,time.upper-time.span()*.14};vy={velocity.lower+velocity.span()*.2,velocity.upper-velocity.span()*.17};}
                else if(camera==2){tx={time.lower+time.span()*.1,time.lower+time.span()*.25};vy={-.5,.5};}
                for(bool log:{false,true}){
                    const auto actual=exactStatistics(view,tx,vy,Polarization(pol),normalized).range(log);
                    const auto expected=test::g1Statistics(view,tx,vy,Polarization(pol),normalized).range(log);
                    require(actual==expected,"exact visible statistics");
                    for(unsigned p=0;p<6;++p)for(double dpr:{1.,2.}){
                        Scene scene;scene.source=&view;scene.pol=Polarization(pol);scene.normalized=normalized;scene.logColor=log;scene.palette=Palette(p);
                        scene.camera={{tx,false},{vy,false}};
                        const QRectF logical(13,17,137,93);
                        const QRect physical(qRound(logical.x()*dpr),qRound(logical.y()*dpr),qRound(logical.width()*dpr),qRound(logical.height()*dpr));
                        Viewport viewport{QSize(180,140),dpr,physical,logical};
                        const auto image=softwareMap(scene,viewport,actual);require(!image.isNull(),"nonempty native raster");
                        const auto& colors=paletteTable(scene.palette);
                        for(int x=0;x<image.width();++x){
                            const double px=logical.left()+(x+.5)*logical.width()/image.width();
                            const double t=tx.lower+tx.span()*(px-logical.left())/logical.width();
                            const int epochCell=bin(timeEdges,t);
                            for(int y=0;y<image.height();++y){
                                QRgb expectedPixel=0;
                                if(epochCell>=0){
                                    const auto e=representative[epochCell];const auto& o=data.observation(e);const auto& g=grids[e];
                                    const double py=logical.top()+(y+.5)*logical.height()/image.height();
                                    const double v=vy.lower+vy.span()*(logical.bottom()-1-py)/logical.height();
                                    const int row=bin(g.edges,v);
                                    require(view.epochAt(t)==int(e),"exact native epoch");
                                    if(row>=0){
                                        const int channel=g.ascending?row:int(o.channels.size())-1-row;
                                        require(view.channelAt(e,v)==channel,"exact native channel");
                                        const double divisor=normalized?o.normalization[pol]:1.;
                                        const double value=std::isfinite(divisor)&&divisor!=0?o.flux[pol][channel]/divisor:NAN;
                                        const int index=paletteIndex(value,actual,log);
                                        if(index>=0)expectedPixel=colors[index];
                                    }
                                }
                                require(image.pixel(x,y)==expectedPixel,"raster cell ownership / palette bin");
                            }
                        }
                        pixels+=std::size_t(image.width())*image.height();++comparisons;
                    }
                }
            }
        }
        std::cout<<"Independent native raster comparisons "<<comparisons<<", pixels "<<pixels<<"\n";
        return 0;
    }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
