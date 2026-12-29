#include "WallView.hpp"
#include "Renderer/Layer3D.hpp"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace be::play {
namespace {
using namespace glm;
using std::array;
// Articulated test suit in the bind pose of Human::adult().
const vec3 shell{.96f,.36f,.022f},gold{1,.56f,.06f},dark{.018f,.035f,.06f},steel{.09f,.14f,.19f},ivory{.88f,.92f,.94f},cyan{.015f,.73f,.70f},ink{.006f,.012f,.025f};
const vec3 verticalUp{0,1,0};
float curve(float f,float n){return std::copysign(std::pow(std::abs(f),n),f);}
void connectRing(Mesh& m,int v,int cols){
    unsigned k=unsigned(v),a=k-cols;
    m.indices.insert(m.indices.end(),{a-1,a,k-1,k-1,k,a});
}
void form(Mesh& mesh,vec3 color,vec3 mid,vec3 r,float shape=1.f,quat rot={1,0,0,0},float stretch=0,int rings=12,int sides=20){
    for(int a=0;a<=rings;a++){
        float lat=(a/float(rings)-.5f)*pi<float>();
        float sy=sin(lat),c=cos(lat);
        for(int b=0;b<=sides;++b){
            float angle=b*2*pi<float>()/sides;
            vec3 d{c*cos(angle),sy,c*sin(angle)};
            vec3 p{curve(d.x,shape),curve(d.y,shape),curve(d.z,shape)};
            vec3 n{curve(d.x,2-shape),curve(d.y,2-shape),curve(d.z,2-shape)};
            p*=r;
            p.y+=sy>0?stretch:-stretch;
            int v=int(mesh.vertices.size());
            mesh.vertices.push_back({mid+rot*p,rot*normalize(n/r),{color,1}});
            if(a&&b)connectRing(mesh,v,sides+1);
        }
    }
}
void capsule(Mesh& m,vec3 a,vec3 b,float r,vec3 color,float from,float to,float round=1.f){
    vec3 d=normalize(b-a);
    auto rot=angleAxis(acos(clamp(d.y,-1.f,1.f)),normalize(cross(verticalUp,d)));
    auto u=mix(a,b,from),v=mix(a,b,to);
    form(m,color,.5f*(u+v),{r,r*round,r},.78f,rot,length(v-u)*.5f,14);
}
array<Mesh,16> suit(){
    array<Mesh,16> m;
    form(m[0],dark,{0,.94f,0},{.168f,.104f,.126f},.67f);
    form(m[0],shell,{0,.982f,.004f},{.177f,.06f,.133f},.48f);
    form(m[0],dark,{0,.985f,.134f},{.067f,.041f,.01f},.37f);
    form(m[0],gold,{0,.986f,.145f},{.045f,.012f,.004f},.5f);
    form(m[1],steel,{0,1.1f,0},{.134f,.132f,.112f},.8f);
    for(int i=0;i<3;++i)form(m[1],dark,{0,1.062f+i*.043f,0},{.14f,.015f,.116f},.6f);
    form(m[2],dark,{0,1.326f,0},{.178f,.184f,.131f},.8f);
    form(m[2],shell,{0,1.368f,.004f},{.192f,.136f,.142f},.65f);
    form(m[2],ivory,{0,1.35f,.112f},{.135f,.095f,.04f},.58f);
    form(m[2],dark,{0,1.375f,.151f},{.063f,.021f,.008f},.5f);
    form(m[2],cyan,{0,1.376f,.159f},{.038f,.007f,.004f},.6f);
    form(m[2],steel,{0,1.507f,.018f},{.057f,.096f,.056f},.61f);
    form(m[2],steel,{0,1.36f,-.111f},{.095f,.105f,.039f},.5f);
    form(m[3],shell,{0,1.67f,.036f},{.103f,.121f,.111f},.68f,quat(1,0,0,0),0,18,32);
    form(m[3],ink,{0,1.673f,.076f},{.108f,.053f,.083f},.51f);
    form(m[3],cyan,{0,1.68f,.159f},{.059f,.006f,.004f},.56f);
    form(m[3],dark,{0,1.584f,.052f},{.065f,.043f,.069f},.69f);
    for(int side=0;side<2;++side){
        float s=side?-1.f:1.f;int u=side?7:4,l=side?13:10;
        form(m[3],dark,{s*.105f,1.668f,.01f},{.014f,.043f,.044f},.82f);
        form(m[3],ivory,{s*.117f,1.668f,.01f},{.011f,.028f,.028f});
        vec3 shoulder{.19f*s,1.404f,.011f},elbow{.359f*s,1.211f,.008f},wrist{.494f*s,1.084f,.199f},fingers{.553f*s,.99f,.32f};
        vec3 hip{.11f*s,.938f,-.016f},knee{.155f*s,.51f,.019f},ankle{.195f*s,.089f,.009f};
        form(m[u],dark,shoulder,vec3(.079f));
        capsule(m[u],shoulder,elbow,.052f,dark,0,1);
        capsule(m[u],shoulder,elbow,.079f,shell,.07f,.32f,.51f);
        capsule(m[u],shoulder,elbow,.060f,ivory,.41f,.74f,.5f);
        form(m[u+1],steel,elbow,vec3(.056f));
        form(m[u+1],ink,elbow+vec3(.045f*s,.0f,0),{.02f,.04f,.04f});
        capsule(m[u+1],elbow,wrist,.041f,dark,0,1);
        capsule(m[u+1],elbow,wrist,.054f,ivory,.26f,.74f,.6f);
        capsule(m[u+1],elbow,wrist,.051f,shell,.73f,.8f,.3f);
        capsule(m[u+2],wrist,fingers,.042f,dark,.04f,.85f,.62f);
        capsule(m[u+2],wrist,fingers,.044f,steel,.23f,.59f,.44f);
        form(m[u+2],ink,mix(wrist,fingers,.42f)+vec3(-.035f*s,.009f,.024f),{.026f,.032f,.028f});
        capsule(m[l],hip,knee,.068f,dark,0,1);
        capsule(m[l],hip,knee,.086f,ivory,.196f,.741f,.53f);
        capsule(m[l],hip,knee,.088f,shell,.256f,.36f,.16f);
        form(m[l+1],dark,knee,vec3(.076f));
        form(m[l+1],steel,knee+vec3(s*.06f,0,0),{.019f,.051f,.051f});
        form(m[l+1],gold,knee+vec3(s*.076f,0,0),{.007f,.03f,.03f});
        capsule(m[l+1],knee,ankle,.047f,dark,0,1);
        capsule(m[l+1],knee,ankle,.063f,ivory,.23f,.771f,.49f);
        capsule(m[l+1],knee,ankle,.063f,shell,.744f,.817f,.27f);
        form(m[l+2],steel,ankle,{.058f,.061f,.061f});
        form(m[l+2],dark,{.195f*s,.05f,.075f},{.065f,.054f,.13f},.54f);
        form(m[l+2],shell,{.195f*s,.071f,.123f},{.062f,.035f,.08f},.63f);
        form(m[l+2],ink,{.195f*s,.018f,.075f},{.067f,.017f,.135f},.39f);
    }
    return m;
}
struct Shadow {vec2 p;float k,f;};
void plane(Mesh& m,const std::vector<Shadow>& shadows){
    auto quad=[&](float x0,float x1,float z0,float z1,float height,vec3 c){
        auto i=unsigned(m.vertices.size());
        for(auto pt:{vec3(x0,height,z0),vec3(x0,height,z1),vec3(x1,height,z1),vec3(x1,height,z0)})m.vertices.push_back({pt,verticalUp,{c,1}});
        m.indices.insert(m.indices.end(),{i,i+1,i+2,i,i+2,i+3});
    };
    vec3 back{.555f,.619f,.676f};
    quad(-18,18,-18,18,-.004f,back);
    // Soft contact shadows on the test floor.
    constexpr int count=120;
    for(int a=0;a<=count;++a)for(int b=0;b<=count;++b){
        float x=a*.08f-4.8f,z=b*.08f-3.6f;
        float amount=0;
        for(const auto& sh:shadows){
            const vec2 d=vec2(x,z)-sh.p;
            float k=dot(d,d)*sh.k;
            if(k<7)amount+=sh.f*std::exp(-k);
        }
        float shadow=1.f-.77f*amount/(amount+.42f);
        int v=int(m.vertices.size());
        m.vertices.push_back({{x,0,z},verticalUp,{back*shadow,1}});
        if(a&&b)connectRing(m,v,count+1);
    }
    for(int j=-28;j<28;++j){
        float k=j*.5f,thick=j%2?.0015f:.0027f;
        vec3 c=back*(j%2?.935f:.85f);
        quad(-14,14,k-thick,k+thick,.0007f,c);
        quad(k-thick,k+thick,-14,14,.0008f,c);
    }
}
// Each block has a narrow bevel to keep the seams visible at a distance.
Mesh block(vec3 dimensions){
    Mesh mesh;
    const auto half=dimensions*.5f;
    const auto core=half-vec3(std::min(.012f,.2f*half.z));
    auto quad=[&](vec3 a,vec3 b,vec3 c,vec3 d){
        const auto n=normalize(cross(b-a,c-a));
        auto k=uint32_t(mesh.vertices.size());
        for(auto v:{a,b,c,d})mesh.vertices.push_back({v,n,vec4(1)});
        mesh.indices.insert(mesh.indices.end(),{k,k+1,k+2,k,k+2,k+3});
    };
    for(int i=0;i<3;++i)for(int sign:{-1,1}){
        vec3 n{},u{},v{};
        n[i]=float(sign);u[(i+1)%3]=1;v[(i+2)%3]=float(sign);
        const auto corners=[&](vec3 r,vec3 p){
            return array{p-r*(u+v),p+r*(u-v),p+r*(u+v),p+r*(v-u)};
        };
        auto front=corners(core,n*half),edge=corners(half,n*core);
        quad(front[0],front[1],front[2],front[3]);
        for(int k=0;k<4;++k)quad(front[k],edge[k],edge[(k+1)%4],front[(k+1)%4]);
    }
    return mesh;
}
void camera(Layer3D& view,const physics::WallSpec& wall,bool withActor,Extent size){
    const auto focus=withActor?vec3(0,1.42f,1.34f):vec3(0,wall.size.y*.44f,.1f);
    const float aspect=float(size.width)/float(size.height);
    const auto h=withActor?std::max(wall.members.empty()?5.15f:5.95f,6.6f/aspect):std::max(1.44f*wall.size.y,1.36f*wall.size.x/aspect);
    view.eye=focus+normalize(withActor?vec3(6,2.6f,3.2f):vec3(3.7f,2.1f,7))*20.f;
    view.viewProjection=orthoRH_ZO(-h*aspect/2,h*aspect/2,-h/2,h/2,.02f,80.f)*lookAtRH(view.eye,focus,verticalUp);
}
} // namespace

