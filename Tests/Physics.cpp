#include "Modules/Physics/World.hpp"
#include "PhysicsLoads.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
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
void run(World& w,float seconds){for(int i=0;i<int(std::lround(seconds/frame));++i)w.update(frame);}
Id floor(World& w,float size=30){
    Body b{.shape=Shape::box({size,.5f,size}),.material=materials::stone,.motion=Motion::Fixed,.position={0,-.5f,0}};
    return w.add(b);
}
Options inlined(){Options o;o.threads=0;return o;}
float tilt(glm::quat q){return std::acos(std::clamp((q*glm::vec3(0,1,0)).y,-1.f,1.f));}

void testMass(){
    World w(inlined());
    const auto crate=w.add({.shape=Shape::box(glm::vec3(.25f)),.material=materials::wood,.fill=.2f});
    check(std::abs(w.mass(crate)-.125f*620*.2f)<.01f,"mass from volume, density and fill",w.mass(crate));
    const auto set=w.add({.shape=Shape::box(glm::vec3(.25f)),.mass=12,.position={2,0,0}});
    check(w.mass(set)==12,"mass set by hand",w.mass(set));
    const Shape::Part parts[]{{Shape::box({.2f,.2f,.2f}),{-.5f,0,0}},{Shape::sphere(.1f),{.5f,0,0}}};
    const auto both=Shape::compound(parts);
    check(std::abs(both.volume()-(.064f+4.18879f*.001f))<1e-4f,"volume of a compound",both.volume());
    check(std::abs(both.low().x+.7f)<.002f&&std::abs(both.high().x-.6f)<.002f,"box of a compound",both.low().x);
    const auto twice=both.at({0,1,0}).scaled(2);
    check(std::abs(twice.volume()-8*both.volume())<1e-3f&&std::abs(twice.low().x+1.4f)<.004f&&std::abs(twice.high().y-2.4f)<.004f,"scaled about its origin",twice.high().y);
    std::vector<glm::vec3> ball;
    for(int i=0;i<4000;++i){
        const float y=1-2*(i+.5f)/4000,r=std::sqrt(1-y*y),a=2.3999632f*i;
        ball.push_back({r*std::cos(a),y,r*std::sin(a)});
    }
    const auto hull=Shape::hull(ball,64);
    check(hull.volume()>.75f*4.18879f&&hull.volume()<=4.18879f,"a hull of 64 corners fills most of a ball",hull.volume()/4.18879f);
}
void testRest(){
    World w(inlined());
    floor(w);
    std::vector<glm::vec3> wedge{{-.3f,0,-.2f},{.3f,0,-.2f},{-.3f,0,.2f},{.3f,0,.2f},{-.3f,.4f,-.2f},{-.3f,.4f,.2f}};
    const Shape::Part table[]{{Shape::box({.5f,.03f,.4f}),{0,.7f,0}},{Shape::box({.04f,.335f,.04f}),{-.42f,.335f,-.32f}},
        {Shape::box({.04f,.335f,.04f}),{.42f,.335f,-.32f}},{Shape::box({.04f,.335f,.04f}),{-.42f,.335f,.32f}},{Shape::box({.04f,.335f,.04f}),{.42f,.335f,.32f}}};
    struct Case {const char* name;Shape shape;float height;};
    const Case cases[]{{"box",Shape::box({.3f,.2f,.25f}),.2f},{"sphere",Shape::sphere(.2f),.2f},{"cylinder",Shape::cylinder(.12f,.2f),.2f},
        {"hull",Shape::hull(wedge),0},{"table of boxes",Shape::compound(table),0}};
    std::vector<Id> ids;
    for(const auto& c:cases)ids.push_back(w.add({.shape=c.shape,.position={float(ids.size())*2-4,c.height+.5f,0}}));
    const auto lying=w.add({.shape=Shape::capsule(.1f,.3f),.position={7,.8f,0},.rotation=glm::angleAxis(1.2f,glm::vec3(0,0,1))});
    run(w,12);
    for(size_t i=0;i<ids.size();++i){
        const auto p=w.pose(ids[i]);
        check(std::abs(p.position.y-cases[i].height)<.012f&&tilt(p.rotation)<.02f&&!w.awake(ids[i]),cases[i].name,p.position.y-cases[i].height);
    }
    check(std::abs(w.pose(lying).position.y-.1f)<.012f,"capsule lies down",w.pose(lying).position.y);
    check(w.stats().awake==0,"everything falls asleep",w.stats().awake);
    check(w.moved().empty(),"nothing reported as moved at rest",double(w.moved().size()));
    // An impulse wakes only what it hits, and the pose keeps up.
    w.push(ids[0],{200,0,0});
    w.update(frame);
    check(w.stats().awake==1&&w.moved().size()==1&&w.moved()[0]==ids[0],"a push wakes one body",w.stats().awake);
    run(w,6);
    check(!w.awake(ids[0])&&w.pose(ids[0]).position.x>-3.9f,"slides, stops and sleeps again",w.pose(ids[0]).position.x+4);
}
void testStack(){
    World w(inlined());
    floor(w);
    std::vector<Id> tower;
    for(int i=0;i<10;++i)tower.push_back(w.add({.shape=Shape::box(glm::vec3(.25f)),.fill=.3f,.position={0,.25f+.5f*float(i),0}}));
    // A pyramid beside it.
    std::vector<Id> pile;
    for(int row=0;row<8;++row)for(int k=0;k<8-row;++k)
        pile.push_back(w.add({.shape=Shape::box({.2f,.15f,.2f}),.fill=.3f,.position={4+.42f*(float(k)+.5f*float(row)),.15f+.3f*float(row),0}}));
    float worst=0;
    std::vector<glm::vec3> start;
    for(auto id:pile)start.push_back(w.pose(id).position);
    run(w,20);
    for(int i=0;i<10;++i){
        const auto p=w.pose(tower[size_t(i)]).position;
        worst=std::max(worst,glm::distance(p,glm::vec3(0,.25f+.5f*float(i),0)));
    }
    check(worst<.06f,"a tower of ten stands",worst);
    worst=0;
    for(size_t i=0;i<pile.size();++i)worst=std::max(worst,glm::distance(w.pose(pile[i]).position,start[i]));
    check(worst<.05f,"a pyramid of 36 stands",worst);
    check(w.stats().awake==0,"both fall asleep",w.stats().awake);
}
void testSurface(){
    const auto apex=[](Material m){
        World w(inlined());
        floor(w);
        const auto ball=w.add({.shape=Shape::sphere(.1f),.material=m,.position={0,2.1f,0}});
        float high=0;bool down=false;
        for(int i=0;i<180;++i){
            w.update(frame);
            const float y=w.pose(ball).position.y-.1f;
            if(y<.1f)down=true;
            if(down)high=std::max(high,y);
        }
        return high;
    };
    const float rubber=apex(materials::rubber),cloth=apex(materials::cloth);
    check(rubber>.4f&&rubber<.8f,"rubber bounces",rubber);
    check(cloth<.1f,"cloth does not",cloth);
    const auto slides=[](Material m){
        World w(inlined());
        const auto lean=glm::angleAxis(.42f,glm::vec3(0,0,1)); // About 24 degrees.
        auto stone=materials::stone;
        w.add({.shape=Shape::box({20,.5f,20}),.material=stone,.motion=Motion::Fixed,.position=lean*glm::vec3(0,-.5f,0),.rotation=lean});
        const auto box=w.add({.shape=Shape::box({.3f,.1f,.3f}),.material=m,.position=lean*glm::vec3(0,.1f,0),.rotation=lean});
        const auto from=w.pose(box).position;
        run(w,2);
        return glm::distance(w.pose(box).position,from);
    };
    auto ice=materials::plastic;ice.friction=.05f;
    check(slides(materials::rubber)<.03f&&slides(ice)>2,"friction holds on a slope, ice does not",slides(ice));
}
void testSpeed(){
    World w(inlined());
    floor(w);
    w.add({.shape=Shape::box({.03f,2,2}),.material=materials::stone,.motion=Motion::Fixed,.position={3,2,0}});
    const auto bottle=w.add({.shape=Shape::cylinder(.035f,.12f),.material=materials::glass,.fill=.3f,.role=Role::Loose,.position={0,1.5f,0},.velocity={45,0,0},.spin={3,9,14}});
    run(w,2);
    check(w.pose(bottle).position.x<3,"a bottle thrown at 45 m/s stops at a thin wall",w.pose(bottle).position.x);
    check(w.pose(bottle).position.y>.02f&&w.pose(bottle).position.y<.2f,"and lies on the floor",w.pose(bottle).position.y);
}
void testCollisionModes(){
    // At 120 m/s the entire 2 cm wall lies between two samples, even
    // for a 40 cm ball. Compare several parallel lanes in a single step.
    using enum CollisionMode;
    World w({.threads=0,.gravity={0,0,0}});
    const auto wall=w.add({.shape=Shape::box({.01f,2,10}),.motion=Motion::Fixed,.position={1,0,0}});
    const auto launch=[&](float lane,float radius,CollisionMode mode){
        return w.add({.shape=Shape::sphere(radius),.mass=2,.position={0,0,lane},.velocity={120,0,0},.drag=0,.collision=mode});
    };
    const auto large=launch(0,.2f,Automatic);
    const auto swept=launch(1,.2f,Continuous);
    const auto small=launch(2,.035f,Automatic);
    const auto cheap=launch(3,.035f,Discrete);
    const auto changed=launch(4,.2f,Discrete);
    w.setCollision(changed,Continuous);
    const auto reset=launch(5,.2f,Continuous);
    w.setCollision(reset,Automatic);
    const auto loose=w.add({.shape=Shape::sphere(.2f),.motion=Motion::Fixed,.position={0,0,6}});
    w.setCollision(loose,Continuous);
    w.setMotion(loose,Motion::Driven);
    w.setMotion(loose,Motion::Free);
    w.setVelocity(loose,{120,0,0});
    const auto asleep=w.add({.shape=Shape::sphere(.2f),.mass=2,.position={0,0,7},.asleep=true});
    w.setCollision(asleep,Continuous);
    check(!w.awake(asleep),"changing collision mode leaves a sleeping body asleep");
    w.push(asleep,{240,0,0});
    auto parcel=w.take({-.5f,-1,3.5f},{.5f,1,4.5f});
    check(parcel.bodies.size()==1&&parcel.bodies.front().collision==Continuous,"a parcel keeps the runtime collision setting");
    const auto restored=w.put(parcel).bodies.at(0);
    w.update(frame);
    const auto hit=[&](Id id){
        return w.get(id).position.x<1&&w.get(id).velocity.x<=0&&std::ranges::any_of(w.contacts(),[&](const Contact& c){
            return ((c.a==id&&c.b==wall)||(c.a==wall&&c.b==id))&&c.speed>119&&c.impulse>0&&std::abs(c.point.x-.99f)<.01f;
        });
    };
    check(hit(small)&&w.get(large).position.x>1.9f,"automatic detection keeps its size threshold");
    check(hit(swept)&&w.get(swept).collision==Continuous,"continuous detection catches large fast debris",w.get(swept).position.x);
    check(w.get(cheap).position.x>1.9f&&w.get(reset).position.x>1.9f,"discrete and reset modes skip sweeps");
    check(hit(loose),"a fixed part keeps continuous detection when driven and then freed");
    check(hit(asleep),"an impulse wakes a body with its new detection mode");
    check(hit(restored)&&w.get(restored).collision==Continuous,"a restored projectile still hits the wall");
    check(w.contacts().size()==5,"each impact is reported exactly once",double(w.contacts().size()));
}
struct Doorway {
    World w{inlined()};
    Id leaf{};Joint hinge{};
    explicit Doorway(float friction=8,bool locked=false,float hold=0){
        floor(w);
        // Hangs at the origin and reaches along +X, clear of the floor.
        leaf=w.add({.shape=Shape::box({.45f,1,.02f}).at({.45f,1.01f,0}),.fill=.6f,.role=Role::Leaf,.asleep=true});
        hinge=w.join({.body=leaf,.axis={0,1,0},.low=0,.high=1.75f,.friction=friction,.locked=locked,.hold=hold});
    }
    float angle(){return w.hinge(hinge).angle;}
};
void testHinge(){
    {
        Doorway d;
        check(std::abs(d.angle())<1e-3f,"a door hangs closed",d.angle());
        d.w.push(d.leaf,{0,0,-14},{.8f,1,0}); // Anticlockwise from above: from +X toward -Z.
        run(d.w,1.5f);
        check(d.angle()>.2f&&d.angle()<1.7f,"pushed open, it turns and stops half way",d.angle());
        const auto end=d.w.pose(d.leaf).rotation*glm::vec3(1,0,0);
        check(std::abs(std::atan2(-end.z,end.x)-d.angle())<.01f,"the angle agrees with the leaf",std::atan2(-end.z,end.x));
        const auto at=d.w.pose(d.leaf).position;
        check(glm::length(at)<.004f,"the hinge stays in place",glm::length(at));
        run(d.w,2);
        check(!d.w.awake(d.leaf),"and it falls asleep there",0);
        float most=0,least=0,slammed=0;
        d.w.push(d.leaf,{0,0,-160},{.8f,1,0});
        for(int i=0;i<60;++i){d.w.update(frame);most=std::max(most,d.angle());}
        d.w.push(d.leaf,{160,0,160},{.8f,1,0});
        for(int i=0;i<120;++i){
            d.w.update(frame);least=std::min(least,d.angle());
            for(const auto& s:d.w.stops())slammed=std::max(slammed,s.speed);
        }
        check(most>1.7f&&most<1.76f,"it cannot turn past its frame",most);
        check(least>-.01f&&slammed>4,"nor through it when slammed, which is reported",least);
    }
    {
        Doorway d(8,true);
        d.w.push(d.leaf,{0,0,-120},{.8f,1,0});
        float most=0;
        for(int i=0;i<60;++i){d.w.update(frame);most=std::max(most,std::abs(d.angle()));}
        check(most<.01f&&d.w.gave().empty(),"a lock holds",most);
        d.w.unlock(d.hinge);
        d.w.push(d.leaf,{0,0,-14},{.8f,1,0});
        run(d.w,1);
        check(d.angle()>.2f,"unlocked, it opens",d.angle());
        const float half=d.angle();
        d.w.lock(d.hinge);
        d.w.push(d.leaf,{0,0,-60},{.8f,1,0});
        run(d.w,1);
        check(std::abs(d.angle()-half)<.01f&&d.w.hinge(d.hinge).locked,"locked half open, it stays",d.angle()-half);
    }
    {
        Doorway d(8,true,900);
        d.w.push(d.leaf,{0,0,-5},{.8f,1,0});
        run(d.w,1);
        check(std::abs(d.angle())<.01f,"a latch stands a knock",d.angle());
        bool told=false;
        d.w.push(d.leaf,{0,0,-60},{.8f,1,0});
        for(int i=0;i<60;++i){d.w.update(frame);told|=d.w.gave().size()==1&&d.w.gave()[0]==d.hinge;}
        check(told&&d.angle()>.5f,"a hard blow breaks it open and is reported",d.angle());
    }
    {
        Doorway d;
        d.w.swing(d.hinge,1.5f,.6f,250);
        float most=0;
        const auto go=[&](float seconds){for(int i=0;i<int(seconds/frame);++i){d.w.update(frame);most=std::max(most,d.angle());}};
        go(.7f);
        check(d.angle()>1.2f,"swings open in the time asked",d.angle());
        go(1);
        check(std::abs(d.angle()-1.5f)<.02f&&most<1.52f,"without going past",most);
        d.w.swing(d.hinge,.2f,.3f,20);
        run(d.w,.4f);
        check(d.angle()>.9f,"with little force it takes longer",d.angle());
        run(d.w,2.4f);
        check(std::abs(d.angle()-.2f)<.02f,"but gets there",d.angle());
        d.w.swing(d.hinge,0,.6f,60,true);
        run(d.w,2);
        check(std::abs(d.angle())<.003f&&d.w.hinge(d.hinge).locked,"swings shut and locks",d.angle());
        // Something heavy in the way stops it.
        const auto block=d.w.add({.shape=Shape::box(glm::vec3(.3f)),.material=materials::stone,.position={.6f,.3f,-.45f}});
        d.w.swing(d.hinge,1.5f,.6f,60);
        run(d.w,4);
        check(d.angle()>.02f&&d.angle()<.6f&&!d.w.awake(d.leaf),"and stops at a block of stone",d.angle());
        d.w.remove(block);
    }
    {
        Doorway d;
        const auto ball=d.w.add({.shape=Shape::sphere(.15f),.mass=8,.role=Role::Loose,.position={.7f,1,3},.velocity={0,0,-8}});
        run(d.w,1);
        check(d.angle()>.4f,"a thrown ball knocks it open",d.angle());
        d.w.remove(d.leaf);
        check(d.w.contains(ball)&&!d.w.contains(d.leaf),"a removed door takes its hinge along",0);
        run(d.w,.2f);
    }
}
void testContacts(){
    World w(inlined());
    const auto ground=floor(w);
    const auto bottle=w.add({.shape=Shape::sphere(.06f),.material=materials::glass,.tag=77,.position={1,1.06f,2}});
    std::vector<Contact> all;
    size_t late=0;
    for(int i=0;i<600;++i){
        w.update(frame);
        for(const auto& c:w.contacts()){all.push_back(c);late+=i>300;}
    }
    check(!all.empty()&&all.size()<8&&late==0,"a drop is a few blows, rest is none",double(all.size()));
    if(all.empty())return;
    const auto& c=all[0];
    const float fall=std::sqrt(2*9.81f);
    check(std::abs(c.speed-fall)<.2f,"at the speed of the fall",c.speed);
    check(std::abs(c.impulse-w.mass(bottle)*c.speed*1.12f)<.15f*c.impulse,"with the momentum it had",c.impulse);
    check(glm::distance(c.point,glm::vec3(1,0,2))<.08f&&std::abs(std::abs(c.normal.y)-1)<.01f,"where it hit",c.point.y);
    const bool first=c.a==bottle;
    check((first?c.b:c.a)==ground&&(first?c.tagA:c.tagB)==77&&(first?c.kindA:c.kindB)==Glass&&(first?c.kindB:c.kindA)==Stone,"who, and of what",0);
}
void testTraces(){
    World w({.threads=0,.gravity={0,-6,0}});
    const auto id=w.add({.shape=Shape::sphere(.25f),.mass=2,.tag=99,.drag=0});
    w.update(frame);
    check(w.traces().empty(),"step tracing starts disabled");
    w.setTracing(true);
    w.setVelocity(id,{});
    w.push(id,{4,0,0});
    w.update(0);
    check(w.traces().empty(),"a frame with no step has no trace");
    w.shift({30,0,0});
    w.update(2*frame);
    auto log=w.traces();
    check(log.size()==2&&log[0].step==2&&log[1].step==3,"trace every fixed step, preserving the world clock");
    if(log.size()!=2||log[0].bodies.empty())return;
    const auto& a=log[0];
    const auto& b=a.bodies[0];
    check(b.id==id&&b.tag==99&&a.external.size()==1&&a.external[0].prior&&a.external[0].body==id&&
          a.external[0].point.x==30&&a.external[0].impulse.x==4&&a.external[0].work==4&&log[1].external.empty(),
          "an impulse before a zero-step update enters the next step once after rebasing");
    check((b.factors&(ExternalImpulse|GravityLoad))==(ExternalImpulse|GravityLoad)&&a.before==4&&
          std::abs(b.gravity.y+.2f)<1e-6f&&glm::length(b.gravity-b.netImpulse)<1e-6f&&
          std::abs(a.after-4.01)<.00001&&a.after==log[1].before&&a.momentumAfter==log[1].momentumBefore,
          "gravity, net impulse, momentum and kinetic energy share fixed-step boundaries");
    w.setTracing(false);
    check(w.traces().empty(),"disabling tracing releases the last update");

    // A queued hit may be the only thing that happens in a sleeping world.
    World idle({.threads=0,.gravity={0,0,0}});
    BreakableWall wall(idle,{});
    idle.setTracing(true);
    wall.hit(1,wall.centre(20),{0,0,160});
    idle.update(frame);
    if(idle.traces().empty()){check(false,"missing sleeping world trace");return;}
    const auto& step=idle.traces().front();
    check(step.before==0&&step.solved==0&&step.after>0&&step.fractures.size()==1&&
          step.external.size()==1&&!step.external[0].prior&&step.external[0].impulse.z==160&&
          std::abs(step.external[0].work-step.after)<.001,
          "a scripted hit accounts for its external work after solving");
    check(std::ranges::any_of(step.bodies,&StepBody::removed)&&
          std::ranges::any_of(step.bodies,&StepBody::created),
          "a recook records removed and newly created body IDs");

    // One swept impact every other step between two walls, but just one
    // public contact per pair for the whole frame.
    World box({.threads=0,.most=8,.gravity={0,0,0}});
    for(float z:{-1.f,1.f})box.add({.shape=Shape::box({1,1,.1f}),.motion=Motion::Fixed,.position={0,0,z}});
    auto elastic=materials::rubber;
    elastic.bounce=1;
    box.add({.shape=Shape::sphere(.1f),.material=elastic,.mass=1,.velocity={0,0,60},
             .drag=.5f,.collision=CollisionMode::Continuous});
    box.setTracing(true);
    box.update(8*frame);
    size_t hits=0;
    bool strongest=box.contacts().size()==2;
    for(const auto& c:box.contacts()){
        float peak=0;
        for(const auto& s:box.traces())for(const auto& t:s.contacts)if(t.reported&&c.a==t.a&&c.b==t.b){
            peak=std::max(peak,t.impulse);
            ++hits;
        }
        strongest&=peak==c.impulse;
    }
    check(strongest&&hits==4,"four distinct hits publish the two strongest frame contacts",double(hits));
}

