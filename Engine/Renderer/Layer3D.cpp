#include "Renderer/Layer3D.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace be {
namespace {
using namespace glm;
struct Corner {
    vec4 clip;
    vec3 shade;
};
struct Projected {
    vec2 p;
    float z, reciprocal;
    vec3 shade;
};

float edge(vec2 a, vec2 b) { return a.x*b.y - a.y*b.x; }

uint8_t encode(float value) {
    return uint8_t(std::sqrt(std::clamp(value, 0.f, 1.f))*255.f+.5f);
}

vec3 unit(vec3 v) {
    const float l = dot(v,v);
    return l > 1.e-12f ? v/std::sqrt(l) : vec3(0);
}

struct Target {
    Extent size;
    float* depth;
    uint8_t* color;

    Projected project(const Corner& v) const {
        const float r = 1.f/v.clip.w;
        return {{(.5f+.5f*v.clip.x*r)*size.width, (.5f-.5f*v.clip.y*r)*size.height},
                v.clip.z*r, r, v.shade*r};
    }

    void triangle(Projected a, Projected b, Projected c) const {
        const vec2 ab=b.p-a.p, ac=c.p-a.p;
        const float area=edge(ab,ac);
        if (std::abs(area)<1.e-6f) return;
        const auto lo=glm::min(a.p,glm::min(b.p,c.p)), hi=glm::max(a.p,glm::max(b.p,c.p));
        const int x0=std::max(0,int(lo.x)), x1=std::min(size.width,int(hi.x)+1);
        const int y0=std::max(0,int(lo.y)), y1=std::min(size.height,int(hi.y)+1);
        const float inv=1.f/area;
        for (int y=y0; y<y1; ++y) {
            for (int x=x0; x<x1; ++x) {
                const vec2 ap=vec2(x+.5f,y+.5f)-a.p;
                const float v=edge(ap,ac)*inv, w=edge(ab,ap)*inv, u=1.f-v-w;
                if (u<-.00001f || v<-.00001f || w<-.00001f) continue;
                const float z=u*a.z + v*b.z + w*c.z;
                const int index=y*size.width+x;
                if (z>=depth[index]) continue;
                depth[index]=z;
                const auto linear=(u*a.shade+v*b.shade+w*c.shade) /
                    (u*a.reciprocal+v*b.reciprocal+w*c.reciprocal);
                auto* p=color+4*index;
                p[0]=encode(linear.r); p[1]=encode(linear.g); p[2]=encode(linear.b); p[3]=255;
            }
        }
    }

    void clip(Corner a, Corner b, Corner c) const {
        // Clip in homogeneous space before dividing. A clipped triangle has
        // at most one additional vertex per plane.
        constexpr vec4 planes[]{{0,0,1,0},{0,0,-1,1},{1,0,0,1},{-1,0,0,1},{0,1,0,1},{0,-1,0,1}};
        std::array<Corner,10> input{a,b,c}, output{};
        int count=3;
        for (const auto& plane : planes) {
            int n=0;
            auto prev=input[count-1];
            float d=dot(plane,prev.clip);
            for (int i=0;i<count;++i) {
                const auto& cur=input[i];
                const float e=dot(plane,cur.clip);
                if ((d<0)!=(e<0)) {
                    const float t=d/(d-e);
                    output[n++]={mix(prev.clip,cur.clip,t),mix(prev.shade,cur.shade,t)};
                }
                if (e>=0) output[n++]=cur;
                prev=cur;
                d=e;
            }
            if (n<3) return;
            std::copy_n(output.begin(),n,input.begin());
            count=n;
        }
        for (int i=0;i<count;++i) if (input[i].clip.w<1.e-6f) return;
        for (int i=2;i<count;++i) triangle(project(input[0]),project(input[i-1]),project(input[i]));
    }
};

bool inside(const vec4& p) {
    return p.w>1.e-6f && std::abs(p.x)<=p.w && std::abs(p.y)<=p.w && p.z>=0 && p.z<=p.w;
}

bool finite(vec4 a) { return !any(isnan(a)) && !any(isinf(a)); }
} // namespace

std::span<const uint8_t> LayerBuffer::render(Extent pixels, const Layer3D& view) {
    if (pixels.width<1 || pixels.height<1 || pixels.width>4096 || pixels.height>4096)
        throw std::invalid_argument("Invalid 3D layer extent");
    const size_t n=size_t(pixels.width)*pixels.height;
    depth_.assign(n,2.f);
    color_.assign(n*4,0);
    const Target target{pixels,depth_.data(),color_.data()};
    const auto sun=unit(view.toLight);
    std::vector<Corner> corners;
    for (const auto& model : view.models) {
        if (!model.mesh || model.mesh->indices.size()%3!=0)
            throw std::invalid_argument("Invalid layer mesh");
        const auto& mesh=*model.mesh;
        const auto basis=mat3(model.transform);
        if (std::abs(determinant(basis))<1.e-12f) throw std::invalid_argument("Singular layer transform");
        const auto normals=transpose(inverse(basis));
        corners.clear();
        corners.reserve(mesh.vertices.size());
        for (const auto& v : mesh.vertices) {
            const auto p=model.transform*vec4(v.position,1);
            const auto normal=unit(normals*v.normal), eye=unit(view.eye-vec3(p));
            const float diffuse=std::max(0.f,dot(normal,sun));
            const float rim=1.f-std::clamp(dot(normal,eye),0.f,1.f);
            const float spec=std::max(0.f,dot(normal,unit(sun+eye)));
            const auto& s = model.surface;
            const bool shaded = s.mapped || s.roughness >= 0;
            const float rough = std::clamp(s.mapped ? v.uv1.x : s.roughness, .03f, 1.f);
            const float glow = s.emission * (s.mapped ? std::clamp(v.uv1.y, 0.f, 1.f) : 1.f);
            const float power = shaded ? 8.f + 168.f*(1-rough)*(1-rough) : 40.f;
            const float gloss = shaded ? s.specular*(1-.92f*rough) : view.gloss;
            const auto lit=(view.ambient+view.light*diffuse+vec3(glow))*model.tint*vec3(v.color)
                + gloss*(std::pow(spec,power)+.30f*rim*rim*rim)*view.light;
            const auto clip=view.viewProjection*p;
            if (!finite(clip) || !finite(vec4(lit,1))) throw std::invalid_argument("Non-finite layer vertex");
            corners.push_back({clip,lit});
        }
        for (size_t i=0;i<mesh.indices.size();i+=3) {
            const auto& a=corners.at(mesh.indices[i]);
            const auto& b=corners.at(mesh.indices[i+1]);
            const auto& c=corners.at(mesh.indices[i+2]);
            if (inside(a.clip) && inside(b.clip) && inside(c.clip))
                target.triangle(target.project(a),target.project(b),target.project(c));
            else target.clip(a,b,c);
        }
    }
    return color_;
}
} // namespace be
