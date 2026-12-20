#include "Cloth.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace be::character {
using glm::vec3;
namespace {
vec3 limit(vec3 v,float radius){
    const float l2=glm::dot(v,v);
    return l2>radius*radius?v*(radius/std::sqrt(l2)):v;
}
void constrain(vec3& x,vec3 anchor,vec3 normal,float travel,float backstop,
               std::span<const ClothCapsule> body){
    for(const auto& c:body){
        const auto axis=c.b-c.a;
        const auto center=c.a+axis*glm::clamp(glm::dot(x-c.a,axis)/std::max(1.e-8f,glm::dot(axis,axis)),0.f,1.f);
        const auto delta=x-center;
        const float d2=glm::dot(delta,delta);
        if(d2<c.radius*c.radius)
            x=center+(d2>1.e-10f?delta/std::sqrt(d2):normal)*c.radius;
    }
    vec3 d=x-anchor;
    d+=normal*std::max(0.f,-backstop-glm::dot(d,normal));
    x=anchor+limit(d,travel);
}
}

void ClothMesh::addPanel(std::span<const Point> panel,unsigned cols,bool wrap){
    if(cols<(wrap?3u:2u)||panel.size()%cols||panel.size()/cols<2)
        throw std::invalid_argument("Invalid cloth grid");
    const auto first=uint32_t(points.size()), rows=uint32_t(panel.size()/cols);
    points.insert(points.end(),panel.begin(),panel.end());
    const auto link=[&](unsigned i,unsigned j,float compliance,bool warp=false){
        const float len=glm::distance(points[i].rest,points[j].rest);
        if(len>1.e-6f)links.push_back({i,j,len,compliance,warp});
    };
    for(unsigned y=0;y<rows;y++)for(unsigned x=0;x<cols;x++){
        const unsigned i=first+y*cols+x,next=first+y*cols+(x+1)%cols;
        if(y)link(i-cols,i,.000016f,true);
        if(y>=2)link(i-2*cols,i,.00041f); // resist folding back on itself
        if(wrap || x+1<cols){
            link(i,next,.000037f);
            if(y){link(i-cols,next,.00015f);link(next-cols,i,.00015f);}
        }
    }
}

void Cloth::simulate(const ClothMesh& mesh,std::span<const ClothTarget> targets,
                     std::span<glm::vec4> output,float dt,std::span<const ClothCapsule> body,vec3 wind){
    const size_t count=mesh.points.size();
    if(targets.size()!=count||output.size()!=count)throw std::invalid_argument("Cloth binding mismatch");
    bool snap=particles.size()!=count || dt>.125f || dt<0 || !std::isfinite(dt);
    for(size_t i=0;!snap&&i<count;++i)
        snap=glm::distance(particles[i].anchor,targets[i].position)>.85f;
    if(snap || colliders.size()!=body.size())colliders.assign(body.begin(),body.end());
    if(snap){
        particles.resize(count);
        for(size_t i=0;i<count;i++){
            const auto x=targets[i].position;
            particles[i]={x,{},x,x,targets[i].outward,0,0};
            output[i]={};
        }
        return;
    }
    if(dt<=1.e-6f){
        for(size_t i=0;i<count;i++){
            const auto& s=particles[i];
            output[i]=glm::vec4(s.x-s.anchor,s.fold);
        }
        return;
    }
    const int steps=std::max(1,int(std::ceil(dt*120.f-.0001f)));
    const float h=dt/steps, invH2=1.f/(h*h);
    lengths.resize(mesh.links.size());
    lambdas.resize(mesh.links.size());
    // Interpolate moving attachments over short substeps. Inertia stays in world
    // space even if a character reverses direction or turns on the spot.
    for(int step=1;step<=steps;step++){
        const float blend=1.f/float(steps-step+1);
        // Keep collision geometry at the same simulation time as the skin.
        for(size_t i=0;i<body.size();i++){
            auto& c=colliders[i];
            c.a=glm::mix(c.a,body[i].a,blend);
            c.b=glm::mix(c.b,body[i].b,blend);
            c.radius=glm::mix(c.radius,body[i].radius,blend);
        }
        for(size_t i=0;i<count;i++){
            auto& s=particles[i];
            const auto& p=mesh.points[i];
            s.old=s.x;
            const vec3 advance=(targets[i].position-s.anchor)*blend;
            s.anchor+=advance;
            if(p.travel==0){s.x=s.anchor;continue;}
            const auto normal=glm::mix(s.outward,targets[i].outward,blend);
            s.outward=glm::dot(normal,normal)>1.e-8f?glm::normalize(normal):targets[i].outward;
            const float decay=std::exp(-h*std::sqrt(p.stiffness)*.85f);
            s.velocity+=h*(vec3(0,-9.81f,0)+2.6f*(wind-s.velocity));
            s.velocity=glm::mix(advance/h,s.velocity,decay);
            const float k=p.stiffness*h*h;
            s.x=s.anchor+(s.x-s.anchor+s.velocity*h)/(1.f+k);
        }
        for(size_t j=0;j<mesh.links.size();j++){
            const auto& l=mesh.links[j];
            auto& a=particles[l.a];auto& b=particles[l.b];
            const float span=glm::distance(a.anchor,b.anchor);
            // The skin can shorten dramatically in a crouch. Only the residual
            // strain goes into the coarse mesh; excess fabric goes into folds.
            lengths[j]=span+glm::clamp(l.length-span,-.055f*l.length,.12f*l.length);
            if(l.warp){
                const float squeeze=glm::clamp(1.f-span/l.length,0.f,.55f);
                a.strain=std::max(a.strain,squeeze);
                b.strain=std::max(b.strain,squeeze);
            }
            lambdas[j]=0;
        }
        for(int pass=0;pass<4;pass++){
            for(size_t k=0;k<mesh.links.size();k++){
                const size_t j=pass%2?mesh.links.size()-1-k:k;
                const auto& l=mesh.links[j];
                auto& a=particles[l.a].x;auto& b=particles[l.b].x;
                const float wa=mesh.points[l.a].travel>0?1.f:0.f,wb=mesh.points[l.b].travel>0?1.f:0.f;
                const vec3 delta=b-a;
                const float d=glm::length(delta);
                if(d<1.e-6f||wa+wb==0)continue;
                const float alpha=l.compliance*invH2;
                const float dl=(lengths[j]-d-alpha*lambdas[j])/(wa+wb+alpha);
                lambdas[j]+=dl;
                const vec3 correction=delta*(dl/d);
                a-=wa*correction;b+=wb*correction;
            }
            for(size_t i=0;i<count;i++)if(mesh.points[i].travel>0){
                auto& s=particles[i];
                const auto& p=mesh.points[i];
                constrain(s.x,s.anchor,s.outward,p.travel*glm::clamp(targets[i].mobility,0.f,1.f),
                          p.backstop,colliders);
            }
        }
        for(size_t i=0;i<count;i++){
            auto& s=particles[i];
            s.velocity=limit((s.x-s.old)/h,14.f);
            const vec3 delta=s.x-s.anchor;
            const float energy=std::min(1.f,2.3f*s.strain+targets[i].compression+
                                        9.f*std::abs(glm::dot(delta,s.outward)));
            const float targetFold=mesh.points[i].travel>0?energy*glm::clamp(targets[i].mobility,0.f,1.f):0.f;
            s.fold=glm::mix(s.fold,targetFold,1.f-std::exp(-h*21.f));
            output[i]=glm::vec4(delta,s.fold);
            s.strain=0;
        }
    }
}
} // namespace be::character