std::optional<uint16_t> pickCell(const physics::WallSpec& wall,glm::vec2 uv){
    Layer3D view;
    camera(view,wall,false,{16,9});
    const auto inv=inverse(view.viewProjection);
    auto ray=[&](float z){return vec3(inv*vec4(2*uv.x-1,1-2*uv.y,z,1));};
    const auto a=ray(0),d=ray(1)-a;
    const auto point=a+d*((.5f*wall.size.z-a.z)/d.z);
    auto p=(point+vec3(.5f*wall.size.x,0,0))/wall.cellSize();
    if(!(p.x>=0&&p.x<wall.columns&&p.y>=0&&p.y<wall.rows))return {};
    return uint16_t(int(p.y)*wall.columns+int(p.x));
}

// The model pointers borrow this stack frame. Both render paths consume
// the poses here, before the temporary meshes go out of scope.
template<typename Consume>
static auto wallView(const WallTrace& trace,unsigned step,Extent size,bool ground,Consume consume){
    if(!step||step>trace.frames.size()||size.width<=0||size.height<=0)throw std::invalid_argument("Invalid preview frame");
    const auto& f=trace.frames[step-1];
    const auto& wall=trace.trial.wall;
    const auto unit=wall.cellSize();
    const bool withActor=!f.actor.empty();
    Mesh floor,brick=block(unit*.99f),fragment=block(wall.debrisSize()),beam,ball,cable,collar;
    std::vector<Model3D> models{{&floor}};
    std::vector<Shadow> shadows;
    auto place=[&](const Mesh& mesh,const physics::Pose& p,vec3 tint,float radius){
        models.push_back({&mesh,translate(mat4(1),p.position)*mat4_cast(p.rotation),tint});
        const float h=std::max(.01f,p.position.y);
        shadows.push_back({vec2(p.position.x,p.position.z)-vec2(.24f,.20f)*h,1/(radius*radius+h*.04f),.35f/(1+3*h)});
    };
    std::vector<float> wear(f.pieces.size());
    for(const auto& [id,damage]:f.damage){
        const auto& b=trace.bonds[id];
        wear[b.a]=std::max(wear[b.a],damage);
        if(b.b!=physics::Foundation)wear[b.b]=std::max(wear[b.b],damage);
    }
    for(const auto& piece:f.pieces){
        const bool anchor=piece.cell==0||piece.cell==wall.columns-1;
        const auto base=wall.material==physics::WallMaterial::Wood?vec3(.56f,.31f,.13f):
                        wall.material==physics::WallMaterial::Brick?vec3(.49f,.15f,.095f):vec3(.12f,.28f,.41f);
        const vec3 masonry=base*(.90f+float((piece.cell*31)%17)*.014f);
        auto color=piece.attached?mix(masonry,gold,wear[piece.cell]):vec3(.97f,.37f,.066f);
        if(anchor&&piece.attached){
            const auto id=uint16_t(trace.bonds.size()-(piece.cell==0?2:1));
            color=std::ranges::find(f.broken,id)==f.broken.end()?cyan:vec3(.98f,.13f,.04f);
        }
        place(piece.attached?brick:fragment,piece.pose,color,.31f);
    }
    std::vector<Mesh> structure;
    structure.reserve(f.members.size());
    for(size_t i=0;i<f.members.size();++i){
        const auto& m=f.members[i];
        const auto& spec=wall.members[i];
        auto color=spec.kind==physics::MemberKind::Slab?vec3(.44f,.53f,.57f):steel;
        if(f.rise.blocker!=physics::Id::None&&f.rise.tag==m.tag)color=vec3(.85f,.10f,.04f);
        else if(m.released&&spec.kind==physics::MemberKind::Beam)color=gold;
        place(structure.emplace_back(block(spec.size)),m.pose,color,.52f);
    }
    if(f.beam){
        beam=block({1.8f,.22f,.96f});
        place(beam,{*f.beam},steel,.54f);
        cable=block({.016f,6,.016f});
        collar=block({.088f,.24f,.974f});
        for(float x:{-.67f,.67f}){
            const auto p=*f.beam+vec3(x,0,0);
            models.push_back({&cable,translate(mat4(1),p+vec3(0,3,0)),steel});
            models.push_back({&collar,translate(mat4(1),p),gold});
        }
    }
    if(f.projectile){
        form(ball,gold,{},vec3(.045f));
        place(ball,{*f.projectile},vec3(1),.08f);
    }
    if(withActor){
        static const auto robot=suit();
        static const auto rig=physics::Human::adult().build();
        for(size_t i=0;i<f.actor.size();++i){
            const auto& p=f.actor[i];
            models.push_back({&robot[i],translate(mat4(1),p.position)*mat4_cast(p.rotation)});
            const auto& shape=rig->limbs()[i].shape;
            auto m=p.position+p.rotation*(.5f*(shape.low()+shape.high()));
            const float r=i<4?.20f:.13f;
            shadows.push_back({vec2(m.x,m.z),1/(r*r),2.f/(1+52*m.y*m.y)});
        }
    }
    if(ground)plane(floor,shadows);
    Layer3D view;
    view.models=models;
    camera(view,wall,withActor,size);
    view.toLight={.42f,.82f,.56f};
    view.light={.73f,.703f,.675f};
    view.ambient={.50f,.53f,.61f};
    view.gloss=.14f;
    return consume(view);
}

