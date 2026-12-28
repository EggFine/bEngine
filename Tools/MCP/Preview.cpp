#include "Preview.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

namespace be::mcp {
namespace {
using glm::vec3;
using glm::vec2;
constexpr int width=640,height=480;

std::string encode(const std::vector<uint8_t>& bytes) {
    static constexpr char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i=0;i<bytes.size();i+=3) {
        unsigned bits=unsigned(bytes[i])<<16;
        if (i+1<bytes.size()) bits|=unsigned(bytes[i+1])<<8;
        if (i+2<bytes.size()) bits|=bytes[i+2];
        out+=alphabet[bits>>18];
        out+=alphabet[bits>>12&63];
        out+=i+1<bytes.size()?alphabet[bits>>6&63]:'=';
        out+=i+2<bytes.size()?alphabet[bits&63]:'=';
    }
    return out;
}

} // namespace

std::string encodePng(std::vector<uint32_t>& pixels,int width,int height) {
    if (width<=0 || height<=0 || pixels.size()!=size_t(width)*height) throw std::invalid_argument("Invalid image size");
    std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> surface(
        SDL_CreateSurfaceFrom(width,height,SDL_PIXELFORMAT_ARGB8888,pixels.data(),width*4),SDL_DestroySurface);
    std::unique_ptr<SDL_IOStream,decltype(&SDL_CloseIO)> stream(SDL_IOFromDynamicMem(),SDL_CloseIO);
    if (!surface || !stream || !SDL_SavePNG_IO(surface.get(),stream.get(),false))
        throw std::runtime_error(SDL_GetError());
    auto size=SDL_GetIOSize(stream.get());
    if (size<=0 || SDL_SeekIO(stream.get(),0,SDL_IO_SEEK_SET)<0) throw std::runtime_error(SDL_GetError());
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (SDL_ReadIO(stream.get(),bytes.data(),bytes.size())!=bytes.size()) throw std::runtime_error(SDL_GetError());
    return encode(bytes);
}

namespace {
struct Canvas {
    std::vector<uint32_t> pixels=std::vector<uint32_t>(width*height);
    std::vector<float> depth=std::vector<float>(width*height,-1e20f);

    // Orthographic projection keeps world depth affine inside each triangle.
    void triangle(vec3 a,vec3 b,vec3 c,uint32_t rgb) {
        vec3 u=b-a,v=c-a;
        float area=u.x*v.y-u.y*v.x;
        if (std::abs(area)<.001f) return;
        vec2 lo=glm::max(vec2(0),vec2(glm::min(a,glm::min(b,c))));
        vec2 hi=glm::min(vec2(width-1,height-1),vec2(glm::max(a,glm::max(b,c))));
        for (int y=int(lo.y);y<=hi.y;++y) for (int x=int(lo.x);x<=hi.x;++x) {
            auto p=vec2(x,y)-vec2(a);
            float s=(p.x*v.y-p.y*v.x)/area, t=(p.y*u.x-p.x*u.y)/area;
            if (s<0 || t<0 || s+t>1.00001f) continue;
            float z=a.z+s*u.z+t*v.z;
            int k=y*width+x;
            if (z>depth[k]) { depth[k]=z; pixels[k]=rgb; }
        }
    }
};

uint32_t color(vec3 c) {
    auto v=glm::uvec3(glm::clamp(c,0.f,1.f)*255.f+.5f);
    return 0xff000000u | (v.r<<16) | (v.g<<8) | v.b;
}
} // namespace

std::string renderBoxes(const play::Prefab& prefab,const std::vector<glm::mat4>& transforms) {
    const auto view=glm::normalize(vec3(4,3,6)),right=glm::normalize(vec3(6,0,-4)),up=glm::cross(view,right);
    auto project=[&](vec3 p) { return vec3(glm::dot(p,right),-glm::dot(p,up),glm::dot(p,view)); };
    struct Box { vec3 corners[8]; const play::Surface* material; };
    std::vector<Box> boxes;
    vec2 lo(1e20f),hi(-1e20f);
    for (size_t i=0;i<transforms.size();++i) {
        const auto& part=prefab.parts[i];
        if (!part.visible) continue;
        auto& box=boxes.emplace_back();
        box.material=&prefab.materials.at(part.material);
        for (int j=0;j<8;++j) {
            vec3 local=vec3(j&1,(j>>1)&1,(j>>2)&1)-.5f;
            vec3 p=transforms[i]*glm::vec4(local,1);
            box.corners[j]=p;
            vec2 q=project(p);
            lo=glm::min(lo,q);
            hi=glm::max(hi,q);
        }
    }
    if (boxes.empty()) { lo=vec2(-1); hi=vec2(1); }
    auto extent=glm::max(hi-lo,vec2(.01f));
    float scale=.80f*std::min(width/extent.x,height/extent.y);
    vec2 offset=vec2(width,height)*.5f-(lo+hi)*(.5f*scale);
    Canvas canvas;
    for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
        auto q=(vec2(x,y)-offset)/scale;
        auto p=q.x*right-q.y*up;
        p-=view*(p.y/view.y);
        auto grid=glm::abs(vec2(p.x,p.z)-glm::round(vec2(p.x,p.z)))*scale;
        float line=scale>=8 && std::min(grid.x,grid.y)<.65f?.045f:0.f;
        canvas.pixels[y*width+x]=color(vec3(.067,.101,.155)+line+.052f*y/height);
    }
    const int faces[][4]={{0,1,3,2},{4,6,7,5},{0,4,5,1},{2,3,7,6},{0,2,6,4},{1,5,7,3}};
    const auto light=glm::normalize(vec3(-.5,1,.7));
    for (auto& box:boxes) {
        vec3 screen[8];
        for (int j=0;j<8;++j) {
            auto q=project(box.corners[j]);
            screen[j]=vec3(vec2(q)*scale+offset,q.z);
        }
        for (auto& f:faces) {
            auto& p=box.corners;
            auto n=glm::cross(p[f[1]]-p[f[0]],p[f[2]]-p[f[0]]);
            if (glm::dot(n,view)>=0) continue;
            float diffuse=std::max(0.f,glm::dot(-glm::normalize(n),light));
            const auto& m=*box.material;
            auto ink=color(glm::sqrt(m.color)*(.51f+.55f*diffuse+.13f*std::min(3.f,m.emission)));
            canvas.triangle(screen[f[0]],screen[f[1]],screen[f[2]],ink);
            canvas.triangle(screen[f[0]],screen[f[2]],screen[f[3]],ink);
        }
    }
    return encodePng(canvas.pixels,width,height);
}
} // namespace be::mcp
