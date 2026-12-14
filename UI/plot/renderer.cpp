#include "renderer.h"
#include "spectrum3d.h"
#include "data/velocity_grid.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QRubberBand>
#include <QKeyEvent>
#include <QOpenGLWidget>
#include <QOpenGLPaintDevice>
#include <QPointer>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLVersionFunctionsFactory>
#include <QOpenGLShaderProgram>
#include <QSurfaceFormat>
#include <QTimer>
#include <QScopeGuard>
#include <QVector2D>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <list>
#include <deque>
#include <set>
#include <map>
#include <tuple>
#include <cstddef>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <cstring>

namespace rt4plot {
namespace {
constexpr int chunk=2048,slotWidth=chunk+1,pageRows=128;
constexpr std::size_t slotBytes=slotWidth*sizeof(float),pageBytes=slotBytes*pageRows;
using GL=QOpenGLFunctions_3_3_Core;
double elapsed(const QElapsedTimer&t){return t.nsecsElapsed()/1e6;}
bool usableFloat(double x){return std::isfinite(x)&&std::abs(x)<=1e30&&(x==0||std::abs(x)>=1e-30);}
constexpr auto spectrumVertex=R"GLSL(#version 330 core
layout(location=0) in vec3 point;
uniform mat4 transform;
uniform vec3 clipLower,clipUpper,sourceOrigin,targetOrigin,viewportScale;
out float amplitude;
void main() {
    gl_ClipDistance[0]=point.x-clipLower.x;
    gl_ClipDistance[1]=clipUpper.x-point.x;
    gl_ClipDistance[2]=point.y-clipLower.y;
    gl_ClipDistance[3]=clipUpper.y-point.y;
    gl_ClipDistance[4]=point.z-clipLower.z;
    gl_ClipDistance[5]=clipUpper.z-point.z;
    vec3 physical=(point-sourceOrigin)*viewportScale+targetOrigin;
    gl_Position=transform*vec4(physical,1);
    amplitude=physical.z+.5;
}
)GLSL";
constexpr auto spectrumFragment=R"GLSL(#version 330 core
in float amplitude;
uniform sampler2D palette;
uniform int ink;
out vec4 color;
void main() {
    if (ink==1) color=vec4(.17,.17,.19,1);
    else if (ink==2) color=vec4(1,.92,.59,1);
    else if (ink==3) color=vec4(.47,.52,.58,1);
    else color=texelFetch(palette,ivec2(int(clamp(amplitude,0.,1.)*349.),0),0);
}
)GLSL";
struct Encoding {
    double origin=0,span=1,maxAbs=0,minAbs=std::numeric_limits<double>::infinity(),error=0;
    bool valid=true;
};
struct Entry {
    GLuint texture=0;int slot=0;Id used=0;bool pinned=false;
    Encoding encoding;
    std::weak_ptr<const RevisionBook> book;
    std::list<ResourceKey>::iterator lru;
};
struct Page {
    GLuint name=0;std::array<bool,pageRows> used{};int count=0;
};
struct BookStamp{std::weak_ptr<const RevisionBook> book;Id payload=0;};
struct SurfaceAccount {
    std::size_t framebuffer=0,geometry=0,overlay=0,raster=0,primitives=0;
    std::size_t total()const{return framebuffer+geometry+overlay+raster+primitives;}
};
struct Group {
    unsigned refs=0;
    std::map<GLuint,Page> pages;
    std::set<GLuint> freePages;
    std::vector<Entry*> pins;
    std::unordered_map<Id,BookStamp> books;
    std::unordered_map<ResourceKey,Entry,KeyHash> entries;
    std::list<ResourceKey> lru;
    GLsync fence=nullptr;bool synchronized=true;
    QPointer<QOpenGLContext> lastContext;
};
struct MapInstance {float x0,x1,y0,y1;float slot,grid,first,divisor;};
struct MapRun {int x0,x1,e,grid;};
struct LineInstance {float sampleSlot,axisSlot,count,divisor;float shift,scale,pattern,phaseRow;float r,g,b,a;float width;};
struct GridRun {int y0,y1,part;};
struct Mapping {std::vector<MapRun> runs;std::vector<int> columns;std::vector<std::vector<GridRun>> ranges;int grids=0;};
struct Pending:std::exception{};
struct Unavailable:std::runtime_error{using std::runtime_error::runtime_error;};
const char* mapVert=R"GLSL(#version 330 core
layout(location=0) in vec4 bounds;
layout(location=1) in vec4 info;
uniform vec2 extent;
flat out ivec3 address;
flat out float divisor;
void main() {
  vec2 uv=vec2(gl_VertexID&1,(gl_VertexID>>1)&1);
  vec2 p=mix(bounds.xz,bounds.yw,uv);
  gl_Position=vec4(2.0*p.x/extent.x-1.0,1.0-2.0*p.y/extent.y,0,1);
  address=ivec3(info.xyz); divisor=info.w;
})GLSL";
const char* mapFrag=R"GLSL(#version 330 core
uniform sampler2D samples;
uniform isampler2D gridMap;
uniform sampler2D palette;
uniform float height, bottom, lo, hi;
uniform bool logarithmic;
flat in ivec3 address;
flat in float divisor;
out vec4 color;
void main() {
    int py=int(height)-1-int(gl_FragCoord.y-bottom);
    int c=texelFetch(gridMap,ivec2(py,address.y),0).r-address.z;
    if(c<0||c>=2048)discard;
    float value=texelFetch(samples,ivec2(c,address.x),0).r/divisor;
    if(isnan(value)||isinf(value))discard;
    float ratio=logarithmic ? log(clamp(value,lo,hi)/lo)/log(hi/lo) : (value-lo)/(hi-lo);
    int i=int(clamp(ratio,0.0,1.0)*349.0);
    color=texelFetch(palette,ivec2(i,0),0);
})GLSL";
const char* lineVert=R"GLSL(#version 330 core
uniform sampler2D samples, axisData, dashPhases;
layout(location=0) in vec4 address;
layout(location=1) in vec4 transform;
layout(location=2) in vec4 ink;
layout(location=3) in float width;
uniform float yLower,ySpan;
uniform vec2 logicalSize;
flat out vec4 lineColor;
flat out int pattern;
noperspective out float dashCoord;
flat out float strokeWidth;
flat out int validSegment;
void main(){
  int a=gl_VertexID/2, b=a+1, i=a+(gl_VertexID&1);
  lineColor=ink;pattern=int(transform.z);dashCoord=0.0;strokeWidth=width;validSegment=0;
  if(b>=int(address.z)){gl_Position=vec4(2,2,0,1);return;}
  float va=texelFetch(samples,ivec2(a,int(address.x)),0).r/address.w;
  float vb=texelFetch(samples,ivec2(b,int(address.x)),0).r/address.w;
  if(isnan(va)||isnan(vb)||isinf(va)||isinf(vb)){gl_Position=vec4(2,2,0,1);return;}
  float xa=transform.x+transform.y*texelFetch(axisData,ivec2(a,int(address.y)),0).r;
  float xb=transform.x+transform.y*texelFetch(axisData,ivec2(b,int(address.y)),0).r;
  validSegment=1;
  if(pattern!=0){
    dashCoord=texelFetch(dashPhases,ivec2(a,int(transform.w)),0).r;
    if(i==b)dashCoord+=length(vec2((xb-xa)*logicalSize.x,(vb-va)/ySpan*logicalSize.y));
  }
  float x=i==a?xa:xb,y=i==a?va:vb;
  gl_Position=vec4(2*x-1,2*(y-yLower)/ySpan-1,0,1);
})GLSL";
// Expand only rasterized native segments. No persistent triangle mesh, and
// the same resident sample, axis and dash textures feed both width paths.
const char* strokeGeom=R"GLSL(#version 330 core
layout(lines) in;
layout(triangle_strip,max_vertices=4) out;
uniform vec2 physicalSize;
uniform float dpr;
flat in vec4 lineColor[];
flat in int pattern[],validSegment[];
noperspective in float dashCoord[];
flat in float strokeWidth[];
flat out vec4 strokeColor;
flat out int strokePattern;
flat out float segmentLength, radius;
noperspective out vec2 local;
noperspective out float phase;
void main() {
    if(validSegment[0]==0)return;
    vec2 a=gl_in[0].gl_Position.xy, b=gl_in[1].gl_Position.xy;
    vec2 delta=(b-a)*physicalSize*0.5;
    float lengthPx=length(delta);
    vec2 direction=lengthPx>0.0?delta/lengthPx:vec2(1.0,0.0);
    vec2 normal=vec2(-direction.y,direction.x);
    float halfWidth=0.5*strokeWidth[0]*dpr, extent=halfWidth+0.5;
    for(int vertex=0;vertex<4;++vertex){
        bool end=vertex>=2;
        float side=(vertex%2==0?-1.0:1.0)*extent;
        float along=end?extent:-extent;
        local=vec2((end?lengthPx:0.0)+along,side);
        phase=dashCoord[end?1:0]+along/dpr;
        strokeColor=lineColor[0];strokePattern=pattern[0];segmentLength=lengthPx;radius=halfWidth;
        gl_Position=vec4((end?b:a)+2.0*(direction*along+normal*side)/physicalSize,0.0,1.0);
        EmitVertex();
    }
    EndPrimitive();
})GLSL";
const char* strokeFrag=R"GLSL(#version 330 core
flat in vec4 strokeColor;
flat in int strokePattern;
flat in float segmentLength,radius;
noperspective in vec2 local;
noperspective in float phase;
out vec4 color;
void main() {
    if(strokePattern==1&&mod(phase,6.0)>=4.0)discard;
    if(strokePattern==2){float p=mod(phase,9.0);if((p>=4.0&&p<6.0)||p>=7.0)discard;}
    float outside=max(max(-local.x,local.x-segmentLength),0.0);
    float coverage=clamp(radius+0.5-length(vec2(outside,local.y)),0.0,1.0);
    color=vec4(strokeColor.rgb,strokeColor.a*coverage);
})GLSL";
const char* lineFrag=R"GLSL(#version 330 core
flat in vec4 lineColor;
flat in int pattern;
noperspective in float dashCoord;
out vec4 color;
void main(){
  if(pattern==1&&mod(dashCoord,6.0)>=4.0)discard;
  if(pattern==2){float phase=mod(dashCoord,9.0);if((phase>=4.0&&phase<6.0)||phase>=7.0)discard;}
  color=lineColor;
})GLSL";
const char* primitiveVert=R"GLSL(#version 330 core
layout(location=0) in vec4 endpoints;
layout(location=1) in vec3 info;
layout(location=2) in vec4 ink;
uniform vec2 extent;
uniform float dpr;
uniform int samplePass;
uniform vec4 errorInk,markerInk;
flat out vec4 colorIn;
flat out int kind;
noperspective out vec2 local;
noperspective out float dash;
void main(){
    vec2 uv=vec2(gl_VertexID&1,(gl_VertexID>>1)&1);
    kind=int(info.z);colorIn=ink;local=uv*2.0-1.0;dash=0.0;
    vec2 a=endpoints.xy,b=endpoints.zw,p;
    float width=info.x,phase=info.y;
    if(samplePass!=0){
        int mask=kind;
        int bit=samplePass==1?2:samplePass==2?4:samplePass==3?8:1;
        if((mask&bit)==0){kind=0;gl_Position=vec4(2,2,0,1);return;}
        if(samplePass==4){kind=5;colorIn=markerInk;}
        else{
            kind=0;colorIn=errorInk;width=dpr;phase=0.0;
            float x=endpoints.x,lo=endpoints.z,hi=endpoints.w,halfWhisker=info.y;
            if(samplePass==1){a=vec2(x,lo);b=vec2(x,hi);}
            else{float y=samplePass==2?lo:hi;a=vec2(x-halfWhisker,y);b=vec2(x+halfWhisker,y);}
        }
    }
    if(kind==5)p=a+local*width;
    else if(kind==6)p=mix(a,b,uv);
    else{
        vec2 delta=b-a;float len=length(delta);
        vec2 dir=len>0.0?delta/len:vec2(1,0);
        float halfWidth=width*0.5;
        p=mix(a,b,uv.x)+vec2(-dir.y,dir.x)*local.y*halfWidth+dir*local.x*halfWidth;
        dash=phase+(uv.x*len+local.x*halfWidth)/dpr;
    }
    gl_Position=vec4(2.0*p.x/extent.x-1.0,1.0-2.0*p.y/extent.y,0,1);
})GLSL";
const char* primitiveFrag=R"GLSL(#version 330 core
flat in vec4 colorIn;
flat in int kind;
noperspective in vec2 local;
noperspective in float dash;
out vec4 color;
void main(){
    if(kind==5&&dot(local,local)>1.0)discard;
    if(kind==1&&mod(dash,6.0)>=4.0)discard;
    if(kind==2){float p=mod(dash,9.0);if((p>=4.0&&p<6.0)||p>=7.0)discard;}
    if(kind==3&&mod(dash,3.0)>=1.0)discard;
    if(kind==4){float p=mod(dash,12.0);if((p>=4.0&&p<6.0)||(p>=7.0&&p<9.0)||p>=10.0)discard;}
    color=colorIn;
})GLSL";

}