void wallGeometry(const WallTrace& trace,unsigned step,Mesh& out,uint32_t material){
    out.vertices.clear();
    out.indices.clear();
    out.parts.clear();
    wallView(trace,step,{16,9},false,[&](const Layer3D& view){
        for(const auto& model:view.models){
            const auto& mesh=*model.mesh;
            if(mesh.indices.empty())continue;
            const auto base=uint32_t(out.vertices.size());
            DrawRange part{uint32_t(out.indices.size()),uint32_t(mesh.indices.size()),false,material};
            glm::vec3 low{1.e20f},high{-1.e20f};
            // The trial uses rigid transforms only.
            for(auto v:mesh.vertices){
                v.position=glm::vec3(model.transform*glm::vec4(v.position,1));
                v.normal=glm::mat3(model.transform)*v.normal;
                v.color*=glm::vec4(model.tint,1);
                low=glm::min(low,v.position);
                high=glm::max(high,v.position);
                out.vertices.push_back(v);
            }
            for(auto i:mesh.indices)out.indices.push_back(base+i);
            part.center=.5f*(low+high);
            part.radius=.5f*glm::length(high-low);
            part.drawDistance=120;
            out.parts.push_back(part);
        }
    });
}

std::vector<uint8_t> drawWall(const WallTrace& trace,unsigned step,Extent size){
    return wallView(trace,step,size,true,[&](const Layer3D& view){
        LayerBuffer buffer;
        const auto pixels=buffer.render(size,view);
        return std::vector<uint8_t>(pixels.begin(),pixels.end());
    });
}
} // namespace be::play
