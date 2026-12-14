#include "spectrum3d.h"
#include "plot.h"
#include <QElapsedTimer>
#include <QFontMetrics>
#include <QVector4D>
#include <algorithm>
#include <cmath>
#include <limits>

namespace rt4plot {
namespace {
constexpr double radians = 0.017453292519943295;
constexpr auto infinity = std::numeric_limits<float>::infinity();
struct Projected {
    float x=0, y=0, depth=infinity, reciprocal=0, color=0;
    bool valid() const { return std::isfinite(depth); }
    QPointF point() const { return {x,y}; }
};

Projected project(const QMatrix4x4& matrix, spectrum3d::Position p, QSize size)
{
    const auto clip = matrix * QVector4D(p.x,p.y,p.z,1.f);
    if (!(clip.w() > .001f) || !std::isfinite(clip.x()) || !std::isfinite(clip.y())) return {};
    const float reciprocal = 1.f / clip.w();
    return {(clip.x()*reciprocal*.5f+.5f)*size.width(), (.5f-clip.y()*reciprocal*.5f)*size.height(),
            clip.z()*reciprocal, reciprocal, p.z+.5f};
}

std::vector<Projected> projected(const spectrum3d::Mesh& mesh,const QMatrix4x4& matrix,QSize size)
{
    std::vector<Projected> result;
    result.reserve(mesh.vertices.size());
    for (const auto& p : mesh.vertices) result.push_back(project(matrix,p,size));
    return result;
}

float edge(Projected a, Projected b, float x, float y)
{
    return (b.x-a.x)*(y-a.y) - (b.y-a.y)*(x-a.x);
}

class Raster {
public:
    Raster(QSize size,const PaletteTable& palette):image(size,QImage::Format_ARGB32_Premultiplied),
        palette_(palette),depth_(std::size_t(size.width())*size.height(),infinity)
    {
        if (image.isNull()) throw std::bad_alloc();
        image.fill(Qt::transparent);
        pixels_=reinterpret_cast<QRgb*>(image.bits());
    }

    void triangle(Projected a,Projected b,Projected c)
    {
        if (!a.valid() || !b.valid() || !c.valid()) return;
        const float area=edge(a,b,c.x,c.y);
        if (std::abs(area)<1e-5f) return;
        const auto bound=[](float v,int last){return std::clamp(v,0.f,float(last));};
        const int left=int(std::floor(bound(std::min({a.x,b.x,c.x}),image.width())));
        const int right=int(std::ceil(bound(std::max({a.x,b.x,c.x}),image.width())));
        const int top=int(std::floor(bound(std::min({a.y,b.y,c.y}),image.height())));
        const int bottom=int(std::ceil(bound(std::max({a.y,b.y,c.y}),image.height())));
        const float stepA=(b.y-c.y)/area,stepB=(c.y-a.y)/area,stepC=-stepA-stepB;
        const bool narrow=(right-left)>12;
        for (int y=top;y<bottom;++y) {
            float wa=edge(b,c,left+.5f,y+.5f)/area, wb=edge(c,a,left+.5f,y+.5f)/area;
            int begin=left,end=right;
            if(narrow) {
                float lower=0.f,upper=float(right-left-1);
                const auto limit=[&](float value,float slope){
                    if(slope>0.f)lower=std::max(lower,-value/slope);
                    else if(slope<0.f)upper=std::min(upper,-value/slope);
                    else if(value<0.f)upper=-2.f;
                };
                limit(wa,stepA);
                limit(wb,stepB);
                limit(1.f-wa-wb,stepC);
                if(lower>upper+1.f)continue;
                begin=left+int(std::max(0.f,std::floor(lower)));
                end=left+int(std::min(float(right-left),std::ceil(upper)+1.f));
                wa+=stepA*(begin-left);
                wb+=stepB*(begin-left);
            }
            for (int x=begin;x<end;++x,wa+=stepA,wb+=stepB) {
                const float wc=1.f-wa-wb;
                if (wa<0 || wb<0 || wc<0) continue;
                const float depth=wa*a.depth+wb*b.depth+wc*c.depth;
                const auto offset=std::size_t(y)*image.width()+x;
                if (!(depth<depth_[offset])) continue;
                const float ra=wa*a.reciprocal,rb=wb*b.reciprocal,rc=wc*c.reciprocal;
                pixels_[offset]=color((ra*a.color+rb*b.color+rc*c.color)/(ra+rb+rc));
                depth_[offset]=depth;
            }
        }
    }