void Budgets::validate()const{
    if(cache<pageBytes||staging<slotBytes||slice<slotBytes||overall<cache||overall-cache<staging||!std::isfinite(sliceMs)||sliceMs<0)
        throw std::invalid_argument("Invalid renderer budgets: cache + staging must fit overall");
}
struct ResourceManager::Impl {
    explicit Impl(Budgets b):budget(b),thread(QThread::currentThread()){b.validate();}
    Budgets budget;
    QThread* thread;
    ResourceCounters stats;
    std::vector<RenderHost*> hosts;
    std::optional<BackendChoice> choice;
    bool profiling=false,workspaceCancelled=false,workspaceFailed=false;
    Id profilingEpoch=0;
    QElapsedTimer workspace;
    std::unordered_set<Id> participants;
    WorkspaceTiming batch;
    std::deque<WorkspaceTiming> latency;
    std::uint64_t cancelledRequests=0,cancelledBatches=0,failedBatches=0;
    Capabilities lastGpu;
    std::map<QString,std::uint64_t> fallbackReasons;
    std::uint64_t fallbackEvents=0,fallbackFrames=0,unavailableFrames=0,redrawRequests=0,coalescedRequests=0;
    void fallback(const QString& reason){
        ++fallbackEvents;
        auto key=reason.isEmpty()?QString("Unspecified"):reason;
        if(fallbackReasons.size()>=32&&!fallbackReasons.count(key))key="Other";
        ++fallbackReasons[key];
    }
    void beginWorkspace(Id id){
        if(!profiling)return;
        if(participants.empty()){workspace.start();batch={};workspaceCancelled=workspaceFailed=false;}
        if(!participants.insert(id).second)++batch.coalesced;
        ++batch.requests;
    }
    void closeWorkspace(){
        if(!participants.empty()||!workspace.isValid())return;
        batch.readyMs=elapsed(workspace);batch.cancelled=workspaceCancelled;batch.failed=workspaceFailed;
        if(workspaceCancelled)++cancelledBatches;
        if(workspaceFailed)++failedBatches;
        if(latency.size()==256)latency.pop_front();
        latency.push_back(batch);
        workspace.invalidate();
    }
    void completeWorkspace(Id id,bool usable,double work,double scheduling,double preparation){
        if(!participants.erase(id))return;
        workspaceFailed|=!usable;batch.renderWorkMs+=work;batch.schedulingMs+=scheduling;batch.preparationMs+=preparation;
        closeWorkspace();
    }
    void cancelWorkspace(Id id,const QString& reason,double work,double wait,double preparation){
        if(!participants.erase(id))return;
        workspaceCancelled=true;++cancelledRequests;
        if(!batch.cancellationReason.contains(reason)){
            if(!batch.cancellationReason.isEmpty())batch.cancellationReason+=", ";
            batch.cancellationReason+=reason;
        }
        batch.renderWorkMs+=work;batch.schedulingMs+=wait;batch.preparationMs+=preparation;
        closeWorkspace();
    }
    void clearWorkspace(){participants.clear();workspace.invalidate();batch={};}
    double uploadMs=0;
    std::unordered_map<QOpenGLContextGroup*,Group> groups;
    std::unordered_map<Id,SurfaceAccount> surfaces;
    void requireThread()const{if(QThread::currentThread()!=thread)throw std::logic_error("Renderer manager thread violation");}
    void peak(){stats.peakOwnedBytes=std::max(stats.peakOwnedBytes,stats.cacheBytes+stats.surfaceBytes+stats.stagingBytes);}
    bool revisionsChanged(const Group&g)const{
        for(const auto& item:g.books){auto b=item.second.book.lock();if(!b||b->payload!=item.second.payload)return true;}return false;
    }
    void recount(){
        stats.groups=groups.size();stats.staleEntries=0;
        for(auto& item:groups)if(revisionsChanged(item.second))for(auto& e:item.second.entries){
            auto b=e.second.book.lock();if(!b||!current(e.first,*b))++stats.staleEntries;}
    }
    void account(const SurfaceAccount&old,const SurfaceAccount&next){
        stats.surfaceBytes=stats.surfaceBytes-old.total()+next.total();
        stats.framebufferBytes=stats.framebufferBytes-old.framebuffer+next.framebuffer;
        stats.geometryBytes=stats.geometryBytes-old.geometry-old.primitives+next.geometry+next.primitives;
        stats.overlayBytes=stats.overlayBytes-old.overlay+next.overlay;
        stats.softwareRasterBytes=stats.softwareRasterBytes-old.raster+next.raster;
    }
    bool surface(Id id,SurfaceAccount next){
        auto old=surfaces[id];
        if(next.total()>budget.overall||stats.cacheBytes+stats.surfaceBytes-old.total()+next.total()+stats.stagingBytes>budget.overall)return false;
        surfaces[id]=next;account(old,next);peak();return true;
    }
    void releaseSurface(Id id){auto it=surfaces.find(id);if(it!=surfaces.end()){account(it->second,{});surfaces.erase(it);}}
    void stage(std::size_t bytes){
        if(bytes>budget.staging||stats.cacheBytes+stats.surfaceBytes+bytes>budget.overall)throw Unavailable("CPU staging budget");
        stats.stagingBytes=bytes;stats.peakStagingBytes=std::max(stats.peakStagingBytes,bytes);peak();
    }
    void synchronize(GL&gl,Group&g){
        // Serialized GUI submission; server-side wait orders the previous
        // shared-context batch. No client wait/finish in interactive frames.
        if(g.fence){if(g.lastContext!=QOpenGLContext::currentContext())gl.glWaitSync(g.fence,0,GL_TIMEOUT_IGNORED);gl.glDeleteSync(g.fence);g.fence=nullptr;}
    }
    void finish(GL&gl,Group&g){
        for(auto*e:g.pins)e->pinned=false;
        stats.pinned-=g.pins.size();g.pins.clear();
        g.fence=gl.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);if(!g.fence)g.synchronized=false;g.lastContext=QOpenGLContext::currentContext();
        gl.glFlush();stats.stagingBytes=0;recount();
    }
    void clearGroup(GL&gl,Group&g){
        synchronize(gl,g);for(auto&item:g.pages)gl.glDeleteTextures(1,&item.second.name);
        stats.cacheBytes-=g.pages.size()*pageBytes;stats.entries-=g.entries.size();stats.pinned-=g.pins.size();
        g.pages.clear();g.freePages.clear();g.entries.clear();g.lru.clear();g.pins.clear();g.books.clear();recount();
    }
    Group& attach(QOpenGLContextGroup* key){requireThread();auto&g=groups[key];++g.refs;recount();return g;}
    void detach(GL&gl,QOpenGLContextGroup*key){
        auto it=groups.find(key);if(it==groups.end())return;
        if(--it->second.refs==0){clearGroup(gl,it->second);groups.erase(it);}recount();
    }
    void abandon(QOpenGLContextGroup*key){
        auto it=groups.find(key);if(it==groups.end())return;
        if(--it->second.refs==0){stats.cacheBytes-=it->second.pages.size()*pageBytes;stats.entries-=it->second.entries.size();stats.pinned-=it->second.pins.size();groups.erase(it);}recount();
    }
    void releaseSlot(Group&g,GLuint texture,int slot){
        auto& page=g.pages.at(texture);page.used[slot]=false;--page.count;g.freePages.insert(texture);
    }
    void occupySlot(Group&g,GLuint texture,int slot){
        auto& page=g.pages.at(texture);page.used[slot]=true;++page.count;if(page.count==pageRows)g.freePages.erase(texture);
    }
    void erase(Group&g,decltype(g.entries)::iterator it,bool retired){
        Q_ASSERT(!it->second.pinned);releaseSlot(g,it->second.texture,it->second.slot);
        if(retired)++stats.retired;else ++stats.evictions;
        g.lru.erase(it->second.lru);g.entries.erase(it);--stats.entries;
    }
    void sweep(GL&gl,Group&g){
        // Common camera/style updates do not inspect all cached payloads.
        if(!revisionsChanged(g))return;
        for(auto it=g.entries.begin();it!=g.entries.end();){auto b=it->second.book.lock();if(!b||!current(it->first,*b)){auto old=it++;erase(g,old,true);}else ++it;}
        for(auto it=g.pages.begin();it!=g.pages.end();){if(!it->second.count){gl.glDeleteTextures(1,&it->second.name);stats.cacheBytes-=pageBytes;g.freePages.erase(it->first);it=g.pages.erase(it);}else ++it;}
        for(auto it=g.books.begin();it!=g.books.end();){auto b=it->second.book.lock();if(!b)it=g.books.erase(it);else{it->second.payload=b->payload;++it;}}
    }
    std::pair<GLuint,int> slot(GL&gl,Group&g){
        if(!g.freePages.empty()){
            auto name=*g.freePages.begin();auto&page=g.pages.at(name);
            for(int i=0;i<pageRows;++i)if(!page.used[i]){occupySlot(g,name,i);return {name,i};}
        }
        if(stats.cacheBytes+pageBytes<=budget.cache&&stats.cacheBytes+pageBytes+stats.surfaceBytes+stats.stagingBytes<=budget.overall){
            Page p;gl.glGenTextures(1,&p.name);gl.glBindTexture(GL_TEXTURE_2D,p.name);
            gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);gl.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            gl.glTexImage2D(GL_TEXTURE_2D,0,GL_R32F,slotWidth,pageRows,0,GL_RED,GL_FLOAT,nullptr);
            if(!p.name||gl.glGetError()!=GL_NO_ERROR){if(p.name)gl.glDeleteTextures(1,&p.name);throw Unavailable("GPU page allocation failed");}
            p.used[0]=true;p.count=1;
            try{g.pages.emplace(p.name,p);g.freePages.insert(p.name);}catch(...){g.pages.erase(p.name);g.freePages.erase(p.name);gl.glDeleteTextures(1,&p.name);throw;}
            stats.cacheBytes+=pageBytes;peak();return {p.name,0};
        }
        auto old=g.entries.end();for(const auto& k:g.lru){auto it=g.entries.find(k);if(!it->second.pinned){old=it;break;}}
        if(old==g.entries.end())throw Unavailable("Cache budget / pinned working set");
        auto t=old->second.texture;int i=old->second.slot;erase(g,old,false);occupySlot(g,t,i);return {t,i};
    }
    void pin(Group&g,Entry&e,Id frame){
        if(!e.pinned){g.pins.push_back(&e);e.pinned=true;++stats.pinned;}
        if(e.used!=frame){e.used=frame;g.lru.splice(g.lru.end(),g.lru,e.lru);}
    }
    const Entry& get(GL&gl,Group&g,const DatasetView&d,std::size_t e,Polarization pol,std::size_t part,ResourceKind kind,std::size_t&uploaded,Id frame){
        ResourceKey key=kind==ResourceKind::Sample?d.sampleKey(e,pol,part):d.axisKey(e,part);
        if(auto it=g.entries.find(key);it!=g.entries.end()){++stats.hits;pin(g,it->second,frame);return it->second;}
        ++stats.misses;
        if(uploaded+slotBytes>budget.slice||(uploaded&&budget.sliceMs>0&&uploadMs>=budget.sliceMs))throw Pending{};
        QElapsedTimer upload;upload.start();
        const auto&o=d.record(e);auto first=part*chunk;auto n=std::min<std::size_t>(slotWidth,o.channels.size()-first);
        std::array<float,slotWidth> values{};Encoding encoding;
        if(kind==ResourceKind::Axis){
            encoding.origin=o.velocityKmPerSecond[first];encoding.span=o.velocityKmPerSecond[first+n-1]-encoding.origin;if(encoding.span==0)encoding.span=1;if(!std::isfinite(encoding.span))throw Unavailable("Axis span requires exact software");
            for(std::size_t i=0;i<n;++i){double x=(o.velocityKmPerSecond[first+i]-encoding.origin)/encoding.span;values[i]=float(x);encoding.error=std::max(encoding.error,std::abs(x-double(values[i])));}
        } else {
            const auto encode = [&](std::size_t sample, double value) {
                if (!std::isfinite(value)) {
                    values[sample] = std::numeric_limits<float>::quiet_NaN();
                    return;
                }
                if (!usableFloat(value)) encoding.valid = false;
                values[sample] = float(value);
                encoding.maxAbs = std::max(encoding.maxAbs, std::abs(value));
                if (value != 0) encoding.minAbs = std::min(encoding.minAbs, std::abs(value));
                encoding.error = std::max(encoding.error, std::abs(value - double(values[sample])));
            };
            const auto& row = o.flux[pol];
            if (row.isDerived()) {
                // Vectorizable Float64 fill ahead of the existing display
                // encoding. The scratch lives only for this upload.
                std::array<double, 256> samples;
                for (std::size_t offset = 0; offset < n;) {
                    const auto count = std::min(samples.size(), n - offset);
                    row.copyTo(first + offset, count, samples.data());
                    for (std::size_t i = 0; i < count; ++i)
                        encode(offset + i, samples[i]);
                    offset += count;
                }
            } else {
                row.visit([&](const auto& samples) {
                    for (std::size_t i = 0; i < n; ++i)
                        encode(i, samples[first + i]);
                });
            }
            if(!encoding.valid)throw Unavailable("Sample precision requires exact software");
        }
        auto [tex,index]=slot(gl,g);
        gl.glBindTexture(GL_TEXTURE_2D,tex);
        gl.glTexSubImage2D(GL_TEXTURE_2D,0,0,index,int(n),1,GL_RED,GL_FLOAT,values.data());
        if(gl.glGetError()!=GL_NO_ERROR){releaseSlot(g,tex,index);throw Unavailable("GPU upload failed");}
        auto book=d.revisions();decltype(g.entries)::iterator storedIt;
        try{
            g.books[book->owner]={book,book->payload};
            g.lru.push_back(key);
            try{Entry entry{tex,index,0,false,encoding,book,std::prev(g.lru.end())};storedIt=g.entries.emplace(key,entry).first;}
            catch(...){g.lru.pop_back();throw;}
        }catch(...){releaseSlot(g,tex,index);throw;}
        auto& stored=storedIt->second;++stats.entries;pin(g,stored,frame);
        uploaded+=slotBytes;uploadMs+=elapsed(upload);
        if(kind==ResourceKind::Sample){++stats.sampleUploads;stats.sampleBytes+=n*sizeof(float);}else{++stats.axisUploads;stats.axisBytes+=n*sizeof(float);}
        return stored;
    }
};
ResourceManager::ResourceManager(Budgets b):impl_(std::make_unique<Impl>(b)){}
ResourceManager::~ResourceManager(){Q_ASSERT(impl_->groups.empty()&&impl_->surfaces.empty()&&impl_->hosts.empty());}
const Budgets& ResourceManager::budgets()const{impl_->requireThread();return impl_->budget;}
ResourceCounters ResourceManager::counters()const{impl_->requireThread();impl_->recount();return impl_->stats;}
void ResourceManager::setBudgets(Budgets b){b.validate();if(!impl_->groups.empty()||!impl_->surfaces.empty())throw std::logic_error("Change renderer budget before creating surfaces");impl_->budget=b;}
void configureGraphics(bool vsync,bool share){QSurfaceFormat f;f.setRenderableType(QSurfaceFormat::OpenGL);f.setVersion(3,3);f.setProfile(QSurfaceFormat::CoreProfile);f.setSamples(0);f.setDepthBufferSize(0);f.setStencilBufferSize(0);f.setSwapInterval(vsync?1:0);QSurfaceFormat::setDefaultFormat(f);if(share)QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);}

bool ColorMapping::setRange(Range r)
{
    if(!r.valid() || (logarithmic_ && r.lower<=0) ||
       r.lower<=-1e250||r.upper>=1e250||r.span()<=1e-280||r.span()>=1e250||
       (r.lower>0&&std::isinf(r.upper/r.lower))||(r.upper<0&&std::isinf(r.lower/r.upper)))return false;
    if(!(r==range_)){range_=r;emit changed();}
    return true;
}
void ColorMapping::setPalette(Palette p){if(p!=palette_){palette_=p;emit changed();}}
void ColorMapping::setLogarithmic(bool log)
{
    if(log==logarithmic_)return;
    logarithmic_=log;
    if(log&&range_.lower<=0)range_=range_.upper>0?Range{std::max(range_.upper*.001,1e-280),range_.upper}:Range{.1,1};
    if(!range_.valid())range_={.1,1};
    emit changed();
}
ColorScaleWidget::ColorScaleWidget(ColorMapping& mapping,QWidget* parent):QWidget(parent),mapping_(&mapping)
{
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    connect(&mapping,&ColorMapping::changed,this,qOverload<>(&QWidget::update));
}
QSize ColorScaleWidget::sizeHint() const{return preferredHint_;}
QSize ColorScaleWidget::minimumSizeHint() const{return minimumHint_;}
void ColorScaleWidget::setLayoutHints(QSize minimum,QSize preferred)
{
    if(minimum==minimumHint_&&preferred==preferredHint_)return;
    minimumHint_=minimum;preferredHint_=preferred;updateGeometry();
}
void ColorScaleWidget::setLayoutProvider(std::function<ColorScaleLayout(QSize,double)> p){provider_=std::move(p);update();}
void ColorScaleWidget::setLabel(QString l){if(l!=label_){label_=std::move(l);update();}}
void ColorScaleWidget::setColors(QColor bg,QColor fg){background_=bg;foreground_=fg;update();}
ColorScaleLayout ColorScaleWidget::layoutForSize() const
{
    if(provider_)return provider_(size(),devicePixelRatioF());
    auto margins=margins_?margins_():QMargins(12,0,12,0);
    ColorScaleLayout l;l.bar=QRect(margins.left(),std::max(0,height()-22),std::max(0,width()-margins.left()-margins.right()),20);
    if(!mapping_)return l;
    AxisDecoration a;a.side=AxisSide::Top;a.rect=l.bar;a.label=label_;a.tickFont=a.labelFont=font();
    a.spine=border_;a.tickColor=a.labelColor=foreground_;a.majorPen=a.minorPen=QPen(foreground_,0);a.labelPadding=6;a.tickPadding=3;a.abbreviatePowers=true;
    Axis axis{mapping_->range(),mapping_->logarithmic()};
    const auto major=ticks(axis,std::max(2,width()/90));
    for(auto t:major)a.major.push_back({l.bar.left()+axis.fraction(t.value)*l.bar.width(),t.label});
    if(axis.logarithmic){
        const int lo=int(std::floor(std::log10(axis.range.lower))),hi=int(std::floor(std::log10(axis.range.upper)));
        // Limit visual subdivisions if a vast log range is displayed.
        if(hi-lo<=20)for(int decade=lo;decade<=hi;++decade)for(int m=2;m<10;++m){
            const double value=m*std::pow(10.,decade);
            if(value>axis.range.lower&&value<axis.range.upper)a.minor.push_back(l.bar.left()+axis.fraction(value)*l.bar.width());
        }
    }else if(major.size()>1){
        for(std::size_t i=1;i<major.size();++i)for(int m=1;m<5;++m){
            const double value=major[i-1].value+(major[i].value-major[i-1].value)*m/5.;
            a.minor.push_back(l.bar.left()+axis.fraction(value)*l.bar.width());
        }
    }
    l.axes.push_back(std::move(a));return l;
}
QRect ColorScaleWidget::barRect() const{return layoutForSize().bar;}
void ColorScaleWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);p.fillRect(rect(),background_);if(!mapping_)return;
    auto l=layoutForSize();
    QImage palette(350,1,QImage::Format_RGB32);
    const auto& table=paletteTable(mapping_->palette());
    std::copy(table.begin(),table.end(),reinterpret_cast<QRgb*>(palette.scanLine(0)));
    if(!l.bar.isEmpty()){p.drawImage(l.gradientRect.value_or(l.bar),palette);p.setPen(border_);p.drawRect(l.bar.adjusted(0,0,-1,-1));}
    paintAxisDecorations(p,l.axes,size());
}
void ColorScaleWidget::mousePressEvent(QMouseEvent* e)
{
    if(mapping_&&e->button()==Qt::LeftButton){
        auto b=barRect();if(b.width()>0){drag_=Axis{mapping_->range(),mapping_->logarithmic()};dragX_=e->position().x();dragWidth_=b.width();e->accept();return;}
    }
    QWidget::mousePressEvent(e);
}
void ColorScaleWidget::mouseMoveEvent(QMouseEvent* e)
{
    if(mapping_&&drag_){auto axis=*drag_;axis.pan((dragX_-e->position().x())/dragWidth_);mapping_->setRange(axis.range);e->accept();return;}
    QWidget::mouseMoveEvent(e);
}
void ColorScaleWidget::mouseReleaseEvent(QMouseEvent* e){if(e->button()==Qt::LeftButton&&drag_){drag_.reset();e->accept();return;}QWidget::mouseReleaseEvent(e);}
void ColorScaleWidget::wheelEvent(QWheelEvent* e)
{
    const auto b=barRect();
    if(!mapping_||b.width()<=0||e->angleDelta().y()==0){e->ignore();return;}
    Axis axis{mapping_->range(),mapping_->logarithmic()};
    axis.zoom(std::pow(.85,e->angleDelta().y()/120.),(e->position().x()-b.left())/b.width());
    mapping_->setRange(axis.range);e->accept();
}

