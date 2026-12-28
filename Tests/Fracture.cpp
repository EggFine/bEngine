#include "Modules/Physics/Fracture.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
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
        const auto reference=shoot(0,1);
        for(int workers:{0,2})for(int batch:{1,4})
            check(shoot(workers,batch)==reference,"nondeterministic fracture events");
        supports();simultaneous();oblique();capacity();resume();
        std::puts("Fracture checks passed");
    }catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
