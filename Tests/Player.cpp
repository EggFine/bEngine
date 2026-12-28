#include "PlayerStart.hpp"
#include "Runtime/PlayerGoal.hpp"
#include <iostream>

namespace {
using namespace be;
using namespace be::play;
void check(bool valid,const char* message) {
    if (!valid) throw std::runtime_error(message);
}

void scenario(bool collision) {
    WorldRuntime world(town::options(true));
    auto spawn=town::approach(world);
    Logic logic;
    logic.compile("on take\n add loot $value\n emit pickup $loot\nend");
    inventory::Item hand;
    PlayerControl player(world,logic,hand,world.motor().state().facing);
    auto seen=player.visible();
    check(!seen.empty() && seen.front().feature.id==spawn.door && !seen.front().inReach,"Spawn sight");
    check(!player.target(),"A distant feature was selectable");
    auto entrance=seen.front().feature.center;
    auto axis=glm::normalize(glm::dvec2(entrance.x-spawn.feet.x,entrance.z-spawn.feet.z));
    std::vector<Action> actions;
    std::vector<Signal> emitted;
    auto advance=[&](Controls c) {
        auto result=player.step(c);
        if (result.outcome==PlayerFrame::Outcome::Accepted) {
            check(c.action && result.picked==c.expected,"Wrong crosshair target");
            actions.push_back(*c.action);
        }
        emitted.insert(emitted.end(),result.signals.begin(),result.signals.end());
        town::settle(world);
        return result;
    };
    auto input=player.idle();
    input.action=Action::Open;
    input.expected=spawn.door;
    check(advance(input).outcome==PlayerFrame::Outcome::NoTarget,"Remote use");
    check(!world.town().find(spawn.door)->state.open,"Remote use changed the door");
    if (collision) {
        auto report=pursue(player,world.town(),Objective::Approach,spawn.door,100,advance);
        check(report && player.target()==spawn.door,"Cannot approach door");
        input=player.idle();
        input.action=Action::Break;
        input.expected=spawn.door+1;
        check(advance(input).outcome==PlayerFrame::Outcome::WrongTarget,"Did not protect unexpected target");
        check(!world.town().find(spawn.door)->state.broken,"Broke the wrong feature");
        for (int i=0;i<60;++i) {
            auto drive=player.idle();
            drive.drive.movement.y=1;
            advance(drive);
        }
        auto d=player.feet()-entrance;
        check(glm::dot(axis,glm::dvec2(d.x,d.z))<-.1,"Walked through closed door");
        check(actions.empty() && hand.count==0 && emitted.empty(),"Unexpected action in negative test");
        return;
    }
    auto report=pursue(player,world.town(),Objective::Collect,0,300,advance);
    if (!report) throw std::runtime_error("Collect stopped at "+std::to_string(report.ticks)+" with "+report.failure);
    check(player.tick()==report.ticks+1 && report.ticks>30,"Timing");
    check(actions==std::vector{Action::Open,Action::Close,Action::Open,Action::Take},"Action sequence");
    auto d=player.feet()-entrance;
    check(glm::dot(axis,glm::dvec2(d.x,d.z))>1. && player.motion().grounded,"Did not enter the building");
    check(!world.town().find(spawn.door)->state.open,"Entry left open");
    check(hand.count==1 && world.town().find(report.target)->state.items==0,"Inventory transfer");
    check(logic.get("loot")==1 && emitted.size()==1 && emitted[0].name=="pickup","Gameplay dispatch");
    input=player.idle();
    input.expected=report.target;
    input.action=Action::Take;
    check(advance(input).outcome==PlayerFrame::Outcome::Rejected && hand.count==1,"Duplicate pickup");
    check(logic.get("loot")==1 && emitted.size()==1,"Rejected action emitted a signal");
    std::cout<<"Collected through the player motor in "<<report.ticks<<" ticks\n";
}
} // namespace

int main() try {
    scenario(true);
    scenario(false);
} catch (const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
