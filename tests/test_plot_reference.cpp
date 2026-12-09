// Reference-only test target. QCustomPlot is NOT linked into the new renderer
// or benchmark; this test compares the unchanged G.0 implementation.
#include "UI/plot/plot.h"
#include "UI/scientific_color_map.h"
#include <QApplication>
#include <iostream>
#include <iomanip>
#include <stdexcept>
using namespace rt4plot;
int main(int argc,char**argv){
    QApplication app(argc,argv);if(argc!=2)return 2;
    try{
        spectral_container d;d.load({argv[1]});DatasetView view;view.publish(d);
        QCustomPlot plot;plot.resize(600,420);plot.show();
        auto*ref=new ScientificColorMap(plot.xAxis,plot.yAxis,&d);ref->prepareGeometry();
        const QCPColorGradient::GradientPreset presets[]={QCPColorGradient::gpJet,QCPColorGradient::gpGrayscale,QCPColorGradient::gpThermal,QCPColorGradient::gpPolar,QCPColorGradient::gpHot,QCPColorGradient::gpCold};
        std::size_t pixels=0,comparisons=0;
        auto time=view.timeRange(),velocity=view.velocityRange();
        for(int normalized=0;normalized<2;++normalized){
            if(normalized){d.setNormalizationCoeffs(26,30);view.displayChanged();}
            for(unsigned pol=0;pol<4;++pol){
                ref->setSamples(Polarization(pol),normalized);
                for(int camera=0;camera<3;++camera){
                    Range tx=time,vy=velocity;if(camera==1){tx={time.lower+time.span()*.12,time.upper-time.span()*.14};vy={velocity.lower+velocity.span()*.2,velocity.upper-velocity.span()*.17};}else if(camera==2){tx={time.lower+time.span()*.1,time.lower+time.span()*.25};vy={-.5,.5};}
                    plot.xAxis->setRange(tx.lower,tx.upper);plot.yAxis->setRange(vy.lower,vy.upper);
                    for(int log=0;log<2;++log){
                        auto actual=exactStatistics(view,tx,vy,Polarization(pol),normalized).range(log);
                        auto expected=ref->visibleColorRange({tx.lower,tx.upper},{vy.lower,vy.upper},log);
                        if(actual.lower!=expected.lower||actual.upper!=expected.upper)throw std::runtime_error("Exact visible statistics differ");
                        ref->setDataRange(expected);ref->setDataScaleType(log?QCPAxis::stLogarithmic:QCPAxis::stLinear);
                        for(unsigned palette=0;palette<6;++palette){
                            QCPColorGradient gradient(presets[palette]);gradient.setNanHandling(QCPColorGradient::nhTransparent);ref->setGradient(gradient);plot.replot(QCustomPlot::rpImmediateRefresh);
                            auto raster=ref->viewportRaster();if(raster.isNull())throw std::runtime_error("No reference raster");
                            Scene scene;scene.source=&view;scene.pol=Polarization(pol);scene.normalized=normalized;scene.logColor=log;scene.palette=Palette(palette);scene.camera={{{tx.lower,tx.upper},false},{{vy.lower,vy.upper},false}};
                            Viewport viewport{raster.size(),1,QRect(QPoint(),raster.size()),QRectF(plot.axisRect()->rect())};
                            auto ours=softwareMap(scene,viewport,actual);
                            for(int y=0;y<raster.height();++y)for(int x=0;x<raster.width();++x)
                                if(raster.pixel(x,y)!=ours.pixel(x,y)){
                                    auto xy=viewport.physicalCenter(scene.camera,x,y);auto r=plot.axisRect()->rect();
                                    auto tx2=plot.xAxis->pixelToCoord(r.left()+(x+.5)*r.width()/raster.width());auto vy2=plot.yAxis->pixelToCoord(r.top()+(y+.5)*r.height()/raster.height());
                                    std::cerr<<std::setprecision(17)<<"normalized="<<normalized<<" pol="<<pol<<" camera="<<camera<<" log="<<log<<" palette="<<palette<<" ours="<<std::hex<<ours.pixel(x,y)<<" ref="<<raster.pixel(x,y)<<std::dec<<" coords "<<xy.x()<<","<<xy.y()<<" ref "<<tx2<<","<<vy2<<" epoch "<<view.epochAt(xy.x())<<","<<ref->epochAt(tx2)<<" color range "<<actual.lower<<","<<actual.upper<<"\n";
                                    throw std::runtime_error("Raster color/pixel ownership differs at "+std::to_string(x)+","+std::to_string(y));}
                            pixels+=std::size_t(raster.width())*raster.height();++comparisons;
                        }
                    }
                }
            }
        }
        std::cout<<"Exact G.0 reference comparisons "<<comparisons<<", pixels "<<pixels<<"\n";return 0;
    }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
