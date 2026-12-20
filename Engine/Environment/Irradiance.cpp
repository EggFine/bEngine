#include "Environment/Irradiance.hpp"
#include "Assets/TextureCook.hpp"
#include "Scene/Mesh.hpp"
#include "Renderer/SceneView.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <thread>

namespace be {
namespace {
using glm::vec3;
using glm::ivec3;
using glm::vec2;
constexpr int stride=3;
struct Hit {
    uint32_t albedo{};
    ivec3 air{};
    vec3 n{};
};
struct Grid {
    ivec3 size;
    std::vector<uint32_t> voxels;
    bool valid(ivec3 c) const {
        return unsigned(c.x)<unsigned(size.x)&&unsigned(c.y)<unsigned(size.y)&&unsigned(c.z)<unsigned(size.z);
    }
    size_t index(ivec3 c) const {return (c.z*size.y+c.y)*size.x+c.x;}

    // Rasterize a triangle along its dominant axis. Keep the closed shells
    // of walls and slabs, with the material of the first surface hit.
    void triangle(vec3 a,vec3 b,vec3 c,uint32_t color){
        const auto normal=glm::cross(b-a,c-a);
        const auto n=glm::abs(normal);
        int k=n.x>n.y?0:1;
        if(n.z>n[k])k=2;
        if(n[k]<.018f)return;
        const int u=(k+1)%3,v=(k+2)%3;
        auto lo=glm::min(a,glm::min(b,c)),hi=glm::max(a,glm::max(b,c));
        if(glm::any(glm::lessThan(hi,vec3(0)))||glm::any(glm::greaterThanEqual(lo,vec3(size))))return;
        const auto bounds=vec3(size-1);
        ivec3 start(glm::clamp(lo,vec3(0),bounds)),stop(glm::clamp(hi,vec3(0),bounds));
        auto ab=b-a,ac=c-a;
        const auto det=1.f/normal[k];
        for(int j=start[v];j<=stop[v];++j)for(int i=start[u];i<=stop[u];++i){
            const float x=i+.5f-a[u],y=j+.5f-a[v];
            const float s=(x*ac[v]-y*ac[u])*det,t=(y*ab[u]-x*ab[v])*det;
            if(s<-.0001f||t<-.0001f||s+t>1.0001f)continue;
            ivec3 cell;cell[u]=i;cell[v]=j;
            cell[k]=int(std::floor(a[k]+s*ab[k]+t*ac[k]));
            if(valid(cell))voxels[index(cell)]=color;
        }
    }

