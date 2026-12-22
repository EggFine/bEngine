#include "Modules/Character/OrbitCamera.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace be::character;
namespace {
int failed=0;
void check(bool success,const char* name,float value=0){
    std::printf("%s  %s (%.4f)\n",success?"PASS":"FAIL",name,double(value));
    failed+=!success;
}
const Box ground{{0,-.1f,0},{30,.1f,30}};
// The view stands where it is asked to, in proportion to the body.
void testDistance(){
    Motor m;
    m.load(1,std::array{ground});
    const auto settle=[&](OrbitCamera& cam,Drive d={}){
        m.reset({});
        for(int i=0;i<90;++i){m.update(1./60,d);cam.update(m,{},1.f/60,i==0);}
        return cam.eye-m.state().feet;
    };
    OrbitCamera usual,near;
    usual.pitch=near.pitch=0;
    near.framing.distance=2.8f;near.framing.shoulder=.46f;near.framing.height=1.44f;near.framing.crouched=.69f;
    const auto a=settle(usual),b=settle(near);
    check(glm::distance(a,glm::vec3(.54f,1.52f,3.04f))<.01f,"the usual place of the view",a.z);
    check(glm::distance(b,glm::vec3(.46f,1.44f,2.8f))<.01f,"another distance, shoulder and height",b.z);
    Drive low;low.crouch=true;
    const auto c=settle(near,low);
    check(std::abs(c.z-2.11f)<.02f&&std::abs(c.y-.83f)<.02f,"nearer when crouched",c.z);
    near.aim=1;
    const auto d=settle(near);
    check(std::abs(d.z-1.4f)<.02f,"half the distance when aiming",d.z);
}
// The view in rooms: one distance, whichever way it points.
void testFraming(){
    OrbitCamera::Framing framing;
    framing.close=1.1f;framing.snug=.7f;framing.fight=.3f;
    Motor m;
    // A passage 2 m wide and 12 m long under a ceiling, open at the end towards +Z, with
    // a street before it. A post 3 cm thick stands in the street.
    const Box walls[]{ground,{{-1.1f,1.5f,-6},{.1f,1.5f,6}},{{1.1f,1.5f,-6},{.1f,1.5f,6}},{{0,1.5f,-12.1f},{1.2f,1.5f,.1f}},
                      {{0,2.8f,-6},{1.2f,.1f,6}},{{8,1.5f,9.2f},{.03f,1.5f,.03f}}};
    m.load(1,walls);
    OrbitCamera cam;
    cam.framing=framing;
    float low,high,step,before;
    const auto head=[&]{return m.state().feet+glm::vec3(0,1.52f,0);};
    const auto start=[&](glm::vec3 feet){
        m.reset(feet);cam.yaw=0;cam.pitch=-.1f;cam.update(m,{},1.f/60,true);
        before=glm::distance(cam.eye,head());low=high=before;step=0;
    };
    const auto run=[&](Drive d,float seconds,float spin=0){
        for(int i=0;i<int(seconds*60);++i){
            m.update(1./60,d);cam.update(m,{spin/60,0},1.f/60);
            const float far=glm::distance(cam.eye,head());
            low=std::min(low,far);high=std::max(high,far);step=std::max(step,std::abs(far-before));before=far;
        }
    };
    // Turning on the spot, twice round, at 100 degrees a second.
    cam.hint=OrbitCamera::Hint{.75f,.25f,0};
    start({0,0,-6});run({},7.2f,1.75f);
    check(high-low<.15f&&low>.5f,"turning in a passage keeps the distance",high-low);
    cam.hint.reset();
    start({0,0,-6});run({},7.2f,1.75f);
    check(cam.space()==OrbitCamera::Space::Passage&&high-low<.15f,"and without a hint",high-low);
    // Beside a wall what pulled the view in keeps it there.
    cam.hint=OrbitCamera::Hint{1.1f,.28f,0};
    start({.25f,0,-6});run({},3.6f,1.75f);low=1e9f;high=0;run({},3.6f,1.75f);
    check(high-low<.15f&&low>.4f,"pulled in, it stays",high-low);
    // Whatever is asked for, it glides there.
    start({0,0,6});cam.hint=OrbitCamera::Hint{.75f,.25f,0};run({},2);
    check(step<.055f&&std::abs(before-.8f)<.1f,"a hint takes hold without a jump",step);
    cam.hint.reset();run({},4);
    check(step<.055f&&before>2.9f,"and lets go without one",before);
    // In and out of the passage. A step or two at its end change nothing.
    start({0,0,7});
    int changes=0;
    auto was=cam.space();
    const auto count=[&](Drive d,float seconds){
        for(int i=0;i<int(seconds*60);++i){run(d,1.01f/60);changes+=(cam.space()==OrbitCamera::Space::Open)!=(was==OrbitCamera::Space::Open);was=cam.space();}
    };
    Drive in,out;in.movement={0,1};out.movement={0,-1};
    count(in,4.2f);
    check(changes==1&&m.state().feet.z<-1&&before<1.2f,"comes close in the passage",before);
    for(int k=0;k<4;++k){count(out,k?.6f:1.8f);count(in,.6f);}
    check(changes==1,"steps at the end of it change nothing",float(changes));
    count(out,5);
    check(changes==2&&before>2.6f&&step<.055f,"goes back once outside",before);
    // Out of the passage where the level knows what is out of doors. The view follows
    // through the opening and has nine tenths of its distance within 0.7 s.
    m.reset({0,0,-1.5f},3.14159265f);cam.yaw=3.14159265f;cam.hint=OrbitCamera::Hint{1.1f,.28f,0};cam.update(m,{},1.f/60,true);
    before=low=high=glm::distance(cam.eye,head());step=0;run({},.5f);
    float since=0,took=9;
    for(int i=0;i<150;++i){
        const float z=m.state().feet.z;
        if(z>.35f)cam.hint=OrbitCamera::Hint{.open=true};
        run({{0,.5f},3.14159265f},1.01f/60);
        if(z>0)since+=1.f/60;
        if(before>.9f*cam.framing.distance)took=std::min(took,since);
    }
    check(took<.7f&&step<.13f,"goes back as soon as somebody is out",took);
    cam.hint.reset();
    // A post that passes between.
    start({6.6f,0,6.4f});run({{1,0}},1.6f);
    check(high-low<.1f,"looks past a post",high-low);
    // Once further for a fight and once back.
    m.unload(1);m.load(1,std::array{ground});
    cam.hint=OrbitCamera::Hint{};
    start({});cam.embattled=true;run({},2);
    const float fighting=before;
    run({},3,1.75f);
    check(fighting>high-.02f&&fighting>low+.2f&&std::abs(before-fighting)<.02f&&step<.055f,"further back in a fight",fighting-low);
}
// Near a wall the view stands higher, and stays there.
void testLift(){
    const Box wall{{0,1.5f,1.2f},{4,1.5f,.1f}},low{{0,.7f,1.2f},{4,.7f,.1f}};
    const auto look=[](std::vector<Box> level,float& sway){
        Motor m;
        m.load(1,level);m.reset({});
        OrbitCamera cam;
        cam.pitch=0;cam.framing.distance=2.8f;cam.framing.height=1.36f;cam.framing.lift=.16f;
        glm::vec3 least(1e9f),most(-1e9f);
        for(int i=0;i<420;++i){
            m.update(1./60,{});cam.update(m,{},1.f/60,i==0);
            if(i>=180){least=glm::min(least,cam.eye);most=glm::max(most,cam.eye);}
        }
        sway=glm::length(most-least);
        return cam.eye;
    };
    float sway=0;
    auto at=look({ground},sway);
    check(std::abs(at.y-1.36f)<.01f&&sway<.001f,"no higher in the open",at.y);
    at=look({ground,wall},sway);
    check(std::abs(at.y-1.52f)<.01f&&at.z<1.f&&sway<.001f,"higher with a wall behind",at.y);
    at=look({ground,low},sway);
    check(at.y>1.5f&&sway<.001f,"steady at a wall that ends right below the view",sway);
}
}
int main(){
    testDistance();
    testLift();
    testFraming();
    return failed!=0;
}
