#include "Modules/Physics/Ragdoll.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
using namespace be::physics;
namespace {
int fails{};
void check(bool success,const char* name,double value=0){
    std::printf("%s  %s (%.4f)\n",success?"PASS":"FAIL",name,value);
    if(!success)++fails;
}
constexpr double frame=1./60;
constexpr size_t N=Human::Count;
using Poses=std::array<Pose,N>;
glm::vec3 on(const Pose& p,glm::vec3 v){return p.position+p.rotation*v;}
std::shared_ptr<const Anatomy> person(){
    return Human::adult().build();
}
Poses standing(glm::vec3 feet,float facing=0){
    Poses p;
    p.fill({feet,glm::angleAxis(facing,glm::vec3(0,1,0))});
    return p;
}
Poses lying(const Anatomy& rig,glm::vec3 hips,bool prone=false){
    Poses p;
    const auto q=glm::angleAxis(glm::radians(prone?90.f:-90.f),glm::vec3(1,0,0));
    p.fill({hips-q*rig.limbs()[Human::Pelvis].at,q});
    return p;
}
Id block(World& w,glm::vec3 low,glm::vec3 high){
    return w.add({.shape=Shape::box(.5f*(high-low)),.material=materials::stone,.motion=Motion::Fixed,.position=.5f*(low+high)});
}
float gap(const Anatomy& a,const Poses& p){
    float most=0;
    for(size_t i=1;i<N;++i){
        const auto& l=a.limbs()[i];
        most=std::max(most,glm::distance(on(p[i],l.at),on(p[size_t(l.parent)],l.at)));
    }
    return most;
}
FILE* trace{};
FILE* open(const char* path){
#ifdef _MSC_VER
    FILE* f{};
    return fopen_s(&f,path,"w")?nullptr:f;
#else
    return std::fopen(path,"w");
#endif
}
void write(const char* name,double t,const Poses& p){
    if(!trace)return;
    std::fprintf(trace,"%s %.3f",name,t);
    for(const auto& q:p)std::fprintf(trace," %.4f %.4f %.4f %.4f %.4f %.4f %.4f",q.position.x,q.position.y,q.position.z,q.rotation.w,q.rotation.x,q.rotation.y,q.rotation.z);
    std::fputc('\n',trace);
}
struct Fall {float slept=99,gap=0,fastest=0,shake=0;Poses end;};
// A blow to somebody who stands there, and what becomes of them.
Fall fall(const char* name,const std::function<void(World&)>& scene,Poses from,int limb,glm::vec3 blow,float seconds=8,uint32_t seed=1){
    Options o;o.threads=0;
    World w(o);
    scene(w);
    const auto body=person();
    Ragdoll r(w,body,from,from,float(frame));
    r.strike(limb,blow,on(from[size_t(limb)],body->limbs()[size_t(limb)].shape.low()*.5f+body->limbs()[size_t(limb)].shape.high()*.5f));
    r.release(limb==Human::Head?.05f:.12f,Human::slump(limb,seed));
    Fall out;
    Poses last=from;
    for(int i=0;i<int(seconds/frame);++i){
        w.update(frame);
        Poses p;
        r.pose(from,p);
        out.gap=std::max(out.gap,gap(*body,p));
        for(size_t k=0;k<N;++k){
            const auto m=.5f*(body->limbs()[k].shape.low()+body->limbs()[k].shape.high());
            const float speed=glm::distance(on(p[k],m),on(last[k],m))/float(frame);
            out.fastest=std::max(out.fastest,speed);
            if(i>int(4/frame))out.shake=std::max(out.shake,speed);
        }
        write(name,i*frame,p);
        if(r.resting()&&out.slept>98)out.slept=float(i*frame);
        last=p;
    }
    out.end=last;
    return out;
}
float lowest(const Anatomy& a,const Poses& p){
    float low=99;
    for(size_t i=0;i<N;++i){
        low=std::min(low,on(p[i],a.limbs()[i].at).y);
        low=std::min(low,on(p[i],.5f*(a.limbs()[i].shape.low()+a.limbs()[i].shape.high())).y);
    }
    return low;
}
void ground(World& w){block(w,{-20,-1,-20},{20,0,20});}
void stairs(World& w){
    ground(w);
    for(int i=0;i<14;++i)block(w,{-.7f,0,.28f*float(i)},{.7f,.17f*float(i+1),.28f*float(i+1)});
    block(w,{-.85f,0,0},{-.7f,4,4});block(w,{.7f,0,0},{.85f,4,4});
    block(w,{-.7f,0,3.92f},{.7f,.17f*14,6});
}
Poses reaching(const Anatomy& a,glm::vec3 feet){
    const auto limbs=a.limbs();
    std::array<float,N> own{};
    own[Human::Waist]=6;own[Human::Chest]=8;
    own[Human::LeftArm]=own[Human::RightArm]=-72;own[Human::LeftForearm]=own[Human::RightForearm]=25;
    own[Human::LeftThigh]=own[Human::RightThigh]=-14;own[Human::LeftCalf]=own[Human::RightCalf]=22;own[Human::LeftFoot]=own[Human::RightFoot]=-8;
    Poses p;
    for(size_t i=0;i<N;++i){
        const auto q=glm::angleAxis(glm::radians(own[i]),glm::vec3(1,0,0));
        if(!i){p[0]={feet-glm::vec3(0,.02f,0),q};continue;}
        const auto& up=p[size_t(limbs[i].parent)];
        const auto turn=up.rotation*q;
        p[i]={on(up,limbs[i].at)-turn*limbs[i].at,turn};
    }
    return p;
}
// The same blows a few times over, to somebody with the arms out ahead. However
// they go down, they end up on the ground at full length or close to it.
void testMany(){
    const auto body=person();
    struct Case {const char* name;int limb;glm::vec3 blow;float ahead;}; // Which way the head has to end up, if any.
    const Case cases[]{{"ahead",Human::Chest,{0,0,-60},-1},{"behind",Human::Chest,{0,0,60},1},{"side",Human::Chest,{50,0,-15},0},
                       {"limp",Human::LeftCalf,{0,0,-26},0},{"skull",Human::Head,{2,0,-14},-1}};
    for(const auto& c:cases){
        float slept=0,fastest=0,hips=0,least=9;
        int flat=0,right=0;
        constexpr int times=8;
        for(int seed=1;seed<=times;++seed){
            const auto name=std::string(c.name)+"-"+std::to_string(seed);
            const auto f=fall(name.c_str(),ground,reaching(*body,{0,.01f,0}),c.limb,c.blow,6,uint32_t(seed));
            const auto head=on(f.end[Human::Head],{0,1.65f,0});
            const float length=std::min(glm::distance(head,on(f.end[Human::LeftFoot],{.195f,.05f,.05f})),glm::distance(head,on(f.end[Human::RightFoot],{-.195f,.05f,.05f})));
            const float high=on(f.end[Human::Pelvis],{0,.95f,0}).y;
            slept=std::max(slept,f.slept);fastest=std::max(fastest,f.fastest);hips=std::max(hips,high);least=std::min(least,length);
            flat+=length>1.1f&&high<.3f;right+=c.ahead==0||head.z*c.ahead>.5f;
        }
        std::printf("      %s: %d of %d stretched out, %d the way they were hit; at rest after %.2f s at most, hips up to %.2f m, at least %.2f m long, %.1f m/s\n",
                    c.name,flat,times,right,slept,hips,least,fastest);
        check(slept<5.5f,"all come to rest",slept);
        check(fastest<9,"nothing flies",fastest);
        check(right==times,"they go down the way they were hit",float(right));
        check(flat>=times/2,"most lie stretched out",float(flat));
    }
}
// With a wall behind the shoulders the small errors along a chain can
// add up to more than the height of a wrist or ankle above the floor.
void testWallClearance(){
    const auto body=person();
    const auto wall=[](World& w){ground(w);block(w,{-3,0,-1},{3,3,-.45f});};
    float height=9,open=0;
    for(const int offset:{-76,-63,-47,-38,-33,14,31,67,79,91,251}){
        const auto name="wall-"+std::to_string(offset);
        const float yaw=.3f+.001f*float(offset);
        const auto f=fall(name.c_str(),wall,standing({0,.01f,0},yaw),Human::Chest,{0,0,-45});
        height=std::min(height,lowest(*body,f.end));
        open=std::max(open,f.gap);
    }
    check(height>.015f,"wrists and ankles stay clear under compression",height);
    check(open<1e-4f,"limbs stay connected through the fall",open);
}
// On a grazing chest impact a convex hull can be paired with the bottom
// of a thick slab. An inverted normal used to drive the chest down and
// flip the attached head upwards for one step despite a small velocity.
void testSlabContact(){
    const auto body=person();
    const auto& chest=body->limbs()[Human::Chest].shape;
    const auto centre=.5f*(chest.low()+chest.high());
    float fastest=0,low=9;
    bool contact=false,inverted=false;
    for(int sample:{20,281,600}){
        World w({.threads=0,.bodies=256});
        const auto floor=block(w,{-20,-1,-20},{20,0,20});
        const auto start=reaching(*body,{0,.002f+.0015f*27,0});
        Ragdoll r(w,body,start,start,float(frame));
        r.strike(Human::Chest,{-.6f+.001f*float(sample-600),0,60},on(start[Human::Chest],centre));
        r.release(.12f,Human::slump(Human::Chest,23));
        w.setTracing(true);
        Poses last=start;
        for(int i=0;i<120;++i){
            w.update(frame);
            Poses p;
            r.pose(start,p);
            for(size_t k=0;k<N;++k){
                const auto& s=body->limbs()[k].shape;
                const auto m=.5f*(s.low()+s.high());
                fastest=std::max(fastest,glm::distance(on(p[k],m),on(last[k],m))/float(frame));
            }
            last=p;
            for(const auto& step:w.traces())for(const auto& c:step.contacts){
                if(c.a!=floor&&c.b!=floor)continue;
                const auto id=c.a==floor?c.b:c.a;
                if(r.limb(id)!=Human::Chest)continue;
                contact=true;
                if((c.a==floor?c.normal.y:-c.normal.y)<0)inverted=true;
                const auto b=w.get(id);
                low=std::min(low,(b.position+b.rotation*centre).y);
            }
        }
    }
    check(contact&&!inverted&&low>0,"the chest lands on the top face of a thick slab",low);
    check(fastest<9,"a grazing impact does not launch a joint",fastest);
}
void testFalls(){
    const auto body=person();
    struct Case {const char* name;std::function<void(World&)> scene;Poses from;int limb;glm::vec3 blow;float floor;};
    const Case cases[]{
        {"flat",ground,standing({0,.01f,0}),Human::Chest,{0,0,-45},0},
        {"behind",ground,standing({0,.01f,0}),Human::Chest,{0,0,60},0},
        {"head",ground,standing({0,.01f,0}),Human::Head,{4,0,-16},0},
        {"leg",ground,standing({0,.01f,0}),Human::LeftCalf,{0,0,-24},0},
        {"stairs",stairs,standing({0,.17f*9+.01f,.28f*8+.12f}),Human::Chest,{6,0,-50},0},
        {"wall",[](World& w){ground(w);block(w,{-3,0,-1},{3,3,-.45f});},standing({0,.01f,0},.3f),Human::Chest,{0,0,-45},0},
    };
    for(const auto& c:cases){
        const auto f=fall(c.name,c.scene,c.from,c.limb,c.blow);
        const auto chest=on(f.end[Human::Chest],{0,1.3f,0});
        std::printf("      %s: at rest after %.2f s, chest at %.2f %.2f %.2f\n",c.name,f.slept,chest.x,chest.y,chest.z);
        check(f.slept<5,"comes to rest within five seconds",f.slept);
        check(f.gap<1e-3f,"joints hold together",f.gap);
        check(f.fastest<9,"nothing flies",f.fastest);
        check(lowest(*body,f.end)>c.floor+.015f,"nothing sinks into the floor",lowest(*body,f.end));
        if(std::string_view(c.name)!="stairs"&&std::string_view(c.name)!="wall")check(chest.y<.4f,"and lies flat",chest.y);
        if(std::string_view(c.name)=="wall"){
            float back=9;
            for(size_t k=0;k<N;++k)back=std::min(back,on(f.end[k],body->limbs()[k].at).z);
            check(back>-.45f,"on this side of the wall",back);
        }
    }
}
void testBlows(){
    // Somebody who lives sways where they were hit, and is back in place soon after.
    Options o;o.threads=0;
    const auto body=person();
    const auto from=standing({0,0,0});
    struct Case {const char* name;int limb;glm::vec3 blow;float least,most;};
    for(const auto& c:{Case{"head",Human::Head,{0,0,-9},.05f,.35f},Case{"chest",Human::Chest,{0,0,-40},.04f,.35f},Case{"leg",Human::LeftCalf,{0,0,-16},.05f,.4f}}){
        World w(o);
        ground(w);
        Ragdoll r(w,body,from,from,float(frame));
        const auto middle=[&](int k){return .5f*(body->limbs()[size_t(k)].shape.low()+body->limbs()[size_t(k)].shape.high());};
        const auto worn=[&]{r.follow(from);w.update(frame);Poses p;r.pose(from,p);return p;};
        for(int i=0;i<30;++i)worn();
        check(r.idle(),"follows without a difference",0);
        w.setTracing(true);
        r.strike(c.limb,c.blow,on(from[size_t(c.limb)],middle(c.limb)));
        std::array<float,N> most{};
        float when=0,wide=0;int until=0;
        for(int i=0;i<120;++i){
            const auto p=worn();
            if(i==0){
                const auto steps=w.traces();
                const auto* hit=steps.size()==1&&steps[0].external.size()==1?&steps[0].external[0]:nullptr;
                check(hit&&hit->prior&&hit->impulse==c.blow&&hit->work>0&&r.limb(hit->body)==c.limb,
                      "a direct strike is traced once on the limb it hit");
                w.setTracing(false);
            }
            write((std::string("alive-")+c.name).c_str(),i*frame,p);
            wide=std::max(wide,gap(*body,p));
            for(size_t k=0;k<N;++k){
                const float off=glm::distance(on(p[k],middle(int(k))),middle(int(k)));
                if(off>most[k]){most[k]=off;if(int(k)==c.limb)when=float(i*frame);}
            }
            if(!r.idle())until=i;
        }
        std::printf("      %s: head %.3f, chest %.3f, pelvis %.3f, left hand %.3f, left calf %.3f, right calf %.3f m, most after %.2f s\n",c.name,
            most[Human::Head],most[Human::Chest],most[Human::Pelvis],most[Human::LeftHand],most[Human::LeftCalf],most[Human::RightCalf],when);
        check(most[size_t(c.limb)]>c.least&&most[size_t(c.limb)]<c.most,"a blow shows where it lands",most[size_t(c.limb)]);
        check(wide<1e-4f,"without pulling a joint apart",wide);
        check(until*frame<1.2,"and is over soon",until*frame);
    }
}
void testRecovery(){
    World w({.threads=0});
    ground(w);
    const auto body=person();
    const auto distance=[&](const Poses& a,const Poses& b){
        float far=0;
        for(size_t i=0;i<N;++i){
            const auto& l=body->limbs()[i];
            for(auto v:{l.at,l.shape.low(),l.shape.high()}){
                const float d=glm::distance(on(a[i],v),on(b[i],v));
                if(!std::isfinite(d))return 1.e6f;
                far=std::max(far,d);
            }
        }
        return far;
    };
    auto target=standing({0,.01f,0});
    Ragdoll r(w,body,target);
    check(!r.recover(target)&&r.idle(),"a following figure does not recover again");
    r.strike(Human::Chest,{0,0,-45},{0,1.3f,0});
    r.release(.12f,Human::slump(Human::Chest,1));
    for(int i=0;i<360;++i)w.update(frame);
    Poses down,p;
    r.pose({},down);
    check(r.resting()&&r.still()>0&&r.centre().y<.3f,"recovery starts from rest");
    const auto invalid=[&](std::span<const Pose> goal,float seconds){
        try{r.recover(goal,seconds);}
        catch(const std::invalid_argument&){return r.resting()&&r.still()>0;}
        return false;
    };
    const float nan=std::numeric_limits<float>::quiet_NaN();
    auto bad=target;
    bad.back().rotation={0,0,0,0};
    check(invalid({},1)&&invalid(target,0)&&invalid(target,nan)&&invalid(bad,1),"invalid recovery leaves sleep intact");
    target=standing({r.centre().x,.01f,r.centre().z},.6f);
    const auto visible=[&]{
        const glm::vec3 up{0,2,0};
        return w.cast(r.centre()+up,r.centre()-up,0,SeeLimbs).body;
    };
    const auto id=visible();
    check(r.recover(target)&&r.recovering()&&!r.idle()&&!r.released()&&!r.resting()&&r.still()==0,
          "recover wakes a sleeping figure");
    r.pose(target,p);
    check(distance(down,p)<1.e-4f&&r.limb(id)>=0&&visible()==id,"recovery preserves the pose and bodies",distance(down,p));
    float fastest=0,open=0,low=99;
    int rising=0;
    for(int i=0;i<155;++i){
        if(i==15){
            const glm::vec3 by{64,0,-32};
            w.shift(by);
            for(auto* poses:{&target,&p})for(auto& limb:*poses)limb.position+=by;
        }
        for(auto& limb:target)limb.position.x+=.003f;
        r.follow(target);
        w.update(frame);
        Poses next;
        r.pose(target,next);
        open=std::max(open,gap(*body,next));
        fastest=std::max(fastest,distance(p,next)/float(frame));
        low=std::min(low,lowest(*body,next));
        rising+=r.recovering();
        p=next;
        write("rise",i*frame,p);
    }
    check(open<1.e-4f&&fastest<10,"recovery stays joined across an origin shift",fastest);
    check(low>.01f,"recovery clears the floor",low);
    check(rising>=112&&rising<=115&&r.idle()&&distance(p,target)<1.e-4f,"recovery reaches the moving animation",rising);
    check(w.contains(id)&&visible()==Id::None,"recovered limbs return to the animation layer");
    // Compare against ordinary following: joint limits may prevent the
    // actual bodies from reaching every angle of the animation exactly.
    World reference({.threads=0});
    Ragdoll other(reference,body,target);
    for(int i=0;i<70;++i)reference.update(frame);
    Poses steady;
    other.pose({},steady);
    r.pose({},p);
    check(distance(p,steady)<.02f,"the bodies have followed too",distance(p,steady));

    // Start again, recover in flight and interrupt it before reaching the goal.
    r.strike(Human::Head,{0,0,-15},on(target[Human::Head],{0,1.65f,0}));
    r.release(0,Human::slump(Human::Head,3));
    for(int i=0;i<45;++i)w.update(frame);
    check(!r.resting()&&r.centre().y<.8f&&r.recover(target,1),"recover while falling",r.centre().y);
    for(int i=0;i<10;++i)w.update(frame);
    r.pose(target,p);
    r.strike(Human::Chest,{0,0,-18},on(p[Human::Chest],{0,1.3f,0}));
    r.release();
    Poses interrupted;
    r.pose(target,interrupted);
    check(r.released()&&!r.recovering()&&visible()!=Id::None&&distance(interrupted,p)<1.e-4f,
          "another fall interrupts recovery in place");
    for(int i=0;i<360;++i)w.update(frame);
    check(r.resting()&&r.centre().y<.3f,"the second fall comes to rest",r.centre().y);
    check(r.recover(target),"a second recovery can start");
    for(int i=0;i<80;++i)w.update(2*frame);
    r.pose({},p);
    check(r.idle()&&distance(p,steady)<.02f,"recovery also works over multiple steps",distance(p,steady));
}
// Reaching the standing pose is not enough. The old straight-body blend
// reached it with both knees nearly locked, while the feet slid backwards.
void testGetUp(){
    using H=Human;
    const auto rig=person();
    for(bool prone:{false,true}){
        World w({.threads=0});
        ground(w);
        auto target=standing({0,.01f,0});
        Ragdoll doll(w,rig,target);
        for(int i=0;i<36;++i)w.update(frame);
        doll.strike(H::Chest,{0,0,prone?45.f:-45.f},on(target[H::Chest],{0,1.35f,0}));
        doll.release(.12f,H::slump(H::Chest,1));
        for(int i=0;i<360;++i)w.update(frame);
        Poses p;
        doll.pose({},p);
        check(doll.resting()&&((p[H::Chest].rotation*glm::vec3(0,0,1)).y<0)==prone,"settled on the intended side");
        target=standing({doll.centre().x,.01f,doll.centre().z},.35f);
        check(doll.recover(target,1.08f),"able to get up from the floor");
        int brace=0,crouch=0,extended=0;
        float drift=0,open=0;
        for(int tick=0;tick<160;++tick){
            doll.follow(target);
            w.update(frame);
            doll.pose(target,p);
            write(prone?"prone":"supine",tick*frame,p);
            open=std::max(open,gap(*rig,p));
            const float hips=doll.centre().y;
            const float head=on(p[H::Head],{0,1.68f,.04f}).y;
            bool tucked=true,planted=true,braced=true,kneeling=true;
            for(int side=0;side<2;++side){
                const auto leg=side?H::RightThigh:H::LeftThigh,hand=side?H::RightHand:H::LeftHand;
                const float sign=side?-1.f:1.f;
                const auto hip=on(p[leg],rig->limbs()[leg].at);
                const auto knee=on(p[leg+1],rig->limbs()[leg+1].at);
                const auto ankle=on(p[leg+2],rig->limbs()[leg+2].at);
                tucked&=glm::dot(knee-hip,ankle-knee)<0; // More than a right angle.
                kneeling&=knee.y<.12f;
                braced&=on(p[hand],{sign*.553f,.99f,.32f}).y<.06f;
                const glm::vec3 toe{sign*.195f,0,.19f};
                const auto at=on(p[leg+2],toe);
                planted&=std::abs(at.y)<.035f;
                if(hips>.65f){
                    const auto delta=at-on(target[leg+2],toe);
                    drift=std::max(drift,glm::length(glm::vec2(delta.x,delta.z)));
                }
            }
            if(braced&&(prone?(hips>.30f&&kneeling):(hips<.25f&&head>.50f)))++brace;
            if(brace&&hips>.26f&&hips<.58f&&tucked&&planted)++crouch;
            if(crouch&&hips>.65f&&planted)++extended;
        }
        check(brace>=8,prone?"hands and knees support the chest":"sits up on the hands before lifting the hips",brace);
        check(crouch>=5&&extended>=20,"both knees fold before pushing up from the feet",crouch);
        check(drift<.035f&&open<.0001f&&doll.idle(),"toes stay planted through leg extension",drift);
    }
    // Both planned feet need support. Losing it must stop the drive.
    World w({.threads=0});
    auto floor=block(w,{-2,-1,-2},{2,0,2});
    Ragdoll doll(w,rig,lying(*rig,{0,.135f,0}));
    doll.release(0);
    check(!doll.recover(standing({1.95f,.01f,0}))&&doll.resting(),"no step off a ledge");
    const auto target=standing({0,.01f,0});
    check(!doll.recover(standing({0,.01f,1.89f}))&&doll.resting(),"no step with only the heel on the ledge");
    check(!doll.recover(standing({0,.01f,-2.f}))&&doll.resting(),"no step with only the forefoot supported");
    const auto wall=block(w,{.35f,0,-2},{.44f,2,2});
    check(!doll.recover(standing({.78f,.01f,0}))&&doll.resting(),"no step through a wall");
    w.remove(wall);
    const auto ceiling=block(w,{-2,1.22f,-2},{2,1.4f,2});
    check(!doll.recover(target)&&doll.resting(),"a low ceiling leaves the sleeper undisturbed");
    w.remove(ceiling);
    check(doll.recover(target),"supported destination accepted");
    for(int i=0;i<45;++i)w.update(frame);
    w.remove(floor);
    for(int i=0;i<25;++i)w.update(frame);
    check(!doll.recovering()&&doll.released()&&doll.centre().y<0,"a collapsing floor interrupts getting up");
}
void testImpactDuringGetUp(){
    const auto rig=person();
    for(float threshold:{0.f,8.f,1000.f}){
        World w({.threads=2,.together=1});
        ground(w);
        Ragdoll doll(w,rig,lying(*rig,{0,.135f,0}));
        doll.fallOnImpact(threshold);
        doll.release(0);
        const auto target=standing({0,.01f,0});
        check(doll.recover(target),"start an interruptible get-up");
        for(int i=0;i<64;++i)w.update(frame);
        check(doll.recovering(),"floor contact must not cause a second knockdown");
        Poses p;
        doll.pose(target,p);
        const auto& chest=rig->limbs()[Human::Chest].shape;
        const auto at=on(p[Human::Chest],.5f*(chest.low()+chest.high()));
        Body ball;
        ball.shape=Shape::sphere(.06f);ball.mass=3;
        ball.position=at-glm::vec3(.8f,0,0);
        ball.velocity.x=55;
        const auto id=w.add(ball);
        w.update(frame);
        const bool hit=std::ranges::any_of(w.contacts(),[&](const Contact& c){
            return (c.a==id||c.b==id)&&c.impulse>8;
        });
        check(hit,"projectile actually struck the rising body");
        check(doll.released()==(threshold==8)&&doll.recovering()==(threshold!=8),"get-up respects the knockdown threshold",threshold);
    }
}
void testAssistedRise(){
    const auto rig=person();
    const auto from=lying(*rig,{0,.135f,0});
    const auto target=standing({0,.01f,0});
    // A sleeper no longer receives impact callbacks. A heavy body that
    // already settled across the chest must still prevent any attempt.
    {
        World w({.threads=0});
        ground(w);
        Ragdoll d(w,rig,from);
        d.release(0);
        const auto beam=w.add({.shape=Shape::box({1.9f,.11f,.22f}),.mass=80,.tag=7001,.position={0,.55f,-.38f}});
        for(int i=0;i<180;++i)w.update(frame);
        d.requestRise(target);
        w.update(frame*4);
        const auto events=d.riseEvents();
        check(events.size()==1&&events[0].step==181&&events[0].status.reason==RiseBlock::Pinned,
              "pin event belongs to the first fixed step of the batch",events.empty()?0:double(events.front().step));
        for(int i=4;i<45;++i)w.update(frame);
        const auto state=d.riseStatus();
        check(d.riseEvents().empty()&&d.released()&&state.reason==RiseBlock::Pinned&&state.blocker==beam&&state.tag==7001&&
              state.limb==Human::Chest,"sleeping beam pressure identifies body and limb",int(state.reason));
        w.hold(beam,{{0,2.7f,-.38f}},3000);
        bool braced=false;
        for(int i=0;i<280;++i){
            w.update(frame);
            braced|=d.riseStatus().phase==RisePhase::Bracing;
        }
        check(braced&&d.riseStatus().phase==RisePhase::Standing&&d.idle(),
              "lifting the beam permits an automatic retry",int(d.riseStatus().reason));
    }
    // The beam is above the body, not on it. Roll under the edge using the
    // only available side, turn onto the chest, then brace and rise.
    for(float side:{1.f,-1.f}){
        World w({.threads=0});
        ground(w);
        const auto roof=block(w,{-.16f,.76f,-.32f},{.16f,.95f,.32f});
        block(w,{-.65f*side-.25f,.76f,-.32f},{-.65f*side+.25f,1.1f,.32f});
        Ragdoll d(w,rig,from);
        d.release(0);
        d.requestRise(target,{.sideStep=0});
        w.update(frame);
        check(d.resting()&&d.riseStatus().reason==RiseBlock::Clearance&&d.riseStatus().blocker==roof,
              "overhead obstacle needs clearance without rolling",int(d.riseStatus().reason));
        d.requestRise(target);
        bool rolled=false,turned=false;
        int braced=0;
        float separated=0,speed=0;
        Poses p;
        auto goal=target;
        for(int i=0;i<230;++i){
            if(i==24){
                const glm::vec3 shift{8,0,-4};
                w.shift(shift);
                for(auto& pose:goal)pose.position+=shift;
            }
            d.follow(goal);
            const auto previous=d.centre();
            w.update(frame);
            d.pose(goal,p);
            write(side>0?"roll-left":"roll-right",i*frame,p);
            const auto phase=d.riseStatus().phase;
            rolled|=phase==RisePhase::Rolling;
            turned|=rolled&&(p[Human::Chest].rotation*glm::vec3(0,0,1)).y<-.7f;
            if(turned&&phase==RisePhase::Bracing&&d.centre().y>.25f&&
               on(p[Human::LeftHand],{.553f,.99f,.32f}).y<.07f&&
               on(p[Human::RightHand],{-.553f,.99f,.32f}).y<.07f)++braced;
            speed=std::max(speed,glm::distance(previous,d.centre())/float(frame));
            separated=std::max(separated,gap(*rig,p));
        }
        const auto status=d.riseStatus();
        check(rolled&&turned&&braced>=8&&separated<1.e-4f,"rolling turns the torso before bracing",braced);
        check(status.phase==RisePhase::Standing&&side*status.offset.x>.6f&&
              glm::distance(p[0].position,goal[0].position+status.offset)<.01f,
              "rolling chooses a supported side and holds the offset",status.offset.x);
        d.release(0);
        Poses fallen;
        d.pose(goal,fallen);
        check(speed<4.f&&glm::distance(fallen[0].position,p[0].position)<.03f,"no snap on a second release",speed);
    }
    {
        World w({.threads=0});
        ground(w);
        Ragdoll d(w,rig,from);
        d.release(0);
        const auto crate=w.add({.shape=Shape::box({.105f,.09f,.105f}),.mass=1,.position={0,.4f,0}});
        for(int i=0;i<90;++i)w.update(frame);
        const auto before=w.get(crate).position;
        w.hold(crate,{before,w.get(crate).rotation},500);
        d.requestRise(target,{.sideStep=0});
        w.update(frame);
        check(d.released()&&d.riseStatus().reason==RiseBlock::Clearance&&d.riseStatus().blocker==crate,
              "a held light object cannot be pushed aside");
        w.drop(crate);
        for(int i=0;i<220;++i)w.update(frame);
        check(d.idle()&&glm::distance(w.get(crate).position,before)>.2f,
              "assisted rise pushes light clutter through contact",glm::distance(w.get(crate).position,before));
    }
    {
        World w({.threads=0});
        block(w,{-.1f,-1,-2},{.1f,0,2});
        Ragdoll d(w,rig,from);
        d.release(0);
        d.requestRise(target,{.sideStep=0});
        w.update(frame);
        check(d.riseStatus().reason==RiseBlock::Footing,"missing foot support is reported",int(d.riseStatus().reason));
        const auto support=block(w,{.1f,-1,-2},{.21f,0,2});
        block(w,{-.21f,-1,-2},{-.1f,0,2});
        for(int i=0;i<20;++i)w.update(frame);
        check(d.riseStatus().reason==RiseBlock::Handhold,"missing hand support is distinct",int(d.riseStatus().reason));
        block(w,{.21f,-1,-2},{2,0,2});
        block(w,{-2,-1,-2},{-.21f,0,2});
        for(int i=0;i<25;++i)w.update(frame);
        check(d.riseStatus().phase==RisePhase::Bracing,"retry finds both hand supports",int(d.riseStatus().reason));
        w.remove(support);
        w.update(frame);
        check(d.released()&&d.riseStatus().reason==RiseBlock::Footing,"losing a support interrupts the drive");
        d.cancelRise();
        check(d.riseStatus().phase==RisePhase::None&&d.released(),"cancelling a retry leaves the body released");
    }
    {
        World w({.threads=0});
        const auto floor=w.add({.shape=Shape::box({2,.1f,2}),.motion=Motion::Driven,.tag=918,.position={0,-.1f,0}});
        Ragdoll d(w,rig,from);
        d.release(0);
        d.requestRise(target);
        w.update(frame*4);
        w.drive(floor,{{.1f,-.1f,0}});
        w.update(frame*4);
        const auto events=d.riseEvents();
        check(d.released()&&!events.empty()&&events.front().step==6&&events.front().status.reason==RiseBlock::Footing&&
              events.front().status.tag==918,"sliding footing interrupts a get-up inside a frame",
              events.empty()?0:double(events.front().step));
    }
    {
        World w({.threads=0});
        ground(w);
        Ragdoll d(w,rig,from);
        d.fallOnImpact(8);
        d.release(0);
        d.requestRise(target);
        for(int i=0;i<64;++i)w.update(frame);
        Poses p;
        d.pose(target,p);
        const auto at=on(p[Human::Chest],{0,1.335f,.0075f});
        const auto ball=w.add({.shape=Shape::sphere(.06f),.mass=3,.tag=812,
                               .position=at-glm::vec3(.8f,0,0),.velocity={55,0,0}});
        w.update(frame);
        const auto hit=d.riseStatus();
        check(d.released()&&hit.reason==RiseBlock::Impact&&hit.blocker==ball&&hit.tag==812,
              "assisted rise records a new impact on the step of contact",int(hit.reason));
        for(int i=0;i<540&&!d.idle();++i)w.update(frame);
        check(d.idle()&&d.riseStatus().attempts>1,"automatic retry after a second hit",int(d.riseStatus().reason));
    }
}
void testMovingStance(){
    const auto rig=person();
    const auto flat=lying(*rig,{0,.135f,0});
    const auto feet=glm::vec3(0,.01f,0);
    const auto step=[](const Poses& a,const Poses& b){
        float most=0;
        for(int foot:{Human::LeftFoot,Human::RightFoot}){
            const glm::vec3 toe{foot==Human::LeftFoot?.195f:-.195f,0,.19f};
            most=std::max(most,glm::distance(on(a[foot],toe),on(b[foot],toe)));
        }
        return most;
    };
    for(float sign:{-1.f,1.f}){
        World w({.threads=0});
        ground(w);
        Ragdoll doll(w,rig,flat);
        doll.release(0);
        check(doll.recover(standing(feet,sign*3.13f)),"turn towards a moving stance");
        auto last=flat;
        float fastest=0;
        for(int i=0;i<150;++i){
            const auto target=standing(feet,sign*(3.13f+float(i)*.00035f));
            doll.follow(target);
            w.update(frame);
            Poses drawn;
            doll.pose(target,drawn);
            fastest=std::max(fastest,step(last,drawn)/float(frame));
            last=drawn;
        }
        check(doll.idle()&&fastest<6.f,"a half turn does not reverse as the target crosses 180 degrees",fastest);
    }
    // Both ends are supported. Only the first of four steps puts the
    // forefoot over the gap, whether or not the caller batches the steps.
    for(int batch:{1,4}){
        World w({.threads=0});
        block(w,{-2,-1,-2},{2,0,.20f});
        block(w,{-2,-1,.225f},{2,0,2});
        Ragdoll doll(w,rig,flat);
        doll.release(0);
        check(doll.recover(standing(feet)),"start clear of a gap");
        for(int i=batch;i<=4;i+=batch){
            doll.follow(standing({0,.01f,.05f*float(i)}));
            w.update(batch*frame);
        }
        check(doll.released(),"check the footing at each physics step",batch);
    }
    for(int change=0;change<3;++change){
        World w({.threads=0});
        ground(w);
        Ragdoll doll(w,rig,flat);
        doll.release(0);
        auto target=standing(feet);
        check(doll.recover(target),"clear standing pose");
        for(int i=0;i<85;++i)w.update(frame);
        Poses before,drawn;
        doll.pose(target,before);
        if(change==0)block(w,{-2,1.6f,-2},{2,1.75f,2});
        if(change==1)target=standing({.56f,.01f,0},1.32f);
        if(change==2)target=standing(feet,-1.32f);
        doll.follow(target);
        w.update(frame);
        doll.pose(target,drawn);
        const float jump=step(before,drawn);
        const char* name=change==0?"losing headroom interrupts the drive":
                         change==1?"a translated target cannot pull the feet away":"a sudden turn cannot twist the feet";
        check(doll.released()&&!doll.recovering()&&jump<.025f,name,jump);
    }
}
void testPacked(){
    const auto body=person();
    const auto f=fall("packed",ground,standing({3,.01f,-2},1),Human::Chest,{20,0,-40});
    const auto small=pack(*body,f.end,{2.5f,0,-2});
    Poses back;
    unpack(*body,small,{2.5f,0,-2},back);
    float off=0;
    for(size_t k=0;k<N;++k)off=std::max(off,glm::distance(on(f.end[k],body->limbs()[k].at),on(back[k],body->limbs()[k].at)));
    check(off<.02f&&small.turns.size()==N,"a pose survives being packed",off);
    // Put back, it lies there asleep until something hits it.
    Options o;o.threads=0;
    World w(o);
    ground(w);
    Ragdoll r(w,body,back);
    r.release(0);
    for(int i=0;i<60;++i)w.update(frame);
    Poses p;
    r.pose({},p);
    check(r.resting()&&w.stats().awake==0&&glm::distance(p[0].position,back[0].position)<1e-5f,"and lies as it did",r.still());
    // Somebody brushing past does not make it stretch or curl up.
    r.strike(Human::LeftCalf,{0,.3f,0},on(p[Human::LeftCalf],{.1f,.3f,0}));
    for(int i=0;i<400;++i)w.update(frame);
    Poses nudged;
    r.pose({},nudged);
    off=0;
    for(size_t k=0;k<N;++k)off=std::max(off,glm::distance(on(p[k],body->limbs()[k].at),on(nudged[k],body->limbs()[k].at)));
    std::printf("      nudged: moved %.3f m at most\n",off);
    check(r.resting()&&off<.06f,"a nudge leaves it as it lies",off);
    r.strike(Human::Chest,{0,30,0},on(p[Human::Chest],{0,1.3f,0}));
    for(int i=0;i<20;++i)w.update(frame);
    check(!r.resting(),"until something hits it",0);
    for(int i=0;i<400;++i)w.update(frame);
    check(r.resting(),"and then lies still again",r.still());
    w.shift({100,0,0});
    Poses moved;
    r.pose({},p);
    w.shift({-100,0,0});
    r.pose({},moved);
    check(std::abs(p[3].position.x-moved[3].position.x-100)<1e-3f,"goes along when the world moves its origin",p[3].position.x-moved[3].position.x);
    check(w.take({-50,-50,-50},{50,50,50}).bodies.size()==1,"and is not taken along with the floor",0); // The floor itself.
    const auto hit=body->cast(back,on(back[Human::Head],{0,1.68f,1}),on(back[Human::Head],{0,1.68f,-1}));
    check(hit.limb==Human::Head&&std::abs(hit.fraction-.43f)<.03f,"a ray finds the head",hit.fraction);
}
// Three who fall over each other come to rest together, and none wakes the next.
void testHeap(){
    Options o;o.threads=0;
    World w(o);
    ground(w);
    const auto body=person();
    std::vector<Ragdoll> all;
    std::vector<Poses> from;
    for(int i=0;i<3;++i)from.push_back(standing({.1f*float(i),.01f,-.55f*float(i)}));
    for(int i=0;i<3;++i){
        all.emplace_back(w,body,from[size_t(i)],from[size_t(i)],float(frame));
        all.back().strike(Human::Chest,{0,0,-50},on(from[size_t(i)][Human::Chest],{0,1.3f,0}));
        all.back().release(.12f,Human::slump(Human::Chest,uint32_t(i+1)));
    }
    float last=0;
    int woken=0;
    bool slept[3]{};
    for(int i=0;i<int(15/frame);++i){
        w.update(frame);
        for(size_t k=0;k<3;++k){
            const bool rests=all[k].resting();
            if(slept[k]&&!rests)++woken;
            if(!rests)last=float(i*frame);
            slept[k]=rests;
        }
    }
    std::printf("      heap: all at rest after %.2f s, woken %d times\n",last,woken);
    check(last<9&&w.stats().awake==0,"a heap comes to rest, and none wakes the others again",last);
}
void benchGetUp(){
    using Clock=std::chrono::steady_clock;
    const auto rig=person();
    for(int workers:{0,2})for(int many:{1,12}){
        std::vector<float> steps,poses;
        for(int round=0;round<6;++round){
            World w({.threads=workers});
            ground(w);
            std::vector<Ragdoll> group;
            std::vector<Poses> targets;
            for(int i=0;i<many;++i){
                const auto feet=glm::vec3(3.f*float(i%4),.01f,3.f*float(i/4));
                const auto down=lying(*rig,feet+glm::vec3(0,.13f,0),(i+round)%2!=0);
                auto& doll=group.emplace_back(w,rig,down);
                doll.release(0);
                targets.push_back(standing(feet,.4f));
                if(!doll.recover(targets.back()))throw std::runtime_error("Get-up benchmark did not start");
            }
            Poses drawn;
            for(int i=0;i<114;++i){
                w.update(frame);
                const auto start=Clock::now();
                for(size_t k=0;k<group.size();++k)group[k].pose(targets[k],drawn);
                const auto took=std::chrono::duration<float,std::milli>(Clock::now()-start).count();
                if(round){steps.push_back(w.stats().milliseconds);poses.push_back(took);}
            }
            for(const auto& doll:group)if(doll.released())throw std::runtime_error("Get-up benchmark interrupted");
        }
        std::ranges::sort(steps);
        std::ranges::sort(poses);
        std::printf("BENCH  %2d getting up, 1+%d threads, step median %.4f ms  p95 %.4f ms  pose median %.4f ms\n",
                    many,workers,steps[steps.size()/2],steps[steps.size()*95/100],poses[poses.size()/2]);
    }
}
void bench(){
    // Twelve fall over at once, again and again.
    const auto body=person();
    for(const int threads:{0,2,4})for(const int many:{1,12}){
        Options o;o.threads=threads;
        std::vector<double> times;
        double awake=0;
        for(int round=0;round<5;++round){
            World w(o);
            ground(w);
            std::vector<Ragdoll> all;
            for(int i=0;i<many;++i){
                const auto from=standing({float(i%4)*.8f,.01f,float(i/4)*.8f},float(i));
                all.emplace_back(w,body,from,from,float(frame));
                all.back().strike(Human::Chest,glm::vec3(std::sin(float(i*7)),0,std::cos(float(i*7)))*45.f,on(from[2],{0,1.3f,0}));
                all.back().release(.12f,Human::slump(Human::Chest,uint32_t(i)));
            }
            for(int i=0;i<150;++i){w.update(frame);times.push_back(w.stats().milliseconds);awake+=w.stats().awake;}
        }
        std::ranges::sort(times);
        std::printf("BENCH  %2d falling, 1+%d threads, %5.1f bodies awake  median %.3f ms  p95 %.3f ms  worst %.3f ms\n",many,threads,awake/double(times.size()),
            times[times.size()/2],times[times.size()*95/100],times.back());
    }
}
}
int main(int argc,char** argv){
    if(argc>1&&std::string_view(argv[1])=="--bench-get-up"){benchGetUp();return 0;}
    if(argc>1&&std::string_view(argv[1])=="--bench"){bench();return 0;}
    if(argc>2&&std::string_view(argv[1])=="--trace")trace=open(argv[2]);
    testFalls();testWallClearance();testSlabContact();testMany();testBlows();testRecovery();testGetUp();testImpactDuringGetUp();testAssistedRise();testMovingStance();testPacked();testHeap();
    if(trace)std::fclose(trace);
    std::printf("%s\n",fails?"FAILED":"All ragdoll tests passed");
    return fails!=0;
}