    Hit trace(ivec3 c,vec3 dir,float limit) const {
        const ivec3 step{dir.x>=0?1:-1,dir.y>=0?1:-1,dir.z>=0?1:-1};
        const vec3 inv=vec3(1)/glm::max(glm::abs(dir),vec3(1.e-6f));
        vec3 next=inv*.5f;
        for(;;){
            int k=next.x<next.y?0:1;
            if(next.z<next[k])k=2;
            if(next[k]>limit)return {};
            next[k]+=inv[k];c[k]+=step[k];
            if(!valid(c))return {};
            const auto packed=voxels[index(c)];
            if(packed){
                vec3 n{};n[k]=-float(step[k]);
                c[k]-=step[k];
                return {packed,c,n};
            }
        }
    }
};

vec3 representative(const Material& m,const Mesh& mesh){
    vec3 color(m.base);
    if(m.textures[0]<0)return color;
    const auto& tex=mesh.textures.at(m.textures[0]);
    if(!tex.width||!tex.height||(tex.format==TextureFormat::RGBA8&&tex.rgba.size()!=size_t(tex.width)*tex.height*4))
        throw std::invalid_argument("Invalid indirect-light texture");
    vec3 sum{};
    for(uint32_t v=0;v<16;++v)for(uint32_t u=0;u<16;++u){
        const auto x=(2*u+1)*tex.width/32,y=(2*v+1)*tex.height/32;
        const auto p=texel(tex,x,y);
        const vec3 srgb=vec3(p[0],p[1],p[2])/255.f;
        sum+=tex.srgb?glm::pow(srgb,vec3(2.2f)):srgb;
    }
    return color*(sum/256.f);
}

void voxelize(Grid& grid,const Mesh& mesh,vec3 origin,float scale){
    std::vector<vec3> colors;
    for(const auto& m:mesh.materials)colors.push_back(representative(m,mesh));
    for(const auto& part:mesh.parts){
        const auto& m=mesh.materials.at(part.material);
        if(m.alpha!=AlphaMode::Opaque||m.unlit||m.environment||m.animatedCaster||m.waterSurface)continue;
        if(part.indexCount%3||size_t(part.firstIndex)+part.indexCount>mesh.indices.size())
            throw std::invalid_argument("Invalid indirect-light draw range");
        vec2 basis=part.drawDistance>0?part.placement:vec2(1,0);
        const auto offset=(part.drawDistance>0?vec3(part.originHeight):vec3(0))-origin;
        const float yScale=glm::length(basis);
        const auto position=[&](vec3 p){return (offset+vec3(basis.x*p.x+basis.y*p.z,
            p.y*yScale,basis.x*p.z-basis.y*p.x))*scale;};
        for(size_t i=part.firstIndex;i<size_t(part.firstIndex)+part.indexCount;i+=3){
            const auto& a=mesh.vertices.at(mesh.indices[i]);
            const auto& b=mesh.vertices.at(mesh.indices[i+1]);
            const auto& c=mesh.vertices.at(mesh.indices[i+2]);
            auto tint=colors[part.material]*vec3(a.color+b.color+c.color)/3.f;
            auto q=glm::uvec3(glm::clamp(tint,0.f,.92f)*255.f+.5f);
            grid.triangle(position(a.position),position(b.position),position(c.position),
                          0xff000000u|q.x|(q.y<<8)|(q.z<<16));
        }
    }
}
// Bin lights by radius so only surfaces inside their influence need to
// trace a second visibility segment. Light positions are in voxel units.
struct LightBins {
    static constexpr int side=12;
    ivec3 size;
    std::vector<std::vector<PointLight>> bins;
    size_t index(ivec3 c)const{return (c.z*size.y+c.y)*size.x+c.x;}
    LightBins(ivec3 extent,vec3 origin,float scale,std::span<const PointLight> lights):
        size((extent+ivec3(side-1))/side),bins(size_t(size.x)*size.y*size.z){
        for(auto light:lights){
            vec3 p=(vec3(light.positionRadius)-origin)*scale;
            float r=light.positionRadius.w*scale;
            if(!(r>0.f&&std::isfinite(r)&&std::isfinite(glm::length(p))))continue;
            light.positionRadius={p,r};
            auto box=[&](vec3 c){return ivec3(glm::clamp(c/float(side),vec3(0),vec3(size-1)));};
            auto a=box(p-r),b=box(p+r);
            for(int z=a.z;z<=b.z;++z)for(int y=a.y;y<=b.y;++y)for(int x=a.x;x<=b.x;++x)
                bins[index({x,y,z})].push_back(light);
        }
    }
    vec3 incoming(const Grid& grid,const Hit& hit,float scale)const{
        vec3 sum{};
        for(const auto& light:bins[index(hit.air/side)]){
            const vec3 delta=vec3(light.positionRadius)-vec3(hit.air)-.5f;
            const float d2=glm::dot(delta,delta),radius=light.positionRadius.w;
            if(d2>=radius*radius||d2<.001f)continue;
            const float dist=std::sqrt(d2);
            const vec3 dir=delta/dist;
            const float cosine=glm::dot(hit.n,dir);
            if(cosine<=0||grid.trace(hit.air,dir,dist-.56f).albedo)continue;
            const float edge=1.f-d2/(radius*radius);
            float cone=1;
            if(light.spot.w>0){
                // Matches spotCone in Material.slang.
                const float inner=glm::mix(light.spot.w,1.f,.45f);
                const float t=glm::clamp((glm::dot(-dir,vec3(light.spot))-light.spot.w)/std::max(inner-light.spot.w,1e-4f),0.f,1.f);
                cone=t*t*(3-2*t);
            }
            const float falloff=cone*cosine*edge*edge/(.39f+d2/(scale*scale));
            sum+=vec3(light.colorIntensity)*(light.colorIntensity.w*falloff);
        }
        return sum;
    }
};
void encode(IrradianceVolume& out,ivec3 p,vec3 rgb,float alpha){
    size_t i=4*((p.z*3*out.size.y+p.y)*out.size.x+p.x);
    auto c=glm::sqrt(glm::clamp(rgb,0.f,1.f));
    for(int k=0;k<3;++k)out.rgba[i+k]=uint8_t(255*c[k]+.5f);
    out.rgba[i+3]=uint8_t(255*glm::clamp(alpha,0.f,1.f)+.5f);
}
}

std::shared_ptr<const IrradianceVolume> bakeIrradiance(const Mesh& mesh,const ProbeSettings& s,
                                                      std::span<const PointLight> fixedLights){
    if(!(s.spacing>0&&std::isfinite(s.spacing)&&s.traceDistance>0&&std::isfinite(s.traceDistance)
         &&s.rays>=8&&s.rays<=256&&glm::length(s.sunDirection)>.001f&&std::isfinite(glm::length(s.sunDirection))))
        throw std::invalid_argument("Invalid probe settings");
    auto cells=glm::ceil((s.maximum-s.minimum)/s.spacing);
    if(!glm::all(glm::greaterThan(cells,vec3(0)))||!glm::all(glm::lessThanEqual(cells,vec3(512)))||
       cells.x*cells.y*cells.z>1400000.f)
        throw std::invalid_argument("Invalid probe extent or excessive probe count");
    auto out=std::make_shared<IrradianceVolume>();
    out->first=s.minimum+vec3(s.spacing*.5f);
    out->spacing=s.spacing;out->size=ivec3(cells);
    out->sunDirection=glm::normalize(s.sunDirection);
    const auto size=out->size;
    out->rgba.resize(size_t(size.x)*size.y*size.z*12);
    Grid grid{size*stride,{}};
    grid.voxels.resize(size_t(grid.size.x)*grid.size.y*grid.size.z);
    const float scale=stride/s.spacing;
    voxelize(grid,mesh,s.minimum,scale);
    const LightBins sources(grid.size,s.minimum,scale,fixedLights);

    // A stable spherical Fibonacci sequence. Project upper-hemisphere sky
    // visibility separately from diffuse transfer off the first visible hit.
    std::vector<vec3> directions;
    float skyWeight=0;
    for(int i=0;i<s.rays;++i){
        const float y=(2*i+1.f)/s.rays-1.f;
        const float r=std::sqrt(1-y*y),a=i*2.39996323f;
        directions.emplace_back(r*std::cos(a),y,r*std::sin(a));
        skyWeight+=std::max(y,0.f);
    }
    const float limit=s.traceDistance*scale;
    std::atomic_int slice{};
    auto worker=[&]{
        for(;;){
            const int z=slice.fetch_add(1);
            if(z>=size.z)return;
            for(int y=0;y<size.y;++y)for(int x=0;x<size.x;++x){
                const ivec3 p{x,y,z};
                auto start=p*stride+ivec3(stride/2);
                if(grid.voxels[grid.index(start)]!=0){
                    // Move a buried probe to adjacent air, preferring up.
                    for(auto step:{ivec3(0,1,0),ivec3(0,-1,0),ivec3(1,0,0),ivec3(-1,0,0),ivec3(0,0,1),ivec3(0,0,-1)})
                        if(grid.valid(start+step)&&!grid.voxels[grid.index(start+step)]){start+=step;break;}
                }
                vec3 ambient{},solar{},local{};
                float open=0;
                for(auto d:directions){
                    const auto hit=grid.trace(start,d,limit);
                    if(!hit.albedo){open+=std::max(0.f,d.y);continue;}
                    const auto b=hit.albedo;
                    vec3 albedo=vec3(b&255,(b>>8)&255,(b>>16)&255)/255.f;
                    float sun=glm::dot(out->sunDirection,hit.n);
                    if(sun>0&&!grid.trace(hit.air,out->sunDirection,limit*2).albedo)solar+=albedo*sun;
                    const float sky=grid.trace(hit.air,{0,1,0},limit).albedo?.075f:1.f;
                    ambient+=albedo*(.5f+.5f*hit.n.y)*sky;
                    if(!fixedLights.empty())local+=albedo*sources.incoming(grid,hit,scale);
                }
                encode(*out,p,ambient/float(s.rays),open/skyWeight);
                const bool exposed=!grid.trace(start,{0,1,0},float(grid.size.y)).albedo;
                encode(*out,p+ivec3(0,size.y,0),solar/float(s.rays),float(exposed));
                encode(*out,p+ivec3(0,2*size.y,0),local/float(s.rays),1.f);
            }
        }
    };
    {
        std::vector<std::jthread> jobs;
        const auto count=std::min(unsigned(size.z),std::clamp(std::thread::hardware_concurrency(),1u,6u));
        for(unsigned i=1;i<count;++i)jobs.emplace_back(worker);
        worker();
    }
    return out;
}
}