struct RenderHost::Impl {
    RenderHost& host;Scene& scene;ResourceManager& manager;BackendChoice choice;Id id=nextIdentity();
    QWidget* child=nullptr;QVBoxLayout* layout=nullptr;StatisticsCache statistics;
    QPointer<ColorMapping> mapping;
    QMetaObject::Connection mappingConnection;
    bool automaticPending=true, publishingAutomatic=false;
    std::function<std::vector<AxisDecoration>(const Viewport&)> axisDecorations;
    QSize minimumHint,preferredHint;
    FrameMetrics last;Capabilities caps;Viewport vp;AxisLayout axes;std::function<Viewport(QSize,double)> viewportLayout;
    QElapsedTimer request,latestRequest,swapRequest,frameWork,preparation;double preparedMs=0;int preparationDepth=0;double initMs=0,swapMs=-1;std::uint64_t swaps=0,visibleSwaps=0,visiblePaints=0;Id activityGeneration=0;bool paintAwaitingSwap=false;
    std::vector<GpuTiming> timings;bool scheduled=false,drag=false;
    QString diagnosticName,fallbackReason;
    ActualBackend actual=ActualBackend::Awaiting;
    GpuTiming gpuTiming{0,-1};
    double readyLatencyMs=-1,latestReadyLatencyMs=-1,schedulingMs=-1,renderWorkMs=-1;Id readyFrame=0;bool requestedFrame=false;
    double ticketWork=0,ticketQueue=0,ticketEnd=0,ticketPreparation=0;
    void cancelRequest(const QString& reason="profiling reset"){
        const double wait=request.isValid()?std::max(0.,elapsed(request)-ticketEnd):0.;
        manager.impl_->cancelWorkspace(id,reason,ticketWork,ticketQueue+wait,ticketPreparation+preparedMs);
        request.invalidate();latestRequest.invalidate();swapRequest.invalidate();requestedFrame=false;
        preparedMs=0;preparationDepth=0;ticketWork=ticketQueue=ticketEnd=ticketPreparation=0;
    }
    std::uint64_t frames=0,fallbackFrames=0,unavailableFrames=0,redrawRequests=0,coalescedRequests=0;
    void setActual(ActualBackend next,const QString& reason={}){
        if((next==ActualBackend::CPUFallback||next==ActualBackend::TemporarySoftware)
            &&(actual!=next||fallbackReason!=reason))manager.impl_->fallback(reason);
        actual=next;fallbackReason=reason;
    }
    QPointF previous,boxStart;bool selecting=false;QRubberBand* rubber=nullptr;
    Impl(RenderHost&h,Scene&s,ResourceManager&m,BackendChoice b):host(h),scene(s),manager(m),choice(b){}
    void start(){
        frameWork.start();if(request.isValid()&&(!host.isVisible()||host.window()->isMinimized()))cancelRequest("hidden");
        requestedFrame=request.isValid();
        swapRequest=requestedFrame?request:QElapsedTimer{};
        if(requestedFrame)ticketQueue+=std::max(0.,elapsed(request)-ticketEnd);
        scheduled=false;if(scene.source){
        scene.interaction.refresh(*scene.source,scene.pol,scene.normalized);
        for(auto& trace:scene.traces)if(!trace.generation){trace.generation=scene.source->generation();trace.owner=scene.source->revisions()->owner;}
        }else scene.interaction.reset();last={};last.frame=nextIdentity();last.preparationMs=preparedMs;preparedMs=0;
        if(mapping){
            scene.palette=mapping->palette();scene.logColor=mapping->logarithmic();
            if(automaticPending){
                automaticPending=false;
                const auto range=statistics.get(scene,last);
                publishingAutomatic=true;mapping->setRange(range);publishingAutomatic=false;
            }
            last.colorRange=mapping->range();
        }else last.colorRange=statistics.get(scene,last);
        QElapsedTimer t;t.start();vp=viewportLayout?viewportLayout(child->size(),child->devicePixelRatioF()):Viewport::layout(child->size(),child->devicePixelRatioF(),scene.axes);
        if(axisDecorations){axes={};axes.decorations=axisDecorations(vp);}
        else axes=prepareAxes(scene,vp,child->font());
        last.layoutMs=elapsed(t);}
    void finish(){
        last.changedMs=requestedFrame?elapsed(request):elapsed(frameWork);last.complete=!last.pending;
        if(requestedFrame&&request.isValid()){
            ticketWork+=elapsed(frameWork);ticketEnd=elapsed(request);ticketPreparation+=last.preparationMs;
            if(last.complete&&!scheduled){
                if(last.usable){readyLatencyMs=ticketEnd;latestReadyLatencyMs=elapsed(latestRequest);schedulingMs=ticketQueue;renderWorkMs=ticketWork;readyFrame=last.frame;}
                else{readyLatencyMs=latestReadyLatencyMs=schedulingMs=renderWorkMs=-1;readyFrame=0;}
                manager.impl_->completeWorkspace(id,last.usable,ticketWork,ticketQueue,ticketPreparation);
                request.invalidate();latestRequest.invalidate();
            }
        }
        if(qobject_cast<QOpenGLWidget*>(child)&&host.isVisible()&&!host.window()->isMinimized())paintAwaitingSwap=true;
        ++frames;
        if(!last.usable)setActual(ActualBackend::Unavailable,last.reason);
        else if(last.gpu)setActual(ActualBackend::GPU);
        else if(qobject_cast<QOpenGLWidget*>(child))setActual(ActualBackend::TemporarySoftware,last.reason);
        else if(choice!=BackendChoice::Software)setActual(ActualBackend::CPUFallback,caps.reason);
        else setActual(ActualBackend::CPU);
        auto& m=*manager.impl_;
        if(actual==ActualBackend::TemporarySoftware||actual==ActualBackend::CPUFallback){++fallbackFrames;++m.fallbackFrames;}
        if(actual==ActualBackend::Unavailable){++unavailableFrames;++m.unavailableFrames;}
        if(host.frameCompleted)host.frameCompleted(last);
    }
};
namespace {
struct RasterKey {
    Id generation=0,display=0,owner=0;
    Camera camera;
    Range color;
    QSize size;
    double dpr=1;
    std::optional<QRectF> logicalWidgetRect;
    Polarization pol=StokesI;
    Palette palette=Palette::Jet;
    bool normalized=false,log=false;
    Id coverage=0;
};
bool matches(const RasterKey& a,const RasterKey& b)
{
    return a.generation==b.generation && a.display==b.display && a.owner==b.owner &&
        a.coverage==b.coverage && a.camera.x.range==b.camera.x.range && a.camera.y.range==b.camera.y.range &&
        a.camera.x.logarithmic==b.camera.x.logarithmic && a.camera.y.logarithmic==b.camera.y.logarithmic &&
        a.color==b.color && a.size==b.size && a.dpr==b.dpr && a.logicalWidgetRect==b.logicalWidgetRect &&
        a.pol==b.pol && a.palette==b.palette && a.normalized==b.normalized && a.log==b.log;
}
RasterKey mapRasterKey(const Scene& scene,const Viewport& viewport,Range color)
{
    const auto& source=*scene.source;
    return {source.generation(),source.displayRevision(),source.revisions()->owner,scene.camera,color,
        viewport.physicalPlot.size(),viewport.dpr,viewport.logicalWidgetRect,scene.pol,scene.palette,
        scene.normalized,scene.logColor,source.coverageRevision()};
}
}

class SoftwareCanvas final:public QWidget{
    RenderHost& h_;
    RasterKey mapKey_;
    QImage mapRaster_;
public:
    explicit SoftwareCanvas(RenderHost&h):QWidget(&h),h_(h){setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);}
    ~SoftwareCanvas()override{h_.impl_->manager.impl_->releaseSurface(h_.impl_->id);}
    void releaseRaster(){
        if(mapRaster_.isNull())return;
        mapRaster_={};
        auto& i=*h_.impl_;
        auto& cache=*i.manager.impl_;
        if(const auto found=cache.surfaces.find(i.id);found!=cache.surfaces.end()){
            auto account=found->second;
            account.raster=0;
            cache.surface(i.id,account);
        }
    }
protected:
    void paintEvent(QPaintEvent*)override{
        auto&i=*h_.impl_;i.start();QElapsedTimer t;t.start();
        auto range=i.last.colorRange;QPainter p(this);auto&cache=*i.manager.impl_;
        const auto fb=std::size_t(i.vp.framebuffer().width())*i.vp.framebuffer().height()*4;
        const auto raster=i.scene.spectrum ? std::min(cache.budget.staging/2,fb*2) :
            i.scene.map ? std::size_t(i.vp.physicalPlot.width())*i.vp.physicalPlot.height()*4 : 0;
        const auto staging=std::min<std::size_t>(cache.budget.staging,8*MiB)+std::size_t(i.vp.physicalPlot.width())*32+std::size_t(i.vp.physicalPlot.height())*8;
        const bool cacheMap=i.scene.map && i.scene.source && !i.scene.spectrum;
        const auto key=cacheMap?mapRasterKey(i.scene,i.vp,range):RasterKey{};
        const bool reuse=cacheMap && !mapRaster_.isNull() && matches(key,mapKey_);
        if(!reuse && !mapRaster_.isNull())releaseRaster();
        if(cache.surface(i.id,{fb,0,0,raster})){
            try{
                cache.stage(std::min(staging,cache.budget.staging));
                const auto scratch=cache.budget.staging/2;
                if(cacheMap){
                    if(!reuse){
                        mapRaster_=softwareMap(i.scene,i.vp,range,scratch,&i.last.geometryMs);
                        if(!i.vp.physicalPlot.isEmpty() && mapRaster_.isNull())throw std::bad_alloc();
                        mapKey_=key;
                        ++i.last.mapRasterBuilds;
                    }
                    p.fillRect(rect(),i.scene.background);
                    p.drawImage(i.vp.logicalPlot(),mapRaster_);
                    paintAxesAndOverlay(p,i.scene,i.vp,range,&i.axes,scratch);
                }else paintSoftware(p,i.scene,i.vp,range,scratch,&i.axes,&i.last.geometryMs);
                cache.stats.stagingBytes=0;
            }
            catch(const std::exception&e){p.fillRect(rect(),i.scene.background);p.setPen(i.scene.foreground);p.drawText(rect(),Qt::AlignCenter,QString::fromLatin1(e.what()));i.last.reason=e.what();i.last.usable=false;cache.stats.stagingBytes=0;}
        }else{
            releaseRaster();p.fillRect(rect(),i.scene.background);p.setPen(i.scene.foreground);
            p.drawText(rect(),Qt::AlignCenter,"Software surface budget exceeded");
            i.last.reason="software surface budget exceeded";i.last.usable=false;
        }
        p.end();
        i.last.cpuMs=elapsed(t);if(i.last.reason.isEmpty())i.last.reason=i.caps.reason.isEmpty()?"software":i.caps.reason;i.finish();
        if(isVisible()&&!window()->isMinimized())++i.visiblePaints;
    }
};