// The same shot is safe to reconcile only when the wall is its sole contact.
// Resting contacts and hinges can disappear from the public event stream.
struct ShotResult {
    glm::vec3 velocity{};
    size_t reported{};
    std::vector<StepTrace> steps;
};
ShotResult shoot(std::string_view mode,bool trace,int threads=0,int batch=1,int length=1){
    World w({.threads=threads,.together=1,.gravity={0,0,0}});
    WallSpec spec;
    spec.key.building=1;
    spec.columns=2;spec.rows=1;spec.size={1,.5f,.15f};
    spec.strength=45;spec.anchorStrength=30;
    BreakableWall wall(w,spec);
    std::unique_ptr<BreakableWall> side;
    Body ball;
    ball.shape=Shape::sphere(.05f);ball.mass=34;ball.drag=0;
    ball.material.bounce=.5f;ball.material.friction=0;
    ball.velocity={0,0,5.6f};ball.position={.25f,.25f,-.125f};
    ball.collision=CollisionMode::Discrete;
    if(mode=="corner"){
        spec.base.rotation=glm::angleAxis(1.5707963268f,glm::vec3(0,1,0));
        spec.key.building=2;
        side=std::make_unique<BreakableWall>(w,spec);
        ball.position.x=.125f;ball.velocity.x=-5.6f;
    }
    if(mode=="ground"||mode=="sliding"||mode=="driven"){
        w.add({.shape=Shape::box({3,.5f,3}),.motion=mode=="driven"?Motion::Driven:Motion::Fixed,.position={0,-.5f,0}});
        ball.position.y=.05f;
        if(mode=="sliding")ball.position.z=-.219f;
    }
    const auto id=w.add(ball);
    if(mode=="hinge")w.join({.body=id,.to=wall.fixed(),.at={0,.25f,-.125f}});
    if(mode=="held")w.hold(id,{{.25f,.25f,1.f}},100);
    w.setTracing(trace);
    ShotResult result;
    for(int i=0;i<length;i+=batch){
        w.update(batch*frame);
        result.reported+=w.contacts().size();
        for(const auto& s:w.traces())result.steps.push_back(s);
    }
    result.velocity=w.get(id).velocity;
    return result;
}
void testAttribution(){
    struct Trial {const char* mode;uint32_t factors;};
    for(auto [mode,factors]:std::array<Trial,7>{{{"isolated",0},{"corner",OtherContact},
            {"ground",OtherContact},{"sliding",OtherContact},{"driven",OtherContact|DrivenControl},
            {"hinge",JointConstraint},{"held",HeldControl}}}){
        const int n=mode==std::string_view("sliding")?2:1;
        const auto r=shoot(mode,true,0,n,n),plain=shoot(mode,false,0,n,n);
        const size_t expected=mode==std::string_view("corner")?2:1;
        if(r.steps.size()!=size_t(n)){check(false,"missing step");continue;}
        const auto& t=r.steps.back();
        bool ok=plain.steps.empty()&&r.velocity==plain.velocity&&plain.reported==r.reported&&
                r.reported==expected&&t.fractures.size()==expected&&t.corrections.size()==expected&&
                size_t(std::ranges::count(t.contacts,true,&StepContact::reported))==expected&&
                t.external.empty()&&!t.full;
        for(const auto& c:t.corrections){
            ok&=c.estimated>0&&!c.exceeded&&(c.factors&factors)==factors;
            if(factors)ok&=!c.isolated&&c.returned==0&&r.velocity.z<0;
            else ok&=c.isolated&&c.returned>0&&c.transferred>0&&c.momentumError<.05&&
                     c.after<=c.before*1.001&&t.after==c.after&&t.solved<t.after&&r.velocity.z>0;
        }
        for(const auto& c:t.contacts)if(c.reported){
            ok&=std::abs(glm::dot(c.beforeA-c.beforeB,c.normal)-c.speed)<.001f&&
                glm::dot(c.afterA-c.afterB,c.normal)<.01f;
        }
        if(factors&JointConstraint)ok&=t.joints.size()==1&&t.joints[0].active&&t.joints[0].to!=Id::None;
        if((factors&OtherContact)&&expected==1)ok&=t.contacts.size()>=2;
        check(ok,mode,r.velocity.z);
    }
    const auto events=[](const ShotResult& shot){
        std::vector<double> out;
        for(const auto& s:shot.steps){
            out.insert(out.end(),{double(s.step),s.before,s.solved,s.after});
            for(const auto& c:s.contacts)out.insert(out.end(),{double(uint32_t(c.a)),double(uint32_t(c.b)),c.impulse,c.speed});
            for(const auto& c:s.corrections)out.insert(out.end(),{double(uint32_t(c.released)),c.returned,c.transferred});
            for(const auto& f:s.fractures){
                out.push_back(double(f.building));
                for(auto bond:f.broken)out.push_back(bond);
            }
        }
        return out;
    };
    const auto reference=events(shoot("corner",true,0,1,4));
    bool same=!reference.empty();
    for(int threads:{0,2,4})for(int batch:{1,4})same&=reference==events(shoot("corner",true,threads,batch,4));
    check(same,"step events agree with 0/2/4 workers and 1/4 steps per update");
}
void testQueries(){
    World w(inlined());
    floor(w);
    const auto solid=w.add({.shape=Shape::box(glm::vec3(.3f)),.material=materials::metal,.tag=5,.position={0,.3f,-3},.asleep=true});
    const auto can=w.add({.shape=Shape::cylinder(.05f,.08f),.role=Role::Loose,.tag=6,.position={0,.3f,-2},.asleep=true});
    const auto hit=w.cast({0,.3f,0},{0,.3f,-10});
    check(hit.body==can&&hit.tag==6&&std::abs(hit.fraction-.195f)<.002f&&hit.normal.z>.99f,"a ray meets the can first",hit.fraction);
    const auto behind=w.cast({0,.3f,0},{0,.3f,-10},.1f,SeeObstacles);
    check(behind.body==solid&&behind.kind==Metal&&std::abs(behind.fraction-.26f)<.002f,"a ball sees past loose things",behind.fraction);
    check(w.cast({0,.3f,0},{0,.3f,-10},0,SeeEverything,can).body==solid,"one body can be left out",0);
    check(!w.cast({0,.3f,0},{0,.3f,-1.5f}),"nothing in the way",0);
    const auto near=w.around({0,.3f,-2.4f},.5f);
    check(near.size()==2&&near[0]==solid&&near[1]==can,"what is around",double(near.size()));
}
void testHold(){
    World w(inlined());
    floor(w);
    w.add({.shape=Shape::box({.1f,2,3}),.motion=Motion::Fixed,.position={3,2,0}});
    const auto box=w.add({.shape=Shape::box(glm::vec3(.2f)),.mass=8,.position={0,.2f,0}});
    Pose goal{{0,1.2f,0}};
    float lag=0;
    for(int i=0;i<150;++i){
        if(i>30)goal.position.x=float(i-30)*.02f; // 1.2 m/s, for 2.4 m.
        w.hold(box,goal,400);w.update(frame);
        if(i>60)lag=std::max(lag,glm::distance(w.pose(box).position,goal.position));
    }
    check(lag<.08f,"a held box keeps up",lag);
    for(int i=0;i<120;++i){goal.position.x=std::min(5.f,goal.position.x+.02f);w.hold(box,goal,400);w.update(frame);}
    check(w.pose(box).position.x<2.75f,"and does not go through a wall",w.pose(box).position.x);
    w.drop(box);
    w.setVelocity(box,{-3,2,0});
    run(w,3);
    check(w.pose(box).position.y<.22f&&w.pose(box).position.x<2,"thrown, it falls",w.pose(box).position.x);
}
void testDriven(){
    World w(inlined());
    floor(w);
    const auto lift=w.add({.shape=Shape::box({1,.1f,1}),.motion=Motion::Driven,.position={0,.1f,0}});
    const auto box=w.add({.shape=Shape::box(glm::vec3(.2f)),.position={0,.41f,0}});
    for(int i=0;i<120;++i){w.drive(lift,{{0,.1f+.01f*float(i+1),0}});w.update(frame);}
    check(std::abs(w.pose(box).position.y-1.6f)<.02f,"a lift carries a box",w.pose(box).position.y);
    run(w,1);
    check(std::abs(w.pose(lift).position.y-1.3f)<.001f,"and stands still when told nothing",w.pose(lift).position.y);
    w.setMotion(lift,Motion::Free);
    run(w,3);
    check(w.pose(lift).position.y<.12f,"set free, it falls",w.pose(lift).position.y);
}
// Loose things, furniture and doors, some still falling.
std::vector<Id> clutter(World& w,int count,glm::vec3 at={},bool asleep=false){
    std::vector<Id> ids;
    const Shape shapes[]{Shape::box({.2f,.15f,.25f}),Shape::cylinder(.06f,.11f),Shape::sphere(.12f),Shape::capsule(.05f,.12f)};
    const Material kinds[]{materials::wood,materials::glass,materials::rubber,materials::plastic};
    for(int i=0;i<count;++i){
        const int k=i%4;
        ids.push_back(w.add({.shape=shapes[k],.material=kinds[k],.fill=.3f,.role=k?Role::Loose:Role::Solid,.tag=uint64_t(i),
            .position=at+glm::vec3(float(i%7)*.33f,.4f+float(i/49)*.5f,float(i/7%7)*.31f),
            .rotation=glm::angleAxis(float(i)*.7f,glm::normalize(glm::vec3(1,float(i%3),.5f))),.asleep=asleep}));
    }
    return ids;
}
uint64_t digest(const World& w,std::span<const Id> ids){
    uint64_t h=1469598103934665603ull;
    const auto add=[&](const void* data,size_t size){for(size_t i=0;i<size;++i)h=(h^static_cast<const unsigned char*>(data)[i])*1099511628211ull;};
    for(auto id:ids){
        const auto b=w.get(id);
        add(&b.position,sizeof b.position);add(&b.rotation,sizeof b.rotation);add(&b.velocity,sizeof b.velocity);add(&b.spin,sizeof b.spin);
    }
    return h;
}
void testAgain(){
    std::vector<uint64_t> states,blows;
    for(int threads:{0,0,1,4}){
        Options o;o.threads=threads;o.together=1;
        World w(o);
        floor(w);
        const auto ids=clutter(w,240);
        uint64_t heard=0;
        for(int i=0;i<240;++i){
            if(i==100)w.push(ids[8],{0,30,12});
            w.update(frame);
            for(const auto& c:w.contacts())heard=heard*31+c.tagA*7+c.tagB+uint64_t(c.speed*1e6f);
            for(auto id:w.moved())heard=heard*31+uint64_t(id);
        }
        states.push_back(digest(w,ids));blows.push_back(heard);
    }
    check(states[1]==states[0]&&blows[1]==blows[0],"the same input gives the same result",0);
    check(states[2]==states[0]&&states[3]==states[0],"whatever the number of threads",0);
    check(blows[2]==blows[0]&&blows[3]==blows[0],"contacts too, in the same order",0);
    // The frame rate only decides when steps run.
    std::vector<uint64_t> rates;
    for(int fps:{60,30,144}){
        World w(inlined());
        floor(w);
        const auto ids=clutter(w,60);
        unsigned steps=0;
        while(steps<120){w.update(1./fps);steps+=w.stats().steps;}
        rates.push_back(digest(w,ids));
    }
    check(rates[1]==rates[0]&&rates[2]==rates[0],"and whatever the frame rate",0);
}
void testBetween(){
    World w(inlined());
    const auto ball=w.add({.shape=Shape::sphere(.1f),.position={0,5,0},.velocity={6,0,0},.drag=0});
    float jump=0,last=0;
    for(int i=0;i<400;++i){
        w.update(1./240);
        const float x=w.pose(ball).position.x;
        if(i>8)jump=std::max(jump,std::abs(x-last-.025f));
        last=x;
    }
    check(jump<.0005f,"poses between steps move evenly at 240 Hz",jump);
}
void testAreas(){
    World w(inlined());
    floor(w);
    const auto here=clutter(w,49),there=clutter(w,20,{12,0,0});
    const auto leaf=w.add({.shape=Shape::box({.45f,1,.02f}).at({.45f,1.01f,0}),.fill=.6f,.role=Role::Leaf,.position={-1.5f,0,-1.5f},.asleep=true});
    const auto hinge=w.join({.body=leaf,.at={-1.5f,0,-1.5f},.low=0,.high=1.7f,.friction=8});
    w.push(leaf,{0,0,-12},{-.8f,1,-1.5f});
    run(w,.7f);
    std::vector<Body> old;
    for(auto id:here)old.push_back(w.get(id));
    const auto door=w.hinge(hinge);
    const auto parcel=w.take({-2,-.3f,-2},{6,10,6});
    check(parcel.bodies.size()==50&&parcel.links.size()==1&&!w.contains(here[0])&&w.contains(there[0]),"an area is taken out",double(parcel.bodies.size()));
    run(w,1);
    const auto placed=w.put(parcel);
    float off=0,speed=0;int asleep=0;
    for(size_t i=0;i<old.size();++i){
        const auto now=w.get(placed.bodies[i]);
        off=std::max(off,glm::distance(now.position,old[i].position)+1-std::abs(glm::dot(now.rotation,old[i].rotation)));
        speed=std::max(speed,glm::distance(now.velocity,old[i].velocity)+glm::distance(now.spin,old[i].spin));
        asleep+=now.asleep!=old[i].asleep||now.tag!=old[i].tag;
    }
    check(off<1e-5f&&speed<1e-5f&&asleep==0,"and stands there again as it was, moving and asleep",off);
    const auto after=w.hinge(placed.joints[0]);
    check(std::abs(after.angle-door.angle)<1e-3f&&door.angle>.1f,"with its door at the same angle",after.angle);
    w.push(placed.bodies.back(),{0,0,-160},glm::vec3(-.8f,1,-1.6f));
    run(w,1);
    check(w.hinge(placed.joints[0]).angle<1.75f,"which still stops at its frame",w.hinge(placed.joints[0]).angle);
    // One frame later than without the trip, everything goes on alike.
    run(w,15);
    check(w.stats().awake==0,"and comes to rest",w.stats().awake);
    const auto still=w.take({-20,-.3f,-20},{20,10,20});
    const auto back=w.put(still);
    w.update(frame);
    check(w.stats().awake==0&&w.contains(back.bodies[0]),"what slept sleeps on",w.stats().awake);
}
void testShift(){
    const glm::vec3 by{-1024,0,2048};
    std::array<std::vector<glm::vec3>,2> ends;
    std::array<float,2> angles{};
    for(int moved=0;moved<2;++moved){
        World w(inlined());
        floor(w);
        std::vector<Id> ids; // Apart from each other, since a heap would magnify any difference.
        for(int i=0;i<12;++i){const auto one=clutter(w,i%4+1,{float(i%4)*3,0,float(i/4)*3+2});for(size_t k=0;k+1<one.size();++k)w.remove(one[k]);ids.push_back(one.back());}
        const auto leaf=w.add({.shape=Shape::box({.45f,1,.02f}).at({.45f,1.01f,0}),.fill=.6f,.role=Role::Leaf,.position={-3,0,0},.asleep=true});
        const auto hinge=w.join({.body=leaf,.at={-3,0,0},.low=0,.high=1.7f,.friction=8});
        w.push(leaf,{0,0,-12},{-2.2f,1,0});
        run(w,.3f);
        if(moved)w.shift(by);
        run(w,8);
        for(auto id:ids)ends[size_t(moved)].push_back(w.pose(id).position-(moved?by:glm::vec3(0)));
        angles[size_t(moved)]=w.hinge(hinge).angle;
        if(moved){
            check(w.stats().awake==0,"after a shift things come to rest",w.stats().awake);
            check(bool(w.cast(by+glm::vec3(9,3,9),by+glm::vec3(9,-3,9)))&&!w.cast({9,3,9},{9,-3,9}),"the level went along",0);
        }
    }
    float off=0;
    for(size_t i=0;i<ends[0].size();++i)off=std::max(off,glm::distance(ends[0][i],ends[1][i]));
    check(off<.05f&&std::abs(angles[0]-angles[1])<.02f,"and end about where they would have",off);
}
void testWrong(){
    World w(inlined());
    const auto throws=[](auto&& f){try{f();}catch(const std::exception&){return true;}return false;};
    check(throws([&]{w.add({});})&&throws([&]{w.add({.shape=Shape::sphere(1),.position={NAN,0,0}});})&&throws([]{Shape::box({1,0,1});})
        &&throws([&]{w.pose(Id::None);})&&throws([&]{w.join({});}),"wrong input is refused",0);
    const auto id=w.add({.shape=Shape::sphere(1)});
    const auto invalid=static_cast<CollisionMode>(255);
    check(throws([&]{w.add({.shape=Shape::sphere(1),.collision=invalid});})&&throws([&]{w.setCollision(id,invalid);})
        &&w.get(id).collision==CollisionMode::Automatic,"invalid collision modes are refused without modifying a body");
    // A compound can have mass and still contain a flat hull, with no inner
    // radius for the solver's linear cast. Automatic must safely use discrete.
    const glm::vec3 sheet[]{{1,0,1},{-1,0,1},{-1,0,-1},{1,0,-1}};
    const Shape::Part parts[]{{Shape::hull(sheet)},{Shape::box(glm::vec3(.4f)),{0,.5f,0}}};
    const auto flat=Shape::compound(parts);
    const auto panel=w.add({.shape=flat,.position={5,0,0}});
    check(throws([&]{w.add({.shape=flat,.collision=CollisionMode::Continuous});})
        &&throws([&]{w.setCollision(panel,CollisionMode::Continuous);})&&w.get(panel).collision==CollisionMode::Automatic,
        "continuous detection needs a positive inner radius");
    w.update(frame);
    check(w.stats().bodies==2&&std::isfinite(w.get(panel).position.y),"a flat panel steps safely in automatic mode");
    w.remove(id);
    check(!w.contains(id)&&throws([&]{w.pose(id);})&&w.add({.shape=Shape::sphere(1)})!=id,"an old id never names a new body",0);
}

