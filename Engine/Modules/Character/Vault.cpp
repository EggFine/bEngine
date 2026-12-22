#include "Modules/Character/Vault.hpp"
#include "Modules/Character/Motor.hpp"
#include <algorithm>
#include <cmath>
namespace be::character {
namespace {
using glm::vec3;
constexpr float Wide=.285f,Tall=1.13f; // The crouched body of a motor.
constexpr float Step=.04f,Probe=.03f;
// The obstacle along one line: how far ahead its edges are, and its top. Out of a window it
// may go on as level as a ledge, to stand on.
struct Profile {float near{},far{},top{};bool window{},ledge{};};
// The height of what is under a point, or far below when there is nothing.
float under(const Motor& world,vec3 at,float from,float to,float radius=Probe){
    const vec3 a{at.x,from,at.z};
    const auto hit=world.sweep(a,{at.x,to,at.z},radius);
    if(hit.fraction>=1)return -1e9f;
    if(hit.fraction<=0)return 1e9f; // Starts in something, which is then too high.
    return hit.point.y;
}
std::optional<Profile> measure(const Motor& world,vec3 feet,vec3 forward,float reach,float stature,const VaultLimits& limits){
    const float low=feet.y+limits.lowest*stature,high=feet.y+limits.highest*stature;
    const auto top=[&](float d){return under(world,feet+forward*d,high+.1f,low-.08f);};
    const auto on=[&](float h){return h>=low&&h<=high;};
    Profile p;
    float d=.12f,h=0;
    for(;;d+=Step){
        if(d>reach)return {};
        h=top(d);
        if(h>high)return {};
        if(on(h))break;
    }
    float out=d-Step,in=d;
    for(int i=0;i<4;++i){const float m=.5f*(out+in);(on(top(m))?in:out)=m;}
    p.near=in;p.top=h;
    const auto covered=[&](float d,float height){
        const vec3 a=vec3(feet.x,p.top+.3f,feet.z)+forward*d;
        return world.sweep(a,a+vec3(0,height,0),.05f).fraction<1;
    };
    p.window=covered(p.near+.1f,1.65f);
    // On to where it ends. What stands on it counts as part of it.
    for(;;d+=Step){
        if(d-p.near>limits.deepest*stature)return {};
        h=top(d);
        if(h>high)return {};
        if(h<p.top-.3f*stature)break;
        p.top=std::max(p.top,h);
        // Out in the open past the wall, with as much again to stand on.
        if(p.window&&d-p.near>.1f&&std::abs(top(d+.4f)-p.top)<.1f&&!covered(d,2.6f)){p.far=d;p.ledge=true;return p;}
    }
    out=d-Step;in=d;
    for(int i=0;i<4;++i){const float m=.5f*(out+in);(top(m)<p.top-.3f*stature?in:out)=m;}
    p.far=in;
    return p;
}
// Whether a crouched body gets from one place to the next.
bool passes(const Motor& world,vec3 from,vec3 to,float stature){
    if(glm::distance(from,to)<1e-4f)return true;
    const float r=(Wide-.025f);
    for(float h:{Wide,.5f*Tall*stature,Tall*stature-Wide})
        if(world.sweep(from+vec3(0,h+.012f,0),to+vec3(0,h+.012f,0),r).fraction<1)return false;
    return true;
}
}
vec3 Vault::at(float time) const {
    const float t=std::clamp(time,0.f,when.back());
    size_t i=0;
    while(i+2<Points&&t>when[i+1])++i;
    // Through every point, with the speed between its neighbours. Never past a point
    // in a coordinate that turns there, or the body would dip into what it passes.
    const auto slope=[&](size_t k){
        if(k==0||k+1==Points){
            const size_t a=k?k-1:0;
            vec3 s=(way[a+1]-way[a])/(when[a+1]-when[a]);
            if(k==0&&!running)s=vec3(0);
            if(k&&!falls)s*=running?.6f:0.f;
            return s;
        }
        const vec3 a=(way[k]-way[k-1])/(when[k]-when[k-1]),b=(way[k+1]-way[k])/(when[k+1]-when[k]);
        vec3 s(0);
        for(int c=0;c<3;++c)if(a[c]*b[c]>0)s[c]=2*a[c]*b[c]/(a[c]+b[c]);
        return s;
    };
    const float span=when[i+1]-when[i],u=(t-when[i])/span,u2=u*u,u3=u2*u;
    return way[i]*(2*u3-3*u2+1)+slope(i)*(span*(u3-2*u2+u))+way[i+1]*(3*u2-2*u3)+slope(i+1)*(span*(u3-u2));
}
vec3 Vault::velocity(float time) const {
    constexpr float e=.004f;
    const float a=std::clamp(time-e,0.f,seconds()),b=std::clamp(time+e,0.f,seconds());
    return b>a?(at(b)-at(a))/(b-a):vec3(0);
}
void Vault::shift(vec3 by){
    for(auto& at:way)at+=by;
    grip+=by;beyond+=by;
}
float Vault::over(float time) const {
    const vec3 along{std::sin(heading),0,-std::cos(heading)};
    const float whole=std::max(.05f,glm::dot(beyond-grip,along));
    return std::clamp(glm::dot(at(time)-grip,along)/whole,0.f,1.f);
}
namespace {
std::optional<Vault> seek(const Motor& world,vec3 feet,float heading,float speed,float stature,const VaultLimits& limits){
    const auto ahead=[](float a){return vec3(std::sin(a),0,-std::cos(a));};
    const auto aside=[](float a){return vec3(std::cos(a),0,std::sin(a));};
    const bool running=speed>2.6f*stature;
    const float reach=(running?.75f+.16f*speed:.85f)*stature+Wide;
    // Straight at it: the edge a little to the left and to the right tells how it lies.
    auto first=measure(world,feet,ahead(heading),reach,stature,limits);
    if(!first)return {};
    const vec3 side=aside(heading);
    const auto left=measure(world,feet-side*.2f,ahead(heading),reach+.2f,stature,limits),right=measure(world,feet+side*.2f,ahead(heading),reach+.2f,stature,limits);
    if(left&&right){
        const float skew=std::atan2(left->near-right->near,.4f);
        if(std::abs(skew)>.75f)return {};
        heading=std::remainder(heading+skew,6.2831853f);
    }
    const vec3 forward=ahead(heading),across=aside(heading);
    const float r=Wide+.05f;
    // Beside where one stands when the frame of a window is in the way there.
    for(float shift:{0.f,.1f,-.1f,.2f,-.2f,.3f,-.3f}){
        const vec3 line=feet+across*shift;
        const auto p=measure(world,line,forward,reach+.15f,stature,limits);
        if(!p)continue;
        Vault v;
        v.heading=heading;v.running=running&&p->near>r+.12f;
        v.height=p->top-feet.y;
        const auto place=[&](float d,float y){return vec3(line.x+forward.x*d,y,line.z+forward.z*d);};
        v.grip=place(p->near+.05f,p->top);v.beyond=place(p->far,p->top);
        const float high=p->top+.025f,behind=p->far+r;
        // Stands on whatever is highest under the feet there.
        const float deepest=std::max(limits.drop*stature,p->window?limits.fall:running?0.f:limits.leap);
        const float floor=under(world,place(behind,0),high+.2f,p->top-deepest-.1f,.16f);
        if(floor<p->top-deepest||floor>p->top+(p->ledge?.1f:-.25f*stature))continue;
        v.drop=p->top-floor;
        v.falls=v.drop>1.4f*stature;
        const float rise=p->top-.2f*stature,before=std::min(p->near-r,v.running?1e9f:p->near-r);
        const float landing=v.running?behind+.45f:behind+.05f;
        const float sink=p->top-.2f*stature; // Out over the edge first, then down.
        v.way={feet,place(before,v.running?glm::mix(feet.y,rise,.72f):feet.y+.02f),place(before+.05f,rise),place(p->near+.02f,high),place(p->far-.02f,high),
               place(behind-.05f,std::max(sink,floor+.01f)),place(v.falls?behind+.12f:landing,v.falls?high-.75f:floor+.01f)};
        // How long each part takes: on the run as fast as it comes, else by the effort.
        const float pace=std::max(2.6f,speed*.82f),slow=limits.slowness*std::sqrt(stature);
        std::array<float,Vault::Points> spans{};
        for(size_t i=1;i<Vault::Points;++i){
            const vec3 d=v.way[i]-v.way[i-1];
            const float level=glm::length(glm::vec2(d.x,d.z));
            spans[i]=v.running?std::max(level/pace,std::abs(d.y)/3.4f)
                              :std::max(level/(i==1?1.6f:1.05f),std::abs(d.y)/(d.y<0?2.6f:v.height>1.3f*stature?1.35f:2.3f));
            spans[i]=std::max(spans[i],.05f)*slow;
        }
        for(size_t i=1;i<Vault::Points;++i)v.when[i]=v.when[i-1]+spans[i];
        bool fits=true;
        vec3 last=v.at(0);
        const int parts=22;
        for(int i=1;i<=parts&&fits;++i){
            const vec3 next=v.at(v.seconds()*float(i)/float(parts));
            fits=passes(world,last,next,stature);
            last=next;
        }
        if(fits)return v;
    }
    return {};
}
}
std::optional<Vault> findVault(const Motor& world,vec3 feet,float heading,float speed,float stature,const VaultLimits& limits){
    if(auto v=seek(world,feet,heading,speed,stature,limits);v||limits.pull<=limits.highest)return v;
    auto high=limits;
    high.lowest=limits.highest-.05f;high.highest=limits.pull;
    return seek(world,feet,heading,0,stature,high);
}
}
