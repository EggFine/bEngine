#include "Modules/Character/OrbitCamera.hpp"
#include "Modules/Character/Cloth.hpp"
#include "Modules/Physics/World.hpp"
#include <algorithm>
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
// Twelve triangles of an axis-aligned box, for mesh collision tests.
void boxMesh(std::vector<glm::vec3>& p,std::vector<uint32_t>& t,glm::vec3 lo,glm::vec3 hi){
    const auto base=uint32_t(p.size());
    for(int i=0;i<8;++i)p.push_back({i&1?hi.x:lo.x,i&2?hi.y:lo.y,i&4?hi.z:lo.z});
    static constexpr uint32_t faces[]{0,1,3,0,3,2, 4,6,7,4,7,5, 0,4,5,0,5,1, 2,3,7,2,7,6, 0,2,6,0,6,4, 1,5,7,1,7,3};
    for(auto f:faces)t.push_back(base+f);
}
// Speeds, times and turns a game may set. Without them nothing changes.
void testMovement(){
    Motor m;
    const auto& s=m.state();
    const Drive on{{0,1}},away{{0,-1}};
    m.load(0,std::array{ground});
    const auto still=[&]{m.reset({});walk(m,{},.2f);};
    const auto speed=[&](Drive d,float seconds=1.5f){still();walk(m,d,seconds);return s.speed;};
    check(std::abs(speed(on)-2.35f)<.001f&&std::abs(speed({{0,1},0,true})-5.22f)<.001f&&std::abs(speed({{0,1},0,false,true})-1.47f)<.001f&&
          std::abs(speed({{0,.5f}})-1.175f)<.001f&&std::abs(speed({{1,0},0,false,false,false,false,true})-2.35f)<.001f,"speeds unless told otherwise",s.speed);
    still();walk(m,on,.1f);
    check(std::abs(s.speed-1.26f)<.12f,"constant push unless told otherwise",s.speed);
    Movement ways;
    ways.walk={1.4f,1.f,.9f,.3f,.25f};ways.run={2.8f,1.7f,1.5f,.4f,.35f};
    ways.sprint={4.8f,1.9f,1.6f,.65f,.5f};ways.crouch={1.2f,1.f,.8f,.35f,.25f};
    ways.turn=9;ways.turnSprinting=4.5f;ways.turnTime=.38f;ways.backing=.3f;
    m.setMovement(ways);
    for(int fps:{30,60,144}){
        still();walk(m,on,.1f,fps);
        const float soon=s.speed;
        walk(m,on,.3f,fps);
        const float later=s.speed;
        check(soon>.6f&&soon<1.4f&&later>.93f*2.8f&&later<2.801f,"a run eases in and is there in time",later);
    }
    walk(m,on,1);walk(m,{},.35f);
    check(s.speed<.07f*2.8f,"comes to a stand in time",s.speed);
    walk(m,{},.5f);
    check(s.speed==0,"stands still");
    Drive aim=on;aim.face=true;
    aim.movement={1,0};const float aside=speed(aim);
    aim.movement={0,-1};const float back=speed(aim);
    aim.movement={.70711f,.70711f};const float across=speed(aim);
    check(std::abs(aside-1.7f)<.01f&&std::abs(back-1.5f)<.01f&&across>1.7f&&across<2.8f,"slower aside and backward",across);
    check(std::abs(speed({{0,.5f}})-1.4f)<.01f,"half a push walks",s.speed);
    check(speed({{0,.75f}})>1.5f&&s.speed<2.7f,"no gap between walk and run",s.speed);
    // A sprint while crouched is quicker and stays low, also under a ceiling that keeps the body down.
    check(std::abs(speed({{0,1},0,true,true})-1.47f)<.001f,"crouched sprint unless told otherwise",s.speed);
    ways.crouchSprint={2.2f,1.3f,1.1f,.45f,.36f};
    m.setMovement(ways);
    for(bool ceiling:{false,true}){
        if(ceiling)m.load(3,std::array{Box{{0,1.45f,-8},{3,.1f,7}}});
        still();
        Drive low{{0,1},0,false,true};
        walk(m,low,1.2f);
        const float creeping=s.speed;
        low.sprint=true;
        if(ceiling)low.crouch=false; // Asks to stand and cannot.
        bool down=true;float tallest=0;
        for(int k=0;k<120;++k){m.update(1./60,low);down&=s.crouched;tallest=std::max(tallest,1-s.stance);}
        const float quick=s.speed;
        low.sprint=false;walk(m,low,.8f);
        check(down&&tallest<.01f&&std::abs(creeping-1.2f)<.01f&&std::abs(quick-2.2f)<.01f&&std::abs(s.speed-1.2f)<.02f&&s.crouched,
              ceiling?"crouched sprint under a ceiling":"crouched sprint stays low",quick);
    }
    m.unload(3);
    // In the air: a jump can be cut short and bent, but not flown back, and the body comes round a little.
    glm::vec3 from{};
    const auto leap=[&](const Movement& how,Drive aloft,glm::vec3& landed,float& snap,const Drive& run){
        m.setMovement(how);
        still();walk(m,run,1);
        Drive jump=run;jump.jump=true;
        m.update(1./60,jump);
        for(int k=0;k<20&&s.grounded;++k)m.update(1./60,run);
        from=s.feet;
        const float before=s.facing;
        float turned=0;
        while(!s.grounded){m.update(1./60,aloft);if(!s.grounded)turned=std::max(turned,std::abs(s.facing-before));}
        landed=s.feet;
        const float was=s.facing;
        m.update(1./60,aloft);
        snap=std::abs(s.facing-was);
        return glm::degrees(turned);
    };
    ways.drift=3.5f;ways.turnInAir=2.1f;ways.twistInAir=1.05f;
    glm::vec3 straight{},landed{};float snap=0;
    leap(ways,on,straight,snap,on);
    const float whole=glm::distance(from,straight);
    float least=9;
    for(int k=0;k<20;++k){m.update(1./60,on);least=std::min(least,s.speed);}
    check(least>2.7f,"lands running",least);
    for(Drive d:{away,Drive{{1,0}},Drive{{0,1},3.14159f,false,false,false,false,true},Drive{{0,1},1.5708f,false,false,false,false,true}}){
        const float turned=leap(ways,d,landed,snap,on);
        const float shift=glm::distance(landed,straight),ahead=glm::dot(landed-from,straight-from)/whole;
        check(turned>30&&turned<61&&snap<.08f,"turns a little in the air",turned);
        check(shift>.5f&&ahead>.35f*whole,"bends a jump",shift);
    }
    for(Drive d:{on,away,Drive{{1,0}}}){
        leap(ways,d,landed,snap,{});
        check(glm::distance(landed,from)>.3f,"goes somewhere from a jump on the spot",glm::distance(landed,from));
    }
    check(leap(Movement{},away,landed,snap,on)>90,"steers in the air unless told otherwise");
    m.setMovement(ways);
    // Round: the turn gathers and settles, keeps its side, and the feet wait for it.
    still();
    float fastest=0,last=s.facing,first=0,wait=0;
    for(int k=0;k<90;++k){
        m.update(1./60,away);
        const float rate=std::abs(s.facing-last)*60;last=s.facing;
        if(k==0)first=rate;
        if(std::abs(s.facing)<1.f)wait=std::max(wait,s.speed);
        fastest=std::max(fastest,rate);
    }
    check(first<3&&fastest>6&&fastest<9.01f&&std::abs(std::abs(s.facing)-3.14159f)<.01f,"a turn gathers and settles",fastest);
    check(wait<1.f&&s.speed>2.7f,"turns before it walks away",wait);
    const auto quickest=[&](Drive d,Drive then){
        still();walk(m,d,2);
        float most=0,was=s.facing;
        for(int k=0;k<20;++k){m.update(1./60,then);most=std::max(most,std::abs(s.facing-was)*60);was=s.facing;}
        return most;
    };
    const float running=quickest(on,{{1,0}}),sprinting=quickest({{0,1},0,true},{{1,0},0,true});
    check(sprinting<.9f*running,"turns wider at a sprint",sprinting);
    bool refused=false;
    try{Movement bad;bad.run.forward=0;m.setMovement(bad);}catch(const std::invalid_argument&){refused=true;}
    check(refused&&m.movement().run.forward==2.8f,"refuses a gait that goes nowhere");
}
// Characters in a world shared with things that move.
void testShared(){
    namespace ph=be::physics;
    using ph::Shape;
    const auto world=std::make_shared<ph::World>(ph::Options{.threads=0});
    Motor m(world);
    const Box yard[]{{{0,-.5f,0},{30,.5f,30}},{{4.45f,1.5f,-2},{1.95f,1.5f,.1f}},{{7.95f,1.5f,-2},{.55f,1.5f,.1f}}};
    m.load(1,yard);
    std::vector<ph::Contact> heard;
    const auto go=[&](Drive d,float seconds){
        heard.clear();
        for(int i=0;i<int(seconds*60);++i){
            m.update(1./60,d);world->update(1./60);
            for(const auto& c:world->contacts())heard.push_back(c);
        }
    };
    // A crate gives way to somebody strong, a heavy one does not.
    const auto crate=world->add({.shape=Shape::box({.3f,.3f,.3f}),.mass=20,.position={0,.3f,-1.5f},.asleep=true});
    m.setStrength(350);
    m.reset({0,0,0},0);
    go({{0,1}},2.5f);
    const float pushed=world->pose(crate).position.z;
    check(pushed<-2.5f&&m.state().feet.z>pushed+.5f,"pushes a crate along",pushed);
    const auto block=world->add({.shape=Shape::box({.3f,.3f,.3f}),.material=ph::materials::stone,.mass=400,.position={-3,.3f,-1.5f},.asleep=true});
    m.reset({-3,0,0},0);
    go({{0,1}},1.5f);
    check(world->pose(block).position.z>-1.52f&&m.state().feet.z>-1.f,"a block of stone stays and is in the way",m.state().feet.z);
    m.setStrength(60);
    const float rests=world->pose(crate).position.z; // It slid on a little.
    m.reset({0,0,rests+1.5f},0);
    go({{0,1}},1.5f);
    check(world->pose(crate).position.z>rests-.05f,"too weak to push the crate",world->pose(crate).position.z-rests);
    // A view over the shoulder is told of the large and passes by the small.
    const auto across=[&](float small){const auto at=world->pose(crate).position;return m.sweep(at+glm::vec3(2,0,0),at-glm::vec3(2,0,0),.1f,small).fraction;};
    check(across(0)<1&&across(.5f)<1&&across(.7f)==1,"a sweep passes by small things if asked to",across(.7f));
    // A can is kicked aside and slows nobody.
    const auto can=world->add({.shape=Shape::cylinder(.04f,.06f),.material=ph::materials::metal,.mass=.2f,.role=ph::Role::Loose,.tag=5,.position={-6,.06f,-1.5f},.asleep=true});
    m.reset({-6,0,0},0);
    go({{0,1}},1.5f);
    const float went=m.state().feet.z;
    const bool kicked=std::ranges::any_of(heard,[](const auto& c){return (c.tagA==ph::Walker&&c.tagB==5)||(c.tagB==ph::Walker&&c.tagA==5);});
    check(went<-2.5f&&world->pose(can).position.z<-2.2f&&kicked,"kicks a can ahead",world->pose(can).position.z);
    go({},4);
    check(!world->awake(can),"which comes to rest",world->pose(can).position.z);
    // A door in the wall: from x 6.4 to 7.4.
    const auto leaf=world->add({.shape=Shape::box({.49f,1,.02f}).at({.49f,1.02f,0}),.mass=22,.role=ph::Role::Leaf,.position={6.41f,0,-2},.asleep=true});
    const auto door=world->join({.body=leaf,.at={6.41f,0,-2},.low=-1.7f,.high=1.7f,.friction=2,.locked=true});
    m.setStrength(350);
    m.reset({6.9f,0,0},0);
    go({{0,1}},1.5f);
    check(m.state().feet.z>-1.75f&&std::abs(world->hinge(door).angle)<.02f,"a locked door stops the character",m.state().feet.z);
    check(m.sweep({6.9f,1,0},{6.9f,1,-4},.1f,5).fraction<1,"and any sweep",0);
    const int other=m.addAgent({6.9f,0,-3.5f},0);
    for(int i=0;i<90;++i){m.moveAgent(other,1./60,{0,1.4f},3.14159f);m.update(1./60,{});world->update(1./60);}
    check(m.agent(other).feet.z<-2.25f,"and an agent on the other side",m.agent(other).feet.z);
    m.removeAgent(other);
    world->unlock(door);
    go({{0,1}},2);
    check(m.state().feet.z<-2.6f&&std::abs(world->hinge(door).angle)>.6f,"unlocked, it is pushed open",world->hinge(door).angle);
    // Kicked from where an agent stands.
    const auto second=world->add({.shape=Shape::cylinder(.04f,.06f),.material=ph::materials::metal,.mass=.2f,.role=ph::Role::Loose,.position={-9,.06f,-1},.asleep=true});
    const int foot=m.addAgent({-9,0,0},0);
    bool told=false;
    for(int i=0;i<90;++i){
        m.moveAgent(foot,1./60,{0,-1.4f},0);world->update(1./60);
        for(const auto& c:world->contacts())told|=c.tagA==ph::Walker+1+uint64_t(foot)||c.tagB==ph::Walker+1+uint64_t(foot);
    }
    check(told&&world->pose(second).position.z<-1.5f,"an agent kicks too, by its own number",world->pose(second).position.z);
    // Moving the origin changes nothing else.
    const auto before=m.state().feet;
    const glm::vec3 by{-1024,0,512};
    world->shift(by);m.shift(by);
    check(glm::distance(m.state().feet,before+by)<.002f&&m.sweep(by+glm::vec3(0,1,5),by+glm::vec3(0,-1,5),.05f).fraction<1,"the origin moves along",glm::distance(m.state().feet,before+by));
    go({{0,1}},1);
    check(m.state().grounded&&m.state().feet.z<before.z+by.z-1.5f,"and the walk goes on",m.state().feet.z-by.z);
    // What a query for the way ahead must not see: the carried crate and cans.
    world->hold(crate,{m.state().feet+glm::vec3(0,1.1f,-.8f)},300);
    go({{0,1}},.5f);
    const auto eye=m.state().feet+glm::vec3(0,1.1f,0);
    check(m.sweep(eye,eye+glm::vec3(0,0,-1.5f),.1f).fraction==1,"a carried crate is no obstacle",0);
}
int main(){
    testCloth();
    testShared();
    testMovement();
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
    {
        // The same wall, crate and ground built from triangles instead of boxes.
        std::vector<glm::vec3> p;std::vector<uint32_t> t;
        boxMesh(p,t,{-8,0,-1.1f},{8,2,-.9f});
        boxMesh(p,t,{12,0,-1.76f},{14,1.02f,-.54f});
        const size_t kept=m.loadMesh(20,p,t,4);
        check(kept==24,"mesh triangles kept",float(kept));
        m.reset({});walk(m,{{1,1}},2);
        check(s.feet.z>-.64f&&s.feet.x>2.85f,"mesh wall slide",s.feet.x);
        m.reset({13,3,.2f});walk(m,{},1.2f);
        check(s.grounded&&std::abs(s.feet.y)<.04f,"stand on the ground beside a mesh crate",s.feet.y);
        m.reset({13,0,.2f});walk(m,{},.1f);m.update(1./60,jump);
        check(s.climbing,"jump mounts a mesh crate");
        walk(m,{},1.5f);
        check(s.grounded&&s.feet.y>.99f,"mesh crate top",s.feet.y);
        check(m.unload(20),"unload mesh region");
        // A rounded top: a 35 degree shoulder runs 0.3 m in from the side before the roof.
        {
            std::vector<glm::vec3> q;std::vector<uint32_t> f;
            const float x0=20,x1=22,z0=-1.9f,z1=-.6f;
            q={{x0,0,z1},{x1,0,z1},{x0,.8f,z1},{x1,.8f,z1},{x0,1.01f,z1-.3f},{x1,1.01f,z1-.3f},{x0,1.01f,z0},{x1,1.01f,z0},{x0,0,z0},{x1,0,z0}};
            f={0,1,3,0,3,2, 2,3,5,2,5,4, 4,5,7,4,7,6, 6,7,9,6,9,8};
            m.loadMesh(21,q,f,4);
            m.reset({21,0,.2f});walk(m,{},.1f);m.update(1./60,jump);
            check(s.climbing,"jump mounts a rounded top");
            walk(m,{},1.5f);
            check(s.grounded&&s.feet.y>.99f,"rounded top reached",s.feet.y);
            m.unload(21);
        }
        m.reset({});walk(m,{{0,1}},2);
        check(s.feet.z<-1.5f,"mesh wall removed",s.feet.z);
    }
    {
        // Render geometry cooked once per model and shared by every placement: a
        // densely tessellated hump, placed as is and turned a quarter with 1.5x scale.
        constexpr int n=40;
        const auto height=[](float x,float z){return .4f+.3f*std::sin(1.5708f*x)*std::cos(1.5708f*z);};
        std::vector<glm::vec3> p;std::vector<uint32_t> t;
        for(int i=0;i<=n;++i)for(int k=0;k<=n;++k){
            const float x=2.f*i/n,z=-1+2.f*k/n;
            p.push_back({x,height(x,z),z});
        }
        for(int i=0;i<n;++i)for(int k=0;k<n;++k){
            const uint32_t a=i*(n+1)+k,b=a+n+1;
            t.insert(t.end(),{a,b,b+1,a,b+1,a+1});
        }
        // A flat floor with needless detail, as exported floors often are.
        std::vector<glm::vec3> fp;std::vector<uint32_t> ft;
        for(int i=0;i<=n;++i)for(int k=0;k<=n;++k)fp.push_back({-1+2.f*i/n,0,-1+2.f*k/n});
        for(int i=0;i<n;++i)for(int k=0;k<n;++k){
            const uint32_t a=i*(n+1)+k,b=a+n+1;
            ft.insert(ft.end(),{a,b,b+1,a,b+1,a+1});
        }
        for(auto& q:fp)q.y=.5f;
        const std::array models{CollisionModel{p,t},CollisionModel{fp,ft}};
        const std::array places{Placement{0,{30,0,0}},Placement{0,{40,0,0},1.5708f,1.5f},Placement{1,{50,0,0}},
                                Placement{1,{54,0,0},.7f,2}};
        const auto cooked=m.loadModels(30,models,places,.015f);
        check(cooked.models==2&&cooked.sourceTriangles==2*2*n*n,"each model is cooked once",float(cooked.models));
        check(cooked.cookedTriangles*4<cooked.sourceTriangles,"dense triangles are simplified",float(cooked.cookedTriangles));
        check(cooked.worstError<=.0151f,"simplification stays within tolerance",cooked.worstError);
        check(cooked.bodies==2,"placements share one body per 32 m cell",float(cooked.bodies));
        // The cooked surface follows the model: world point to model space, then height.
        const auto model=[&](const Placement& at,glm::vec3 w){
            const glm::vec3 d=(w-at.position)/at.scale;
            const float c=std::cos(at.yaw),sn=std::sin(at.yaw);
            return glm::vec2(c*d.x-sn*d.z,sn*d.x+c*d.z);
        };
        float worst=0;
        for(int pl=0;pl<2;++pl)for(float u:{.15f,.5f,1.f,1.5f,1.85f})for(float v:{-.85f,-.4f,0.f,.4f,.85f}){
            const auto& at=places[pl];
            const float c=std::cos(at.yaw),sn=std::sin(at.yaw);
            const glm::vec3 w=at.position+at.scale*glm::vec3(c*u+sn*v,0,-sn*u+c*v);
            const auto local=model(at,w);
            const auto hit=m.sweep(w+glm::vec3(0,3,0),w-glm::vec3(0,1,0),.005f);
            worst=std::max(worst,std::abs(hit.point.y-at.position.y-at.scale*height(local.x,local.y)));
        }
        check(worst<.025f,"cooked surface follows the model",worst);
        // Turned the right way: the quarter turn puts model +X at world -Z.
        const auto out=m.sweep({40,3,1.5f},{40,-1,1.5f},.005f);
        const auto in=m.sweep({40,3,-1.5f},{40,-1,-1.5f},.005f);
        check((out.fraction>=1||out.point.y<.05f)&&in.point.y>.9f,"placements turn about +Y",in.point.y);
        m.reset({40,2,-1.5f});walk(m,{},1.5f);
        check(s.grounded&&std::abs(s.feet.y-1.5f*height(1,0))<.04f,"stand on a scaled, turned model",s.feet.y);
        m.reset({54,2,1.2f});walk(m,{},1.5f);
        check(s.grounded&&std::abs(s.feet.y-1)<.03f,"stand on a scaled floor",s.feet.y);
        check(m.unload(30),"unload cooked models");
        const auto gone=m.sweep({40,3,-1.5f},{40,-1,-1.5f},.005f);
        check(gone.fraction>=1||gone.point.y<.05f,"cooked models removed",gone.point.y);
        // A thin fin 30 cm tall, 1 cm thick and a metre long, in ten segments:
        // simplified with a 5 cm tolerance it keeps its height and its ends.
        {
            std::vector<glm::vec3> q;std::vector<uint32_t> f;
            for(int i=0;i<=10;++i)for(glm::vec2 c:{glm::vec2(0,-.005f),glm::vec2(0,.005f),glm::vec2(.3f,.005f),glm::vec2(.3f,-.005f)})
                q.push_back({.1f*i,c.x,c.y});
            for(uint32_t i=0;i<10;++i)for(uint32_t k=0;k<4;++k){
                const uint32_t a=4*i+k,b=4*i+(k+1)%4,c=a+4,d=b+4;
                f.insert(f.end(),{a,b,d,a,d,c});
            }
            f.insert(f.end(),{0,2,1,0,3,2,40,41,42,40,42,43});
            const std::array fin{CollisionModel{q,f}};
            m.loadModels(32,fin,std::array{Placement{0,{60,0,0}}},.05f);
            const auto top=m.sweep({60.03f,2,0},{60.03f,-1,0},.004f);
            check(top.fraction<1&&top.point.y>.25f,"a thin fin keeps its ends",top.point.y);
            const auto end=m.sweep({58,.15f,0},{62,.15f,0},.1f);
            check(end.fraction<1&&std::abs(end.point.x-60)<.05f,"a thin fin still blocks at its end",end.point.x);
            m.unload(32);
        }
        bool refused=false;
        try{m.loadModels(31,models,std::array{Placement{5}});}catch(const std::out_of_range&){refused=true;}
        check(refused,"a placement must name a model");
    }
    {
        // Agents walk in the same scene: a wall stops one, and it pushes against the player.
        m.load(30,std::array{Box{{0,1,-3},{8,1,.1f}}});
        m.reset({0,0,4});
        const int a=m.addAgent({0,0,0});
        for(int i=0;i<180;++i)m.moveAgent(a,1./60,{0,-2.f},3.14159f);
        check(m.agent(a).feet.z>-2.75f&&m.agent(a).grounded,"agent stopped by a wall",m.agent(a).feet.z);
        for(int i=0;i<180;++i)m.moveAgent(a,1./60,{0,2.f},0);
        walk(m,{},.2f);
        check(m.agent(a).feet.z<3.6f,"agent blocked by the player",m.agent(a).feet.z);
        const int b=m.addAgent({2,0,0});
        check(b!=a,"second agent");
        m.removeAgent(a);
        check(m.addAgent({-2,0,0})==a,"agent id reused");
        m.removeAgent(a);m.removeAgent(b);
        m.unload(30);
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
