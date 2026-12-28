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
    bool lifting{};
    vec3 overhead{};
    void stand(vec3 feet){
        goal.fill({feet,glm::angleAxis(glm::pi<float>(),vec3(0,1,0))});
    }
    Actor(World& w,float x){
        stand({x,.01f,1.2f});
        doll=std::make_unique<Ragdoll>(w,Human::adult().build(),goal);
        doll->fallOnImpact(8);
    }
    void advance(World& w,BreakableWall& wall,WallTrace& trace,unsigned step){
        const auto& plan=trace.trial;
        if(plan.riseStep){
            // The player requests one attempt. All subsequent decisions and
            // retries belong to the ragdoll, including loss of either support.
            if(step==plan.riseStep&&doll->released()){
                auto pos=doll->centre();
                stand({pos.x,.01f,pos.z});
                doll->requestRise(goal);
            }
            if(plan.liftStep&&step>=plan.liftStep){
                const auto& members=wall.spec().members;
                const auto beamIt=std::ranges::find(members,7001u,&MemberSpec::tag);
                if(beamIt==members.end())throw std::invalid_argument("Missing beam for grab");
                const auto id=wall.memberBody(unsigned(beamIt-members.begin()));
                const auto age=step-plan.liftStep;
                if(age==0&&w.get(id).motion==Motion::Free){
                    lifting=true;
                    overhead=w.get(id).position;
                }
                // A recorded grab path, sampled every four steps. The body
                // remains dynamic and can be stopped by a real obstruction.
                if(lifting&&age<152&&age%4==0){
                    auto p=overhead;
                    p.y=glm::mix(p.y,2.65f,glm::smoothstep(0.f,52.f,float(age)));
                    p.z+=2.6f*glm::smoothstep(60.f,124.f,float(age));
                    w.hold(id,{p},3000);
                }else if(age==152&&lifting)w.drop(id);
            }
            return;
        }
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
        const auto events=doll->riseEvents();
        trace.riseEvents.insert(trace.riseEvents.end(),events.begin(),events.end());
        frame.rise=doll->riseStatus();
        if(frame.rise.reason==RiseBlock::Pinned&&!trace.blocked)trace.blocked=frame.step;
        if(trace.trial.riseStep&&trace.blocked&&!trace.cleared&&frame.rise.reason!=RiseBlock::Pinned)
            trace.cleared=frame.step;
        if(frame.rising&&trace.cleared&&!trace.restarted)trace.restarted=frame.step;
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
    if(name=="fatigue"){
        t.wall.preset(WallMaterial::Brick);
        for(unsigned step:{1u,25u,49u})t.hits.push_back({step,t.wall.cellCentre(target),{0,0,80}});
    }else if(name=="room"||name=="pressure"){
        // Two impacts below the single-hit threshold. A real projectile
        // dislodges the weakened brick toward the standing figure.
        t.wall.fatigue={.4f,.55f,1.2f};
        t.wall.secondary=true;t.wall.splitsPerStep=1;
        t.projectile=t.actor=true;t.actorX=.125f;
        t.shotStep=50;t.riseStep=198;t.liftStep=name=="room"?270:0;
        t.steps=600;
        for(unsigned step:{1u,25u})t.hits.push_back({step,t.wall.cellCentre(target),{0,0,80}});
        for(uint16_t i=1;i<7;++i)t.hits.push_back({125,t.wall.cellCentre(i),{0,0,-160}});
        t.hits.push_back({150,t.wall.cellCentre(0),{0,0,-160}});
        t.hits.push_back({180,t.wall.cellCentre(7),{0,0,-160}});
        t.wall.members={
            {7003,MemberKind::Beam,{-1.75f,1.33f,1.42f},{.18f,.16f,2.69f},32,{16},{}},
            {7004,MemberKind::Beam,{1.75f,1.33f,1.42f},{.18f,.16f,2.69f},32,{23},{}},
            {7001,MemberKind::Beam,{0,1.52f,2.57f},{3.8f,.22f,.44f},80,{},{0,1}},
            {7002,MemberKind::Slab,{0,3.10f,-.42f},{3.8f,.2f,1.15f},380,{40,47},{}}
        };
    }else if(name=="supports"||name=="cascade"||name=="budget"){
        t.wall.secondary=name!="supports";
        if(name=="budget"){t.bodies=10;t.wall.splitsPerStep=1;}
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
    if(!std::isfinite(trial.actorX)||!trial.steps||trial.steps>1200||trial.hits.size()>128||trial.workers<0||trial.workers>4||
       !trial.shotStep||trial.shotStep>trial.steps||trial.bodies<2||trial.bodies>16384||
       (trial.liftStep&&(!trial.riseStep||trial.wall.members.empty()||trial.liftStep>trial.steps)))
        throw std::invalid_argument("Invalid wall trial limits");
    WallTrace out;
    out.trial=trial;
    auto& plan=out.trial;
    plan.wall.base={};
    for(const auto& hit:plan.hits)if(!hit.step||hit.step>plan.steps)throw std::invalid_argument("Hit outside trial");
    std::ranges::stable_sort(plan.hits,{},&WallInput::step);
    World w({.threads=trial.workers,.together=1,.bodies=trial.bodies});
    w.setTracing(plan.diagnostics);
    box(w,{0,-.5f,0},{26,.5f,26});
    BreakableWall wall(w,plan.wall);
    if(plan.wall.columns!=8||plan.wall.rows!=6)throw std::invalid_argument("Trial requires the 8 x 6 grid");
    for(auto [i,strength]:plan.strengths)wall.strength(i,strength);
    out.bonds.assign(wall.bonds().begin(),wall.bonds().end());
    std::optional<Actor> actor;
    if(plan.actor)actor.emplace(w,plan.actorX);
    Id shot=Id::None;
    const auto launch=[&]{
        Body b;
        b.shape=Shape::sphere(.045f);
        b.mass=1.6f;b.collision=CollisionMode::Continuous;
        b.position=wall.centre(target)-forward*4.f;b.velocity=forward*121.f;
        shot=w.add(b);
    };
    size_t next=0;
    out.frames.reserve(plan.steps);
    const vec3 half=plan.wall.debrisSize()*.5f;
    for(unsigned first=1;first<=plan.steps;){
        if(plan.projectile&&first==plan.shotStep)launch();
        while(next<plan.hits.size()&&plan.hits[next].step==first){
            const auto& hit=plan.hits[next++];
            if(!wall.hit(next,hit.point,hit.impulse))out.missed.push_back(unsigned(next));
        }
        // Commands, actor control and projectile removal are fixed-step boundaries.
        unsigned step=std::min(first+batch-1,plan.steps);
        if(next<plan.hits.size())step=std::min(step,plan.hits[next].step-1);
        const auto boundary=[&](unsigned command){
            if(first<command)step=std::min(step,command-1);
        };
        if(plan.projectile)boundary(plan.shotStep);
        if(shot!=Id::None)step=std::min(step,plan.shotStep+3);
        if(actor){
            if(!plan.riseStep)step=first; // Legacy scripted fixture.
            else{
                boundary(plan.riseStep);
                if(plan.liftStep)for(unsigned delay=0;delay<=152;delay+=4)boundary(plan.liftStep+delay);
            }
            actor->advance(w,wall,out,first);
        }
        w.update(dt*(step-first+1));
        first=step+1;
        if(w.stats().full)throw std::runtime_error("Incomplete contacts in wall trial");
        if(plan.diagnostics)out.diagnostics.insert(out.diagnostics.end(),w.traces().begin(),w.traces().end());
        out.events.insert(out.events.end(),wall.events().begin(),wall.events().end());
        auto& f=out.frames.emplace_back();
        f.step=step;f.anchors=wall.anchors();f.supported=wall.supported();
        auto saved=wall.save();
        f.stats=w.stats();
        f.broken=std::move(saved.broken);
        f.damage=std::move(saved.damage);
        f.members=std::move(saved.members);
        f.pending=std::move(saved.pending);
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
            if(step==plan.shotStep+3){w.remove(shot);shot=Id::None;}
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
        if(a.damage!=b.damage){
            const auto [x,y]=std::ranges::mismatch(a.damage,b.damage);
            const auto id=std::min(x==a.damage.end()?Foundation:x->first,y==b.damage.end()?Foundation:y->first);
            auto value=[&](const auto& d,auto it){return it==d.end()||it->first!=id?"0":std::to_string(it->second);};
            return WallDifference{a.step,expected.bonds.at(id).a,"damage["+std::to_string(id)+"]",
                                  value(a.damage,x),value(b.damage,y)};
        }
        if(a.pending!=b.pending){
            const auto jobs=[](const auto& list){
                std::string s;
                for(const auto& p:list)s+=std::to_string(p.source)+indices(p.bonds);
                return s;
            };
            return WallDifference{a.step,0,"pending",jobs(a.pending),jobs(b.pending)};
        }
        if(a.members.size()!=b.members.size())
            return WallDifference{a.step,0,"members",std::to_string(a.members.size()),std::to_string(b.members.size())};
        for(size_t k=0;k<a.members.size();++k){
            const auto& x=a.members[k];
            const auto& y=b.members[k];
            const auto key="member["+std::to_string(x.tag)+"]";
            if(x.released!=y.released||x.asleep!=y.asleep||x.tag!=y.tag){
                const auto state=[](const auto& m){
                    return std::to_string(m.tag)+(m.released?(m.asleep?" sleeping":" free"):" supported");
                };
                return WallDifference{a.step,0,key,state(x),state(y)};
            }
            if(glm::distance(x.pose.position,y.pose.position)>.001f)
                return WallDifference{a.step,0,key+".position",position(x.pose.position),position(y.pose.position)};
            if(!close(x.pose.rotation,y.pose.rotation))
                return WallDifference{a.step,0,key+".rotation",position(glm::eulerAngles(x.pose.rotation)),position(glm::eulerAngles(y.pose.rotation))};
            if(glm::distance(x.velocity,y.velocity)>.001f)
                return WallDifference{a.step,0,key+".velocity",position(x.velocity),position(y.velocity)};
            if(glm::distance(x.spin,y.spin)>.001f)
                return WallDifference{a.step,0,key+".spin",position(x.spin),position(y.spin)};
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
        const auto describe=[](const RiseStatus& s){
            return std::to_string(int(s.phase))+"/"+std::to_string(int(s.reason))+"/"+std::to_string(s.tag)+
                   "/"+std::to_string(s.limb)+"/"+std::to_string(s.attempts)+"/"+position(s.offset);
        };
        if(a.rise!=b.rise)
            return WallDifference{a.step,target,"actor.rise",describe(a.rise),describe(b.rise)};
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

std::string checkWallScheduling(const WallTrace& reference){
    auto plan=reference.trial;
    plan.diagnostics=false;
    for(int workers:{0,2,4})for(unsigned batch:{1u,4u}){
        plan.workers=workers;
        const auto run=simulate(plan,batch);
        const auto context=" ("+std::to_string(workers)+" workers, batch "+std::to_string(batch)+")";
        if(run.events.size()!=reference.events.size())return "Fracture count differed"+context;
        for(size_t i=0;i<run.events.size();++i){
            const auto& a=reference.events[i];
            const auto& b=run.events[i];
            if(a.step!=b.step||a.broken!=b.broken||a.damaged!=b.damaged||a.detached!=b.detached||
               a.deferred!=b.deferred||a.pending!=b.pending||a.released!=b.released||a.source!=b.source||a.error!=b.error)
                return "Fracture differed at step "+std::to_string(a.step)+context;
        }
        if(run.riseEvents.size()!=reference.riseEvents.size())return "Rise event count differed"+context;
        for(size_t i=0;i<run.riseEvents.size();++i){
            const auto& a=reference.riseEvents[i];
            const auto& b=run.riseEvents[i];
            if(a.step!=b.step||a.status!=b.status)return "Rise differed at step "+std::to_string(a.step)+context;
        }
        // Commands split a long update at their exact fixed step. Compare
        // state at the actual end of each batch and events at every substep.
        WallTrace sampled;
        sampled.bonds=reference.bonds;
        if(batch>1)for(const auto& f:run.frames)sampled.frames.push_back(reference.frames.at(f.step-1));
        if(auto diff=compareWalls(batch==1?reference:sampled,run))
            return "Replay differed at step "+std::to_string(diff->step)+" ("+diff->field+")"+context;
    }
    return {};
}

std::string checkWall(std::string_view name,const WallTrace& trace){
    if(trace.frames.empty()||trace.events.empty())return "No fracture";
    for(const auto& e:trace.events)if(!e.error.empty()&&!e.deferred)return e.error;
    for(const auto& step:trace.diagnostics)for(const auto& c:step.corrections)
        if(c.exceeded)return "Isolated correction exceeded tolerance at step "+std::to_string(step.step);
    const auto& last=trace.frames.back();
    const auto secondary=[](const Fracture& e){return e.source!=Foundation&&e.detached.size()>1;};
    if(name=="fatigue"){
        if(trace.events.size()!=3||trace.events[0].damaged.size()!=4||!trace.events[1].broken.empty()||
           trace.events[2].step!=49||trace.events[2].broken.size()!=4||last.supported!=47)
            return "Expected two subcritical strikes before the opening";
    }else if(name=="room"||name=="pressure"){
        if(trace.frames.size()<210||!trace.knocked||!trace.blocked||!std::ranges::any_of(trace.events,secondary))
            return "Expected a knockdown, a second fracture and a blocked rise";
        if(trace.frames[148].anchors!=2||trace.frames[149].anchors!=1||trace.frames[179].anchors!=0)
            return "The anchors did not fail separately";
        for(const auto& e:trace.events)if(!e.released.empty()&&e.step!=180)return "Early support failure";
        for(const auto& m:trace.frames[179].members)if(!m.released)return "Member left hanging";
        const auto& pinned=trace.frames[trace.blocked-1].rise;
        if(pinned.tag!=7001||pinned.reason!=RiseBlock::Pinned||pinned.limb<0)
            return "Missing beam or limb at first pin";
        if(trace.trial.liftStep){
            if(!trace.cleared||trace.cleared<=trace.trial.liftStep||trace.restarted<trace.cleared||
               !trace.stood||!last.idle)return "Expected relief, a new attempt and a completed rise";
        }else if(trace.cleared||trace.restarted||!last.released||last.rise.tag!=7001)
            return "The actor escaped without moving the beam";
    }else if(name=="budget"){
        if(last.pending.empty()||last.debris.size()!=9||last.stats.bodies!=10||
           !std::ranges::any_of(trace.events,[](const auto& e){return e.deferred&&e.source!=Foundation;}))
            return "Expected a deferred split with its collider intact";
    }else if(name=="cascade"){
        if(!std::ranges::any_of(trace.events,secondary)||last.debris.size()<=9||!last.pending.empty())
            return "Expected the falling panel to split on impact";
    }else if(name=="supports"){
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
        if(name=="determinism")return checkWallScheduling(trace);
    }else return "Unknown wall case";
    return {};
}
} // namespace be::play
