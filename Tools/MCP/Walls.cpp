#include "Tools.hpp"
#include "Preview.hpp"
#include "TownStart.hpp"
#include "WallView.hpp"
#include <algorithm>

namespace be::mcp {
namespace {
using namespace play;
using namespace physics;
Json xyz(glm::vec3 p){return {p.x,p.y,p.z};}
glm::vec3 vector(const Json& v){return {v[0].get<float>(),v[1].get<float>(),v[2].get<float>()};}
std::string name(WallKey k){
    return std::to_string(k.building)+"/"+std::to_string(k.floor)+"/"+std::to_string(k.source);
}
Json rotation(glm::quat q){return {q.x,q.y,q.z,q.w};}
Json body(physics::Id id){return id==physics::Id::None?Json(nullptr):Json(uint32_t(id));}
Json rise(const RiseStatus& s){
    constexpr const char* phases[]{"none","waiting","rolling","bracing","rising","standing"};
    constexpr const char* reasons[]{"none","pinned","clearance","footing","handhold","impact","unsettled"};
    return {{"phase",phases[int(s.phase)]},{"reason",reasons[int(s.reason)]},{"blocker",body(s.blocker)},
            {"tag",std::to_string(s.tag)},{"limb",s.limb},{"offset",xyz(s.offset)},{"attempts",s.attempts}};
}
Json factors(uint32_t flags){
    constexpr const char* bits[]{"otherContact","joint","held","driven","limb","external","gravity","damping","friction","unresolved"};
    auto out=Json::array();
    for(unsigned i=0;i<std::size(bits);++i)if(flags&(1u<<i))out.push_back(bits[i]);
    return out;
}
Json diagnostics(const StepTrace& s){
    auto vec=[](glm::dvec3 v){return Json{v.x,v.y,v.z};};
    Json out={{"step",s.step},{"energyJ",{{"before",s.before},{"solved",s.solved},{"after",s.after}}},
              {"momentumBefore",vec(s.momentumBefore)},{"momentumAfter",vec(s.momentumAfter)},{"contactOverflow",s.full}};
    for(auto key:{"bodies","contacts","corrections","external","joints","fractures"})out[key]=Json::array();
    for(const auto& b:s.bodies){
        out["bodies"].push_back({{"id",body(b.id)},{"tag",std::to_string(b.tag)},{"massKg",b.mass},
            {"before",xyz(b.velocityBefore)},{"solved",xyz(b.velocitySolved)},{"after",xyz(b.velocityAfter)},
            {"spinBefore",xyz(b.spinBefore)},{"spinSolved",xyz(b.spinSolved)},{"spinAfter",xyz(b.spinAfter)},
            {"forceN",xyz(b.force)},{"torqueNm",xyz(b.torque)},{"steeringNs",xyz(b.steering)},{"estimatedGravityNs",xyz(b.gravity)},{"netImpulseNs",xyz(b.netImpulse)},
            {"energyJ",{b.before,b.solved,b.after}},{"factors",factors(b.factors)},{"created",b.created},{"removed",b.removed}});
    }
    for(const auto& c:s.contacts){
        out["contacts"].push_back({{"a",body(c.a)},{"b",body(c.b)},{"point",xyz(c.point)},{"normal",xyz(c.normal)},
            {"beforeA",xyz(c.beforeA)},{"beforeB",xyz(c.beforeB)},{"afterA",xyz(c.afterA)},{"afterB",xyz(c.afterB)},
            {"speed",c.speed},{"estimatedNs",c.impulse},{"reported",c.reported},{"factors",factors(c.factors)}});
    }
    for(const auto& c:s.corrections){
        out["corrections"].push_back({{"striker",body(c.striker)},{"released",body(c.released)},{"point",xyz(c.point)},
            {"normal",xyz(c.normal)},{"estimatedNs",c.estimated},{"returnedNs",c.returned},{"transferredNs",c.transferred},
            {"beforeJ",c.before},{"afterJ",c.after},{"momentumError",c.momentumError},{"factors",factors(c.factors)},
            {"isolated",c.isolated},{"exceeded",c.exceeded}});
    }
    for(const auto& e:s.external)
        out["external"].push_back({{"body",body(e.body)},{"point",xyz(e.point)},{"impulseNs",xyz(e.impulse)},
                                   {"workJ",e.work},{"prior",e.prior}});
    for(const auto& j:s.joints)
        out["joints"].push_back({{"joint",uint32_t(j.joint)},{"body",body(j.body)},{"to",body(j.to)},
            {"impulseNs",xyz(j.impulse)},{"swingNms",{j.swing.x,j.swing.y}},{"limit",j.limit},
            {"motor",j.motor},{"locked",j.locked},{"active",j.active}});
    for(const auto& f:s.fractures){
        auto released=Json::array();
        for(auto tag:f.released)released.push_back(std::to_string(tag));
        out["fractures"].push_back({{"wall",name({f.building,f.floor,f.source})},{"broken",f.broken},{"damaged",f.damaged},
            {"sourceCell",f.sourceCell==Foundation?Json(nullptr):Json(f.sourceCell)},{"detached",f.detached},
            {"pending",f.pending},{"failed",f.failed},{"deferred",f.deferred},{"released",released}});
    }
    return out;
}
Json performance(const WallTrace& t,unsigned step){
    std::vector<float> times;
    unsigned peak=0,overflows=0;
    Json failure=nullptr;
    for(unsigned i=0;i<step;++i){
        const auto& s=t.frames[i].stats;
        times.push_back(s.milliseconds);
        peak=std::max(peak,s.awake);
        if(s.full)++overflows;
        if(!t.diagnostics.empty()&&failure.is_null())for(const auto& c:t.diagnostics[i].corrections)if(c.exceeded){
            failure={{"step",i+1},{"striker",body(c.striker)},{"released",body(c.released)}};
            break;
        }
    }
    std::ranges::sort(times);
    auto percentile=[&](unsigned p){return times[(p*step+99)/100-1];};
    return {{"samples",step},{"medianMs",percentile(50)},{"p95Ms",percentile(95)},{"p99Ms",percentile(99)},
            {"peakAwake",peak},{"overflowSteps",overflows},{"traced",!t.diagnostics.empty()},{"firstViolation",failure}};
}

Json describe(const WallSpec& s){
    constexpr const char* presets[]{"classic","brick","wood"};
    return {{"wall",name(s.key)},{"building",std::to_string(s.key.building)},{"floor",s.key.floor},
            {"source",s.key.source},{"size",xyz(s.size)},{"columns",s.columns},{"rows",s.rows},
            {"strength",s.strength},{"anchorStrength",s.anchorStrength},{"material",presets[int(s.material)]},
            {"density",s.density},{"secondary",s.secondary},{"splitsPerStep",s.splitsPerStep},{"maxDebris",s.maxDebris},
            {"fatigue",{{"onset",s.fatigue.onset},{"rate",s.fatigue.rate},{"exponent",s.fatigue.exponent}}}};
}
std::string image(const WallTrace& trace,unsigned step){
    constexpr int width=800,height=450;
    auto rgba=drawWall(trace,step,{width,height});
    std::vector<uint32_t> pixels(width*height);
    for(size_t i=0;i<pixels.size();++i){
        const auto* p=&rgba[4*i];
        pixels[i]=0xff000000u | uint32_t(p[0])<<16 | uint32_t(p[1])<<8 | p[2];
    }
    return encodePng(pixels,width,height);
}
Json observation(const WallTrace& t,unsigned step,bool detail){
    if(!step||step>t.frames.size())throw std::invalid_argument("Step outside recorded trial");
    const auto& f=t.frames[step-1];
    auto out=describe(t.trial.wall);
    out.update({{"step",step},{"steps",t.frames.size()},{"hz",60},{"anchors",f.anchors},{"supported",f.supported},
                {"broken",f.broken},{"missed",Json::array()},{"events",Json::array()},{"groups",Json::array()}});
    out["damage"]=Json::array();
    for(auto [id,value]:f.damage)out["damage"].push_back({{"bond",id},{"fraction",value}});
    out["pending"]=Json::array();
    for(const auto& p:f.pending)out["pending"].push_back({{"sourceCell",p.source},{"bonds",p.bonds}});
    out["performance"]=performance(t,step);
    out["stats"]={{"bodies",f.stats.bodies},{"awake",f.stats.awake},{"ms",f.stats.milliseconds}};
    if(detail&&!t.diagnostics.empty())out["diagnostics"]=diagnostics(t.diagnostics.at(step-1));
    out["members"]=Json::array();
    for(size_t i=0;i<f.members.size();++i){
        const auto& m=f.members[i];
        const auto& spec=t.trial.wall.members[i];
        auto parents=Json::array();
        for(auto j:spec.parents)parents.push_back(std::to_string(f.members[j].tag));
        out["members"].push_back({{"tag",std::to_string(m.tag)},{"kind",spec.kind==MemberKind::Beam?"beam":"slab"},
            {"massKg",spec.mass},{"cells",spec.cells},{"parents",parents},{"released",m.released},{"sleeping",m.asleep},
            {"position",xyz(m.pose.position)},{"rotation",rotation(m.pose.rotation)},{"velocity",xyz(m.velocity)},{"spin",xyz(m.spin)}});
    }
    for(auto id:t.missed)if(t.trial.hits[id-1].step<=step)out["missed"].push_back(id);
    for(const auto& e:t.events)if(e.step<=step){
        auto members=Json::array();
        for(auto tag:e.released)members.push_back(std::to_string(tag));
        if(!e.broken.empty()&&!out.contains("firstFailure"))
            out["firstFailure"]={{"step",e.step},{"bonds",e.broken},{"bond",e.broken.front()}};
        out["events"].push_back({{"step",e.step},{"broken",e.broken},{"damaged",e.damaged},{"released",members},
                                 {"sourceCell",e.source==Foundation?Json(nullptr):Json(e.source)},
                                 {"pending",e.pending},{"deferred",e.deferred},{"detached",e.detached},{"anchors",e.anchors},
                                 {"supported",e.supported},{"merged",e.merged},{"error",e.error}});
    }
    for(size_t k=0;k<f.debris.size();++k){
        const auto& d=f.debris[k];
        out["groups"].push_back({{"cells",d.cells},{"position",xyz(d.pose.position)},{"velocity",xyz(d.velocity)},
                                 {"spin",xyz(d.spin)},{"rotation",rotation(d.pose.rotation)},{"grounded",bool(f.grounded[k])},{"sleeping",d.asleep}});
    }
    if(!f.actor.empty()){
        const auto occurred=[&](unsigned at){return at<=step?at:0;};
        out["actor"]={{"knocked",occurred(t.knocked)},{"blocked",occurred(t.blocked)},{"restarted",occurred(t.restarted)},
                      {"stood",occurred(t.stood)},{"released",f.released},{"resting",f.resting},
                      {"recovering",f.rising},{"standing",f.idle}};
        out["actor"]["cleared"]=occurred(t.cleared);
        out["actor"]["rise"]=rise(f.rise);
        out["actor"]["events"]=Json::array();
        for(const auto& e:t.riseEvents)if(e.step<=step){
            auto state=rise(e.status);
            state["step"]=e.step;
            out["actor"]["events"].push_back(std::move(state));
        }
        if(f.beam)out["actor"]["headroom"]=f.beam->y-.11f;
    }
    if(detail){
        std::vector<float> damage(t.bonds.size());
        for(auto [id,value]:f.damage)damage[id]=value;
        for(auto id:f.broken)damage[id]=1;
        out["bonds"]=Json::array();
        for(size_t i=0;i<t.bonds.size();++i){
            const auto& b=t.bonds[i];
            out["bonds"].push_back({{"id",i},{"a",b.a},{"b",b.b==Foundation?Json(nullptr):Json(b.b)},
                                     {"strength",b.strength},{"damage",damage[i]},{"broken",std::ranges::binary_search(f.broken,uint16_t(i))}});
        }
        out["cells"]=Json::array();
        for(const auto& p:f.pieces)
            out["cells"].push_back({{"cell",p.cell},{"body",body(p.body)},{"rotation",rotation(p.pose.rotation)},{"position",xyz(p.pose.position)},{"attached",p.attached}});
    }
    return out;
}
struct Walls {
    std::map<std::string,WallSpec> partitions;
    std::optional<WallTrace> last;
    Json input;
    void prepare(){
        if(!partitions.empty())return;
        auto options=town::options(true);
        options.partitionsPerTile=12;
        WorldRuntime world(options);
        town::prepare(world);
        for(auto key:world.walls())partitions.emplace(name(key),world.wall(key)->spec());
    }
    const WallTrace& current() const{
        if(!last)throw std::logic_error("Call wall_run or wall_test first");
        return *last;
    }
    Json list(){
        prepare();
        Json rows=Json::array({describe(wallCase("impact").wall)});
        for(const auto& [_,s]:partitions)rows.push_back(describe(s));
        return {{"walls",rows},{"seed",town::seed},{"coordinates","wall-local metres, bottom centre, +X right, +Y up, +Z out"}};
    }
    void configure(WallTrial& trial,const Json& args) const{
        if(args.contains("material")){
            const auto type=args.at("material").get<std::string>();
            trial.wall.preset(type=="wood"?WallMaterial::Wood:type=="brick"?WallMaterial::Brick:WallMaterial::Classic);
        }
        trial.wall.secondary=args.value("secondary",trial.wall.secondary);
        trial.wall.maxDebris=args.value("maxDebris",trial.wall.maxDebris);
        trial.wall.splitsPerStep=args.value("splitsPerStep",trial.wall.splitsPerStep);
        trial.workers=args.value("workers",trial.workers);
        trial.diagnostics=args.value("diagnostics",trial.diagnostics);
        if(args.contains("liftStep")||args.contains("actorX")){
            if(!trial.riseStep)throw std::invalid_argument("Lift and actor inputs require room or pressure");
            trial.liftStep=args.value("liftStep",trial.liftStep);
            trial.actorX=args.value("actorX",trial.actorX);
        }
        if(args.contains("override")){
            const auto& o=args.at("override");
            trial.strengths.emplace_back(o.at("bond").get<uint16_t>(),o.at("strength").get<float>());
        }
    }
    Result run(const Json& a,bool builtin){
        WallTrial plan;
        if(builtin)plan=wallCase(a.at("case").get<std::string>());
        else{
            plan.wall.key={1,0,0};
            const auto id=a.at("wall").get<std::string>();
            if(id!=name(plan.wall.key)){
                prepare();
                const auto it=partitions.find(id);
                if(it==partitions.end())throw std::invalid_argument("Unknown partition. Use wall_list");
                plan.wall=it->second;
            }
            plan.steps=a.at("steps");
            for(const auto& h:a.at("hits")){
                const auto step=h.at("step").get<unsigned>();
                if(!plan.hits.empty()&&step<plan.hits.back().step)throw std::invalid_argument("Hits must be in step order");
                plan.hits.push_back({step,vector(h.at("point")),vector(h.at("impulse"))});
            }
        }
        configure(plan,a);
        auto trace=runWall(plan);
        auto out=observation(trace,plan.steps,false);
        if(builtin){
            const auto which=a.at("case").get<std::string>();
            const auto reason=checkWall(which,trace);
            out.update({{"case",which},{"passed",reason.empty()},{"reason",reason}});
        }
        auto png=a.value("preview",false)?image(trace,plan.steps):std::string{};
        input={{"tool",builtin?"wall_test":"wall_run"},{"arguments",a}};
        out["reproduce"]=input;
        last=std::move(trace);
        return {std::move(out),std::move(png)};
    }
    Json replay(const Json& a) const{
        const auto& ref=current();
        auto trial=ref.trial;
        configure(trial,a);
        auto result=runWall(trial);
        auto diff=compareWalls(ref,result);
        Json out={{"wall",name(trial.wall.key)},{"matched",!diff},{"steps",trial.steps},{"workers",trial.workers}};
        out["reproduce"]=Json::array({input,{{"tool","wall_replay"},{"arguments",a}}});
        out["performance"]=performance(result,trial.steps);
        if(diff)out["difference"]={{"step",diff->step},{"cell",diff->cell},{"field",diff->field},
                                    {"expected",diff->expected},{"actual",diff->actual}};
        return out;
    }
};
} // namespace

void addWallTools(Catalog& tools){
    auto lab=std::make_shared<Walls>();
    auto mode=string(16);
    mode["enum"]={"impact","supports","knockdown","determinism","fatigue","cascade","budget","pressure","room"};
    auto material=string(10);
    material["enum"]={"classic","brick","wood"};
    const auto edit=object({{"bond",integer(0,83)},{"strength",number(.001,100000)}},{"bond","strength"});
    const Json options={{"workers",integer(0,4)},{"override",edit},{"diagnostics",flag()},{"material",material},
                        {"secondary",flag()},{"maxDebris",integer(1,64)},{"splitsPerStep",integer(1,48)}};
    auto cases=options;
    cases["liftStep"]=integer(0,600);
    cases["actorX"]=number(-1,1);
    const auto hit=object({{"step",integer(1,600)},{"point",array(number(-100,100),3,3)},
                           {"impulse",array(number(-5000,5000),3,3)}},{"step","point","impulse"});
    auto custom=options;
    custom.update({{"wall",string(56)},{"steps",integer(1,600)},{"hits",array(hit,64)},{"preview",flag()}});
    add(tools,"wall_list","List the 8 x 6 lab wall and actual partitions extracted from the sample town. Local metres.",
        Access::Read,object({}),[lab](const Json&){return lab->list();});
    add(tools,"wall_run","Simulate a selected partition alone at 60 Hz. Ordered hits use 1-based steps, local points and impulse vectors in Ns. Replaces the last wall trace.",
        Access::Simulate,object(custom,{"wall","steps","hits"}),
        [lab](const Json& a){return lab->run(a,false);});
    auto test=cases;
    test.update({{"case",mode},{"preview",flag()}});
    add(tools,"wall_test","Record a 60 Hz regression case. Room includes a beam rescue, pressure leaves it pinned. Set diagnostics to capture solver steps. liftStep 0 disables the grab.",
        Access::Simulate,object(test,{"case"}),
        [lab](const Json& a){return lab->run(a,true);});
    add(tools,"wall_observe","Read a recorded step, cells, bonds and optional PNG without advancing time. A null endpoint is an anchor.",
        Access::Read,object({{"step",integer(1,600)},{"preview",flag()}}),[lab](const Json& a){
            const auto& t=lab->current();
            const auto step=a.value("step",t.trial.steps);
            auto out=observation(t,step,true);
            out["reproduce"]=lab->input;
            return Result(std::move(out),a.value("preview",false)?image(t,step):std::string{});
        });
    add(tools,"wall_replay","Repeat the last run with optional worker count or one changed bond. Report the first divergence, preserving the original.",
        Access::Read,object(cases),[lab](const Json& a){return lab->replay(a);});
}
} // namespace be::mcp
