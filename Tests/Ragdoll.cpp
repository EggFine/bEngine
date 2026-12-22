#include "Modules/Physics/Ragdoll.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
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
    Human h;
    h.waist={0,1.05f,-.03f};h.chest={0,1.17f,-.035f};h.neck={0,1.51f,.004f};
    h.pelvis={{-.175f,.84f,-.125f},{.175f,1.05f,.13f}};h.belly={{-.165f,1.f,-.125f},{.165f,1.19f,.14f}};
    h.ribs={{-.185f,1.17f,-.13f},{.185f,1.5f,.145f}};h.head={{-.083f,1.55f,-.065f},{.083f,1.785f,.145f}};
    for(int i=0;i<2;++i){
        const float s=i?-1.f:1.f;
        h.sides[size_t(i)]={{.19f*s,1.404f,.011f},{.359f*s,1.211f,.008f},{.494f*s,1.084f,.199f},{.553f*s,.99f,.32f},
                            {.11f*s,.938f,-.016f},{.155f*s,.51f,.019f},{.195f*s,.089f,.009f},
                            {i?glm::vec3(-.245f,0,-.05f):glm::vec3(.15f,0,-.05f),i?glm::vec3(-.15f,.09f,.2f):glm::vec3(.245f,.09f,.2f)}};
    }
    return h.build();
}
Poses standing(glm::vec3 feet,float facing=0){
    Poses p;
    p.fill({feet,glm::angleAxis(facing,glm::vec3(0,1,0))});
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
        r.strike(c.limb,c.blow,on(from[size_t(c.limb)],middle(c.limb)));
        std::array<float,N> most{};
        float when=0,wide=0;int until=0;
        for(int i=0;i<120;++i){
            const auto p=worn();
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
                all.back().release();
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
    if(argc>1&&std::string_view(argv[1])=="--bench"){bench();return 0;}
    if(argc>2&&std::string_view(argv[1])=="--trace")trace=open(argv[2]);
    testFalls();testBlows();testPacked();
    if(trace)std::fclose(trace);
    std::printf("%s\n",fails?"FAILED":"All ragdoll tests passed");
    return fails!=0;
}
