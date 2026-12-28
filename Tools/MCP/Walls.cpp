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
Json describe(const WallSpec& s){
    return {{"wall",name(s.key)},{"building",std::to_string(s.key.building)},{"floor",s.key.floor},
            {"source",s.key.source},{"size",xyz(s.size)},{"columns",s.columns},{"rows",s.rows},
            {"strength",s.strength},{"anchorStrength",s.anchorStrength}};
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
    for(auto id:t.missed)if(t.trial.hits[id-1].step<=step)out["missed"].push_back(id);
    for(const auto& e:t.events)if(e.step<=step){
        out["events"].push_back({{"step",e.step},{"broken",e.broken},{"detached",e.detached},{"anchors",e.anchors},
                                 {"supported",e.supported},{"merged",e.merged},{"error",e.error}});
    }
    for(size_t k=0;k<f.debris.size();++k){
        const auto& d=f.debris[k];
        out["groups"].push_back({{"cells",d.cells},{"position",xyz(d.pose.position)},{"velocity",xyz(d.velocity)},
                                 {"grounded",bool(f.grounded[k])},{"sleeping",d.asleep}});
    }
    if(!f.actor.empty()){
        const auto occurred=[&](unsigned at){return at<=step?at:0;};
        out["actor"]={{"knocked",occurred(t.knocked)},{"blocked",occurred(t.blocked)},{"restarted",occurred(t.restarted)},
                      {"stood",occurred(t.stood)},{"released",f.released},{"resting",f.resting},
                      {"recovering",f.rising},{"standing",f.idle}};
        if(f.beam)out["actor"]["headroom"]=f.beam->y-.11f;
    }
    if(detail){
        out["bonds"]=Json::array();
        for(size_t i=0;i<t.bonds.size();++i){
            const auto& b=t.bonds[i];
            out["bonds"].push_back({{"id",i},{"a",b.a},{"b",b.b==Foundation?Json(nullptr):Json(b.b)},
                                     {"strength",b.strength},{"broken",std::ranges::binary_search(f.broken,uint16_t(i))}});
        }
        out["cells"]=Json::array();
        for(const auto& p:f.pieces)
            out["cells"].push_back({{"cell",p.cell},{"position",xyz(p.pose.position)},{"attached",p.attached}});
    }
    return out;
}
struct Walls {
    std::map<std::string,WallSpec> partitions;
    std::optional<WallTrace> last;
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
    void overrideBond(WallTrial& trial,const Json& args) const{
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
            overrideBond(plan,a);
        }
        auto trace=runWall(plan);
        auto out=observation(trace,plan.steps,false);
        if(builtin){
            const auto which=a.at("case").get<std::string>();
            const auto reason=checkWall(which,trace);
            out.update({{"case",which},{"passed",reason.empty()},{"reason",reason}});
        }
        auto png=a.value("preview",false)?image(trace,plan.steps):std::string{};
        last=std::move(trace);
        return {std::move(out),std::move(png)};
    }
    Json replay(const Json& a) const{
        const auto& ref=current();
        auto trial=ref.trial;
        trial.workers=a.value("workers",trial.workers);
        overrideBond(trial,a);
        auto result=runWall(trial);
        auto diff=compareWalls(ref,result);
        Json out={{"wall",name(trial.wall.key)},{"matched",!diff},{"steps",trial.steps},{"workers",trial.workers}};
        if(diff)out["difference"]={{"step",diff->step},{"cell",diff->cell},{"field",diff->field},
                                    {"expected",diff->expected},{"actual",diff->actual}};
        return out;
    }
};
} // namespace

void addWallTools(Catalog& tools){
    auto lab=std::make_shared<Walls>();
    auto mode=string(16);
    mode["enum"]={"impact","supports","knockdown","determinism"};
    const auto edit=object({{"bond",integer(0,83)},{"strength",number(.001,100000)}},{"bond","strength"});
    const auto hit=object({{"step",integer(1,600)},{"point",array(number(-100,100),3,3)},
                           {"impulse",array(number(-5000,5000),3,3)}},{"step","point","impulse"});
    add(tools,"wall_list","List the 8 x 6 lab wall and actual partitions extracted from the sample town. Local metres.",
        Access::Read,object({}),[lab](const Json&){return lab->list();});
    add(tools,"wall_run","Simulate a selected partition alone at 60 Hz. Ordered hits use 1-based steps, local points and impulse vectors in Ns. Replaces the last wall trace.",
        Access::Simulate,object({{"wall",string(56)},{"steps",integer(1,600)},{"hits",array(hit,64)},
                                {"override",edit},{"preview",flag()}},{"wall","steps","hits"}),
        [lab](const Json& a){return lab->run(a,false);});
    add(tools,"wall_test","Run and record an isolated regression case. Inspect passed, events, groups and actor milestones.",
        Access::Simulate,object({{"case",mode},{"preview",flag()}},{"case"}),
        [lab](const Json& a){return lab->run(a,true);});
    add(tools,"wall_observe","Read a recorded step, cells, bonds and optional PNG without advancing time. A null endpoint is an anchor.",
        Access::Read,object({{"step",integer(1,600)},{"preview",flag()}}),[lab](const Json& a){
            const auto& t=lab->current();
            const auto step=a.value("step",t.trial.steps);
            auto out=observation(t,step,true);
            return Result(std::move(out),a.value("preview",false)?image(t,step):std::string{});
        });
    add(tools,"wall_replay","Repeat the last run with optional worker count or one changed bond. Report the first divergence, preserving the original.",
        Access::Read,object({{"workers",integer(0,4)},{"override",edit}}),[lab](const Json& a){return lab->replay(a);});
}
} // namespace be::mcp
