#include "Player.hpp"
#include <condition_variable>
#include <future>
#include <thread>

namespace be::mcp {
namespace {
using player::Session;

struct Lab {
    std::unique_ptr<Session> session;
    Json lastTest;

    Session& current() {
        if (!session) throw std::logic_error("Call player_start or player_test first");
        return *session;
    }

    Result call(Project& project,const std::string& name,const Json& a) {
        if (name=="player_start" || name=="player_test" || name=="player_retest") {
            if (name=="player_retest" && lastTest.is_null()) throw std::logic_error("No previous player_test");
            auto& recipe=name=="player_retest"?lastTest:a;
            if (recipe.contains("steps")) for (auto& step:recipe.at("steps")) player::checkCommand(step);
            Document script;
            if (recipe.contains("script")) script=project.read(recipe.at("script"),".be");
            auto next=std::make_unique<Session>(std::move(script));
            session=std::move(next);
            if (name=="player_start") {
                session->clock(a.value("live",false));
                return session->observe();
            }
            if (name=="player_test") lastTest=a;
            auto report=session->test(recipe.at("steps"));
            bool image=!report.at("passed").get<bool>() && recipe.value("failureImage",true);
            return {std::move(report),image?session->capture():std::string{}};
        }
        auto& s=current();
        if (name=="player_observe") return {s.observe(),a.value("image",true)?s.capture():std::string{}};
        if (name=="player_trace") return s.trace(a.value("offset",0u),a.value("limit",32u));
        if (name=="player_replay") return s.replay();
        if (name=="player_clock") {
            s.clock(a.at("live").get<bool>());
            return s.observe();
        }
        auto result=s.execute({{name=="player_input"?"input":"goal",a}});
        result["state"]=s.observe();
        return result;
    }
};

// The owner thread pumps the live clock even while the MCP transport blocks
// on stdin. Requests are serialized; no world pointer crosses the boundary.
class Host {
    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::packaged_task<Result(Lab&)> pending_;
    std::jthread worker_;
    void pump(std::stop_token stop) {
        Lab lab;
        std::unique_lock lock(mutex_);
        while (!stop.stop_requested()) {
            auto available=[&]{return pending_.valid();};
            if (lab.session && lab.session->live)
                wake_.wait_until(lock,stop,lab.session->next,available);
            else wake_.wait(lock,stop,available);
            if (stop.stop_requested()) break;
            auto task=std::move(pending_);
            lock.unlock();
            if (task.valid()) task(lab);
            else {
                // advance records faults and pauses. The next observation
                // exposes the failure without breaking JSON-RPC framing.
                try { lab.session->advance(lab.session->pilot->idle()); }
                catch (const std::exception&) { lab.session->live=false; }
            }
            lock.lock();
        }
    }
public:
    Result invoke(Project& project,const std::string& name,const Json& args) {
        std::unique_lock lock(mutex_);
        if (!worker_.joinable()) worker_=std::jthread([this](std::stop_token stop){pump(stop);});
        pending_=std::packaged_task<Result(Lab&)>([&](Lab& lab){return lab.call(project,name,args);});
        auto result=pending_.get_future();
        lock.unlock();
        wake_.notify_one();
        return result.get();
    }
};
} // namespace

void addPlayerTools(Catalog& tools,Project& project) {
    auto host=std::make_shared<Host>();
    auto tool=[&](std::string name,std::string description,Json schema,Access access=Access::Simulate) {
        add(tools,name,description,access,std::move(schema),[host,&project,name](const Json& a){
            return host->invoke(project,name,a);
        });
    };
    auto id=string(20,"Nonzero decimal feature ID, kept as a string");
    auto action=string(12);
    action["enum"]=player::actions;
    auto kind=string(12);
    kind["enum"]=player::objectives;
    auto input=object({{"ticks",integer(1,150)},{"move",array(number(-1,1),2,2)},
                       {"yaw",number(-180,180)},{"pitch",number(-89,89)},
                       {"sprint",flag()},{"jump",flag()},{"crouch",flag()},
                       {"action",action},{"expectedId",id}});
    auto goal=object({{"kind",kind},{"id",id},{"ticks",integer(1,600)}},{"kind"});
    auto variable=object({{"name",string(64)},{"value",number(-1e12,1e12)}},{"name","value"});
    auto expect=object({{"hand",integer(0,99)},{"grounded",flag()},{"outcome",string(48)},
                        {"variables",array(variable,32)},{"minDisplacement",number(0,100)},{"signal",string(64)}});
    auto step=object({{"input",input},{"goal",goal},{"expect",expect}});
    tool("player_start","Start a fresh first-person game in the test tile. Optional .be script. "
         "Default paused, live true ticks at 30 Hz. Replaces the previous player session.",
         object({{"script",path(".be")},{"live",flag()}}));
    tool("player_observe","First-person CPU image, visible objects, crosshair target within 3 m, pose and inventory. "
         "Image defaults to true.",object({{"image",flag()}}),Access::Read);
    tool("player_clock","Resume real time or pause. Live idle ticks brake without repeating input. "
         "Paused sessions advance only on explicit actions.",object({{"live",flag()}},{"live"}));
    tool("player_input","Drive for ticks (default 1). move is [right,forward]. Absolute yaw/pitch in degrees, "
         "yaw 0 faces -Z. Jump once at start, act on the crosshair at the end. expectedId prevents wrong-target actions.",input);
    tool("player_goal","Approach a feature, enter a doorway or collect from storage through player controls. "
         "Defaults to a visible target or nearest mapped storage. Tick budget defaults to 300. Inspect outcome.",goal);
    tool("player_trace","Read the input recording and observed results. Zero-based offset, first frame tick 1.",
         object({{"offset",integer(0,3600)},{"limit",integer(1,100)}}),Access::Read);
    tool("player_replay","Replay all recorded inputs and original script in a fresh game. Report first divergence. "
         "Requires a paused session and leaves it intact.",object({}),Access::Read);
    tool("player_test","Run steps in a fresh paused game, stopping with a report and optional image on first failed "
         "expectation. Each step has input or goal and/or expect. Actions must succeed unless expect.outcome says otherwise.",
         object({{"script",path(".be")},{"steps",array(step,32,1)},{"failureImage",flag()}},{"steps"}));
    tool("player_retest","Run the last test again from spawn with the latest script on disk. Replaces the active game.",object({}));
}
} // namespace be::mcp