class GLCanvas final:public QOpenGLWidget{
    RenderHost& h_;
    GL* gl_=nullptr;QOpenGLContextGroup* group_=nullptr;
    GLuint vao_=0,instance_=0,mapping_=0,palette_=0,dashPhase_=0,activeQuery_=0;
    std::unique_ptr<QOpenGLShaderProgram> map_,line_,stroke_,spectrumProgram_;
    struct SpectrumBuffers {
        std::weak_ptr<const spectrum3d::Mesh> mesh;
        GLuint positions=0, indices=0;
    };
    SpectrumBuffers spectrumBuffers_, selectionBuffers_;
    bool attached_=false,ready_=false;
    struct Query {std::array<GLuint,2> names{};int count=0;Id frame=0,epoch=0;};
    Query frameQueries_;bool queryIncomplete_=false;
    std::vector<Query> queries_;
    QMetaObject::Connection destroyConnection_;
    SurfaceAccount surface_;
    QImage pendingRaster_;
    RasterKey pendingKey_;
    // One viewport-sized exact geometry mapping. Style, selection and row
    // mutations cannot change native cell ownership.
    Mapping mapGeometry_;
    RasterKey geometryKey_;
    bool mappingTextureValid_=false;
    std::size_t geometryRangeBytes_=0;
    QSize mappingSize_;
    int paletteIndex_=-1;
    struct DashKey {
        Range x,y;QSize size;Id display=0;bool normalized=false;
        std::vector<std::pair<ResourceKey,int>> rows;
        bool operator==(const DashKey& b)const{return x==b.x&&y==b.y&&size==b.size&&display==b.display&&normalized==b.normalized&&rows==b.rows;}
    };
    std::optional<DashKey> dashKey_;
    int dashTextureRows_=0;
    auto& state(){return *h_.impl_;}
    auto& cache(){return *state().manager.impl_;}
    void cleanup(){
        if(!attached_&&!gl_)return;
        disconnect(destroyConnection_);makeCurrent();
        if(gl_&&context()&&QOpenGLContext::currentContext()==context()&&context()->isValid()){
            for(auto q:queries_)gl_->glDeleteQueries(q.count,q.names.data());
            map_.reset();line_.reset();stroke_.reset();primitive_.reset();
            releaseSpectrum(spectrumBuffers_);releaseSpectrum(selectionBuffers_);
            for(auto& b:primitiveBuffers_)if(b.name)gl_->glDeleteBuffers(1,&b.name);
            if(vao_)gl_->glDeleteVertexArrays(1,&vao_);
            if(instance_)gl_->glDeleteBuffers(1,&instance_);
            GLuint t[]={mapping_,palette_,dashPhase_};gl_->glDeleteTextures(3,t);
            if(attached_)cache().detach(*gl_,group_);
            doneCurrent();
        }else{if(attached_)cache().abandon(group_);map_.reset();line_.reset();stroke_.reset();}
        spectrumProgram_.reset();spectrumBuffers_={};selectionBuffers_={};
        primitiveBuffers_.clear();overlayKey_.reset();primitiveBytes_=0;primitive_.reset();cache().releaseSurface(state().id);surface_={};pendingRaster_={};queries_.clear();vao_=instance_=mapping_=palette_=dashPhase_=0;dashKey_.reset();dashTextureRows_=0;mappingSize_={};mapGeometry_={};geometryKey_={};geometryRangeBytes_=0;mappingTextureValid_=false;paletteIndex_=-1;group_=nullptr;attached_=ready_=false;gl_=nullptr;
    }
    void fail(QString reason){state().caps.reason=reason;if(!state().caps.version.isEmpty())cache().lastGpu=state().caps;ready_=false;QPointer<GLCanvas> self(this);QTimer::singleShot(0,&h_,[self,reason]{if(self&&self->h_.canvas()==self)self->h_.forceSoftware(reason);});}
    bool program(std::unique_ptr<QOpenGLShaderProgram>&p,const char*v,const char*f,const char* geometry=nullptr){
        p=std::make_unique<QOpenGLShaderProgram>();
        return p->addShaderFromSourceCode(QOpenGLShader::Vertex,h_.forceShaderFailure?"invalid shader":v)&&
            (!geometry||p->addShaderFromSourceCode(QOpenGLShader::Geometry,geometry))&&
            p->addShaderFromSourceCode(QOpenGLShader::Fragment,f)&&p->link();
    }
    void bindTexture(GLenum unit,GLuint name){gl_->glActiveTexture(unit);gl_->glBindTexture(GL_TEXTURE_2D,name);}
    void checkError(const char* label){if(gl_->glGetError()!=GL_NO_ERROR)throw Unavailable(label);}
    bool safeColor(const Encoding&e,double divisor,Range r,bool log){
        if(!usableFloat(divisor)||divisor==0||!usableFloat(r.lower)||!usableFloat(r.upper)||!usableFloat(r.span()))return false;
        const double a=e.maxAbs/std::abs(divisor);
        if(a>1e30)return false;
        if(e.minAbs<std::numeric_limits<double>::infinity()&&e.minAbs/std::abs(divisor)<1e-30)return false;
        // Conservative float error bound in lookup bins. A narrow range on
        // a large offset or huge log ratio goes through the exact CPU path.
        if(log){if(r.lower<=0||r.upper/r.lower>1e30)return false;return 349.*4e-6/std::log(r.upper/r.lower)<.4;}
        return 349.*(e.error/std::abs(divisor)+4e-6*(a+std::abs(r.lower)+std::abs(r.upper)))/r.span()<.4;
    }
    std::size_t framebufferBytes(const Viewport&v){return std::size_t(v.framebuffer().width())*v.framebuffer().height()*4*2;} // Qt FBO + backing/composition allowance
    void reserveSurface(std::size_t framebuffer,std::size_t geometry=0,std::size_t overlay=0){
        auto account=surface_;
        account.framebuffer=std::max(framebuffer,account.framebuffer);account.geometry=std::max(geometry,account.geometry);account.overlay=std::max(overlay,account.overlay);
        if(!cache().surface(state().id,account))throw Unavailable("Overall framebuffer/geometry budget");
        surface_=account;
    }
    void clearPending(){pendingRaster_={};surface_.raster=0;cache().surface(state().id,surface_);}
    void paintFallback(QPainter&p,const Scene&s,const Viewport&v,Range range){
        if(!s.map){
            clearPending();
            auto& manager=cache();
            const auto remaining=manager.budget.overall-manager.stats.cacheBytes-manager.stats.surfaceBytes;
            const auto scratch=std::min(manager.budget.staging/4,remaining);
            const bool wideNative=s.source&&std::any_of(s.traces.cbegin(),s.traces.cend(),
                [](const Trace& trace){return trace.width>1;});
            const bool wideConnected=std::any_of(s.polylines.cbegin(),s.polylines.cend(),
                [](const Polyline& line){return line.connected&&line.width>1&&line.style==Qt::SolidLine;});
            manager.stage(std::min(manager.budget.staging,wideNative||wideConnected?std::max(MiB,scratch):MiB));
            const auto clear=qScopeGuard([&]{manager.stats.stagingBytes=0;});
            paintSoftware(p,s,v,range,scratch,&state().axes);
            return;
        }
        if(!s.source){clearPending();paintSoftware(p,s,v,range,cache().budget.staging/4,&state().axes);return;}
        const auto key=mapRasterKey(s,v,range);
        if(!matches(key,pendingKey_)||pendingRaster_.isNull()){
            clearPending();auto account=surface_;account.raster=std::size_t(v.physicalPlot.width())*v.physicalPlot.height()*4;
            if(!cache().surface(state().id,account))throw Unavailable("Software fallback requires independent surface");
            surface_=account;cache().stage(cache().budget.staging/2);
            pendingRaster_=softwareMap(s,v,range,cache().budget.staging/4,&state().last.geometryMs);cache().stats.stagingBytes=0;
            if(!v.physicalPlot.isEmpty()&&pendingRaster_.isNull())throw std::bad_alloc();
            pendingKey_=key;
            ++state().last.mapRasterBuilds;
        }
        p.fillRect(QRectF(QPointF(),QSizeF(v.logical)),s.background);p.drawImage(v.logicalPlot(),pendingRaster_);paintAxesAndOverlay(p,s,v,range,&state().axes);
        if(!state().last.pending)clearPending();
    }
    void pollQueries(){
        for(auto it=queries_.begin();it!=queries_.end();){
            bool ready=true;
            for(int j=0;j<it->count;++j){GLint available=0;gl_->glGetQueryObjectiv(it->names[j],GL_QUERY_RESULT_AVAILABLE,&available);ready&=available!=0;}
            if(!ready){++it;continue;}
            double totalMs=0;
            for(int j=0;j<it->count;++j){GLuint64 ns=0;gl_->glGetQueryObjectui64v(it->names[j],GL_QUERY_RESULT,&ns);totalMs+=ns/1e6;}
            if(cache().profiling&&it->epoch==cache().profilingEpoch){
                state().gpuTiming={it->frame,totalMs};
                if(state().timings.size()<4096)state().timings.push_back(state().gpuTiming);
            }
            gl_->glDeleteQueries(it->count,it->names.data());it=queries_.erase(it);
        }
    }
    void beginTimer(){
        if(!cache().profiling||queries_.size()>=16||activeQuery_)return;
        if(frameQueries_.count>=int(frameQueries_.names.size())){queryIncomplete_=true;return;}
        gl_->glGenQueries(1,&activeQuery_);
        if(activeQuery_)gl_->glBeginQuery(GL_TIME_ELAPSED,activeQuery_);else queryIncomplete_=true;
    }
    void endTimer(){
        if(!activeQuery_)return;
        gl_->glEndQuery(GL_TIME_ELAPSED);frameQueries_.names[frameQueries_.count++]=activeQuery_;activeQuery_=0;
    }
    // Screen-space instances are prepared in double precision and clipped
    // before float conversion. Only these bounded rendering artifacts live
    // in GL; the provider remains the sole authoritative sample storage.
    struct PrimitiveInstance {
        float x0,y0,x1,y1,width,phase,kind;
        unsigned char r,g,b,a;
    };
    struct PrimitiveKey {
        RasterKey camera;
        Id revision=0,errors=0;
        std::size_t count=0;
        bool connected=false,sorted=false;
        Qt::PenStyle style=Qt::SolidLine;
        double width=0,radius=0,whisker=0;
        QColor line,marker,error;
    };
    struct PrimitiveBuffer {
        GLuint name=0;
        std::size_t capacity=0,count=0;
        bool samples=false,hasErrors=false,hasMarkers=false;QColor errorInk,markerInk;
        std::optional<PrimitiveKey> key;
    };
    std::vector<PrimitiveBuffer> primitiveBuffers_;
    struct OverlayKey {
        RasterKey camera;
        std::vector<Segment> segments;
        std::vector<Marker> markers;
        std::vector<ErrorBar> errors;
        std::vector<Rectangle> rectangles;
    };
    std::optional<OverlayKey> overlayKey_;
    bool sameOverlay(const Scene& s,const RasterKey& camera){
        if(!overlayKey_||!matches(overlayKey_->camera,camera))return false;
        const auto& o=*overlayKey_;
        auto equal=[](const auto& a,const auto& b,auto predicate){return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),predicate);};
        // Qt point/rectangle comparisons may be fuzzy; cache identities
        // must remain exact even for narrowly zoomed physical MJD values.
        auto point=[](QPointF a,QPointF b){return a.x()==b.x()&&a.y()==b.y();};
        return equal(o.segments,s.segments,[&](const Segment&a,const Segment&b){return point(a.a,b.a)&&point(a.b,b.b)&&a.color==b.color&&a.style==b.style&&a.width==b.width;})&&
               equal(o.markers,s.markers,[&](const Marker&a,const Marker&b){return point(a.center,b.center)&&a.color==b.color&&a.radius==b.radius;})&&
               equal(o.errors,s.errors,[&](const ErrorBar&a,const ErrorBar&b){return point(a.center,b.center)&&a.minus==b.minus&&a.plus==b.plus&&a.color==b.color;})&&
               equal(o.rectangles,s.rectangles,[](const Rectangle&a,const Rectangle&b){return a.coords.x()==b.coords.x()&&a.coords.y()==b.coords.y()&&a.coords.width()==b.coords.width()&&a.coords.height()==b.coords.height()&&a.color==b.color&&a.filled==b.filled;});
    }
    std::unique_ptr<QOpenGLShaderProgram> primitive_;
    std::size_t primitiveBytes_=0;
    void releasePrimitive(PrimitiveBuffer& b){
        if(b.name)gl_->glDeleteBuffers(1,&b.name);
        primitiveBytes_-=b.capacity*sizeof(PrimitiveInstance);b={};
        surface_.primitives=primitiveBytes_;cache().surface(state().id,surface_);
    }
    bool samePrimitive(const PrimitiveKey&a,const PrimitiveKey&b){
        return matches(a.camera,b.camera)&&a.revision==b.revision&&a.errors==b.errors&&a.count==b.count&&
            a.connected==b.connected&&a.sorted==b.sorted&&a.style==b.style&&a.width==b.width&&a.radius==b.radius&&
            a.whisker==b.whisker&&a.line==b.line&&a.marker==b.marker&&a.error==b.error;
    }
    void drawPrimitives(const Scene&s,const Viewport&v){
        const auto rect=v.logicalPlot();
        const double w=v.physicalPlot.width(),h=v.physicalPlot.height(),dpr=v.dpr;
        if(w<=0||h<=0)return;
        const std::size_t buffers=s.polylines.size()+1;
        if(buffers!=primitiveBuffers_.size())overlayKey_.reset();
        while(primitiveBuffers_.size()>buffers){releasePrimitive(primitiveBuffers_.back());primitiveBuffers_.pop_back();}
        primitiveBuffers_.resize(buffers);
        const double xOrigin=rect.left()*dpr-v.physicalPlot.x(),yOrigin=(rect.bottom()-(v.logicalWidgetRect?1:0))*dpr-v.physicalPlot.y();
        const double xScale=rect.width()*dpr,yScale=rect.height()*dpr;
        auto projectY=[&](double y){return yOrigin-yScale*s.camera.y.fraction(y);};
        auto project=[&](QPointF p){return QPointF(xOrigin+xScale*s.camera.x.fraction(p.x()),projectY(p.y()));};
        auto finite=[](QPointF p){return std::isfinite(p.x())&&std::isfinite(p.y());};
        auto pattern=[](Qt::PenStyle p){
            switch(p){case Qt::SolidLine:return 0;case Qt::DashLine:return 1;case Qt::DashDotLine:return 2;case Qt::DotLine:return 3;case Qt::DashDotDotLine:return 4;default:return -1;}
        };
        RasterKey camera;camera.camera=s.camera;camera.size=v.physicalPlot.size();camera.dpr=dpr;camera.logicalWidgetRect=v.logicalWidgetRect;
        // Use one bounded staging block per buffer. Buffer capacity is
        // reserved against the shared manager before driver allocation.
        auto prepare=[&](PrimitiveBuffer& b,std::size_t maximum,auto generate){
            QElapsedTimer geometry;geometry.start();const double uploadedBefore=cache().uploadMs;
            b.key.reset();b.count=0;b.samples=false;
            if(maximum>cache().budget.overall/sizeof(PrimitiveInstance))throw Unavailable("Data primitive geometry budget");
            if(maximum>b.capacity||maximum<b.capacity/4||(maximum==0&&b.capacity!=0)){
                if(b.name)releasePrimitive(b);
                if(!maximum)return;
                const auto bytes=maximum*sizeof(PrimitiveInstance);
                auto account=surface_;account.primitives=primitiveBytes_+bytes;
                if(!cache().surface(state().id,account))throw Unavailable("Data primitive geometry budget");
                surface_=account;primitiveBytes_+=bytes;b.capacity=maximum;
                gl_->glGenBuffers(1,&b.name);
                if(!b.name){releasePrimitive(b);throw Unavailable("Data primitive buffer allocation");}
                gl_->glBindBuffer(GL_ARRAY_BUFFER,b.name);
                gl_->glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(bytes),nullptr,GL_DYNAMIC_DRAW);
                try{checkError("Data primitive buffer allocation");}catch(...){releasePrimitive(b);throw;}
            }
            if(!maximum)return;
            gl_->glBindBuffer(GL_ARRAY_BUFFER,b.name);
            const std::size_t block=std::min({maximum,std::size_t(16384),cache().budget.staging/sizeof(PrimitiveInstance)});
            cache().stage(block*sizeof(PrimitiveInstance));
            auto clear=qScopeGuard([&]{cache().stats.stagingBytes=0;});
            std::vector<PrimitiveInstance> items;items.reserve(block);
            auto flush=[&]{
                if(items.empty())return;
                if(b.count+items.size()>maximum)throw Unavailable("Data primitive count exceeded");
                QElapsedTimer upload;upload.start();
                auto bytes=items.size()*sizeof(PrimitiveInstance);
                gl_->glBufferSubData(GL_ARRAY_BUFFER,GLintptr(b.count*sizeof(PrimitiveInstance)),GLsizeiptr(bytes),items.data());
                checkError("Data primitive upload");cache().stats.otherBytes+=bytes;cache().uploadMs+=elapsed(upload);
                b.count+=items.size();items.clear();
            };
            auto emitInstance=[&](QPointF a,QPointF z,double width,double phase,int kind,QColor c){
                items.push_back({float(a.x()),float(a.y()),float(z.x()),float(z.y()),float(width),float(phase),float(kind),
                    static_cast<unsigned char>(c.red()),static_cast<unsigned char>(c.green()),static_cast<unsigned char>(c.blue()),static_cast<unsigned char>(c.alpha())});
                if(items.size()==block)flush();
            };
            // Clip in double screen coordinates. Axis-spanning annotations
            // deliberately use enormous finite endpoints; handle them
            // analytically rather than losing the visible endpoints to float.
            auto stroke=[&](QPointF a,QPointF z,double width,Qt::PenStyle style,QColor c,double phase=0.){
                if(!finite(a)||!finite(z)||style==Qt::NoPen)return;
                const int pat=pattern(style);if(pat<0)throw Unavailable("Unsupported data line style");
                const double pad=std::max(.5,width*dpr/2),minX=-pad,maxX=w+pad,minY=-pad,maxY=h+pad;
                if(std::max(a.x(),z.x())<minX||std::min(a.x(),z.x())>maxX||std::max(a.y(),z.y())<minY||std::min(a.y(),z.y())>maxY)return;
                const auto orig=a;
                if(a.x()==z.x()){a.setY(std::clamp(a.y(),minY,maxY));z.setY(std::clamp(z.y(),minY,maxY));}
                else if(a.y()==z.y()){a.setX(std::clamp(a.x(),minX,maxX));z.setX(std::clamp(z.x(),minX,maxX));}
                else{
                    // Extreme non-axis-aligned strokes cannot reliably be
                    // clipped at subpixel precision by this representation.
                    if(std::max({std::abs(a.x()),std::abs(a.y()),std::abs(z.x()),std::abs(z.y())})>1e12)
                        throw Unavailable("Data stroke projection precision");
                    auto delta=z-a;double lo=0,hi=1;
                    auto edge=[&](double p,double q){if(p==0)return q>=0;double t=q/p;if(p<0)lo=std::max(lo,t);else hi=std::min(hi,t);return lo<=hi;};
                    if(!edge(-delta.x(),a.x()-minX)||!edge(delta.x(),maxX-a.x())||!edge(-delta.y(),a.y()-minY)||!edge(delta.y(),maxY-a.y()))return;
                    z=a+delta*hi;a=a+delta*lo;
                }
                // Keep dash arithmetic small even for long annotations.
                if(pat){const double period=pat==1?6:pat==2?9:pat==3?3:12;phase=std::fmod(phase+std::hypot(a.x()-orig.x(),a.y()-orig.y())/dpr,period);}
                emitInstance(a,z,std::max(1.,width*dpr),phase,pat,c);
            };
            auto marker=[&](QPointF p,double radius,QColor c){
                radius*=dpr;if(!finite(p)||radius<=0||p.x()<-radius||p.x()>w+radius||p.y()<-radius||p.y()>h+radius)return;
                emitInstance(p,p,radius,0,5,c);
            };
            auto fill=[&](QPointF a,QPointF z,QColor c){
                if(!finite(a)||!finite(z))return;
                auto r=QRectF(a,z).normalized().intersected(QRectF(0,0,w,h));
                if(!r.isEmpty())emitInstance(r.topLeft(),r.bottomRight(),0,0,6,c);
            };
            // A disconnected series needs just one compact instance per
            // sample. Four GPU passes expand the error stem, two whiskers
            // and the marker, preserving marker-over-error drawing order.
            auto sample=[&](QPointF q,QPointF e,double radius,double whisker){
                const auto p=project(q);
                if(!finite(p))return;
                radius*=dpr;whisker*=dpr/2;
                int mask=0;double lo=0,hi=0;
                if(radius>0&&p.x()>=-radius&&p.x()<=w+radius&&p.y()>=-radius&&p.y()<=h+radius)mask|=1;
                if(finite(e)&&e.x()>=0&&e.y()>=0&&p.x()>=-whisker-dpr&&p.x()<=w+whisker+dpr){
                    // Avoid extra X transformations and provider calls.
                    lo=projectY(q.y()-e.x());hi=projectY(q.y()+e.y());
                    if(std::isfinite(lo)&&std::isfinite(hi)){
                        if(std::max(lo,hi)>=-dpr&&std::min(lo,hi)<=h+dpr)mask|=2;
                        if(lo>=-dpr&&lo<=h+dpr)mask|=4;
                        if(hi>=-dpr&&hi<=h+dpr)mask|=8;
                        lo=std::clamp(lo,-dpr,h+dpr);hi=std::clamp(hi,-dpr,h+dpr);
                    }
                }
                if(mask)emitInstance(QPointF(p.x(),std::clamp(p.y(),-radius-dpr,h+radius+dpr)),QPointF(lo,hi),radius,whisker,mask,Qt::white);
            };
            generate(stroke,marker,fill,sample);flush();
            state().last.geometryMs+=std::max(0.,elapsed(geometry)-(cache().uploadMs-uploadedBefore));
        };
        auto draw=[&](PrimitiveBuffer& b){
            if(!b.count)return;
            primitive_->bind();primitive_->setUniformValue("extent",QVector2D(float(w),float(h)));primitive_->setUniformValue("dpr",float(dpr));
            gl_->glBindVertexArray(vao_);gl_->glBindBuffer(GL_ARRAY_BUFFER,b.name);
            auto attr=[&](GLuint n,int size,GLenum type,bool normalized,std::size_t offset){gl_->glEnableVertexAttribArray(n);gl_->glVertexAttribPointer(n,size,type,normalized,sizeof(PrimitiveInstance),reinterpret_cast<void*>(offset));gl_->glVertexAttribDivisor(n,1);};
            attr(0,4,GL_FLOAT,false,0);attr(1,3,GL_FLOAT,false,4*sizeof(float));attr(2,4,GL_UNSIGNED_BYTE,true,7*sizeof(float));
            gl_->glEnable(GL_BLEND);gl_->glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
            if(b.samples){
                primitive_->setUniformValue("errorInk",b.errorInk);primitive_->setUniformValue("markerInk",b.markerInk);
                if(b.hasErrors)for(int pass=1;pass<=3;++pass){primitive_->setUniformValue("samplePass",pass);gl_->glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(b.count));}
                if(b.hasMarkers){primitive_->setUniformValue("samplePass",4);gl_->glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(b.count));}
            }else{primitive_->setUniformValue("samplePass",0);gl_->glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(b.count));}
            gl_->glDisable(GL_BLEND);primitive_->release();
        };
        for(std::size_t n=0;n<s.polylines.size();++n){
            const auto& line=s.polylines[n];auto& b=primitiveBuffers_[n];
            if(!line.point||!line.count){releasePrimitive(b);continue;}
            PrimitiveKey key{camera,line.revision,line.uncertainty?line.uncertaintyRevision:0,line.count,line.connected,line.sorted,line.style,line.width,line.markerRadius,line.whisker,line.color,line.markerColor,line.errorColor};
            const bool persistent=line.persistent&&line.revision&&(!line.uncertainty||line.uncertaintyRevision);
            if(!persistent||!b.key||!samePrimitive(*b.key,key)){
                std::size_t first=0,last=line.count;
                if(line.sorted){
                    auto bound=[&](double x,bool upper){std::size_t lo=0,hi=line.count;while(lo<hi){auto m=lo+(hi-lo)/2;double value=line.point(m).x();if(value<x||(upper&&value==x))lo=m+1;else hi=m;}return lo;};
                    first=bound(s.camera.x.range.lower,false);last=bound(s.camera.x.range.upper,true);if(first)--first;if(last<line.count)++last;
                }
                const bool samples=!line.connected;
                const std::size_t factor=samples?1:std::size_t(line.connected)+3*std::size_t(bool(line.uncertainty))+std::size_t(line.markerRadius>0);
                if(factor&&(last-first)>cache().budget.overall/sizeof(PrimitiveInstance)/factor)throw Unavailable("Data primitive geometry budget");
                prepare(b,(last-first)*factor,[&](auto stroke,auto marker,auto,auto sample){
                    if(samples){
                        for(auto i=first;i<last;++i)sample(line.point(i),line.uncertainty?line.uncertainty(i):QPointF(NAN,NAN),line.markerRadius,line.whisker);
                        return;
                    }
                    if(line.connected){QPointF previous;bool have=false;double phase=0;
                        for(auto i=first;i<last;++i){auto q=project(line.point(i));if(!finite(q)){have=false;phase=0;continue;}
                            if(have){stroke(previous,q,line.width,line.style,line.color,phase);phase=std::fmod(phase+std::hypot(q.x()-previous.x(),q.y()-previous.y())/dpr,36.);}
                            previous=q;have=true;}
                    }
                    const auto ink=line.errorColor.isValid()?line.errorColor:line.color;
                    if(line.uncertainty)for(auto i=first;i<last;++i){auto p=line.point(i),e=line.uncertainty(i);if(!finite(p)||!finite(e)||e.x()<0||e.y()<0)continue;
                        auto a=project({p.x(),p.y()-e.x()}),z=project({p.x(),p.y()+e.y()});if(!finite(a)||!finite(z))continue;
                        const QPointF half(line.whisker*dpr/2,0);stroke(a,z,1,Qt::SolidLine,ink);stroke(a-half,a+half,1,Qt::SolidLine,ink);stroke(z-half,z+half,1,Qt::SolidLine,ink);
                    }
                    if(line.markerRadius>0)for(auto i=first;i<last;++i)marker(project(line.point(i)),line.markerRadius,line.markerColor.isValid()?line.markerColor:line.color);
                });
                b.samples=samples;b.hasErrors=bool(line.uncertainty);b.hasMarkers=line.markerRadius>0;
                b.errorInk=line.errorColor.isValid()?line.errorColor:line.color;
                b.markerInk=line.markerColor.isValid()?line.markerColor:line.color;
                if(persistent)b.key=key;
            }
        }
        // Small dynamic data annotations/grid/cursor markers use the same
        // native batches, independently of persistent series geometry.
        auto& overlay=primitiveBuffers_.back();
        const auto overlayCount=s.segments.size()+s.errors.size()+s.markers.size()+s.rectangles.size();
        if(!sameOverlay(s,camera)){
        overlayKey_.reset();
        prepare(overlay,s.segments.size()+s.errors.size()*3+s.markers.size()+s.rectangles.size()*4,[&](auto stroke,auto marker,auto fill,auto){
            for(const auto& l:s.segments)stroke(project(l.a),project(l.b),l.width,l.style,l.color);
            for(const auto& e:s.errors){auto a=project({e.center.x(),e.center.y()-e.minus}),z=project({e.center.x(),e.center.y()+e.plus});const QPointF half(3*dpr,0);stroke(a,z,1,Qt::SolidLine,e.color);stroke(a-half,a+half,1,Qt::SolidLine,e.color);stroke(z-half,z+half,1,Qt::SolidLine,e.color);}
            for(const auto&m:s.markers)marker(project(m.center),m.radius,m.color);
            for(const auto&r:s.rectangles){auto a=project(r.coords.topLeft()),z=project(r.coords.bottomRight());if(r.filled)fill(a,z,r.color);else{QPointF b(a.x(),z.y()),c(z.x(),a.y());for(auto edge:{std::make_pair(a,b),std::make_pair(b,z),std::make_pair(z,c),std::make_pair(c,a)})stroke(edge.first,edge.second,1,Qt::SolidLine,r.color);}}
        });
        // Only small decorations are copied as a comparison key. Large
        // consumer-provided overlay arrays remain streaming and bounded.
        if(overlayCount<=512)overlayKey_=OverlayKey{camera,s.segments,s.markers,s.errors,s.rectangles};
        }
        // CPU projection and buffer uploads are complete before timing the
        // generic GL draw pass. Native and generic queries are summed only
        // when all results for the same frame are available.
        if(std::any_of(primitiveBuffers_.begin(),primitiveBuffers_.end(),[](const auto& b){return b.count>0;})){
            beginTimer();
            for(auto& b:primitiveBuffers_)draw(b);
        }
    }
    void bindPalette(Palette palette){
        bindTexture(GL_TEXTURE2,palette_);
        if(paletteIndex_==int(palette))return;
        std::array<unsigned char,350*4> bytes{};
        const auto& table=paletteTable(palette);
        for(int i=0;i<350;++i){bytes[4*i]=qRed(table[i]);bytes[4*i+1]=qGreen(table[i]);bytes[4*i+2]=qBlue(table[i]);bytes[4*i+3]=255;}
        gl_->glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        gl_->glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        gl_->glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,350,1,0,GL_RGBA,GL_UNSIGNED_BYTE,bytes.data());
        paletteIndex_=int(palette);cache().stats.otherBytes+=bytes.size();
    }
    void releaseSpectrum(SpectrumBuffers& buffers){
        if(buffers.positions)gl_->glDeleteBuffers(1,&buffers.positions);
        if(buffers.indices)gl_->glDeleteBuffers(1,&buffers.indices);
        buffers={};
    }
    static std::size_t spectrumBytes(const std::shared_ptr<const spectrum3d::Mesh>& mesh){
        return mesh?mesh->vertices.size()*sizeof(spectrum3d::Position)+
            (mesh->triangles.size()+mesh->lines.size()+mesh->points.size()+mesh->support.size())*sizeof(std::uint32_t):0;
    }
    void bindSpectrum(SpectrumBuffers& buffers,const std::shared_ptr<const spectrum3d::Mesh>& mesh){
        if(!buffers.positions)gl_->glGenBuffers(1,&buffers.positions);
        if(!buffers.indices)gl_->glGenBuffers(1,&buffers.indices);
        if(!buffers.positions||!buffers.indices)throw Unavailable("3D buffer creation failed");
        gl_->glBindBuffer(GL_ARRAY_BUFFER,buffers.positions);
        gl_->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers.indices);
        gl_->glEnableVertexAttribArray(0);
        gl_->glVertexAttribDivisor(0,0);
        gl_->glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(spectrum3d::Position),nullptr);
        if(buffers.mesh.lock()==mesh)return;
        const auto bytes=spectrumBytes(mesh);
        if(bytes>cache().budget.slice)throw Unavailable("3D upload exceeds the renderer slice");
        cache().stage(bytes);
        const auto reset=qScopeGuard([&]{cache().stats.stagingBytes=0;});
        QElapsedTimer clock;clock.start();
        const auto triangles=mesh->triangles.size()*sizeof(std::uint32_t);
        const auto lines=mesh->lines.size()*sizeof(std::uint32_t);
        const auto points=mesh->points.size()*sizeof(std::uint32_t);
        const auto support=mesh->support.size()*sizeof(std::uint32_t);
        gl_->glBufferData(GL_ARRAY_BUFFER,mesh->vertices.size()*sizeof(spectrum3d::Position),mesh->vertices.data(),GL_STATIC_DRAW);
        gl_->glBufferData(GL_ELEMENT_ARRAY_BUFFER,triangles+lines+points+support,nullptr,GL_STATIC_DRAW);
        if(triangles)gl_->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER,0,triangles,mesh->triangles.data());
        if(lines)gl_->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER,triangles,lines,mesh->lines.data());
        if(points)gl_->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER,triangles+lines,points,mesh->points.data());
        if(support)gl_->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER,triangles+lines+points,support,mesh->support.data());
        checkError("3D geometry upload failed");
        cache().uploadMs+=elapsed(clock);cache().stats.otherBytes+=bytes;
        buffers.mesh=mesh;
    }
    void drawSpectrum(const Scene& scene,const Viewport& viewport){
        const auto& view=*scene.spectrum;
        const auto bytes=spectrumBytes(view.mesh)+spectrumBytes(view.selection);
        if(!view.mesh && spectrumBuffers_.positions)releaseSpectrum(spectrumBuffers_);
        if(!view.selection && selectionBuffers_.positions)releaseSpectrum(selectionBuffers_);
        auto account=surface_;
        account.framebuffer=framebufferBytes(viewport)+std::size_t(viewport.framebuffer().width())*viewport.framebuffer().height()*4;
        account.geometry=bytes;
        account.overlay=paletteTable(scene.palette).size()*4;
        if(!cache().surface(state().id,account))throw Unavailable("3D framebuffer/geometry exceeds the shared budget");
        surface_=account;
        if(!view.mesh)return;
        if(!spectrumProgram_&&!program(spectrumProgram_,spectrumVertex,spectrumFragment))
            throw Unavailable("3D shader compilation failed");
        bindPalette(scene.palette);
        gl_->glBindVertexArray(vao_);
        const auto restore=qScopeGuard([&]{
            if(view.viewportPreview)for(GLenum i=0;i<6;++i)gl_->glDisable(GL_CLIP_DISTANCE0+i);
            gl_->glDisable(GL_DEPTH_TEST);
            gl_->glDisable(GL_POLYGON_OFFSET_FILL);
            gl_->glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
            gl_->glLineWidth(1);
            gl_->glPointSize(1);
            gl_->glDisableVertexAttribArray(0);
            spectrumProgram_->release();
        });
        spectrumProgram_->bind();
        spectrumProgram_->setUniformValue("palette",2);
        spectrumProgram_->setUniformValue("transform",view.camera.matrix(double(viewport.physicalPlot.width())/viewport.physicalPlot.height()));
        if(view.viewportPreview)for(GLenum i=0;i<6;++i)gl_->glEnable(GL_CLIP_DISTANCE0+i);
        const auto project=[&](const spectrum3d::Mesh& mesh,bool footprint=false){
            const auto viewTransform=spectrumMeshTransform(view,mesh,footprint);
            if(!viewTransform.visible)return false;
            spectrumProgram_->setUniformValue("clipLower",viewTransform.lower);
            spectrumProgram_->setUniformValue("clipUpper",viewTransform.upper);
            spectrumProgram_->setUniformValue("sourceOrigin",viewTransform.sourceOrigin);
            spectrumProgram_->setUniformValue("targetOrigin",viewTransform.targetOrigin);
            spectrumProgram_->setUniformValue("viewportScale",viewTransform.scale);
            return true;
        };
        gl_->glEnable(GL_DEPTH_TEST);
        gl_->glDepthFunc(GL_LEQUAL);
        bindSpectrum(spectrumBuffers_,view.mesh);
        const auto& mesh=*view.mesh;
        const auto triangles=mesh.triangles.size();
        spectrumProgram_->setUniformValue("ink",0);
        beginTimer();
        if(!mesh.support.empty() && project(mesh,true)){
            spectrumProgram_->setUniformValue("ink",3);
            gl_->glPointSize(2);
            gl_->glDrawElements(GL_POINTS,int(mesh.support.size()),GL_UNSIGNED_INT,
                reinterpret_cast<void*>((triangles+mesh.lines.size()+mesh.points.size())*sizeof(std::uint32_t)));
            spectrumProgram_->setUniformValue("ink",0);
        }
        if(project(mesh)){
            if(view.wireframe){gl_->glPolygonOffset(1,1);gl_->glEnable(GL_POLYGON_OFFSET_FILL);}
            if(triangles)gl_->glDrawElements(GL_TRIANGLES,int(triangles),GL_UNSIGNED_INT,nullptr);
            if(view.wireframe && triangles){
                gl_->glDisable(GL_POLYGON_OFFSET_FILL);
                gl_->glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);
                spectrumProgram_->setUniformValue("ink",1);
                gl_->glDrawElements(GL_TRIANGLES,int(triangles),GL_UNSIGNED_INT,nullptr);
                gl_->glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
                spectrumProgram_->setUniformValue("ink",0);
            }
            if(view.curves && !mesh.lines.empty())gl_->glDrawElements(GL_LINES,int(mesh.lines.size()),GL_UNSIGNED_INT,
                reinterpret_cast<void*>(triangles*sizeof(std::uint32_t)));
            if(view.curves && !mesh.points.empty()){
                gl_->glPointSize(2);
                gl_->glDrawElements(GL_POINTS,int(mesh.points.size()),GL_UNSIGNED_INT,
                    reinterpret_cast<void*>((triangles+mesh.lines.size())*sizeof(std::uint32_t)));
            }
        }
        endTimer();
        if(view.selection && (!view.selection->lines.empty() || !view.selection->points.empty())){
            const auto& selected=*view.selection;
            if(project(selected)){
                bindSpectrum(selectionBuffers_,view.selection);
                gl_->glDisable(GL_DEPTH_TEST);
                spectrumProgram_->setUniformValue("ink",2);
                beginTimer();
                if(!selected.lines.empty())gl_->glDrawElements(GL_LINES,int(selected.lines.size()),GL_UNSIGNED_INT,nullptr);
                if(!selected.points.empty()){
                    gl_->glPointSize(3);
                    gl_->glDrawElements(GL_POINTS,int(selected.points.size()),GL_UNSIGNED_INT,
                        reinterpret_cast<void*>(selected.lines.size()*sizeof(std::uint32_t)));
                }
                endTimer();
            }
        }else if(selectionBuffers_.positions)releaseSpectrum(selectionBuffers_);
        checkError("3D draw failed");
    }
    void drawMap(const Scene&s,const Viewport&v,Range range,Group&g,std::size_t&uploaded){
        auto&d=*s.source;const int w=v.physicalPlot.width(),height=v.physicalPlot.height();if(!w||!height)return;
        if(height>state().caps.maxTexture)throw Unavailable("Viewport lookup exceeds GL texture limit");
        const auto baseBytes=std::size_t(w)*(sizeof(MapRun)+sizeof(int)+64)+slotBytes;
        RasterKey key;key.generation=d.generation();key.owner=d.revisions()->owner;key.coverage=d.coverageRevision();key.camera=s.camera;
        key.size=v.physicalPlot.size();key.dpr=v.dpr;key.logicalWidgetRect=v.logicalWidgetRect;
        const bool geometryChanged=!matches(key,geometryKey_);
        if(geometryChanged){
            QElapsedTimer geometryTimer;geometryTimer.start();
            mapGeometry_={};mappingTextureValid_=false;geometryKey_={};
            Mapping m;std::unordered_map<std::size_t,int> ids;std::vector<int> gridEpochs;
            cache().stage(baseBytes);m.runs.reserve(w);gridEpochs.reserve(w);
            for(int x=0;x<w;){
                int e=d.epochAt(v.physicalCenter(s.camera,x,0).x()),end=x+1;
                while(end<w&&d.epochAt(v.physicalCenter(s.camera,end,0).x())==e)++end;
                if(e>=0){auto[it,added]=ids.emplace(d.axisId(e),m.grids);
                    if(added){++m.grids;gridEpochs.push_back(e);}
                    m.runs.push_back({x,end,e,it->second});}
                x=end;
            }
            if(m.grids>state().caps.maxTexture)throw Unavailable("Too many distinct viewport grids");
            const std::size_t columnCount=std::size_t(m.grids)*height;
            const std::size_t mapBytes=columnCount*sizeof(int);
            std::size_t rangeBytes=std::size_t(m.grids)*sizeof(std::vector<GridRun>);
            cache().stage(baseBytes+mapBytes+rangeBytes+std::size_t(height)*sizeof(double));m.columns.resize(columnCount);m.ranges.resize(m.grids);
            std::vector<double> velocities(height);
            for(int y=0;y<height;++y)velocities[y]=v.physicalCenter(s.camera,0,y).y();
            for(int index=0;index<m.grids;++index){
                const auto&axis=d.record(gridEpochs[index]).velocityKmPerSecond;
                VelocityGrid grid(axis);
                const auto& values=axis.values();
                const auto count=values.size();
                const bool ascending=grid.ascending();
                auto center=[&](std::size_t row){return values[ascending?row:count-1-row];};
                const double lower=grid.edge(0),upper=grid.edge(count);
                // Same double midpoint expression and upper-bin tie rule
                // as VelocityGrid::nearest. Cache immutable axis geometry
                // access for this viewport, not a resampled spectrum.
                auto edge=[&](std::size_t i){const double a=center(i-1);return a+(center(i)-a)/2;};
                auto start=std::size_t(index)*height;
                std::size_t high=count;
                for(int y=0;y<height;++y){
                    const double velocity=velocities[y];
                    int native=-1;
                    if(velocity>=lower&&velocity<=upper){
                        std::size_t lo=0,hi=high;
                        while(lo+1<hi){const auto mid=lo+(hi-lo)/2;if(velocity<edge(mid))hi=mid;else lo=mid;}
                        native=int(ascending?lo:count-1-lo);
                        // Physical y increases as velocity decreases.
                        high=lo+1;
                    }
                    m.columns[start+y]=native;
                }
                auto& ranges=m.ranges[index];
                const auto capacity=std::min<std::size_t>(height,(axis.size()+chunk-1)/chunk);
                rangeBytes+=capacity*sizeof(GridRun);cache().stage(baseBytes+mapBytes+rangeBytes+std::size_t(height)*sizeof(double));ranges.reserve(capacity);
                for(int y=0;y<height;){int c=m.columns[start+y],part=c<0?-1:c/chunk,end=y+1;
                    while(end<height&&(m.columns[start+end]<0?-1:m.columns[start+end]/chunk)==part)++end;
                    if(part>=0)ranges.push_back({y,end,part});
                    y=end;}
            }
            // Include the retained CPU lookup, GPU lookup texture and run
            // metadata in the existing bounded surface accounting.
            reserveSurface(framebufferBytes(v),mapBytes*2+rangeBytes+m.runs.capacity()*sizeof(MapRun));
            mapGeometry_=std::move(m);geometryKey_=key;geometryRangeBytes_=rangeBytes;state().last.geometryMs=elapsed(geometryTimer);
        }
        const auto& m=mapGeometry_;
        const auto mapBytes=m.columns.size()*sizeof(int),rangeBytes=geometryRangeBytes_;
        std::map<GLuint,std::vector<MapInstance>> batches;
        std::size_t instances=0;
        // Count needed resources before uploading, to avoid pathological
        // repeated partial preloads of a working set that cannot fit.
        for(auto r:m.runs){const auto&o=d.record(r.e);double divisor=s.normalized?o.normalization[s.pol]:1.;
            if(!std::isfinite(divisor)||!divisor)continue;
            instances+=m.ranges[r.grid].size();}
        if(instances*slotBytes>cache().budget.cache||((instances+pageRows-1)/pageRows)*pageBytes>cache().budget.cache)throw Unavailable("Visible sample working set exceeds cache");
        std::size_t scratch=std::size_t(m.columns.size())*sizeof(int)+instances*sizeof(MapInstance)*2+paletteTable(s.palette).size()*4;
        cache().stage(baseBytes+mapBytes+rangeBytes+instances*sizeof(MapInstance)*2);
        reserveSurface(framebufferBytes(v),scratch+mapBytes+rangeBytes+m.runs.capacity()*sizeof(MapRun)-paletteTable(s.palette).size()*4,paletteTable(s.palette).size()*4);
        for(auto r:m.runs){const auto&o=d.record(r.e);double divisor=s.normalized?o.normalization[s.pol]:1.;
            if(!std::isfinite(divisor)||!divisor)continue;
            for(auto span:m.ranges[r.grid]){
                const auto& entry=cache().get(*gl_,g,d,r.e,s.pol,span.part,ResourceKind::Sample,uploaded,state().last.frame);
                if(!safeColor(entry.encoding,divisor,range,s.logColor))throw Unavailable("Color precision requires exact software");
                batches[entry.texture].push_back({float(r.x0),float(r.x1),float(span.y0),float(span.y1),float(entry.slot),float(r.grid),float(span.part*chunk),float(divisor)});
            }
        }
        if(m.grids==0)return;
        bindTexture(GL_TEXTURE1,mapping_);gl_->glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);gl_->glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        if(!mappingTextureValid_){
            gl_->glTexImage2D(GL_TEXTURE_2D,0,GL_R32I,height,m.grids,0,GL_RED_INTEGER,GL_INT,m.columns.data());mappingSize_={height,m.grids};
            checkError("Native lookup upload failed");mappingTextureValid_=true;
            cache().stats.otherBytes+=m.columns.size()*sizeof(int);
        }
        bindPalette(s.palette);
        auto bottom=v.framebuffer().height()-v.physicalPlot.y()-height;
        map_->bind();map_->setUniformValue("extent",QVector2D(w,height));map_->setUniformValue("height",float(height));map_->setUniformValue("bottom",float(bottom));
        map_->setUniformValue("lo",float(range.lower));map_->setUniformValue("hi",float(range.upper));map_->setUniformValue("logarithmic",s.logColor);
        map_->setUniformValue("samples",0);map_->setUniformValue("gridMap",1);map_->setUniformValue("palette",2);
        gl_->glBindVertexArray(vao_);gl_->glBindBuffer(GL_ARRAY_BUFFER,instance_);
        gl_->glEnableVertexAttribArray(0);gl_->glEnableVertexAttribArray(1);
        gl_->glVertexAttribPointer(0,4,GL_FLOAT,GL_FALSE,sizeof(MapInstance),nullptr);gl_->glVertexAttribPointer(1,4,GL_FLOAT,GL_FALSE,sizeof(MapInstance),reinterpret_cast<void*>(4*sizeof(float)));
        gl_->glVertexAttribDivisor(0,1);gl_->glVertexAttribDivisor(1,1);
        beginTimer();for(auto&[tex,items]:batches){bindTexture(GL_TEXTURE0,tex);auto bytes=items.size()*sizeof(MapInstance);gl_->glBufferData(GL_ARRAY_BUFFER,bytes,items.data(),GL_STREAM_DRAW);cache().stats.otherBytes+=bytes;gl_->glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,int(items.size()));}
        gl_->glDisableVertexAttribArray(0);gl_->glDisableVertexAttribArray(1);map_->release();checkError("Native map draw failed");
    }
    void drawLines(const Scene&s,const Viewport&v,Group&g,std::size_t&uploaded){
        if(s.camera.x.logarithmic||s.camera.y.logarithmic)throw Unavailable("Log coordinate lines use exact software");
        const auto&d=*s.source;auto xr=s.camera.x.range,yr=s.camera.y.range;
        if(!usableFloat(yr.lower)||!usableFloat(yr.span()))throw Unavailable("Line amplitude precision requires software");
        std::map<std::tuple<bool,GLuint,GLuint>,std::vector<LineInstance>> draws;
        std::size_t count=0,phaseCount=0;
        DashKey signature{xr,yr,v.logicalPlot().size().toSize(),d.displayRevision(),s.normalized,{}};
        auto pattern=[](Qt::PenStyle style){return style==Qt::DashLine?1:style==Qt::DashDotLine?2:0;};
        for(auto t:s.traces){if(!t.validFor(d))continue;auto&o=d.record(t.epoch);VelocityGrid grid(o.velocityKmPerSecond);auto bounds=grid.overlap(xr.lower,xr.upper);
            if(bounds.first==bounds.second)continue;
            auto c=grid.channel(bounds.first),e=grid.channel(bounds.second-1);auto first=std::min(c,e);auto last=std::max(c,e);if(first)--first;if(last+1<o.channels.size())++last;
            const auto parts=last/chunk-first/chunk+1;count+=parts;
            if(t.residentOnly)for(auto part=first/chunk;part<=last/chunk;++part){
                if(!g.entries.count(d.axisKey(t.epoch,part)) || !g.entries.count(d.sampleKey(t.epoch,t.pol,part)))
                    throw Unavailable("Selected spectrum uses native CPU samples");
            }
            if(pattern(t.style)&&(!s.normalized||(std::isfinite(o.normalization[t.pol])&&o.normalization[t.pol]!=0))){
                phaseCount+=parts;signature.rows.emplace_back(d.sampleKey(t.epoch,t.pol,first/chunk),pattern(t.style));
            }
        }
        if(count*slotBytes>cache().budget.cache)throw Unavailable("Line working set exceeds cache");
        if(phaseCount>std::size_t(state().caps.maxTexture))throw Unavailable("Dashed stroke viewport geometry exceeds texture limit");
        constexpr std::size_t batchRows=32;
        const bool newPhase=phaseCount&&(!dashKey_||!(*dashKey_==signature)||dashTextureRows_!=int(phaseCount));
        cache().stage(slotBytes+count*sizeof(LineInstance)*2+(newPhase?batchRows*slotBytes:0));
        reserveSurface(framebufferBytes(v),count*sizeof(LineInstance)*2+phaseCount*slotBytes);
        if(!phaseCount&&dashTextureRows_){gl_->glDeleteTextures(1,&dashPhase_);gl_->glGenTextures(1,&dashPhase_);dashTextureRows_=0;dashKey_.reset();}
        if(newPhase){
            dashKey_.reset();
            bindTexture(GL_TEXTURE2,dashPhase_);
            if(dashTextureRows_!=int(phaseCount)){
                gl_->glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);gl_->glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                gl_->glTexImage2D(GL_TEXTURE_2D,0,GL_R32F,slotWidth,int(phaseCount),0,GL_RED,GL_FLOAT,nullptr);
                checkError("Dashed stroke geometry allocation failed");dashTextureRows_=int(phaseCount);
            }
        }
        gl_->glActiveTexture(GL_TEXTURE0);
        std::vector<float> phases;if(newPhase)phases.reserve(batchRows*slotWidth);
        std::size_t phaseRow=0,phaseUploaded=0;
        auto uploadPhase=[&]{
            if(phases.empty())return;
            QElapsedTimer upload;upload.start();
            bindTexture(GL_TEXTURE2,dashPhase_);const int rows=int(phases.size()/slotWidth);
            gl_->glTexSubImage2D(GL_TEXTURE_2D,0,0,int(phaseUploaded),slotWidth,rows,GL_RED,GL_FLOAT,phases.data());
            checkError("Dashed stroke geometry upload failed");
            cache().stats.otherBytes+=phases.size()*sizeof(float);state().last.geometryMs+=elapsed(upload);
            phaseUploaded+=rows;phases.clear();gl_->glActiveTexture(GL_TEXTURE0);
        };
        for(auto t:s.traces){if(!t.validFor(d))continue;auto&o=d.record(t.epoch);double divisor=s.normalized?o.normalization[t.pol]:1.;
            if(!std::isfinite(divisor)||!divisor)continue;
            if(!usableFloat(divisor))throw Unavailable("Line normalization precision");
            VelocityGrid grid(o.velocityKmPerSecond);auto bounds=grid.overlap(xr.lower,xr.upper);if(bounds.first==bounds.second)continue;
            auto c=grid.channel(bounds.first),e=grid.channel(bounds.second-1);auto first=std::min(c,e),last=std::max(c,e);if(first)--first;if(last+1<o.channels.size())++last;
            double phase=0.;const int style=pattern(t.style);
            for(auto part=first/chunk;part<=last/chunk;++part){
                auto n=std::min<std::size_t>(slotWidth,o.channels.size()-part*chunk);if(n<2)continue;
                const auto& axis=cache().get(*gl_,g,d,t.epoch,t.pol,part,ResourceKind::Axis,uploaded,state().last.frame);
                const auto& row=cache().get(*gl_,g,d,t.epoch,t.pol,part,ResourceKind::Sample,uploaded,state().last.frame);
                double shift=(axis.encoding.origin-xr.lower)/xr.span(),scale=axis.encoding.span/xr.span();
                double xe=(std::abs(shift)+std::abs(scale))*4e-7+axis.encoding.error*std::abs(scale);
                double ye=(row.encoding.error/std::abs(divisor)+4e-7*(row.encoding.maxAbs/std::abs(divisor)+std::abs(yr.lower)))/yr.span();
                if(!std::isfinite(xe)||!std::isfinite(ye)||xe*v.physicalPlot.width()>.25||ye*v.physicalPlot.height()>.25||!usableFloat(row.encoding.maxAbs/std::abs(divisor)))throw Unavailable("Line projection requires double software");
                const auto dashRow=phaseRow;
                if(style){
                    if(newPhase){
                        QElapsedTimer prepare;prepare.start();
                        auto base=phases.size();phases.resize(base+slotWidth,0.f);
                        const auto offset=part*chunk;
                        const double xScale=v.logicalPlot().width()/xr.span(),yScale=v.logicalPlot().height()/(yr.span()*divisor);
                        const double period=style==1?6.:9.;
                        o.flux[t.pol].visit([&](const auto& values){
                            for(std::size_t j=0;j<n;++j){
                                phases[base+j]=float(phase);
                                if(j+1>=n)continue;
                                const double a=values[offset+j],b=values[offset+j+1];
                                if(!std::isfinite(a)||!std::isfinite(b)){phase=0;continue;}
                                const double dx=(o.velocityKmPerSecond[offset+j+1]-o.velocityKmPerSecond[offset+j])*xScale,dy=(b-a)*yScale;
                                const double distance=std::sqrt(dx*dx+dy*dy);
                                if(!std::isfinite(distance)){phase=0;continue;}
                                phase+=distance;
                                if(phase>=period)phase-=period*std::floor(phase/period);
                            }
                        });
                        state().last.geometryMs+=elapsed(prepare);
                        if(phases.size()>=batchRows*slotWidth)uploadPhase();
                    }
                    ++phaseRow;
                }
                draws[{t.width>1,row.texture,axis.texture}].push_back({float(row.slot),float(axis.slot),float(n),float(divisor),float(shift),float(scale),float(style),float(dashRow),float(t.color.redF()),float(t.color.greenF()),float(t.color.blueF()),float(t.color.alphaF()),float(t.width)});
            }
        }
        if(newPhase){uploadPhase();dashKey_=std::move(signature);}
        auto setup=[&](QOpenGLShaderProgram& shader){
            shader.bind();shader.setUniformValue("samples",0);shader.setUniformValue("axisData",1);shader.setUniformValue("dashPhases",2);
            shader.setUniformValue("logicalSize",QVector2D(v.logicalPlot().width(),v.logicalPlot().height()));
            shader.setUniformValue("yLower",float(yr.lower));shader.setUniformValue("ySpan",float(yr.span()));
        };
        if(!draws.empty()&&std::get<0>(draws.rbegin()->first)&&!stroke_&&
           !program(stroke_,lineVert,strokeFrag,strokeGeom)){
            stroke_.reset();
            throw Unavailable("Native stroke shader failed");
        }
        bindTexture(GL_TEXTURE2,dashPhase_);gl_->glBindVertexArray(vao_);
        gl_->glBindBuffer(GL_ARRAY_BUFFER,instance_);
        for(int attr=0;attr<3;++attr){gl_->glEnableVertexAttribArray(attr);gl_->glVertexAttribPointer(attr,4,GL_FLOAT,GL_FALSE,sizeof(LineInstance),reinterpret_cast<void*>(std::size_t(attr)*4*sizeof(float)));gl_->glVertexAttribDivisor(attr,1);}
        gl_->glEnableVertexAttribArray(3);
        gl_->glVertexAttribPointer(3,1,GL_FLOAT,GL_FALSE,sizeof(LineInstance),reinterpret_cast<void*>(offsetof(LineInstance,width)));
        gl_->glVertexAttribDivisor(3,1);
        setup(*line_);
        bool thickActive=false;
        beginTimer();for(auto&[route,items]:draws){
            const auto [thick,samples,axes]=route;
            if(thick&&!thickActive){
                setup(*stroke_);
                stroke_->setUniformValue("physicalSize",QVector2D(v.physicalPlot.width(),v.physicalPlot.height()));
                stroke_->setUniformValue("dpr",float(v.dpr));
                gl_->glEnable(GL_BLEND);
                gl_->glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
                thickActive=true;
            }
            bindTexture(GL_TEXTURE0,samples);bindTexture(GL_TEXTURE1,axes);
            auto bytes=items.size()*sizeof(LineInstance);gl_->glBufferData(GL_ARRAY_BUFFER,bytes,items.data(),GL_STREAM_DRAW);cache().stats.otherBytes+=bytes;
            gl_->glDrawArraysInstanced(GL_LINES,0,chunk*2,int(items.size()));}
        for(int attr=0;attr<4;++attr)gl_->glDisableVertexAttribArray(attr);
        if(thickActive){gl_->glDisable(GL_BLEND);stroke_->release();}
        else line_->release();
        checkError("Native line draw failed");
    }