// Independent checks of both linear momentum and rotational kinetic energy.
// These use the sphere and brick dimensions, independent of Jolt's inertia API.
struct ImpactBalance {
    glm::vec3 momentum{};
    float before{},after{};
    void incoming(const Body& shot){
        momentum+=shot.mass*shot.velocity;
        before+=.5f*shot.mass*glm::dot(shot.velocity,shot.velocity);
    }
    void outgoing(const World& w,Id id,glm::vec3 moments){
        const auto body=w.get(id);
        const float mass=w.mass(id);
        const auto local=glm::conjugate(body.rotation)*body.spin;
        momentum-=mass*body.velocity;
        after+=.5f*mass*(glm::dot(body.velocity,body.velocity)+glm::dot(moments*local,local));
    }
    void finish(const World& w,const BreakableWall& wall,std::span<const Id> shots){
        for(auto id:shots)outgoing(w,id,glm::vec3(.4f*.05f*.05f));
        const auto size=wall.spec().debrisSize();
        const auto moments=(glm::dot(size,size)-size*size)/12.f;
        for(unsigned i=0;i<wall.groups();++i)outgoing(w,wall.groupBody(i),moments);
    }
};
struct ImpactChecks {
    unsigned trials{},failed{};
    float peakRatio{},peakError{};
    void record(const ImpactBalance& trial,bool valid){
        const float ratio=trial.after/trial.before;
        const float error=glm::length(trial.momentum);
        if(!valid||!(ratio<=1.001f&&error<.05f)){
            std::printf("FAIL  impact %u  energy ratio %.7f  momentum error %.7f\n",trials,ratio,error);
            ++failed;
        }
        peakRatio=std::max(peakRatio,ratio);
        peakError=std::max(peakError,error);
        ++trials;
    }
    void report(const char* name) const {
        std::printf("%s  %u %s  failures %u  max energy ratio %.7f  max momentum error %.7f kg m/s\n",
                    failed?"FAIL":"PASS",trials,name,failed,peakRatio,peakError);
    }
};
int verifyImpacts(){
    std::mt19937 generator(9012);
    const auto sample=[&](float lo,float hi){return std::uniform_real_distribution<float>(lo,hi)(generator);};
    ImpactChecks single,simultaneous;
    for(int workers:{0,2}){
        World w({.threads=workers,.together=1,.gravity={0,0,0}});
        w.setTracing(true);
        for(int i=0;i<300;++i){
            WallSpec spec;
            spec.strength=129;
            spec.density=sample(200,2200);
            const float z=sample(-30,30),y=sample(-5,5),x=sample(-30,30);
            spec.base.position={x,y,z};
            const auto turn=glm::angleAxis(sample(-3,3),glm::vec3(0,1,0));
            spec.base.rotation=turn;
            BreakableWall wall(w,spec);
            Body shot;
            shot.material.friction=0;shot.material.bounce=sample(0,1);
            shot.drag=shot.damping=0;shot.shape=Shape::sphere(.05f);shot.mass=std::exp(sample(.1f,5.4f));
            const float side=i%2?1.f:-1.f;
            const float depth=sample(.127f,.45f),dy=sample(-.08f,.08f),dx=sample(-.085f,.085f);
            shot.velocity=turn*glm::vec3(0,0,side*(185/shot.mass));
            shot.position=wall.centre(20)+turn*glm::vec3(dx,dy,-side*depth);
            ImpactBalance balance;
            balance.incoming(shot);
            const std::array shots{w.add(shot)};
            for(int n=0;n<60&&wall.groups()==0;++n)w.update(frame);
            balance.finish(w,wall,shots);
            const auto log=w.traces();
            single.record(balance,wall.groups()==1&&wall.supported()==47&&!wall.attached(20)&&!w.stats().full&&
                          log.size()==1&&log[0].corrections.size()==1&&log[0].corrections[0].isolated&&
                          !log[0].corrections[0].exceeded);
            w.remove(shots[0]);
        }
    }
    single.report("single-brick impacts, seed 9012");
    for(int workers:{0,2,4})for(int batch:{1,2})for(bool sameCell:{true,false})
    for(bool addTap:{false,true})for(bool reverse:{false,true}){
        World w({.threads=workers,.together=1,.gravity={0,0,0}});
        BreakableWall wall(w,{});
        ImpactBalance balance;
        std::vector<Id> shots;
        for(int side:{-1,1}){
            Body shot;
            shot.shape=Shape::sphere(.05f);shot.mass=34;shot.drag=0;
            shot.material.friction=0;shot.material.bounce=.65f;
            shot.position=wall.centre(sameCell||side>0?20:26);
            const float direction=float(reverse?-side:side);
            shot.position.z-=direction*.24f;
            shot.velocity.z=direction*190/34;
            shots.push_back(w.add(shot));
            balance.incoming(shot);
        }
        bool valid=true;
        if(addTap){
            // A scripted input is a fixed-step boundary. The centre tap adds
            // momentum perpendicular to the impact, hence J^2 / (2 m) work.
            w.update(frame);
            valid=wall.hit(1,wall.centre(20),{7,0,0});
            w.update(frame);
            balance.momentum.x+=7;
            balance.before+=.5f*49/33.75f;
        }else for(int i=0;i<2;i+=batch)w.update(batch*frame);
        balance.finish(w,wall,shots);
        simultaneous.record(balance,valid&&wall.groups()==(sameCell?1u:2u)&&w.contacts().size()==2&&!w.stats().full);
    }
    simultaneous.report("simultaneous impacts");
    return single.failed||simultaneous.failed;
}

