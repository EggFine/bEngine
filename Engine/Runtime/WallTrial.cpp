#include "Runtime/WallTrial.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace be::play {
namespace {
using namespace physics;
using glm::vec3;
constexpr double dt=1./60;
constexpr uint16_t target=20;
constexpr vec3 forward{0,0,1};

Id box(World& w,vec3 centre,vec3 half){
    return w.add({.shape=Shape::box(half),.material=materials::stone,.motion=Motion::Fixed,.position=centre});
}
struct Actor {
    std::array<Pose,Human::Count> goal;
    std::unique_ptr<Ragdoll> doll;
    Id beam=Id::None;
    unsigned down{};
    vec3 overhead{};
    void stand(vec3 feet){
        goal.fill({feet,glm::angleAxis(glm::pi<float>(),vec3(0,1,0))});
    }
    explicit Actor(World& w){
        stand({.25f,.01f,1.2f});
        doll=std::make_unique<Ragdoll>(w,Human::adult().build(),goal);
        doll->fallOnImpact(8);
    }
    void advance(World& w,BreakableWall& wall,WallTrace& trace,unsigned step){
        if(!doll->released())doll->follow(goal);
        if(!down&&doll->resting()){
            down=step;
            overhead=doll->centre();
            overhead.y=3;
            beam=box(w,overhead,{.9f,.11f,.48f});
        }
        if(!down)return;
        const auto age=step-down;
        // Bring an overhead beam down over the fallen figure. Test recovery
        // while it obstructs the stance, then lift it and clear the loose brick.
        const float t=float(age);
        const float low=glm::smoothstep(0.f,28.f,t)-glm::smoothstep(54.f,86.f,t);
        overhead.y=3-1.67f*low;
        w.place(beam,{overhead});
        if(age==32 || (age>=114&&!trace.restarted&&doll->resting())){
            const auto pos=doll->centre();
            stand({pos.x,.01f,pos.z});
            const bool started=doll->recover(goal);
            if(age==32&&!started)trace.blocked=step;
            if(age>=114&&started)trace.restarted=step;
        }
        if(age==54){
            const auto piece=wall.pieces(false)[target];
            if(!piece.attached)w.push(piece.body,{125,12,-35});
        }
    }
    void record(WallTrace& trace,WallFrame& frame) const {
        frame.actor.resize(goal.size());
        doll->pose(goal,frame.actor);
        frame.released=doll->released();
        frame.resting=doll->resting();
        frame.rising=doll->recovering();
        frame.idle=doll->idle();
        if(beam!=Id::None)frame.beam=overhead;
        if(!trace.knocked&&frame.released)trace.knocked=frame.step;
        if(trace.restarted&&!trace.stood&&frame.idle)trace.stood=frame.step;
    }
};

std::string indices(const std::vector<uint16_t>& cells){
    std::string out="[";
    for(auto c:cells){
        if(out.size()>1)out+=',';
        out+=std::to_string(c);
    }
    return out+"]";
}
std::string position(vec3 p){
    std::ostringstream out;
    out.precision(8);
    out<<'['<<p.x<<','<<p.y<<','<<p.z<<']';
    return out.str();
}
bool close(glm::quat a,glm::quat b){
    return std::abs(glm::dot(a,b))>.999999f;
}
} // namespace

WallTrial wallCase(std::string_view name){
    WallTrial t;
    t.wall.key={1,0,0};
    if(name=="supports"){
        // Open the bottom course first. The remaining five rows of masonry
        // must span the gap until the second corner gives way.
        for(int i=1;i<7;++i)t.hits.push_back({12,{.5f*float(i)-1.75f,.25f,0},{0,0,160}});
        t.hits.push_back({58,{-1.75f,.25f,0},{0,0,160}});
        t.hits.push_back({108,{1.75f,.25f,0},{0,0,160}});
        t.steps=240;
    }else if(name=="knockdown"){
        t.projectile=true;t.actor=true;t.steps=480;
    }else if(name=="impact"||name=="determinism"){
        t.projectile=true;
        t.hits={{1,{.25f,1.25f,0},{0,0,10}}};
    }else throw std::invalid_argument("Unknown wall case");
    return t;
}