public:
    explicit GLCanvas(RenderHost&h):QOpenGLWidget(&h),h_(h){setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);QSurfaceFormat f=QSurfaceFormat::defaultFormat();f.setRenderableType(QSurfaceFormat::OpenGL);f.setVersion(3,3);f.setProfile(QSurfaceFormat::CoreProfile);f.setSamples(0);if(state().scene.spectrum)f.setDepthBufferSize(24);setFormat(f);}
    ~GLCanvas()override{cleanup();}
    void collectObsolete(){
        auto* source=state().scene.source;
        if(!pendingRaster_.isNull() && (!source || pendingKey_.generation!=source->generation() || pendingKey_.display!=source->displayRevision()))clearPending();
        const bool obsoleteGeometry=!source||geometryKey_.generation!=source->generation();
        if(obsoleteGeometry){
            dashKey_.reset();
            mapGeometry_={};geometryKey_={};geometryRangeBytes_=0;mappingTextureValid_=false;
        }
        if(!ready_||!context()||!isValid())return;
        makeCurrent();
        if(QOpenGLContext::currentContext()==context()){
            if(state().scene.spectrum){
                const auto& spectrum=*state().scene.spectrum;
                if(!spectrum.mesh || spectrumBuffers_.mesh.lock()!=spectrum.mesh)releaseSpectrum(spectrumBuffers_);
                if(!spectrum.selection || selectionBuffers_.mesh.lock()!=spectrum.selection)releaseSpectrum(selectionBuffers_);
                surface_.geometry=spectrumBytes(spectrumBuffers_.mesh.lock())+spectrumBytes(selectionBuffers_.mesh.lock());
                cache().surface(state().id,surface_);
                doneCurrent();return;
            }
            for(auto& b:primitiveBuffers_)releasePrimitive(b);primitiveBuffers_.clear();overlayKey_.reset();if(obsoleteGeometry&&mapping_){gl_->glDeleteTextures(1,&mapping_);gl_->glGenTextures(1,&mapping_);gl_->glDeleteTextures(1,&dashPhase_);gl_->glGenTextures(1,&dashPhase_);dashTextureRows_=0;mappingSize_={};surface_.geometry=0;cache().surface(state().id,surface_);}auto&g=cache().groups.at(group_);cache().synchronize(*gl_,g);cache().sweep(*gl_,g);cache().finish(*gl_,g);doneCurrent();}
    }