// Both ways in turns, so a processor that slows down as it warms up slows both.
void bench(){
    struct Way {const char* name;int threads;std::unique_ptr<World> world;std::vector<Id> ids;std::vector<double> times;double awake{};};
    std::array<Way,4> ways{{{"1 thread",0,{},{},{},0},{"1+1",1,{},{},{},0},{"1+2",2,{},{},{},0},{"1+4",4,{},{},{},0}}};
    for(const int stirred:{0,20,100,400}){
        for(auto& way:ways){
            Options o;o.threads=way.threads;o.together=1;
            way.world=std::make_unique<World>(o);way.times.clear();way.awake=0;
            floor(*way.world,80);
            way.ids.clear();
            // Twenty heaps of fifty.
            for(int k=0;k<20;++k){auto heap=clutter(*way.world,50,{float(k%5)*8-16,0,float(k/5)*8-12});way.ids.insert(way.ids.end(),heap.begin(),heap.end());}
            for(int i=0;i<1200&&(i<60||way.world->stats().awake);++i)way.world->update(frame);
        }
        for(int i=0;i<1200;++i)for(size_t k=0;k<ways.size();++k){
            auto& way=ways[(k+size_t(i))%ways.size()];
            // Keeps `stirred` of them awake: the first heaps are tossed again and again.
            if(i%20==0)for(int n=0;n<stirred;++n)way.world->push(way.ids[size_t(n)],glm::vec3(0,2.2f,0)*way.world->mass(way.ids[size_t(n)]));
            way.world->update(frame);
            way.times.push_back(way.world->stats().milliseconds);
            way.awake+=way.world->stats().awake;
        }
        for(auto& way:ways){
            std::ranges::sort(way.times);
            std::printf("BENCH  1000 bodies, %3d stirred, %5.1f awake, %-8s  median %.4f ms  p99 %.4f ms  worst %.4f ms\n",stirred,
                way.awake/1200,way.name,way.times[600],way.times[1188],way.times.back());
        }
    }
}
}
int main(int argc,char** argv){
    if(argc>1&&std::string_view(argv[1])=="--bench"){bench();return 0;}
    if(argc>1&&std::string_view(argv[1])=="--verify-impacts")return verifyImpacts();
    if(argc>1&&std::string_view(argv[1])=="--bench-loads"){loads::run(argc>2&&std::string_view(argv[2])=="--csv");return 0;}
    testMass();testRest();testStack();testSurface();testSpeed();testCollisionModes();testHinge();testContacts();testQueries();testHold();testDriven();
    testTraces();testAttribution();testAgain();testBetween();testAreas();testShift();testWrong();
    std::printf("%s\n",fails?"FAILED":"All physics tests passed");
    return fails!=0;
}
