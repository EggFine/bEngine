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
        std::puts("Fracture checks passed");
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