protected:
    void initializeGL()override{
        QElapsedTimer t;t.start();auto&i=state();auto*c=context();i.caps={};
        // Probe the actual context even if it cannot run our 3.3 shaders.
        auto* functions=c->functions();functions->initializeOpenGLFunctions();
        auto str=[&](GLenum key){return QString::fromLatin1(reinterpret_cast<const char*>(functions->glGetString(key)));};
        auto f=c->format();i.caps.major=f.majorVersion();i.caps.minor=f.minorVersion();i.caps.swapInterval=f.swapInterval();i.caps.vendor=str(GL_VENDOR);i.caps.renderer=str(GL_RENDERER);i.caps.version=str(GL_VERSION);
        if(f.majorVersion()>=2)i.caps.glsl=str(GL_SHADING_LANGUAGE_VERSION);
        functions->glGetIntegerv(GL_MAX_TEXTURE_SIZE,&i.caps.maxTexture);
        if(f.majorVersion()>=3)functions->glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS,&i.caps.maxArrayLayers);
        cache().lastGpu=i.caps;
        gl_=QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_3_3_Core>(c);
        if(!gl_||c->isOpenGLES()||!gl_->initializeOpenGLFunctions()){fail("OpenGL 3.3 core unavailable");return;}
        if(i.caps.maxTexture<slotWidth){fail("Texture limit insufficient");return;}
        i.caps.supported=true;i.caps.timerQueries=true;cache().lastGpu=i.caps;
        if(!program(map_,mapVert,mapFrag)||!program(line_,lineVert,lineFrag)||!program(primitive_,primitiveVert,primitiveFrag)){i.initMs=elapsed(t);fail("Shader compilation/link failed");return;}
        group_=c->shareGroup();cache().attach(group_);attached_=true;
        gl_->glGenVertexArrays(1,&vao_);gl_->glGenBuffers(1,&instance_);gl_->glGenTextures(1,&mapping_);gl_->glGenTextures(1,&palette_);gl_->glGenTextures(1,&dashPhase_);
        if(!vao_||!instance_||!mapping_||!palette_||!dashPhase_){fail("GL object creation failure");return;}
        destroyConnection_=connect(c,&QOpenGLContext::aboutToBeDestroyed,this,[this]{cleanup();});
        ready_=true;i.initMs=elapsed(t);
    }
    void paintGL()override{
        auto&i=state();i.start();QElapsedTimer cpu;cpu.start();Range range=i.last.colorRange;
        if(!ready_){QPainter p(this);try{paintSoftware(p,i.scene,i.vp,range,cache().budget.staging/4,&i.axes);}catch(...){i.last.usable=false;}p.end();i.last.pending=true;i.last.reason=i.caps.reason;i.last.cpuMs=elapsed(cpu);i.finish();return;}
        auto&g=cache().groups.at(group_);
        if(!g.synchronized){i.last.pending=true;i.last.usable=false;i.last.reason="GL synchronization failed";fail(i.last.reason);i.finish();return;}
        cache().synchronize(*gl_,g);cache().sweep(*gl_,g);pollQueries();
        std::size_t uploaded=0;cache().uploadMs=0;
        activeQuery_=0;frameQueries_={};queryIncomplete_=false;
        auto&v=i.vp;auto&s=i.scene;
        gl_->glBindFramebuffer(GL_FRAMEBUFFER,defaultFramebufferObject());gl_->glViewport(0,0,v.framebuffer().width(),v.framebuffer().height());gl_->glDisable(GL_SCISSOR_TEST);gl_->glDisable(GL_BLEND);gl_->glDisable(GL_DEPTH_TEST);gl_->glClearColor(s.background.redF(),s.background.greenF(),s.background.blueF(),1);gl_->glClear(s.spectrum ? GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT);
        try{
            if(h_.forceAllocationFailure)throw Unavailable("Forced GPU allocation failure");
            reserveSurface(framebufferBytes(v));
            auto r=v.physicalPlot;gl_->glViewport(r.x(),v.framebuffer().height()-r.y()-r.height(),r.width(),r.height());gl_->glEnable(GL_SCISSOR_TEST);gl_->glScissor(r.x(),v.framebuffer().height()-r.y()-r.height(),r.width(),r.height());
            if(s.spectrum && r.width()>0 && r.height()>0)drawSpectrum(s,v);
            else {
                if(s.source&&s.source->size()&&r.width()>0&&r.height()>0){gl_->glActiveTexture(GL_TEXTURE0);if(s.map)drawMap(s,v,range,g,uploaded);else drawLines(s,v,g,uploaded);}
                endTimer();
                drawPrimitives(s,v);
            }
            i.last.gpu=true;
        }catch(const Pending&){i.last.pending=true;i.last.reason="Incremental upload";}catch(const Unavailable&e){i.last.reason=e.what();}catch(const std::bad_alloc&){i.last.reason="CPU staging allocation failed";}
        i.last.uploadMs=cache().uploadMs;
        endTimer();
        if(frameQueries_.count){
            if(i.last.gpu&&!queryIncomplete_){frameQueries_.frame=i.last.frame;frameQueries_.epoch=cache().profilingEpoch;queries_.push_back(frameQueries_);}
            else gl_->glDeleteQueries(frameQueries_.count,frameQueries_.names.data());
        }
        gl_->glDisable(GL_SCISSOR_TEST);gl_->glBindVertexArray(0);gl_->glBindBuffer(GL_ARRAY_BUFFER,0);gl_->glActiveTexture(GL_TEXTURE0);
        cache().finish(*gl_,g);
        // The data pass uses a sub-viewport. Qt's GL paint engine must
        // target the complete physical FBO, including the surrounding axes.
        gl_->glViewport(0,0,v.framebuffer().width(),v.framebuffer().height());
        QOpenGLPaintDevice paintDevice(v.framebuffer());
        paintDevice.setDevicePixelRatio(v.dpr);
        QPainter p(&paintDevice);
        if(i.last.gpu){
            clearPending();auto& manager=cache();
            const auto occupied=manager.stats.cacheBytes+manager.stats.surfaceBytes;
            const auto scratch=std::min({8*MiB,manager.budget.staging,occupied<manager.budget.overall?manager.budget.overall-occupied:std::size_t(0)});
            manager.stage(scratch);
            if(s.spectrum)paintSpectrumAxes(p,s,v);
            else paintAxesAndOverlay(p,s,v,range,&state().axes,scratch,false);
            manager.stats.stagingBytes=0;
        }
        else{
            try{paintFallback(p,s,v,range);}
            catch(const std::exception&e){cache().stats.stagingBytes=0;clearPending();i.last.usable=false;i.last.pending=true;fail(QString::fromLatin1(e.what()));}
        }
        p.end();
        i.last.cpuMs=elapsed(cpu);i.finish();
        if(i.last.pending){QPointer<GLCanvas> self(this);QTimer::singleShot(0,&h_,[self]{if(self&&self->h_.canvas()==self&&self->isVisible())self->update();});}
    }
};