static WallTrace simulate(const WallTrial& trial,unsigned batch){
    if(!trial.steps||trial.steps>1200||trial.hits.size()>128||trial.workers<0||trial.workers>4)
        throw std::invalid_argument("Invalid wall trial limits");
    WallTrace out;
    out.trial=trial;
    auto& plan=out.trial;
    plan.wall.base={};
    for(const auto& hit:plan.hits)if(!hit.step||hit.step>plan.steps)throw std::invalid_argument("Hit outside trial");
    std::ranges::stable_sort(plan.hits,{},&WallInput::step);
    World w({.threads=trial.workers,.together=1});
    box(w,{0,-.5f,0},{26,.5f,26});
    BreakableWall wall(w,plan.wall);
    if(plan.wall.columns!=8||plan.wall.rows!=6)throw std::invalid_argument("Trial requires the 8 x 6 grid");
    for(auto [i,strength]:plan.strengths)wall.strength(i,strength);
    out.bonds.assign(wall.bonds().begin(),wall.bonds().end());
    std::optional<Actor> actor;
    if(plan.actor)actor.emplace(w);
    Id shot=Id::None;
    if(plan.projectile){
        Body b;
        b.shape=Shape::sphere(.045f);
        b.mass=1.6f;b.collision=CollisionMode::Continuous;
        b.position=wall.centre(target)-forward*4.f;b.velocity=forward*121.f;
        shot=w.add(b);
    }
    size_t next=0;
    out.frames.reserve(plan.steps);
    const vec3 half=plan.wall.debrisSize()*.5f;
    for(unsigned first=1;first<=plan.steps;){
        while(next<plan.hits.size()&&plan.hits[next].step==first){
            const auto& hit=plan.hits[next++];
            if(!wall.hit(next,hit.point,hit.impulse))out.missed.push_back(unsigned(next));
        }
        // Commands, actor control and projectile removal are fixed-step boundaries.
        unsigned step=std::min(first+batch-1,plan.steps);
        if(next<plan.hits.size())step=std::min(step,plan.hits[next].step-1);
        if(shot!=Id::None)step=std::min(step,4u);
        if(actor){step=first;actor->advance(w,wall,out,step);}
        w.update(dt*(step-first+1));
        first=step+1;
        if(w.stats().full)throw std::runtime_error("Incomplete contacts in wall trial");
        out.events.insert(out.events.end(),wall.events().begin(),wall.events().end());
        auto& f=out.frames.emplace_back();
        f.step=step;f.anchors=wall.anchors();f.supported=wall.supported();
        auto saved=wall.save();
        f.broken=std::move(saved.broken);
        f.debris=std::move(saved.debris);
        f.pieces=wall.pieces(false);
        for(const auto& group:f.debris){
            float low=1.e6f;
            for(auto i:group.cells){
                const auto& p=f.pieces[i].pose;
                const auto q=glm::mat3_cast(p.rotation);
                const float radius=glm::dot(glm::abs(vec3(q[0].y,q[1].y,q[2].y)),half);
                low=std::min(low,p.position.y-radius);
            }
            f.grounded.push_back(low<.025f&&std::abs(group.velocity.y)<.25f);
        }
        if(shot!=Id::None){
            f.projectile=w.get(shot).position;
            if(step==4){w.remove(shot);shot=Id::None;}
        }
        const auto blocked=[&](uint16_t i){
            const auto p=wall.centre(i);
            const auto d=(half.z+.2f)*forward;
            return bool(w.cast(p-d,p+d,0,SeeObstacles));
        };
        f.hole=!blocked(target);
        f.adjacent=blocked(target+1);
        if(actor)actor->record(out,f);
    }
    return out;
}

WallTrace runWall(const WallTrial& trial){return simulate(trial,1);}