    void line(Projected a,Projected b,QRgb ink=0,bool highlight=false)
    {
        if (!a.valid() || !b.valid()) return;
        const float dx=b.x-a.x,dy=b.y-a.y;
        // Clip the parameter interval to the target before stepping. This
        // bounds zoomed or panned lines by their screen coverage.
        float first=0, last=1;
        const auto clip=[&](float origin,float delta,float upper){
            if (delta==0) return origin>=0 && origin<upper;
            const float p=-origin/delta,q=(upper-origin)/delta;
            first=std::max(first,std::min(p,q));last=std::min(last,std::max(p,q));
            return first<=last;
        };
        if (!clip(a.x,dx,float(image.width())) || !clip(a.y,dy,float(image.height()))) return;
        const int count=std::max(1,int(std::ceil((last-first)*std::max(std::abs(dx),std::abs(dy)))));
        for (int i=0;i<=count;++i) {
            const float f=first+(last-first)*i/count;
            const int x=int(a.x+dx*f),y=int(a.y+dy*f);
            if (x<0 || x>=image.width() || y<0 || y>=image.height()) continue;
            const auto offset=std::size_t(y)*image.width()+x;
            const float depth=a.depth+(b.depth-a.depth)*f;
            if (!highlight && depth>depth_[offset]+.0005f) continue;
            pixels_[offset]=ink?ink:color(a.color+(b.color-a.color)*f);
            depth_[offset]=std::min(depth_[offset],depth);
            if (highlight && y+1<image.height()) pixels_[offset+image.width()]=ink;
        }
    }

    QImage image;
private:
    QRgb color(float value) const { return palette_[std::clamp(int(349.f*value),0,349)]; }
    const PaletteTable& palette_;
    std::vector<float> depth_;
    QRgb* pixels_;
};

QVector3D vertex(const spectrum3d::Mesh& mesh,std::uint32_t index)
{
    const auto p=mesh.vertices[index];
    return {p.x,p.y,p.z};
}

bool inside(const SpectrumMeshTransform& view,const QVector3D& point)
{
    for(int axis=0;axis<3;++axis)
        if(point[axis]<view.lower[axis] || point[axis]>view.upper[axis])return false;
    return true;
}

Projected remap(const SpectrumMeshTransform& view,const QMatrix4x4& matrix,QSize size,const QVector3D& point)
{
    const auto p=(point-view.sourceOrigin)*view.scale+view.targetOrigin;
    return project(matrix,{p.x(),p.y(),p.z()},size);
}

// Keep screen projections for the original vertices. A clipped primitive
// uses only stack storage, even when it crosses several viewport planes.
class ProjectedMesh {
public:
    ProjectedMesh(const spectrum3d::Mesh& mesh,const SpectrumMeshTransform& view,const QMatrix4x4& matrix,
                  QSize size,bool preview)
        : mesh_(mesh),view_(view),matrix_(matrix),size_(size),preview_(preview)
    {
        if(!view_.visible)return;
        if(!preview_) {
            pixels_=projected(mesh_,matrix_,size_);
            return;
        }
        pixels_.reserve(mesh_.vertices.size());
        for(std::size_t i=0;i<mesh_.vertices.size();++i) {
            const auto v=vertex(mesh_,std::uint32_t(i));
            pixels_.push_back(inside(view_,v)?projectVertex(v):Projected{});
        }
    }

    void point(Raster& raster,std::uint32_t a,QRgb ink=0,bool highlight=false) const
    {
        if(view_.visible)raster.line(pixels_[a],pixels_[a],ink,highlight);
    }

    void line(Raster& raster,std::uint32_t a,std::uint32_t b,QRgb ink=0,bool highlight=false) const
    {
        if(!view_.visible)return;
        if(!preview_ || (pixels_[a].valid() && pixels_[b].valid())) {
            raster.line(pixels_[a],pixels_[b],ink,highlight);
            return;
        }
        const auto first=vertex(mesh_,a);
        const auto step=vertex(mesh_,b)-first;
        float low=0.f,high=1.f;
        for(int axis=0;axis<3;++axis) {
            if(step[axis]==0.f) {
                if(first[axis]<view_.lower[axis] || first[axis]>view_.upper[axis])return;
                continue;
            }
            const auto t0=(view_.lower[axis]-first[axis])/step[axis];
            const auto t1=(view_.upper[axis]-first[axis])/step[axis];
            low=std::max(low,std::min(t0,t1));
            high=std::min(high,std::max(t0,t1));
            if(low>high)return;
        }
        raster.line(projectVertex(first+low*step),projectVertex(first+high*step),ink,highlight);
    }

