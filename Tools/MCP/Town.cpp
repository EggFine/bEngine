#include "Tools.hpp"
#include "Runtime/Playtest.hpp"
#include "TownStart.hpp"
#include <charconv>

namespace be::mcp {
namespace {
using namespace play;
constexpr std::array kinds={"door","window","storage","prop"};
constexpr std::array actions={"open","close","lock","unlock","break","take","store"};
constexpr std::array areas={"street","entry","room","threshold","stair"};
constexpr std::array intents={"idle","patrol","investigate","pursue","search"};

Json xyz(glm::dvec3 p) { return {p.x,p.y,p.z}; }
glm::dvec3 position(const Json& p) {
    return {p.at(0).get<double>(),p.at(1).get<double>(),p.at(2).get<double>()};
}
Json describe(const Feature& f) {
    return {{"id",std::to_string(f.id)},{"kind",kinds.at(size_t(f.kind))},{"building",std::to_string(f.building)},
            {"floor",f.floor},{"position",xyz(f.center)},{"exterior",f.exterior},{"open",f.state.open},
            {"locked",f.state.locked},{"broken",f.state.broken},{"items",f.state.items}};
}

// Generate the sample tile lazily, then reset by cloning its immutable districts.
struct Fixture {
    std::unique_ptr<Town> layout;
    town::Start spawn;
    std::unique_ptr<Playtest> session;

    Playtest& current() {
        if (!session) throw std::runtime_error("Call town_start first");
        return *session;
    }
    Json status() {
        auto& s=current();
        auto& g=s.npc();
        return {{"tick",s.tick()},{"hand",s.items()},{"variables",s.variables()},
                {"guard",{{"intent",intents.at(size_t(g.intent))},{"position",xyz(g.feet)},{"target",xyz(g.target)}}}};
    }
    Json start(std::string_view script) {
        if (!layout) {
            WorldRuntime world(town::options(true));
            spawn=town::prepare(world);
            auto fresh=std::make_unique<Town>();
            for (auto& [key,d]:world.town().districts()) fresh->publish(d);
            layout=std::move(fresh);
        }
        session=std::make_unique<Playtest>(*layout,spawn.feet,script);
        auto out=status();
        out.update({{"seed",town::seed},{"spawn",xyz(spawn.feet)},{"hz",Clock::Hz},
                    {"entrance",describe(*session->town().find(spawn.door))}});
        return out;
    }
    const Feature& find(const std::string& text) {
        Id id{};
        auto end=text.data()+text.size();
        auto r=std::from_chars(text.data(),end,id);
        if (!id || r.ec!=std::errc{} || r.ptr!=end) throw std::invalid_argument("Expected a decimal feature ID string");
        auto* f=current().town().find(id);
        if (!f) throw std::invalid_argument("Unknown feature ID");
        return *f;
    }
    Json observe(const Json& a) {
        auto out=status();
        if (a.contains("id")) {
            if (a.size()!=1) throw std::invalid_argument("Specify just id or use the paged feature query");
            out["feature"]=describe(find(a.at("id")));
            return out;
        }
        std::vector<const Feature*> list;
        for (auto& [key,d]:current().town().districts()) for (auto& f:d->features)
            if (!a.contains("kind") || a.at("kind")==kinds.at(size_t(f.kind))) list.push_back(&f);
        std::ranges::sort(list,[&](auto* l,auto* r) {
            auto left=glm::distance(spawn.feet,l->center),right=glm::distance(spawn.feet,r->center);
            return left==right?l->id<r->id:left<right;
        });
        auto first=a.value("offset",0u);
        auto last=std::min(list.size(),size_t(first+a.value("limit",12u)));
        Json features=Json::array();
        for (size_t i=first;i<last;++i) features.push_back(describe(*list[i]));
        out.update({{"total",list.size()},{"features",features}});
        return out;
    }
    Json advance(unsigned ticks) {
        PlaytestReport report;
        try {
            report=current().advance(ticks);
        } catch (const std::exception& e) {
            session.reset();
            throw std::runtime_error(std::string("Playtest stopped. Call town_start to reset. ")+e.what());
        }
        auto out=status();
        Json signals=Json::array();
        for (auto& entry:report.signals)
            signals.push_back({{"tick",entry.tick},{"name",entry.signal.name},{"value",entry.signal.value}});
        out.update({{"signals",signals},{"truncated",report.truncated},{"sounds",report.sounds},{"pathRequests",report.paths}});
        return out;
    }
};
} // namespace

void addTownTools(Catalog& tools,Project& project) {
    auto fixture=std::make_shared<Fixture>();
    auto id=string(20,"Feature ID as a decimal string, never round to a floating point number");
    auto vec=array(number(-1e6,1e6),3,3);
    auto kind=string(12);
    kind["enum"]=kinds;
    auto action=string(12);
    action["enum"]=actions;
    add(tools,"town_start","Reset an isolated one-tile town with one guard, optionally using a project script. "
        "No connection to a running game or saves.",Access::Simulate,object({{"script",path(".be")}}),
        [fixture,&project](const Json& a) {
            if (!a.contains("script")) return fixture->start({});
            auto d=project.read(a.at("script"),".be");
            if (d.bytes.empty()) throw std::invalid_argument("Empty script");
            auto out=fixture->start(d.bytes);
            out["scriptRevision"]=d.revision;
            return out;
        });
    add(tools,"town_observe","Inspect the guard, hand and script state. Select a feature by id or page by kind, nearest to spawn first.",
        Access::Read,object({{"id",id},{"kind",kind},{"offset",integer(0,1000000)},{"limit",integer(1,64)}}),
        [fixture](const Json& a){return fixture->observe(a);});
    add(tools,"town_route","Plan from spawn or from a specified world position. openDoors allows unlocked gates (default true).",
        Access::Read,object({{"from",vec},{"to",vec},{"openDoors",flag()}},{"to"}),[fixture](const Json& a) {
            auto from=a.contains("from")?position(a.at("from")):fixture->spawn.feet;
            auto route=fixture->current().route(from,position(a.at("to")),a.value("openDoors",true));
            Json steps=Json::array();
            for (auto& s:route.steps) {
                if (steps.size()>=256) break;
                steps.push_back({{"position",xyz(s.position)},{"area",areas.at(size_t(s.area))},{"gate",std::to_string(s.gate)}});
            }
            return Json{{"reachable",bool(route)},{"metres",route.length},{"steps",steps},{"truncated",steps.size()<route.steps.size()}};
        });
    add(tools,"town_act","Try an action directly on a feature without a distance check. Advance one tick even if rejected.",
        Access::Simulate,object({{"id",id},{"action",action}},{"id","action"}),[fixture](const Json& a) {
            auto& f=fixture->find(a.at("id"));
            auto which=std::ranges::find(actions,a.at("action").get<std::string>());
            bool ok=fixture->current().act(f.id,Action(which-actions.begin()));
            auto out=fixture->advance(1);
            out.update({{"accepted",ok},{"feature",describe(f)}});
            return out;
        });
    add(tools,"town_step","Advance the in-memory guard and scripts at 30 Hz. Report sounds, signals and path requests.",
        Access::Simulate,object({{"ticks",integer(1,300)}},{"ticks"}),
        [fixture](const Json& a){return fixture->advance(a.at("ticks"));});
}
} // namespace be::mcp
