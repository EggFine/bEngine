#include "Modules/Character/OrbitCamera.hpp"
#include "Modules/Character/Cloth.hpp"
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>
using namespace be::character;
namespace {
int fails{};
void check(bool success,const char* name,float value=0){
    std::printf("%s  %s (%.4f)\n",success?"PASS":"FAIL",name,value);
    if(!success)++fails;
}
const Box ground{{0,-.1f,0},{30,.1f,30}};
void walk(Motor& m,Drive input,float seconds=1,int fps=60){
    for(int i=0;i<int(std::round(seconds*fps));++i)m.update(1./fps,input);
}
void testCloth(){
    ClothMesh mesh;
    std::array<ClothMesh::Point,9> grid{};
    std::array<ClothTarget,9> anchors{};
    for(int i=0;i<9;i++){
        const glm::vec3 p{(i%3-1)*.1f,1-(i/3)*.1f,0};
        grid[i]={p,i<3?0.f:.045f,.004f,800.f};
        anchors[i]={p,{0,0,1}};
    }
    mesh.addPanel(grid,3,false);
    Cloth cloth;
    std::array<glm::vec4,9> output{};
    auto frame=[&](float dt){cloth.simulate(mesh,anchors,output,dt);};
    frame(0);
    for(auto& a:anchors)a.position.z-=.03f;
    frame(1.f/60);
    check(glm::length(output[1])<.00001f,"shoulder pin",output[1].z);
    check(output[7].z>.002f,"inertial lag",output[7].z);
    for(int k=0;k<90;k++)frame(1.f/60);
    check(std::abs(output[7].z)<.0004f,"cloth settles after stop",output[7].z);
    for(auto& a:anchors)a.position.z+=.1f;
    frame(1.f/30);
    check(output[7].z>=-.0041f&&glm::length(glm::vec3(output[7]))<.0451f,"body backstop",output[7].z);
    anchors[7].position.y+=.043f;
    for(int k=0;k<15;k++)frame(1.f/60);
    check(output[7].w>.55f,"compression increases folds",output[7].w);
    const auto paused=output;
    frame(0);
    check(output==paused,"zero time leaves cloth unchanged");
    for(auto& a:anchors)a.position.x+=8;
    frame(1.f/60);
    check(glm::length(output[7])==0,"teleport clears history");
    const std::array<ClothCapsule,1> body{{{{7.8f,.843f,.045f},{8.2f,.843f,.045f},.05f}}};
    cloth.simulate(mesh,anchors,output,1.f/60,body);
    check(output[7].z>.018f,"capsule pushes fabric out",output[7].z);
    auto sample=[&](int fps){
        cloth.reset();
        for(int i=0;i<=fps;i++){
            for(auto& a:anchors)a.position.z=.085f*std::sin(i*(6.2831853f/fps));
            frame(1.f/fps);
        }
        return glm::vec3(output[7]);
    };
    auto slow=sample(30),fast=sample(120);
    const float error=glm::distance(slow,fast);
    check(error<.0025f,"30/120 Hz garment agreement",error);
    // A sleeve collides with a swinging arm partway through a 30 Hz frame.
    // Moving the collider to its end position before solving the first substep
    // pushes the cloth too early, particularly when the arm pulls back again.
    auto sweep=[&](int subframes){
        cloth.reset();
        std::array<ClothCapsule,1> arm{{{{-.1f,.8f,-.09f},{.1f,.8f,-.09f},.05f}}};
        for(size_t i=0;i<grid.size();i++)anchors[i].position=grid[i].rest;
        cloth.simulate(mesh,anchors,output,0,arm);
        for(int direction:{1,-1})for(int k=1;k<=subframes;k++){
            float t=float(k)/subframes;
            if(direction<0)t=1-t;
            arm[0].a.z=arm[0].b.z=-.09f+.07f*t;
            cloth.simulate(mesh,anchors,output,1.f/(30*subframes),arm);
        }
        return glm::vec3(output[7]);
    };
    const auto coarse=sweep(1),fine=sweep(4);
    const float contactError=glm::distance(coarse,fine);
    check(contactError<.0002f,"moving capsule 30/120 Hz agreement",contactError);
}
}
int main(){
    testCloth();
    Motor m;
    const Drive forward{{0,1}};
    const auto& s=m.state();
    m.load(0,std::array{ground});
    m.reset({});walk(m,{},.2f);
    Drive jump{};jump.jump=true;
    m.update(1./240,jump);
    float highest=0;bool landed=false;
    for(int k=0;k<100;++k){
        m.update(1./60,{});
        highest=std::max(highest,s.feet.y);
        if(k==26)m.update(1./120,jump); // no mid-air jump
        landed|=s.landing>.2f;
    }
    check(highest>.60f&&highest<1.09f&&landed&&s.grounded,"buffered jump and landing",highest);
    const auto crate=Box{{0,.51f,-1.15f},{1,.51f,.61f}};
    m.load(9,std::array{crate});
    Drive climb{};climb.climb=true;
    m.reset({});walk(m,{},.1f);
    m.update(1./60,climb);
    check(s.climbing,"start mantle");
    walk(m,{},1.5f);
    check(s.grounded&&!s.climbing&&s.feet.y>.99f&&s.feet.z<-.84f,"mantle lands on top",s.feet.y);
    // Jump is the climb button: it mounts a ledge ahead and jumps everywhere else.
    m.reset({});walk(m,{},.1f);m.update(1./60,jump);
    check(s.climbing,"jump mounts ledge ahead");
    walk(m,{},1.5f);
    check(s.grounded&&!s.climbing&&s.feet.y>.99f,"jump mount lands on top",s.feet.y);
    m.reset({},3.14159265f);walk(m,{},.1f);m.update(1./60,jump);walk(m,{},.15f);
    check(!s.climbing&&!s.grounded,"jump with the ledge behind",s.feet.y);
    walk(m,{},1.2f);
    m.reset({0,0,1});walk(m,forward,1.5f);
    check(!s.climbing&&s.feet.y<.05f,"walking into a ledge never climbs",s.feet.y);
    // Each press checks once. A jump into a ledge mounts it only when pressed again in the air.
    Drive leap=forward;leap.jump=true;
    const auto airPress=[&](glm::vec3 from){
        m.reset(from);walk(m,{},.1f);m.update(1./60,leap);
        bool early=s.climbing;
        for(int k=0;k<60&&s.feet.z>from.z-.55f;++k){m.update(1./60,forward);early|=s.climbing;}
        const bool airborne=!s.grounded;
        m.update(1./60,leap);
        return !early&&airborne;
    };
    m.reset({0,0,1});walk(m,{},.1f);m.update(1./60,leap);
    bool climbed=s.climbing;
    for(int k=0;k<70;++k){m.update(1./60,forward);climbed|=s.climbing;}
    check(!climbed&&s.grounded&&s.feet.y<.05f,"jump into a ledge without a second press",s.feet.y);
    check(airPress({0,0,1})&&s.climbing,"second press mounts mid-air",s.feet.y);
    walk(m,{},1.5f);
    check(s.grounded&&s.feet.y>.99f,"mid-air mount lands on top",s.feet.y);
    // A 2.1 m top lies beyond the 1.73 m standing reach even at the top of a jump.
    m.load(13,std::array{Box{{6,1.05f,-1.15f},{1,1.05f,.61f}}});
    climbed=!airPress({6,0,1})||s.climbing;
    for(int k=0;k<72;++k){m.update(1./60,forward);climbed|=s.climbing;}
    check(!climbed&&s.feet.y<.05f,"mid-air reach matches standing reach",s.feet.y);
    m.unload(13);
    m.load(10,std::array{Box{{0,2.2f,-1.f},{1,.12f,1.1f}}});
    m.reset({});walk(m,{},.1f);m.update(1./60,climb);
    check(!s.climbing,"blocked mantle headroom");
    m.unload(10);m.unload(9);
    m.load(11,std::array{Box{{0,.58f,-1.f},{1,.58f,.49f}}});
    m.reset({});walk(m,{},.1f);m.update(1./60,climb);
    walk(m,{},.32f);m.reset({});
    check(!s.climbing&&s.feet.y==0,"reset interrupts traversal");
    m.unload(11);
    m.reset({0,3,0});walk(m,{},1.2f);
    check(s.grounded&&std::abs(s.feet.y)<.04f,"gravity and floor",s.feet.y);
    m.reset({});walk(m,forward,2,30);
    const float z=s.feet.z;
    m.reset({});walk(m,forward,2,144);
    check(z<-4&&std::abs(s.feet.z-z)<.001f,"fixed step 30/144 Hz",s.feet.z);
    walk(m,{});
    check(s.speed<.01f&&s.feet.z-z>-.29f,"controlled stop",s.feet.z-z);
    m.reset({});walk(m,{{1,1},0,true});
    check(s.speed>5&&s.speed<5.24f,"normalized sprint",s.speed);
    check(stick({.02f,.03f})==glm::vec2{}&&glm::length(stick({1,1}))<=1.001f,"stick deadzone");
    // Facing the heading: strafing to the right keeps the character turned to 1.2 rad.
    m.reset({});walk(m,{{1,0},1.2f,false,false,false,false,true},1);
    check(std::abs(std::remainder(s.facing-1.2f,6.2831853f))<.01f&&s.speed>2,"face the heading while strafing",s.facing);
    {
        // Aiming eases the follow camera in over the shoulder.
        OrbitCamera wide,close;close.aim=1;
        m.reset({});
        for(int i=0;i<60;++i){wide.update(m,{},1.f/60);close.update(m,{},1.f/60);}
        const auto head=s.feet+glm::vec3(0,1.5f,0);
        check(glm::distance(close.eye,head)<glm::distance(wide.eye,head)*.7f,"aim pulls the camera in",close.boom);
    }
    m.load(1,std::array{Box{{0,1,-1},{8,1,.1f}}});
    m.reset({});walk(m,{{1,1}},2);
    check(s.feet.z>-.64f&&s.feet.x>2.85f,"wall slide",s.feet.x);
    check(m.unload(1)&&!m.unload(1),"region unload");
    m.reset({});walk(m,forward);
    check(s.feet.z<-1.8f,"removed collision",s.feet.z);
    m.load(2,std::array{Box{{0,1.57f,-2},{2,.27f,1}}});
    m.reset({});walk(m,forward);
    check(s.feet.z>-.8f,"standing blocked by overhang",s.feet.z);
    walk(m,{{0,1},0,false,true},1);walk(m,forward,.2f);
    check(s.blocked&&s.crouched&&s.feet.z<-1.5f,"safe crouch under ceiling",s.feet.z);
    walk(m,forward,1.2f);
    check(!s.blocked&&!s.crouched&&s.feet.z<-3.4f,"stand when clear",s.feet.z);
    m.unload(2);
    m.load(7,std::array{Box{{0,1.72f,-2},{2,.22f,1}}});
    m.reset({});
    check(m.setStature(.73f),"shorter body");
    walk(m,forward,.9f);
    check(!s.crouched && s.feet.z<-1.5f,"child passes under low roof",s.feet.z);
    const auto previous=s.feet;
    check(m.setStature(1.f)&&s.crouched&&glm::length(s.feet-previous)<.001f,"resize keeps feet and crouches");
    walk(m,forward,1.6f);
    check(!s.crouched&&!s.blocked,"adult recovers clearance");
    m.unload(7);
    std::vector<Box> steps;
    for(int i=0;i<7;++i)steps.push_back({{0,.085f*(i+1),-1.f-.42f*i},{2,.085f*(i+1),.21f}});
    steps.push_back({{0,.595f,-5.73f},{2,.595f,2}});
    m.load(3,steps);m.reset({});walk(m,forward,2.4f);
    check(s.grounded&&s.feet.y>1.17f&&s.feet.z<-3.7f,"ascend staircase",s.feet.y);
    walk(m,{{0,-1}},2.85f);
    check(s.grounded&&s.feet.y<.04f&&s.feet.z>-.6f,"descend staircase",s.feet.z);
    m.unload(3);
    for(float slope:{25.f,60.f}){
        auto q=glm::angleAxis(glm::radians(slope),glm::vec3(1,0,0));
        m.load(4,std::array{Box{glm::vec3(0,0,-.8f)+q*glm::vec3(0,-.1f,-3),{2,.1f,3},q}});
        m.reset({});walk(m,forward,1.6f);
        check(slope<44?s.feet.y>.75f:s.feet.y<.32f,slope<44?"25 degree ramp":"60 degree slope rejected",s.feet.y);
        m.unload(4);
    }
    m.reset({});OrbitCamera cam;
    cam.update(m,{},.016f,true);cam.swap();
    for(int i=0;i<40;++i)cam.update(m,{},.016f);
    check(cam.eye.x<-.49f,"swap shoulder",cam.eye.x);
    m.load(5,std::array{Box{{0,1,1.2f},{2,1.8f,.12f}}});
    cam.update(m,{},.016f);
    check(cam.eye.z>.75f&&cam.eye.z<.95f,"camera obstruction",cam.eye.z);
    m.unload(5);cam.update(m,{},.016f);
    check(cam.eye.z<1.28f&&cam.eye.z>.93f,"smooth extension",cam.eye.z);
    for(int i=0;i<80;++i)cam.update(m,{},.016f);
    check(cam.eye.z>2.97f,"camera restored",cam.eye.z);
    m.load(6,std::array{Box{{0,.91f,-1},{.75f,.11f,.022f},{1,0,0,0},100},
                        Box{{2,.91f,-1},{.75f,.11f,.022f},{1,0,0,0},100}});
    walk(m,forward);
    check(s.feet.z>-.68f,"intact barrier",s.feet.z);
    const glm::vec3 at{.32f,1.f,-.978f};
    m.impact(6,at,{0,.1f,-1},.5f,52);
    check(m.fragment(6,0).damage>.5f&&!m.fragment(6,0).detached,"persistent local damage",m.fragment(6,0).damage);
    check(m.impact(6,at,{0,.1f,-1},.5f,52)==1&&!m.fragment(6,1).damage,"localized break");
    walk(m,{},1.6f);
    check(m.fragment(6,0).center.z<-1.01f,"rigid fragment motion",m.fragment(6,0).center.z);
    m.unload(6);
    return fails?1:0;
}