std::optional<WallDifference> compareWalls(const WallTrace& expected,const WallTrace& actual){
    const auto n=std::min(expected.frames.size(),actual.frames.size());
    for(size_t i=0;i<n;++i){
        const auto& a=expected.frames[i];
        const auto& b=actual.frames[i];
        if(a.broken!=b.broken){
            const auto [x,y]=std::ranges::mismatch(a.broken,b.broken);
            const auto id=std::min(x==a.broken.end()?Foundation:*x,y==b.broken.end()?Foundation:*y);
            const auto& bond=expected.bonds.at(id);
            return WallDifference{a.step,bond.a,"bond["+std::to_string(id)+"]",indices(a.broken),indices(b.broken)};
        }
        if(a.anchors!=b.anchors)
            return WallDifference{a.step,0,"anchors",std::to_string(a.anchors),std::to_string(b.anchors)};
        if(a.supported!=b.supported)
            return WallDifference{a.step,0,"support",std::to_string(a.supported),std::to_string(b.supported)};
        for(size_t k=0;k<std::max(a.debris.size(),b.debris.size());++k){
            const std::vector<uint16_t> none;
            const auto& x=k<a.debris.size()?a.debris[k].cells:none;
            const auto& y=k<b.debris.size()?b.debris[k].cells:none;
            if(x!=y)return WallDifference{a.step,x.empty()?y.front():x.front(),"group",indices(x),indices(y)};
            if(glm::distance(a.debris[k].velocity,b.debris[k].velocity)>.001f)
                return WallDifference{a.step,x.front(),"velocity",position(a.debris[k].velocity),position(b.debris[k].velocity)};
            if(glm::distance(a.debris[k].spin,b.debris[k].spin)>.001f)
                return WallDifference{a.step,x.front(),"spin",position(a.debris[k].spin),position(b.debris[k].spin)};
            if(a.grounded[k]!=b.grounded[k]||a.debris[k].asleep!=b.debris[k].asleep){
                auto state=[&](const WallFrame& f){return std::to_string(f.grounded[k])+","+std::to_string(f.debris[k].asleep);};
                return WallDifference{a.step,x.front(),"grounded,asleep",state(a),state(b)};
            }
        }
        for(const auto& p:a.pieces){
            const auto& q=b.pieces.at(p.cell);
            if(glm::distance(p.pose.position,q.pose.position)>.001f)
                return WallDifference{a.step,p.cell,"position",position(p.pose.position),position(q.pose.position)};
            if(!close(p.pose.rotation,q.pose.rotation))
                return WallDifference{a.step,p.cell,"rotation",position(glm::eulerAngles(p.pose.rotation)),position(glm::eulerAngles(q.pose.rotation))};
        }
        if(a.hole!=b.hole||a.adjacent!=b.adjacent){
            auto rays=[](const WallFrame& f){return std::to_string(f.hole)+","+std::to_string(f.adjacent);};
            return WallDifference{a.step,target,"hole,adjacent",rays(a),rays(b)};
        }
        const auto status=[](const WallFrame& f){
            return f.actor.empty()?"absent":f.resting?"resting":f.released?"released":f.rising?"recovering":f.idle?"standing":"following";
        };
        if(std::string_view(status(a))!=status(b))return WallDifference{a.step,target,"actor",status(a),status(b)};
        for(size_t k=0;k<a.actor.size();++k){
            const auto& x=a.actor[k];
            const auto& y=b.actor.at(k);
            const auto limb="actor["+std::to_string(k)+"]";
            if(glm::distance(x.position,y.position)>.001f)
                return WallDifference{a.step,target,limb+".position",position(x.position),position(y.position)};
            if(!close(x.rotation,y.rotation))
                return WallDifference{a.step,target,limb+".rotation",position(glm::eulerAngles(x.rotation)),position(glm::eulerAngles(y.rotation))};
        }
    }
    if(expected.frames.size()!=actual.frames.size())
        return WallDifference{unsigned(n+1),0,"steps",std::to_string(expected.frames.size()),std::to_string(actual.frames.size())};
    return {};
}

std::string checkWall(std::string_view name,const WallTrace& trace){
    if(trace.frames.empty()||trace.events.empty())return "No fracture";
    for(const auto& e:trace.events)if(!e.error.empty())return e.error;
    const auto& last=trace.frames.back();
    if(name=="supports"){
        if(trace.events.size()!=3||trace.events[0].anchors!=2||trace.events[1].anchors!=1||
           trace.events[1].supported!=41||last.anchors||last.supported||last.debris.size()!=9||
           last.debris.back().cells.size()!=40||last.pieces[8].pose.position.y>.60f)
            return "Incorrect anchor collapse";
    }else if(name=="knockdown"){
        if(!trace.knocked||!trace.blocked||!trace.restarted||!trace.stood||!last.idle)
            return "Expected a knockdown, blocked attempt and successful recovery";
    }else if(name=="impact"||name=="determinism"){
        if(trace.events.front().step!=2||last.supported!=47||!last.hole||!last.adjacent)
            return "Expected a local opening on the second fixed step";
        if(name=="determinism"){
            auto sampled=trace;
            std::erase_if(sampled.frames,[](const WallFrame& f){return f.step%4!=0;});
            auto plan=trace.trial;
            for(int workers:{0,2})for(unsigned batch:{1u,4u}){
                if(!workers&&batch==1)continue;
                plan.workers=workers;
                const auto run=simulate(plan,batch);
                if(run.events.size()!=trace.events.size())return "Fracture count differed";
                for(size_t i=0;i<run.events.size();++i){
                    const auto& a=trace.events[i];
                    const auto& b=run.events[i];
                    if(a.step!=b.step||a.broken!=b.broken||a.detached!=b.detached)
                        return "Fracture differed at step "+std::to_string(a.step);
                }
                if(auto diff=compareWalls(batch==1?trace:sampled,run))
                    return "Replay differed at step "+std::to_string(diff->step)+" ("+diff->field+")";
            }
        }
    }else return "Unknown wall case";
    return {};
}
} // namespace be::play
