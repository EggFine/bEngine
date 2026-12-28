#include "Player.hpp"
#include "PlayerStart.hpp"
#include <charconv>
#include <cmath>

namespace be::mcp::player {
Id parseId(const Json& value) {
    const auto& text=value.get_ref<const std::string&>();
    Id id=0;
    const auto end=text.data()+text.size();
    auto r=std::from_chars(text.data(),end,id);
    if (!id || r.ec!=std::errc{} || r.ptr!=end) throw std::invalid_argument("Expected a nonzero decimal feature ID");
    return id;
}

Session::Session(Document source):script(std::move(source)) {
    if (!script.path.empty()) logic.compile(script.bytes);
    world=std::make_unique<WorldRuntime>(view.configure(town::options(true)),&view);
    spawnHeight=town::approach(*world).feet.y;
    pilot=std::make_unique<PlayerControl>(*world,logic,hand,world->motor().state().facing);
    tape.reserve(limit);
}

void Session::clock(bool run) {
    if (run && (!fault.empty() || tape.size()>=limit)) throw std::runtime_error("Restart with player_start");
    live=run;
    next=Wall::now()+interval;
}

PlayerFrame Session::advance(Controls c) {
    if (!fault.empty()) throw std::runtime_error(fault);
    if (tape.size()>=limit) throw std::runtime_error("Session tick limit. Call player_start.");
    try {
        if (live) std::this_thread::sleep_until(next);
        auto frame=pilot->step(c);
        if (!std::isfinite(glm::length(pilot->feet())) || worldChunk(pilot->feet())!=worldChunk(town::center) ||
            std::abs(pilot->feet().y-spawnHeight)>40) throw std::runtime_error("Left the player test area");
        town::settle(*world);
        signalCount+=frame.signals.size();
        if (signalCount>4096) throw std::runtime_error("Session signal budget exceeded");
        tape.push_back({c,frame,pilot->feet(),hand.count,pilot->motion().grounded});
        if (tape.size()==limit) live=false;
        if (live) next=std::max(next+interval,Wall::now());
        return frame;
    } catch (const std::exception& e) {
        live=false;
        fault="Stopped at tick "+std::to_string(tape.size()+1)+". "+e.what();
        throw std::runtime_error(fault);
    }
}

Json Session::observe() const {
    Json seen=Json::array();
    for (const auto& item:pilot->visible()) {
        auto& f=item.feature;
        Json info={{"id",std::to_string(f.id)},{"kind",kinds.at(size_t(f.kind))},{"center",xyz(f.center)},
                   {"distance",item.distance},{"inReach",item.inReach},{"open",f.state.open},{"broken",f.state.broken}};
        if (f.kind==Kind::Storage && f.state.open) info["items"]=f.state.items;
        seen.push_back(std::move(info));
        if (seen.size()==24) break;
    }
    Json target=nullptr;
    if (auto id=pilot->target()) target=std::to_string(*id);
    Json state={{"tick",tape.size()},{"hz",Clock::Hz},{"remaining",limit-tape.size()},{"live",live},
                {"feet",xyz(pilot->feet())},{"eye",xyz(pilot->eye())},{"velocity",xyz(pilot->motion().velocity)},
                {"yaw",glm::degrees(pilot->yaw())},{"pitch",glm::degrees(pilot->pitch())},
                {"grounded",pilot->motion().grounded},{"crouched",pilot->motion().crouched},
                {"target",target},{"visible",seen},{"hand",hand.count},{"variables",logic.variables()}};
    if (!fault.empty()) {
        state["fault"]=fault;
        state["faultTick"]=tape.size()+1;
    }
    if (!script.path.empty()) state["scriptRevision"]=script.revision;
    return state;
}

static Json signals(const Sample& s) {
    Json list=Json::array();
    for (auto& entry:s.result.signals) list.push_back({{"name",entry.name},{"value",entry.value}});
    return list;
}

Json Session::trace(size_t offset,size_t count) const {
    Json samples=Json::array();
    for (size_t i=offset;i<std::min(offset+count,tape.size());++i) {
        const auto& s=tape[i];
        const auto& c=s.controls;
        Json input={{"yaw",glm::degrees(c.drive.heading)},{"pitch",glm::degrees(c.pitch)},
                    {"move",{c.drive.movement.x,c.drive.movement.y}},{"sprint",c.drive.sprint},
                    {"crouch",c.drive.crouch},{"jump",c.drive.jump}};
        if (c.expected) input["expectedId"]=std::to_string(c.expected);
        if (c.action) input["action"]=actions.at(size_t(*c.action));
        samples.push_back({{"tick",i+1},{"input",input},{"feet",xyz(s.feet)},{"hand",s.hand},
                           {"outcome",outcomes.at(size_t(s.result.outcome))},{"picked",std::to_string(s.result.picked)},
                           {"grounded",s.grounded},{"signals",signals(s)}});
    }
    return {{"total",tape.size()},{"frames",std::move(samples)},{"seed",town::seed}};
}

void checkCommand(const Json& command) {
    if (command.contains("goal") && command.contains("input"))
        throw std::invalid_argument("A step can contain either input or goal");
    if (!command.contains("goal") && !command.contains("input") &&
        (!command.contains("expect") || command.at("expect").empty()))
        throw std::invalid_argument("Empty test step");
    if (command.contains("goal")) {
        auto& goal=command.at("goal");
        if (goal.contains("id")) parseId(goal.at("id"));
    }
    if (command.contains("input")) {
        auto& input=command.at("input");
        if (input.contains("expectedId")) {
            if (!input.contains("action")) throw std::invalid_argument("expectedId requires an action");
            parseId(input.at("expectedId"));
        }
    }
}

Json Session::execute(const Json& command) {
    checkCommand(command);
    if (!fault.empty()) throw std::runtime_error(fault);
    auto start=tape.size();
    auto before=pilot->feet();
    Json result={{"fromTick",start},{"outcome","observed"}};
    if (command.contains("goal")) {
        auto& goal=command.at("goal");
        auto kind=std::ranges::find(objectives,goal.at("kind").get<std::string>());
        auto id=goal.contains("id")?parseId(goal.at("id")):Id{};
        unsigned budget=std::min(goal.value("ticks",300u),unsigned(limit-tape.size()));
        auto report=pursue(*pilot,world->town(),Objective(kind-objectives.begin()),id,budget,
                           [&](Controls c){return advance(c);});
        result["outcome"]=report?"reached":report.failure;
        result["destination"]=std::to_string(report.target);
    } else if (command.contains("input")) {
        const auto& input=command.at("input");
        auto c=pilot->idle();
        if (input.contains("move")) {
            auto& v=input.at("move");
            c.drive.movement=glm::vec2(v.at(0).get<float>(),v.at(1).get<float>());
        }
        if (input.contains("yaw")) c.drive.heading=glm::radians(input.at("yaw").get<float>());
        if (input.contains("pitch")) c.pitch=glm::radians(input.at("pitch").get<float>());
        c.drive.sprint=input.value("sprint",false);
        c.drive.crouch=input.value("crouch",false);
        c.drive.jump=input.value("jump",false);
        auto ticks=input.value("ticks",1u);
        if (ticks>limit-tape.size()) throw std::invalid_argument("Insufficient session ticks");
        for (unsigned i=0;i<ticks;++i) {
            if (i+1==ticks && input.contains("action")) {
                auto it=std::ranges::find(actions,input.at("action").get<std::string>());
                c.action=Action(it-actions.begin());
                if (input.contains("expectedId")) c.expected=parseId(input.at("expectedId"));
            }
            advance(c);
            c.drive.jump=false;
        }
        result["outcome"]=outcomes.at(size_t(tape.back().result.outcome));
    }
    Json events=Json::array(),emitted=Json::array();
    size_t total=0;
    for (auto i=start;i<tape.size();++i) {
        const auto& s=tape[i];
        if (s.controls.action)
            events.push_back({{"tick",i+1},{"action",actions.at(size_t(*s.controls.action))},
                              {"picked",std::to_string(s.result.picked)},{"outcome",outcomes.at(size_t(s.result.outcome))}});
        for (auto& signal:s.result.signals) if (++total<=128)
            emitted.push_back({{"tick",i+1},{"name",signal.name},{"value",signal.value}});
    }
    result.update({{"tick",tape.size()},{"displacement",glm::distance(before,pilot->feet())},{"actions",events},
                   {"signals",emitted},{"signalsTruncated",total>128},{"hand",hand.count},{"feet",xyz(pilot->feet())}});
    return result;
}
} // namespace be::mcp::player
