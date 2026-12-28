#include "Modules/Physics/Fracture.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>

using namespace be::physics;
namespace {
constexpr double dt=1./60;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
void ground(World& w){
    w.add({.shape=Shape::box({42,.5f,20}),.motion=Motion::Fixed,.position={0,-.5f,0}});
}
float total(World& w,BreakableWall& wall){
    std::set<Id> seen;
    float mass=0;
    for(auto p:wall.pieces()){
        check(w.contains(p.body),"missing collider");
        if(seen.insert(p.body).second)mass+=w.mass(p.body);
    }
    return mass;
}
struct Record {
    uint64_t step;
    std::vector<uint16_t> bonds;
    std::vector<std::vector<uint16_t>> islands;
    bool operator==(const Record&) const = default;
};
std::vector<Record> shoot(int workers,int batch){
    World w({.threads=workers,.together=1});
    ground(w);
    BreakableWall wall(w,{});
    const auto mass=total(w,wall);
    const auto at=wall.centre(20);
    Body shot;
    shot.shape=Shape::sphere(.045f);shot.mass=1.6f;
    shot.position=at-glm::vec3(0,0,4);shot.velocity={0,0,121};shot.collision=CollisionMode::Continuous;
    w.add(shot);
    std::vector<Record> records;
    for(int tick=0;tick<40;tick+=batch){
        w.update(dt*batch);
        for(auto& e:wall.events())records.push_back({e.step,e.broken,e.detached});
    }
    check(records.size()==1&&records.front().step==2,"expected one impact in the second fixed step");
    check(wall.groups()==1&&wall.supported()==47&&records.front().islands==std::vector<std::vector<uint16_t>>{{20}},"high-speed hit should detach one brick");
    auto blocked=[&](glm::vec3 p){return bool(w.cast(p-glm::vec3(0,0,.3f),p+glm::vec3(0,0,.3f)));};
    check(!blocked(at)&&blocked(wall.centre(21)),"hole or neighbour has incorrect collision");
    check(std::abs(total(w,wall)-mass)<.001f,"lost mass");
    return records;
}
// The 20 mm Jolt contact margin can contain a complete step of travel.
void approach(){
    for(bool turn:{true,false}){
        World w({.threads=2,.together=1,.gravity={0,0,0}});
        BreakableWall wall(w,{});
        Body ball;
        ball.shape=Shape::sphere(.05f);ball.mass=200;ball.drag=0;
        ball.position=wall.centre(20)-glm::vec3(0,0,.24f);
        ball.velocity.z=.95f;
        const auto id=w.add(ball);
        for(int i=0;i<7;++i){
            w.update(dt);
            check(w.contacts().empty()&&wall.events().empty()&&wall.supported()==48,"Speculative contact broke a wall across a gap");
        }
        if(turn)w.setVelocity(id,{0,0,-1});
        w.update(dt);
        check(w.contacts().size()==unsigned(!turn)&&wall.groups()==unsigned(!turn),"Lost or spurious persisted impact");
        w.update(4*dt);
        check(wall.events().empty(),"Repeated damage from a persisted contact");
    }
}
// Isolated, frictionless sphere against one brick. Include the kinetic energy
// of rotation on off-centre hits, both for slow approaches and swept impacts.
void checkTransfer(World& w,BreakableWall& wall,const Body& ball,bool elastic=false){
    const auto id=w.add(ball);
    for(int i=0;i<60&&!wall.groups();++i)w.update(dt);
    check(wall.groups()==1&&wall.supported()==47,"Single impact missed its brick");
    const auto brick=wall.pieces(false)[20].body;
    const auto a=w.get(id),b=w.get(brick);
    const auto size=wall.spec().debrisSize();
    const auto inertia=w.mass(brick)*(glm::dot(size,size)-size*size)/12.f;
    const auto spin=glm::conjugate(b.rotation)*b.spin;
    const float before=ball.mass*glm::dot(ball.velocity,ball.velocity);
    const float after=ball.mass*(glm::dot(a.velocity,a.velocity)+.4f*.05f*.05f*glm::dot(a.spin,a.spin))
                    +w.mass(brick)*glm::dot(b.velocity,b.velocity)+glm::dot(inertia*spin,spin);
    check(after<=before*1.001f,"Fracture created kinetic energy");
    check(glm::length(ball.mass*(a.velocity-ball.velocity)+w.mass(brick)*b.velocity)<.05f,"Lost or duplicated normal momentum");
    check(glm::dot(b.velocity,ball.velocity)>0,"Debris travelled the wrong way");
    if(elastic)check(after>=before*.99f,"Elastic collision lost its rebound");
    w.remove(id);
}
void transfer(){
    for(float mass:{200.f,34.f,1.6f})for(float bounce:{.05f,1.f})for(float offset:{0.f,.07f}){
        World w({.threads=0,.gravity={0,0,0}});
        BreakableWall wall(w,{});
        Body ball;
        ball.shape=Shape::sphere(.05f);ball.mass=mass;ball.drag=0;
        ball.material.friction=0;ball.material.bounce=bounce;
        ball.velocity.z=190/mass;
        ball.position=wall.centre(20)+glm::vec3(offset,0,-.24f);
        checkTransfer(w,wall,ball,!offset&&bounce==1&&ball.velocity.z>1);
        if(offset)check(w.get(wall.groupBody(0)).spin.y<-.1f,"No torque at point of impact");
    }
    // Reuse solver slots across yaw angles, material densities and both
    // faces. These inputs leave a margin on both sides of the bond threshold.
    for(int workers:{0,2}){
        World w({.threads=workers,.together=1,.gravity={0,0,0}});
        std::mt19937 gen(9012);
        const auto sample=[&](float lo,float hi){return std::uniform_real_distribution<float>(lo,hi)(gen);};
        for(int i=0;i<300;++i){
            WallSpec s;
            s.strength=129;
            s.density=sample(200,2200);
            s.base.position={sample(-30,30),sample(-5,5),sample(-30,30)};
            s.base.rotation=glm::angleAxis(sample(-3,3),glm::vec3(0,1,0));
            BreakableWall wall(w,s);
            Body ball;
            ball.shape=Shape::sphere(.05f);ball.drag=ball.damping=0;
            ball.material.friction=0;ball.material.bounce=sample(0,1);
            ball.mass=std::exp(sample(.1f,5.4f));
            const float side=i%2?1.f:-1.f;
            ball.velocity=s.base.rotation*glm::vec3{0,0,side*185/ball.mass};
            ball.position=wall.centre(20)+s.base.rotation*glm::vec3{sample(-.085f,.085f),sample(-.08f,.08f),-side*sample(.127f,.45f)};
            checkTransfer(w,wall,ball);
        }
    }
}
void supports(){
    World w({.threads=0});
    BreakableWall wall(w,{});
    const auto mass=total(w,wall);
    check(!wall.hit(1,{40,40,0},{1,0,0}),"hit outside wall");
    wall.hit(1,wall.centre(0),{0,0,10});
    w.update(dt);
    check(wall.events().empty()&&wall.anchors()==2,"light hit");
    wall.hit(2,wall.centre(0),{0,0,55});
    check(!wall.hit(2,wall.centre(7),{0,0,55}),"duplicate queued");
    w.update(dt);
    check(wall.anchors()==1&&wall.supported()==48&&wall.groups()==0,"early collapse");
    check(wall.hit(3,wall.centre(7),{0,0,55}),"second anchor");
    w.update(dt);
    check(wall.events().size()==1&&wall.events()[0].step==3&&wall.events()[0].detached.size()==1&&
          wall.events()[0].detached[0].size()==48&&
          wall.fixed()==Id::None&&wall.anchors()==0&&wall.groups()==1,"last support failed to release the wall");
    check(std::abs(total(w,wall)-mass)<.001f,"group mass");
    check(!wall.hit(3,wall.centre(7),{0,0,55}),"duplicate impact");
    check(w.take(glm::vec3(-30),glm::vec3(30)).bodies.empty(),"streaming stole a wall");
}
void simultaneous(){
    World w({.threads=0});
    BreakableWall wall(w,{});
    wall.hit(1,wall.centre(20),{0,0,160});
    wall.hit(2,wall.centre(32),{30,0,0});
    w.update(dt);
    const auto state=wall.save();
    check(state.debris.size()==1&&state.debris.front().cells==std::vector<uint16_t>{20},"Unexpected second hole");
    const auto& group=state.debris.front();
    check(group.velocity.x==0 && glm::length(group.spin)<.001f,"A distant tap accelerated debris");
    check(std::abs(group.velocity.z*w.mass(wall.pieces()[20].body)-160)<.001f,"Impulse was not applied once");
}
void oblique(){
    // A generated 3.4 m partition. Four simultaneous off-centre impacts
    // used to cut all twelve bonds but leave the blocks wedged in place.
    for(float angle:{0.f,1.5707963f,3.1415926f,.47f})for(float side:{-1.f,1.f}){
        WallSpec s;
        s.size={3.4f,3.68f,.12f};
        const glm::vec3 up{0,1,0};
        s.base={{10,0,-15},glm::angleAxis(angle,up)};
        World w({.threads=0});
        ground(w);
        BreakableWall wall(w,s);
        const auto mass=total(w,wall);
        const auto normal=s.base.rotation*glm::vec3(0,0,side);
        const auto right=glm::cross(-normal,up);
        unsigned serial=0;
        for(uint16_t i:std::array<uint16_t,4>{19,20,27,28}){
            const auto sign=i%2?-1.f:1.f;
            const auto p=wall.centre(i)+right*(.036f*sign)+up*(i<21?.061f:-.048f);
            const auto impulse=normal*(i<21?145.f:121.f)+right*(42.f*sign)-up*78.f;
            check(wall.hit(++serial,p,impulse),"Oblique strike missed");
        }
        w.update(dt);
        check(wall.groups()==4&&wall.supported()==44&&std::abs(total(w,wall)-mass)<.001f,"Oblique split");
        for(int k=1;k<12;++k)w.update(dt);
        for(const auto& piece:wall.pieces(false))if(!piece.attached)
            check(glm::dot(normal,piece.pose.position-wall.centre(piece.cell))>.175f,"Wedged fragment");
        for(int k=12;k<72;++k)w.update(dt);
        for(uint16_t i:std::array<uint16_t,5>{19,20,27,28,21}){
            const auto p=wall.centre(i);
            check(bool(w.cast(p-.16f*normal,p+.16f*normal))==(i==21),"Oblique hit left the opening blocked");
        }
    }
}
void capacity(){
    for(unsigned slots:{1u,2u}){
        World w({.threads=0,.bodies=slots});
        BreakableWall wall(w,{});
        const auto id=wall.fixed();
        wall.hit(1,wall.centre(19),{0,0,135});
        wall.hit(2,wall.centre(20),{0,0,135});
        w.update(dt);
        check(wall.events().size()==1,"missing capacity report");
        const auto& e=wall.events().front();
        if(slots==1)check(!e.error.empty()&&e.broken.empty()&&wall.fixed()==id&&wall.save().broken.empty()&&
                          wall.supported()==48&&w.stats().bodies==1,"failed split changed the original");
        else check(e.error.empty()&&e.merged==1&&wall.groups()==1&&wall.supported()==46&&w.stats().bodies==2,"failed to merge small fragments");
    }
}
void separated(){
    for(unsigned limit:{1u,2u}){
        World w({.threads=0});
        WallSpec spec;
        spec.maxDebris=limit;
        BreakableWall wall(w,spec);
        const auto fixed=wall.fixed();
        wall.hit(1,wall.centre(15),{0,0,135});
        wall.hit(2,wall.centre(16),{0,0,135});
        if(limit==2)wall.hit(3,wall.centre(24),{0,0,135});
        w.update(dt);
        check(wall.events().size()==1,"Missing budget result");
        const auto& e=wall.events().front();
        if(limit==1)check(!e.error.empty()&&e.broken.empty()&&!e.merged&&wall.fixed()==fixed&&wall.supported()==48,
                          "Budget fused opposite sides of the wall");
        else check(e.error.empty()&&e.merged==1&&e.detached==std::vector<std::vector<uint16_t>>{{15},{16,24}},
                   "Budget missed a vertical neighbour");
    }
}
void resume(){
    WallState saved;
    {
        World w({.threads=0});
        BreakableWall wall(w,{});
        wall.hit(1,wall.centre(20),{0,0,180});
        w.update(dt*4);
        const auto p=wall.pieces(false)[20].pose.position;
        w.shift({72,0,-56});
        check(glm::distance(wall.pieces(false)[20].pose.position,p+glm::vec3(72,0,-56))<.0001f,"rebasing");
        wall.hit(2,wall.centre(0),{0,0,55});
        saved=wall.save();
    }
    World w({.threads=0});
    ground(w);
    auto bad=saved;
    bad.debris.front().cells.push_back(20);
    try{BreakableWall invalid(w,{},bad);check(false,"duplicate saved cell");}
    catch(const std::invalid_argument&){}
    BreakableWall wall(w,{},saved);
    check(!wall.hit(2,wall.centre(7),{0,0,55}),"restored serial");
    const auto id=wall.pieces()[20].body;
    w.update(dt);
    check(wall.anchors()==1&&w.stats().bodies==3&&w.get(id).velocity.z>1,"moving save or pending hit lost");
    for(int i=0;i<500;++i)w.update(dt);
    check(!w.awake(id)&&wall.save().debris.front().asleep,"debris did not sleep");
    {
        World reload({.threads=0});
        ground(reload);
        BreakableWall resting(reload,{},wall.save());
        const auto restored=resting.pieces()[20].body;
        reload.update(dt);
        check(!reload.awake(restored),"Saved sleep state lost");
    }
    w.push(id,{0,55,0});
    w.update(dt);
    check(w.awake(id),"debris did not wake");
}
void joined(){
    World w({.threads=0});
    BreakableWall wall(w,{});
    Body door;
    door.shape=Shape::box({.4f,1,.04f});
    door.position={2.4f,1,0};
    const auto id=w.add(door);
    const auto joint=w.join({.body=id,.to=wall.fixed(),.at={2,1,0}});
    const auto area=w.take(glm::vec3(-5),glm::vec3(5));
    check(area.bodies.empty()&&area.links.empty()&&w.contains(id)&&w.hinge(joint).to==wall.fixed(),
          "Streaming severed a joint to an owned collider");
    w.part(joint);
    check(w.take(glm::vec3(-5),glm::vec3(5)).bodies.size()==1,"Detached door did not stream");
}
// Measure the whole update (including frame contact publication) when a
// pile of loose props hits the ground in a district of idle partitions.

void fatigue(){
    WallSpec spec;
    for(auto material:{WallMaterial::Classic,WallMaterial::Brick,WallMaterial::Wood}){
        spec.preset(material);
        World w({.threads=0});
        BreakableWall wall(w,spec);
        auto strike=[&](unsigned serial,float impulse){
            check(wall.hit(serial,wall.centre(20),{0,0,impulse}),"fatigue hit");
            w.update(dt);
        };
        for(unsigned i=1;i<=60;++i)strike(i,15);
        check(wall.save().damage.empty()&&!wall.groups(),"subthreshold fatigue");
        strike(61,80);
        if(material==WallMaterial::Wood){
            check(wall.groups()==1,"wood preset threshold");
            continue;
        }
        strike(62,80);
        if(material==WallMaterial::Classic){
            for(unsigned i=63;i<80;++i)strike(i,80);
            check(!wall.groups()&&wall.save().damage.empty(),"changed classic behaviour");
            continue;
        }
        const auto saved=wall.save();
        check(saved.damage.size()==4&&saved.broken.empty()&&saved.damage.front().second>.65f,
              "wrong subcritical response");
        World copy({.threads=0});
        BreakableWall resumed(copy,spec,saved);
        resumed.hit(63,resumed.centre(20),{0,0,80});
        copy.update(dt);
        strike(63,80);
        check(wall.groups()==1&&wall.save().damage.empty()&&wall.save().broken==resumed.save().broken&&
              w.get(wall.groupBody(0)).velocity==copy.get(resumed.groupBody(0)).velocity,"lost accumulated damage");
    }
    // A massive load resting on top creates large support impulses every step.
    // It is not an impact, even when the world reports slow contacts.
    World w({.threads=0,.faint=0});
    spec.preset(WallMaterial::Brick);
    BreakableWall wall(w,spec);
    w.add({.shape=Shape::box({.2f,.2f,.2f}),.mass=1200,.position={.25f,3.2f,0}});
    for(int i=0;i<180;++i)w.update(dt);
    check(wall.save().damage.empty()&&!wall.groups(),"resting load cracked wall");
}

WallSpec panel(){
    WallSpec s;
    s.columns=2;s.rows=2;s.size={1,1,.15f};
    s.secondary=true;
    return s;
}
WallState airborne(){
    WallState state;
    state.broken={4,5};
    state.debris={{{0,1,2,3},{{0,2,0},glm::angleAxis(.43f,glm::normalize(glm::vec3(1,-2,4)))},
                   {1,2,3},{.7f,-2,.3f},false}};
    return state;
}
struct Totals {
    double mass{},energy{};
    glm::dvec3 momentum{},angular{};
};
// Integrate each cuboid independently, including its spin about its own centre.
Totals measure(World& w,BreakableWall& wall){
    Totals t;
    using glm::dvec3;
    auto d=dvec3(wall.spec().debrisSize());
    for(const auto& piece:wall.pieces(false)){
        auto b=w.get(piece.body);
        const auto cells=std::ranges::count(wall.pieces(false),piece.body,&WallPiece::body);
        const double m=w.mass(piece.body)/double(cells);
        const dvec3 spin=b.spin,p=piece.pose.position;
        const dvec3 v=dvec3(b.velocity)+glm::cross(spin,p-dvec3(b.position));
        const auto r=glm::dmat3(glm::mat3_cast(piece.pose.rotation));
        const dvec3 inertia=m/12.*(glm::dot(d,d)-d*d);
        const dvec3 local=r*(inertia*(glm::transpose(r)*spin));
        t.mass+=m;t.momentum+=m*v;
        t.angular+=glm::cross(p,m*v)+local;
        t.energy+=.5*(m*glm::dot(v,v)+glm::dot(local,spin));
    }
    return t;
}
void secondary(){
    const Options quiet{.threads=0,.gravity={}};
    World w(quiet),control(quiet);
    BreakableWall wall(w,panel(),airborne()),uncut(control,panel(),airborne());
    check(wall.separate(2,std::array<uint16_t,4>{0,1,2,3}),"seam selection");
    w.update(dt);control.update(dt);
    const auto a=measure(control,uncut),b=measure(w,wall);
    check(wall.groups()==4&&wall.pending()==0&&wall.events().front().source==0,"secondary groups");
    check(std::abs(a.mass-b.mass)<.001&&glm::distance(a.momentum,b.momentum)<.001&&
          glm::distance(a.angular,b.angular)<.001&&std::abs(a.energy-b.energy)<.001,"split changed momentum or energy");
    for(auto p:wall.pieces(false))
        check(glm::distance(p.pose.position,uncut.pieces(false)[p.cell].pose.position)<1.e-5f,"split teleported cell");

    World tight({.threads=0,.gravity={},.bodies=2});
    BreakableWall queue(tight,panel(),airborne());
    const auto dummy=tight.add({.shape=Shape::sphere(.2f),.motion=Motion::Fixed,.position={7,0,0}});
    const auto id=queue.groupBody(0);
    const std::array<uint16_t,2> line{0,3};
    check(queue.separate(0,line)&&queue.separate(1,line),"cannot queue cut");
    tight.update(dt);
    check(queue.pending()==1&&queue.groupBody(0)==id&&queue.groups()==1&&
          queue.events().front().deferred&&queue.save().broken.size()==2,"queue destroyed parent");
    const auto saved=queue.save();
    tight.remove(dummy);
    World copy(quiet);
    BreakableWall restored(copy,panel(),saved);
    tight.update(dt);copy.update(dt);
    check(queue.groups()==2&&!queue.pending()&&restored.groups()==2&&
          queue.save().broken==restored.save().broken,"failed capacity retry");

    World held(quiet);
    BreakableWall carrying(held,panel(),airborne());
    const auto picked=carrying.groupBody(0);
    held.hold(picked,held.pose(picked),500);
    carrying.separate(1,line);
    held.update(dt);
    check(carrying.pending()==1&&carrying.groupBody(0)==picked,"split held body");
    held.drop(picked);
    held.update(dt);
    check(carrying.groups()==2&&!carrying.pending(),"held cut never resumed");

    auto s=panel();
    s.splitsPerStep=1;
    WallState two;
    two.broken={0,3,4,5};
    two.debris={{{0,2},{{-.25f,2,0}}},{{1,3},{{.25f,2,0}}}};
    for(int workers:{0,2,4}){
        World stage({.threads=workers,.together=1});
        BreakableWall batched(stage,s,two);
        batched.separate(1,std::array<uint16_t,1>{2});
        batched.separate(0,std::array<uint16_t,1>{1});
        stage.update(dt);
        check(batched.groups()==3&&batched.pending()==1&&batched.events().front().source==1&&
              batched.events().back().deferred,"per-step split budget");
        stage.update(dt);
        check(batched.groups()==4&&batched.events().front().source==0&&!batched.pending(),"FIFO retry");
    }
    World fall({.threads=0});
    ground(fall);
    two=airborne();two.debris.front().pose={{0,2,0}};
    two.debris.front().velocity={};two.debris.front().spin={};
    BreakableWall dropped(fall,s,two);
    for(int i=0;i<120&&dropped.groups()==1;++i)fall.update(dt);
    check(dropped.groups()>1&&std::abs(total(fall,dropped)-135)<.01,"Jolt landing did not break panel");
}

void structure(){
    World w({.threads=0});
    WallSpec s;
    s.members={{7001,MemberKind::Beam,{0,.55f,2},{3.8f,.22f,.44f},80,{0,7},{}},
               {7002,MemberKind::Slab,{0,.75f,2},{3,.18f,1},90,{},{0}}};
    BreakableWall wall(w,s);
    const auto beam=wall.memberBody(0),slab=wall.memberBody(1);
    wall.hit(1,wall.centre(20),{0,0,-160});w.update(dt);
    check(wall.events().front().released.empty()&&w.get(beam).motion==Motion::Fixed,"partition dropped beam");
    wall.hit(2,wall.centre(0),{0,0,-55});w.update(dt);
    check(wall.anchors()==1&&w.get(beam).motion==Motion::Fixed,"single support failed");
    wall.hit(3,wall.centre(7),{0,0,-55});w.update(dt);
    check(wall.events().back().released==std::vector<uint64_t>{7001,7002}&&
          w.get(beam).motion==Motion::Free&&w.get(slab).motion==Motion::Free,"chained release");
    w.update(dt*3);w.shift({61,0,17});
    const auto state=wall.save();
    check(state.members[0].velocity.y<0&&state.members[0].pose.position.y<.55f,"released beam did not fall");
    World copy({.threads=0});
    BreakableWall restored(copy,wall.spec(),state);
    const auto b=copy.get(restored.memberBody(1));
    check(glm::distance(w.get(slab).position,b.position)<.0001f&&w.get(slab).velocity==b.velocity,"member restore");
    s.members[0].parents={1};
    try{BreakableWall invalid(w,s);check(false,"support cycle accepted");}catch(const std::invalid_argument&){}

    // No floor or scripted hits. With the upper slab as the only other
    // collider, the translating wall can break only on contact with it.
    auto falling=panel();
    falling.members={{777,MemberKind::Slab,{0,3.5f,0},{1.1f,.2f,.4f},240,{0,1},{}}};
    auto saved=airborne();
    saved.debris.front().pose={{0,2,0}};
    saved.debris.front().velocity=saved.debris.front().spin={};
    saved.members={{777,{{0,3.5f,0}},{0,-6,0},{},true,false}};
    World crash({.threads=0});
    BreakableWall target(crash,falling,saved);
    for(int i=0;i<60&&target.groups()==1;++i)crash.update(dt);
    check(target.groups()>1&&target.events().back().source==0&&
          std::ranges::any_of(crash.contacts(),[](const Contact& c){return c.tagA==777||c.tagB==777;}),
          "released structural slab did not trigger secondary damage");
}

void benchContacts(){
    using Clock=std::chrono::steady_clock;
    for(int many:{0,128,1024}){
        World w({.threads=0,.gravity={0,0,0}});
        ground(w);
        std::vector<std::unique_ptr<BreakableWall>> walls;
        for(int i=0;i<many;++i){
            WallSpec spec;
            spec.base.position={float(i%32)*5,0,30+float(i/32)*2};
            walls.push_back(std::make_unique<BreakableWall>(w,spec));
        }
        Body ball;
        ball.shape=Shape::sphere(.05f);
        std::array<Id,512> balls;
        for(auto& b:balls)b=w.add(ball);
        std::vector<double> ms;
        for(int i=0;i<115;++i){
            for(int hit:{0,1}){
                for(size_t j=0;j<balls.size();++j){
                    w.place(balls[j],{{float(j%32),hit?.051f:1.f,float(j/32)}});
                    w.setVelocity(balls[j],{0,hit?-4.f:0.f,0});
                }
                const auto start=Clock::now();
                w.update(dt);
                const auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                check(w.contacts().size()==(hit?balls.size():0),"Missing contacts in benchmark");
                if(i>=15&&hit)ms.push_back(elapsed);
            }
        }
        std::ranges::sort(ms);
        std::printf("%d idle walls   %zu contacts   median %.5f ms   P95 %.5f ms\n",many,balls.size(),ms[50],ms[95]);
    }
}
void bench(){
    for(int many:{1,10}){
        std::vector<float> ms;
        unsigned peak=0;
        for(int trial=0;trial<6;++trial){
            World w({.threads=0});
            ground(w);
            std::vector<std::unique_ptr<BreakableWall>> walls;
            for(int i=0;i<many;++i){
                WallSpec spec;
                spec.base.position.x=(float(i)-4.5f)*5;
                auto& wall=*walls.emplace_back(std::make_unique<BreakableWall>(w,spec));
                for(int k=0;k<4;++k)wall.hit(k+1,wall.centre(uint16_t(18+k)),{0,0,160});
            }
            for(int step=0;step<60;++step){
                w.update(dt);
                if(trial)ms.push_back(w.stats().milliseconds);
                peak=std::max(peak,w.stats().awake);
                if(!step)for(auto& wall:walls)check(wall->groups()==4,"benchmark split");
            }
        }
        std::ranges::sort(ms);
        std::printf("%d walls   peak %u awake   median %.5f ms   P95 %.5f ms\n",many,peak,ms[ms.size()/2],ms[ms.size()*95/100]);
    }
}
}
int main(int argc,char** argv){
    try{
        if(argc==2&&std::string_view(argv[1])=="--bench"){bench();return 0;}
        if(argc==2&&std::string_view(argv[1])=="--bench-contacts"){benchContacts();return 0;}
        const auto reference=shoot(0,1);
        for(int workers:{0,2})for(int batch:{1,4})
            check(shoot(workers,batch)==reference,"nondeterministic fracture events");
        approach();transfer();supports();simultaneous();oblique();capacity();separated();joined();resume();
        fatigue();secondary();structure();
        std::puts("Fracture checks passed");
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