RenderHost::RenderHost(Scene&s,ResourceManager&m,BackendChoice b,QWidget*parent):QWidget(parent),impl_(std::make_unique<Impl>(*this,s,m,b)){
    impl_->layout=new QVBoxLayout(this);impl_->layout->setContentsMargins(0,0,0,0);m.impl_->hosts.push_back(this);recreate(m.impl_->choice.value_or(b));
}
RenderHost::~RenderHost(){auto& m=*impl_->manager.impl_;impl_->cancelRequest("destroyed");m.hosts.erase(std::remove(m.hosts.begin(),m.hosts.end(),this),m.hosts.end());if(impl_->child)impl_->child->removeEventFilter(this);delete impl_->child;impl_->child=nullptr;}
QSize RenderHost::minimumSizeHint() const{return impl_->minimumHint.isValid()?impl_->minimumHint:QWidget::minimumSizeHint();}
QSize RenderHost::sizeHint() const{return impl_->preferredHint.isValid()?impl_->preferredHint:QWidget::sizeHint();}
void RenderHost::setLayoutHints(QSize minimum,QSize preferred){
    auto&i=*impl_;if(i.minimumHint==minimum&&i.preferredHint==preferred)return;
    i.minimumHint=minimum;i.preferredHint=preferred;updateGeometry();
}
void RenderHost::recreate(BackendChoice b){
    auto&i=*impl_;++i.activityGeneration;i.paintAwaitingSwap=false;i.cancelRequest("backend recreation");if(i.child){QEvent cancel(QEvent::UngrabMouse);if(inputHandler)inputHandler(i.child,&cancel);i.drag=i.selecting=false;i.rubber=nullptr;i.child->removeEventFilter(this);delete i.child;i.child=nullptr;}
    i.choice=b;i.caps={};i.last={};i.scheduled=false;i.actual=ActualBackend::Awaiting;i.fallbackReason.clear();i.gpuTiming={0,-1};i.readyLatencyMs=i.latestReadyLatencyMs=i.schedulingMs=i.renderWorkMs=-1;i.readyFrame=0;
    // Offscreen/minimal are deterministic CPU fallback; no private QPA calls.
    if(b==BackendChoice::Software||QApplication::platformName()=="offscreen"||QApplication::platformName()=="minimal"){
        i.child=new SoftwareCanvas(*this);i.caps.reason=b==BackendChoice::Software?"software requested":"No native GL surface on this QPA";
        i.setActual(b==BackendChoice::Software?ActualBackend::CPU:ActualBackend::CPUFallback,i.caps.reason);
    }else{
        auto*gl=new GLCanvas(*this);i.child=gl;
        connect(gl,&QOpenGLWidget::frameSwapped,this,[this]{auto&i=*impl_;++i.swaps;if(i.paintAwaitingSwap&&isVisible()&&!window()->isMinimized())++i.visibleSwaps;i.paintAwaitingSwap=false;i.swapMs=i.swapRequest.isValid()?elapsed(i.swapRequest):-1;i.last.swapMs=i.swapMs;if(swapped)swapped();});
        // QOpenGLWidget may never initialize if the platform creates no context.
        QPointer<GLCanvas> ptr(gl);QTimer::singleShot(500,this,[this,ptr]{if(ptr&&impl_->child==ptr&&isVisible()&&!ptr->isValid())forceSoftware("GL context unavailable");});
    }
    i.rubber=new QRubberBand(QRubberBand::Rectangle,i.child);i.child->installEventFilter(this);i.layout->addWidget(i.child);i.child->show();requestFrame();
}
void RenderHost::releaseHiddenSurface(){
    if(isVisible())return;
    auto&i=*impl_;
    if(auto* gl=qobject_cast<QOpenGLWidget*>(i.child)){
        if(gl->isValid())recreate(i.choice);
    }else{
        if(auto* software=dynamic_cast<SoftwareCanvas*>(i.child))software->releaseRaster();
        i.manager.impl_->releaseSurface(i.id);
    }
}
void RenderHost::forceSoftware(QString reason){
    auto caps=impl_->caps;auto requested=impl_->choice;
    recreate(BackendChoice::Software);impl_->choice=requested;impl_->caps=caps;impl_->caps.reason=std::move(reason);
    impl_->setActual(ActualBackend::CPUFallback,impl_->caps.reason);
}
void RenderHost::setViewportLayout(std::function<Viewport(QSize,double)> policy){impl_->viewportLayout=std::move(policy);requestFrame();}
void RenderHost::setAxisDecorations(std::function<std::vector<AxisDecoration>(const Viewport&)> policy){impl_->axisDecorations=std::move(policy);requestFrame();}
void RenderHost::bindColorMapping(ColorMapping* mapping){
    auto&i=*impl_;disconnect(i.mappingConnection);i.mapping=mapping;i.automaticPending=false;
    if(mapping)i.mappingConnection=connect(mapping,&ColorMapping::changed,this,[this]{if(!impl_->publishingAutomatic)requestFrame();});
    requestFrame();
}
void RenderHost::requestAutomaticColorRange(){impl_->automaticPending=true;requestFrame();}
void RenderHost::beginPreparation(){
    auto&i=*impl_;auto&m=*i.manager.impl_;
    if(!m.profiling||!isVisible())return;
    if(i.preparationDepth++==0)i.preparation.start();
}
void RenderHost::endPreparation(){
    auto&i=*impl_;if(i.preparationDepth>0&&--i.preparationDepth==0)i.preparedMs+=elapsed(i.preparation);
}
void RenderHost::requestFrame(){
    auto&i=*impl_;auto&m=*i.manager.impl_;
    ++i.redrawRequests;++m.redrawRequests;
    if(i.scheduled||i.request.isValid()){++i.coalescedRequests;++m.coalescedRequests;}
    i.scheduled=true;
    if(i.child&&isVisible()&&i.child->isVisible()&&!window()->isMinimized()){
        if(!i.request.isValid()){
            i.request.start();i.ticketWork=i.ticketQueue=i.ticketEnd=i.ticketPreparation=0;
        }
        i.latestRequest.start();m.beginWorkspace(i.id);i.child->update();
    }else if(i.request.isValid())i.cancelRequest("hidden");
}
void RenderHost::setDiagnosticName(QString name){impl_->diagnosticName=std::move(name);}
PlotDiagnostics RenderHost::diagnostics()const{
    const auto&i=*impl_;
    const bool upload=i.last.pending&&i.last.reason=="Incremental upload";
    return {i.id,i.diagnosticName.isEmpty()?objectName():i.diagnosticName,i.fallbackReason,isVisible(),i.scheduled,upload,i.last.pending&&!upload,
        i.choice,i.actual,i.caps,i.last,i.gpuTiming,i.readyLatencyMs,i.latestReadyLatencyMs,i.schedulingMs,i.renderWorkMs,i.readyFrame,i.frames,i.fallbackFrames,i.unavailableFrames,i.redrawRequests,i.coalescedRequests};
}
bool RenderHost::hasPendingFrame()const{return impl_->scheduled||impl_->last.pending;}
void ResourceManager::setBackendChoice(BackendChoice b){
    impl_->requireThread();const bool initial=!impl_->choice;impl_->choice=b;
    std::vector<QPointer<RenderHost>> targets;targets.reserve(impl_->hosts.size());
    for(auto* h:impl_->hosts)targets.emplace_back(h);
    for(auto& h:targets)if(h&&(!initial||h->impl_->choice!=b))h->recreate(b);
}
void ResourceManager::trimInactiveSurfaces(const QWidget* incoming){
    auto& m=*impl_;m.requireThread();
    const auto occupied=[&]{return m.stats.cacheBytes+m.stats.surfaceBytes+m.stats.stagingBytes;};
    const auto threshold=m.budget.overall-m.budget.overall/4;
    if(occupied()<=threshold)return;
    // Never change GL context ownership inside a paint. Activation is the
    // safe point to reclaim hidden primary surfaces under pressure.
    std::vector<QPointer<RenderHost>> candidates;
    for(auto* h:m.hosts)if(!h->isVisible()&&(!incoming||(incoming!=h&&!incoming->isAncestorOf(h))))candidates.emplace_back(h);
    for(auto& h:candidates){if(occupied()<=threshold)break;if(h)h->releaseHiddenSurface();}
}
bool ResourceManager::detailedProfiling()const{return impl_->profiling;}
void ResourceManager::setDetailedProfiling(bool enabled){
    impl_->requireThread();if(impl_->profiling==enabled)return;
    impl_->profiling=enabled;++impl_->profilingEpoch;impl_->clearWorkspace();
    for(auto* h:impl_->hosts){h->impl_->cancelRequest();h->impl_->timings.clear();h->impl_->gpuTiming={0,-1};}
}
std::vector<PlotDiagnostics> ResourceManager::plotDiagnostics()const{
    impl_->requireThread();std::vector<PlotDiagnostics> out;out.reserve(impl_->hosts.size());
    for(auto* h:impl_->hosts)out.push_back(h->diagnostics());
    return out;
}
FrameActivity ResourceManager::primaryFrameActivity()const{
    impl_->requireThread();
    for(auto* h:impl_->hosts){
        const auto& i=*h->impl_;
        if(!h->isVisible()||h->window()->isMinimized()||!i.child||!i.child->isVisible())continue;
        const bool gl=qobject_cast<QOpenGLWidget*>(i.child)!=nullptr;
        return {i.id,i.activityGeneration,i.diagnosticName,gl,gl?i.visibleSwaps:i.visiblePaints};
    }
    return {};
}
DiagnosticsSnapshot ResourceManager::diagnostics()const{
    auto&m=*impl_;m.requireThread();DiagnosticsSnapshot out;
    out.budgets=m.budget;out.resources=counters();out.lastGpu=m.lastGpu;out.detailedProfiling=m.profiling;
    out.fallbackReasons=m.fallbackReasons;out.fallbackEvents=m.fallbackEvents;out.fallbackFrames=m.fallbackFrames;out.unavailableFrames=m.unavailableFrames;
    out.redrawRequests=m.redrawRequests;out.coalescedRequests=m.coalescedRequests;
    out.plots=plotDiagnostics();
    out.cancelledRequests=m.cancelledRequests;out.cancelledBatches=m.cancelledBatches;out.failedBatches=m.failedBatches;
    out.workspaceTimings.assign(m.latency.begin(),m.latency.end());for(const auto& t:m.latency)if(!t.cancelled&&!t.failed)out.workspaceLatencyMs.push_back(t.readyMs);auto sorted=out.workspaceLatencyMs;
    std::sort(sorted.begin(),sorted.end());auto percentile=[&](double q){return sorted.empty()?-1.:sorted[std::size_t(std::ceil(q*sorted.size()))-1];};
    out.p50=percentile(.50);out.p95=percentile(.95);out.p99=percentile(.99);return out;
}
void ResourceManager::resetStatistics(){
    auto&m=*impl_;m.requireThread();auto&s=m.stats;
    s.sampleUploads=s.sampleBytes=s.axisUploads=s.axisBytes=s.otherBytes=s.hits=s.misses=s.evictions=s.retired=0;
    s.peakOwnedBytes=s.cacheBytes+s.surfaceBytes+s.stagingBytes;s.peakStagingBytes=s.stagingBytes;
    m.fallbackReasons.clear();m.fallbackEvents=m.fallbackFrames=m.unavailableFrames=m.redrawRequests=m.coalescedRequests=0;
    m.latency.clear();m.clearWorkspace();m.cancelledRequests=m.cancelledBatches=m.failedBatches=0;++m.profilingEpoch;
    for(auto*h:m.hosts){auto&i=*h->impl_;i.cancelRequest();i.frames=i.fallbackFrames=i.unavailableFrames=i.redrawRequests=i.coalescedRequests=0;i.timings.clear();i.gpuTiming={0,-1};i.readyLatencyMs=i.latestReadyLatencyMs=i.schedulingMs=i.renderWorkMs=-1;i.readyFrame=0;i.preparedMs=0;}
}
const FrameMetrics&RenderHost::lastFrame()const{return impl_->last;}
ResourceCounters RenderHost::resourceCounters()const{return impl_->manager.counters();}
const Capabilities&RenderHost::capabilities()const{return impl_->caps;}
const Viewport&RenderHost::viewport()const{return impl_->vp;}
double RenderHost::initializationMs()const{return impl_->initMs;}
double RenderHost::latestSwapMs()const{return impl_->swapMs;}
std::uint64_t RenderHost::swapCount()const{return impl_->swaps;}
std::vector<GpuTiming>RenderHost::takeGpuTimings(){std::vector<GpuTiming> t;t.swap(impl_->timings);return t;}
QImage RenderHost::capture(){if(auto*g=qobject_cast<QOpenGLWidget*>(impl_->child))return g->grabFramebuffer();return impl_->child->grab().toImage();}
QWidget*RenderHost::canvas()const{return impl_->child;}
void RenderHost::collectObsolete(){
    impl_->statistics.collectObsolete(impl_->scene.source);
    if(auto* gl=dynamic_cast<GLCanvas*>(impl_->child))gl->collectObsolete();
    if(auto* software=dynamic_cast<SoftwareCanvas*>(impl_->child))software->releaseRaster();
}
bool RenderHost::eventFilter(QObject*o,QEvent*e){
    auto&i=*impl_;if(o!=i.child)return QWidget::eventFilter(o,e);
    if(e->type()==QEvent::Show||e->type()==QEvent::Hide){++i.activityGeneration;i.paintAwaitingSwap=false;}
    auto&s=i.scene;const bool hasNative=s.source&&s.source->size();
    if(e->type()==QEvent::Resize||e->type()==QEvent::Show){
        requestFrame();
        if(e->type()==QEvent::Show){
            QPointer<QOpenGLWidget> gl=qobject_cast<QOpenGLWidget*>(i.child);
            if(gl)QTimer::singleShot(500,this,[this,gl]{if(gl&&canvas()==gl&&isVisible()&&!gl->isValid())forceSoftware("GL context unavailable");});
        }
        return false;
    }
    if(e->type()==QEvent::Hide)i.cancelRequest("hidden");
    if(inputHandler)return inputHandler(i.child,e);
    if(e->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape){i.selecting=i.drag=false;i.rubber->hide();return true;}
    if(e->type()==QEvent::Hide||e->type()==QEvent::UngrabMouse){i.selecting=i.drag=false;i.rubber->hide();}
    auto clampCamera=[&]{if(!s.map||!hasNative)return;auto bound=[](Axis& a,Range full){if(!full.valid()||a.logarithmic)return;double width=a.range.span();if(width>=full.span()){a.range=full;return;}if(a.range.lower<full.lower)a.range={full.lower,full.lower+width};if(a.range.upper>full.upper)a.range={full.upper-width,full.upper};};bound(s.camera.x,s.source->timeRange());bound(s.camera.y,s.source->velocityRange());};
    if(e->type()==QEvent::Wheel){auto*w=static_cast<QWheelEvent*>(e);auto p=w->position();auto r=i.vp.logicalPlot();if(r.isEmpty())return false;
        double f=std::pow(.85,w->angleDelta().y()/120.);if(p.x()>=r.left()&&p.x()<=r.right())s.camera.x.zoom(f,(p.x()-r.left())/r.width());if(p.y()>=r.top()&&p.y()<=r.bottom())s.camera.y.zoom(f,(r.bottom()-p.y())/r.height());clampCamera();++s.cameraRevision;requestFrame();return true;}
    if(e->type()==QEvent::MouseButtonPress){auto*m=static_cast<QMouseEvent*>(e);if(m->button()==Qt::MiddleButton&&i.vp.logicalPlot().contains(m->position())){i.drag=true;i.previous=m->position();return true;}if(m->button()==Qt::LeftButton&&i.vp.logicalPlot().contains(m->position())){i.selecting=true;i.boxStart=m->position();return true;}}
    if(e->type()==QEvent::MouseMove){auto*m=static_cast<QMouseEvent*>(e);auto p=m->position();
        if(i.drag){auto d=p-i.previous;s.camera.x.pan(-d.x()/i.vp.logicalPlot().width());s.camera.y.pan(d.y()/i.vp.logicalPlot().height());i.previous=p;clampCamera();++s.cameraRevision;requestFrame();return true;}
        if(i.selecting){if((p-i.boxStart).manhattanLength()>=8){i.rubber->setGeometry(QRect(i.boxStart.toPoint(),p.toPoint()).normalized().intersected(i.vp.logicalPlot().toRect()));i.rubber->show();}return true;}
        if(s.map&&hasNative&&i.vp.logicalPlot().contains(p)){s.interaction.move(*s.source,i.vp.coordinate(s.camera,p),s.pol,s.normalized);++s.overlayRevision;}return false;}
    if(e->type()==QEvent::MouseButtonRelease){auto*m=static_cast<QMouseEvent*>(e);i.drag=false;if(i.selecting){i.selecting=false;i.rubber->hide();auto p=m->position();auto delta=p-i.boxStart;
        if(std::abs(delta.x())>=10&&std::abs(delta.y())>=10){auto a=i.vp.coordinate(s.camera,i.boxStart),b=i.vp.coordinate(s.camera,p);Range xr{std::min(a.x(),b.x()),std::max(a.x(),b.x())},yr{std::min(a.y(),b.y()),std::max(a.y(),b.y())};if(xr.valid()&&yr.valid()){s.camera.x.range=xr;s.camera.y.range=yr;clampCamera();++s.cameraRevision;}}
        else if(s.map&&hasNative&&i.vp.logicalPlot().contains(p)){s.interaction.select(*s.source,i.vp.coordinate(s.camera,p),s.pol,s.normalized);++s.overlayRevision;}
        requestFrame();return true;}}
    return false;
}
} // namespace rt4plot