    void triangle(Raster& raster,std::uint32_t a,std::uint32_t b,std::uint32_t c) const
    {
        if(!view_.visible)return;
        if(!preview_ || (pixels_[a].valid() && pixels_[b].valid() && pixels_[c].valid())) {
            raster.triangle(pixels_[a],pixels_[b],pixels_[c]);
            return;
        }
        std::array<QVector3D,9> polygon{vertex(mesh_,a),vertex(mesh_,b),vertex(mesh_,c)}, clipped;
        int count=3;
        const auto clip=[&](int axis,float plane,bool lower) {
            if(!count)return;
            const auto contains=[&](float v){return lower?v>=plane:v<=plane;};
            int used=0;
            auto previous=polygon[count-1];
            for(int i=0;i<count;++i) {
                const auto current=polygon[i];
                if(contains(previous[axis])!=contains(current[axis])) {
                    const float t=(plane-previous[axis])/(current[axis]-previous[axis]);
                    auto crossing=previous+t*(current-previous);
                    crossing[axis]=plane;
                    clipped[used++]=crossing;
                }
                if(contains(current[axis]))clipped[used++]=current;
                previous=current;
            }
            std::copy_n(clipped.begin(),used,polygon.begin());
            count=used;
        };
        for(int axis=0;axis<3 && count>=3;++axis) {
            clip(axis,view_.lower[axis],true);
            clip(axis,view_.upper[axis],false);
        }
        if(count<3)return;
        const auto first=projectVertex(polygon[0]);
        auto previous=projectVertex(polygon[1]);
        for(int i=2;i<count;++i) {
            const auto current=projectVertex(polygon[i]);
            raster.triangle(first,previous,current);
            previous=current;
        }
    }

private:
    Projected projectVertex(const QVector3D& point) const {return remap(view_,matrix_,size_,point);}
    const spectrum3d::Mesh& mesh_;
    SpectrumMeshTransform view_;
    const QMatrix4x4& matrix_;
    QSize size_;
    bool preview_;
    std::vector<Projected> pixels_;
};

QSize rasterSize(QSize requested, std::size_t bytes)
{
    if (requested.isEmpty() || bytes<8) return {};
    const auto pixels=double(requested.width())*requested.height();
    const auto limit=double(std::min<std::size_t>(bytes/8,1500000));
    const double scale=std::min(1.,std::sqrt(limit/pixels));
    return {std::max(1,int(requested.width()*scale)),std::max(1,int(requested.height()*scale))};
}

QPointF logicalProjection(const QMatrix4x4& matrix, spectrum3d::Position v, QRectF rect)
{
    return rect.topLeft()+project(matrix,v,rect.size().toSize()).point();
}
} // namespace

QMatrix4x4 SpectrumCamera::matrix(double aspect) const
{
    const double az=azimuth*radians, el=std::clamp(elevation,-88.,88.)*radians;
    const float fit=float(std::max({velocity,time,amplitude*exaggeration,1.}));
    QMatrix4x4 model,view,projectionMatrix,screen;
    model.scale(float(velocity)/fit,float(time)/fit,float(amplitude*exaggeration)/fit);
    view.lookAt(QVector3D(float(3.2*std::cos(el)*std::sin(az)),float(-3.2*std::cos(el)*std::cos(az)),
                           float(3.2*std::sin(el))),QVector3D(),QVector3D(0,0,1));
    const float ratio=float(std::clamp(aspect,.1,10.));
    if (projection==Projection::Perspective)
        projectionMatrix.perspective(32.f,ratio,.1f,12.f);
    else
        projectionMatrix.ortho(-.98f*ratio,.98f*ratio,-.98f,.98f,.1f,12.f);
    screen.translate(float(pan.x()),float(pan.y()));
    screen.scale(float(zoom),float(zoom),1);
    return screen*projectionMatrix*view*model;
}

SpectrumMeshTransform spectrumMeshTransform(const Spectrum3DView& view,const spectrum3d::Mesh& mesh,bool footprint)
{
    SpectrumMeshTransform result;
    if(!view.viewportPreview)return result;
    for(int axis=0;axis<(footprint?2:3);++axis) {
        const auto source=mesh.bounds[axis], target=view.bounds[axis];
        if(!source.valid() || !target.valid() || source==target)continue;
        const double lower=std::max(source.lower,target.lower);
        const double upper=std::min(source.upper,target.upper);
        if(lower>upper) {result.visible=false;break;}
        result.lower[axis]=float(source.normalized(lower));
        result.upper[axis]=float(source.normalized(upper));
        const double extent=target.upper-target.lower;
        const double span=source.upper-source.lower;
        double scale=0.;
        if(extent>0.) {
            scale=std::isfinite(span) && std::isfinite(extent) ? span/extent :
                (source.upper*.5-source.lower*.5)/(target.upper*.5-target.lower*.5);
        }
        // The published mesh uses Float32 positions. Enormous scale ratios
        // can exceed its precision or the GPU's projection range.
        if(!std::isfinite(scale) || scale>1.e30 ||
           (lower<upper && result.lower[axis]==result.upper[axis])) {result.visible=false;break;}
        result.scale[axis]=float(scale);
        result.sourceOrigin[axis]=result.lower[axis];
        result.targetOrigin[axis]=float(target.normalized(lower));
    }
    return result;
}

void paintSpectrumSoftware(QPainter& painter,const Scene& scene,const Viewport& viewport,
                           std::size_t scratch,double* projectionMs)
{
    const auto& view=*scene.spectrum;
    const auto area=viewport.logicalPlot();
    const auto full=viewport.physicalPlot.size();
    if (full.isEmpty()) return;
    if (!view.mesh) {paintSpectrumAxes(painter,scene,viewport);return;}
    const auto& mesh=*view.mesh;
    const auto extra=(mesh.vertices.size()+(view.selection?view.selection->vertices.size():0))*sizeof(Projected);
    auto available=scratch>extra?scratch-extra:0;
    if(view.moving && mesh.triangles.size()/3>20000) {
        const auto pixels=std::clamp<std::size_t>(6500000000ULL/(mesh.triangles.size()/3),90000,240000);
        available=std::min(available,pixels*8);
    }
    const auto size=rasterSize(full,available);
    if (size.isEmpty()) { paintSpectrumAxes(painter,scene,viewport); return; }
    const auto matrix=view.camera.matrix(double(full.width())/full.height());
    QElapsedTimer clock;clock.start();
    const auto transform=spectrumMeshTransform(view,mesh);
    const ProjectedMesh points(mesh,transform,matrix,size,view.viewportPreview);
    if (projectionMs) *projectionMs+=clock.nsecsElapsed()/1e6;
    Raster raster(size,paletteTable(scene.palette));
    if(view.viewportPreview && !mesh.support.empty()) {
        const auto footprint=spectrumMeshTransform(view,mesh,true);
        if(footprint.visible)for(auto index:mesh.support) {
            const auto point=vertex(mesh,index);
            if(!inside(footprint,point))continue;
            const auto pixel=remap(footprint,matrix,size,point);
            raster.line(pixel,pixel,qRgb(119,132,147));
        }
    }else{
        for(auto index:mesh.support)points.point(raster,index,qRgb(119,132,147));
    }
    const auto& triangles=mesh.triangles;
    for (std::size_t i=0;i<triangles.size();i+=3)
        points.triangle(raster,triangles[i],triangles[i+1],triangles[i+2]);
    if (view.wireframe) for (std::size_t i=0;i<triangles.size();i+=3) {
        const QRgb ink=qRgb(43,43,48);
        points.line(raster,triangles[i],triangles[i+1],ink);
        points.line(raster,triangles[i+1],triangles[i+2],ink);
        points.line(raster,triangles[i+2],triangles[i],ink);
    }
    if (view.curves) for (std::size_t i=0;i<mesh.lines.size();i+=2)
        points.line(raster,mesh.lines[i],mesh.lines[i+1]);
    if (view.curves) for (auto index : mesh.points)
        points.point(raster,index);
    if(view.selection) {
        clock.restart();
        const auto& mesh=*view.selection;
        const ProjectedMesh selected(mesh,spectrumMeshTransform(view,mesh),matrix,size,view.viewportPreview);
        if(projectionMs)*projectionMs+=clock.nsecsElapsed()/1e6;
        for(std::size_t i=0;i<mesh.lines.size();i+=2)
            selected.line(raster,mesh.lines[i],mesh.lines[i+1],qRgb(255,235,150),true);
        for(auto index:mesh.points)selected.point(raster,index,qRgb(255,235,150),true);
    }
    painter.drawImage(area,raster.image);
    paintSpectrumAxes(painter,scene,viewport);
}

void paintSpectrumAxes(QPainter& painter,const Scene& scene,const Viewport& viewport)
{
    const auto& view=*scene.spectrum;
    const auto area=viewport.logicalPlot();
    const auto& bounds=view.viewportPreview || !view.mesh?view.bounds:view.mesh->bounds;
    if (!bounds[0].valid() || !bounds[1].valid() || area.isEmpty()) return;
    const auto matrix=view.camera.matrix(area.width()/area.height());
    auto pixel=[&](spectrum3d::Position p){return logicalProjection(matrix,p,area);};
    constexpr float low=-.5f,high=.5f;
    std::array<spectrum3d::Position,8> box;
    for (unsigned i=0;i<8;++i) box[i]={i&1?high:low,i&2?high:low,i&4?high:low};
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing,true);
    painter.setClipRect(QRectF(QPointF(),QSizeF(viewport.logical)));
    QColor grid=scene.foreground;grid.setAlpha(96);
    painter.setPen(grid);
    for (unsigned i=0;i<8;++i) for (unsigned bit=1;bit<=4;bit*=2)
        if (!(i&bit)) painter.drawLine(pixel(box[i]),pixel(box[i|bit]));
    QColor gap(210,144,65);gap.setAlpha(220);
    painter.setPen(QPen(gap,2,Qt::DashLine));
    for (const auto& span:view.gaps) painter.drawLine(pixel({low,span.first,low}),pixel({low,span.last,low}));
    const QString names[]={QObject::tr("Velocity (km/s)"),QObject::tr("MJD"),view.amplitudeLabel};
    const auto middle=pixel({0,0,0});
    const QFontMetrics metrics(painter.font());
    std::vector<QRectF> labels;
    const auto label=[&](QPointF center,const QString& text){
        const double width=metrics.horizontalAdvance(text)+4.;
        QRectF bounds(center.x()-width*.5,center.y()-metrics.height()*.5,width,metrics.height());
        const QRectF screen(QPointF(),QSizeF(viewport.logical));
        if (!screen.contains(bounds) || std::any_of(labels.begin(),labels.end(),[&](auto r){return r.intersects(bounds);})) return;
        painter.drawText(bounds,Qt::AlignCenter,text);
        labels.push_back(bounds);
    };
    painter.setPen(scene.foreground);
    for (unsigned axis=0;axis<3;++axis) {
        const unsigned bit=1u<<axis;
        unsigned start=0;
        double longest=-1;
        for (unsigned corner=0;corner<8;++corner) if (!(corner&bit)) {
            const auto a=pixel(box[corner]),b=pixel(box[corner|bit]);
            const auto center=(a+b)*.5;
            if (center.x()<area.left()+25 || center.x()>area.right()-25 ||
                center.y()<area.top()+18 || center.y()>area.bottom()-18) continue;
            const double distance=QLineF(center,middle).length();
            if (distance>longest) {start=corner;longest=distance;}
        }
        const auto a=pixel(box[start]),b=pixel(box[start|bit]);
        const auto center=(a+b)*.5;
        auto outward=center-middle;
        const auto magnitude=QLineF(QPointF(),outward).length();
        if (magnitude>0) outward/=magnitude;
        label(center+outward*33.,names[axis]);
        const auto bound=bounds[axis];
        if (!bound.valid() || QLineF(a,b).length()<44.) continue;
        const int count=bound.lower==bound.upper?1:3;
        for (int i=0;i<count;++i) {
            const double fraction=count==1?.5:i*.5;
            const auto point=a+(b-a)*fraction;
            painter.drawLine(point,point+outward*4.);
            const auto value=bound.physical(fraction-.5);
            const double width=std::abs(bound.upper*.5-bound.lower*.5);
            const double magnitude=std::max(std::abs(bound.upper),std::abs(bound.lower));
            const int precision=axis==1
                ? (width>0. && width<1. ? int(std::clamp(std::ceil(-std::log10(width))+1.,2.,14.)) : 2)
                : (width>0. && magnitude>width ? int(std::clamp(std::ceil(std::log10(magnitude/width))+2.,5.,17.)) : 5);
            label(point+outward*14.,QString::number(value,axis==1?'f':'g',precision));
        }
    }
    if(view.viewportPreview) {
        painter.drawText(QRectF(17,12,viewport.logical.width()-140.,26),Qt::AlignLeft|Qt::AlignVCenter,
                         QObject::tr("Navigation preview · uncovered regions await refinement"));
    }else if(view.mesh && view.mesh->detail!=spectrum3d::Detail::Native) {
        painter.drawText(QRectF(17,12,viewport.logical.width()-140.,26),Qt::AlignLeft|Qt::AlignVCenter,
            view.mesh->detail==spectrum3d::Detail::Coverage ? QObject::tr("Coverage overview") : QObject::tr("Reduced spectral detail"));
    }
    const auto amplitude=bounds[2];
    if(amplitude.valid() && amplitude.lower<amplitude.upper && viewport.logical.width()>=500){
        const int right=viewport.logical.width()-16;
        const QRectF ramp(right-11,28,11,101);
        const auto& palette=paletteTable(scene.palette);
        painter.setRenderHint(QPainter::Antialiasing,false);
        for(int y=0;y<101;++y)painter.fillRect(QRectF(ramp.left(),ramp.top()+y,ramp.width(),1),
            QColor::fromRgb(palette[349-y*349/100]));
        painter.setPen(scene.foreground);
        painter.drawRect(ramp);
        for(double endpoint : {.5,-.5}) {
            const auto number=QString::number(amplitude.physical(endpoint),'g',5);
            const double y=endpoint>0?ramp.top():ramp.bottom();
            painter.drawText(QRectF(ramp.left()-78,y-8,72,17),Qt::AlignVCenter|Qt::AlignRight,number);
        }
    }
    painter.restore();
}

