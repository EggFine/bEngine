#include "Player.hpp"
#include <cmath>

namespace be::mcp::player {
namespace {
Json mismatch(std::string field,Json expected,Json actual) {
    return {{"field",std::move(field)},{"expected",std::move(expected)},{"actual",std::move(actual)}};
}

Json check(const Session& s,const Json& command,const Json& result) {
    auto expect=command.value("expect",Json::object());
    std::string outcome="observed";
    if (command.contains("goal")) outcome="reached";
    if (command.contains("input")) outcome=command.at("input").contains("action")?"accepted":"moved";
    outcome=expect.value("outcome",outcome);
    if (result.at("outcome")!=outcome) return mismatch("outcome",outcome,result.at("outcome"));
    if (expect.contains("hand") && expect.at("hand")!=s.hand.count)
        return mismatch("hand",expect.at("hand"),s.hand.count);
    if (expect.contains("grounded") && expect.at("grounded")!=s.pilot->motion().grounded)
        return mismatch("grounded",expect.at("grounded"),s.pilot->motion().grounded);
    if (expect.contains("minDisplacement") && result.at("displacement")<expect.at("minDisplacement"))
        return mismatch("minDisplacement",expect.at("minDisplacement"),result.at("displacement"));
    if (expect.contains("signal")) {
        bool found=false;
        for (auto i=result.at("fromTick").get<size_t>();i<s.tape.size();++i)
            for (const auto& item:s.tape[i].result.signals)
                if (item.name==expect.at("signal").get_ref<const std::string&>()) found=true;
        if (!found) return mismatch("signal",expect.at("signal"),result.at("signals"));
    }
    for (auto& var:expect.value("variables",Json::array())) {
        auto name=var.at("name").get<std::string>();
        if (!s.logic.variables().contains(name)) return mismatch(name,var.at("value"),nullptr);
        auto value=s.logic.get(name);
        if (std::abs(value-var.at("value").get<double>())>1e-8)
            return mismatch(name,var.at("value"),value);
    }
    return nullptr;
}

std::string difference(const Sample& a,const Sample& b) {
    if (glm::distance(a.feet,b.feet)>.001) return "feet";
    if (a.grounded!=b.grounded) return "grounded";
    if (a.hand!=b.hand) return "hand";
    if (a.result.picked!=b.result.picked) return "picked";
    if (a.result.outcome!=b.result.outcome) return "outcome";
    if (a.result.signals.size()!=b.result.signals.size()) return "signals";
    for (size_t i=0;i<a.result.signals.size();++i) {
        const auto& x=a.result.signals[i];
        const auto& y=b.result.signals[i];
        if (x.name!=y.name || x.value!=y.value) return "signals";
    }
    return {};
}
} // namespace

Json Session::test(const Json& steps) {
    Json report={{"passed",true},{"steps",Json::array()}};
    for (size_t i=0;i<steps.size();++i) {
        auto& command=steps.at(i);
        Json issue;
        try {
            auto result=execute(command);
            issue=check(*this,command,result);
            report["steps"].push_back(std::move(result));
        } catch (const std::exception& e) {
            issue=mismatch("runtime","completed",e.what());
        }
        if (!issue.is_null()) {
            issue["step"]=i;
            issue["tick"]=tape.size()+size_t(!fault.empty());
            report["passed"]=false;
            report["failure"]=std::move(issue);
            break;
        }
    }
    report["state"]=observe();
    return report;
}

Json Session::replay() const {
    if (live) throw std::logic_error("Pause with player_clock before replay");
    if (!fault.empty()) throw std::logic_error("Incomplete recording. Run player_retest to reproduce the fault.");
    Session replay(script);
    for (size_t i=0;i<tape.size();++i) {
        replay.advance(tape[i].controls);
        auto field=difference(tape[i],replay.tape.back());
        if (!field.empty())
            return {{"matched",false},{"tick",i+1},{"field",field},{"expected",trace(i,1).at("frames").front()},
                    {"actual",replay.trace(i,1).at("frames").front()}};
    }
    if (logic.variables()!=replay.logic.variables())
        return {{"matched",false},{"tick",tape.size()},{"field","variables"},
                {"expected",logic.variables()},{"actual",replay.logic.variables()}};
    return {{"matched",true},{"ticks",tape.size()},{"state",replay.observe()}};
}
} // namespace be::mcp::player