std::optional<spectrum3d::NativePoint> pickSpectrum(const Spectrum3DView& view,QSize logical,QPointF cursor)
{
    if (!view.mesh || view.viewportPreview || logical.isEmpty()) return {};
    const auto matrix=view.camera.matrix(double(logical.width())/logical.height());
    std::optional<spectrum3d::NativePoint> hit;
    float depth=infinity;
    double nearest=7.;
    const auto inspect=[&](const spectrum3d::Mesh& mesh,bool lines) {
        const auto pixels=projected(mesh,matrix,logical);
        if (lines) for (auto index : mesh.points) {
            const auto& pixel=pixels[index];
            if (!pixel.valid()) continue;
            const auto distance=QLineF(cursor,pixel.point()).length();
            if (distance<nearest && pixel.depth<=depth+.001f) {
                depth=pixel.depth;nearest=distance;hit=mesh.native[index];
            }
        }
        if (lines) for (std::size_t i=0;i<mesh.lines.size();i+=2) {
            const auto a=mesh.lines[i],b=mesh.lines[i+1];
            if (!pixels[a].valid() || !pixels[b].valid()) continue;
            const auto first=pixels[a].point();
            const auto delta=pixels[b].point()-first;
            const auto length=QPointF::dotProduct(delta,delta);
            const double t=length>0?std::clamp(QPointF::dotProduct(cursor-first,delta)/length,0.,1.):0.;
            const double distance=QLineF(cursor,first+t*delta).length();
            const float z=float(pixels[a].depth+(pixels[b].depth-pixels[a].depth)*t);
            if (distance<nearest && z<=depth+.001f) {
                depth=z;nearest=distance;hit=mesh.native[t<.5?a:b];
            }
        }
        for (std::size_t i=0;i<mesh.triangles.size();i+=3) {
            const auto a=mesh.triangles[i],b=mesh.triangles[i+1],c=mesh.triangles[i+2];
            const auto x=pixels[a],y=pixels[b],z=pixels[c];
            if (!x.valid() || !y.valid() || !z.valid()) continue;
            const float area=edge(x,y,z.x,z.y);
            if (std::abs(area)<1e-5f) continue;
            const float wa=edge(y,z,float(cursor.x()),float(cursor.y()))/area;
            const float wb=edge(z,x,float(cursor.x()),float(cursor.y()))/area;
            const float wc=1.f-wa-wb;
            if (wa<0 || wb<0 || wc<0) continue;
            const float d=wa*x.depth+wb*y.depth+wc*z.depth;
            if (d>=depth) continue;
            depth=d;
            hit=mesh.native[wa>=wb && wa>=wc?a:wb>=wc?b:c];
        }
    };
    if (view.selection) inspect(*view.selection,true);
    if (!hit) inspect(*view.mesh,view.curves);
    return hit;
}
} // namespace rt4plot
