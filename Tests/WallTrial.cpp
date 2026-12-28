#include "Runtime/WallTrial.hpp"
#include <iostream>
#include <algorithm>
#include <stdexcept>

using namespace be::play;
int main() try {
    for(auto name:{"impact","supports","knockdown","determinism","fatigue","cascade","budget","pressure","room"}){
        auto plan=wallCase(name);
        plan.diagnostics=true;
        const auto trace=runWall(plan);
        if(trace.diagnostics.size()!=plan.steps||trace.diagnostics.back().step!=plan.steps)
            throw std::runtime_error("Missing step diagnostics");
        plan.diagnostics=false;
        std::cout<<name<<" events="<<trace.events.size()<<" hit="<<trace.knocked<<" blocked="<<trace.blocked
                 <<" restarted="<<trace.restarted<<" stood="<<trace.stood<<'\n';
        if(auto reason=checkWall(name,trace);!reason.empty())throw std::runtime_error(reason);
        if(compareWalls(trace,runWall(plan)))throw std::runtime_error("Identical replay diverged");
        const std::string_view test=name;
        if(test=="room"||test=="cascade"||test=="budget"||test=="pressure")
            if(auto why=checkWallScheduling(trace);!why.empty())throw std::runtime_error(why);
        if(test=="room"||test=="pressure"){
            // Exactly enough for the floor, the actor, four structural
            // members and the ten primary groups. No slots for a recook.
            auto tight=plan;
            tight.bodies=31;
            const auto constrained=runWall(tight);
            const auto& last=constrained.frames.back();
            const auto& pinned=constrained.frames.at(239);
            if(last.stats.bodies!=tight.bodies||last.pending.size()!=1||last.debris.size()!=10||
               pinned.rise.tag!=7001||pinned.rise.reason!=be::physics::RiseBlock::Pinned||
               !std::ranges::any_of(last.debris,[](const auto& d){return d.cells.size()==39;})||
               !std::ranges::all_of(last.members,[](const auto& m){return m.released;}))
                throw std::runtime_error("Deferred split lost a collider, supporter or obstruction");
            if(test=="pressure"?(last.rise.tag!=7001||constrained.stood):(!last.idle||!constrained.stood))
                throw std::runtime_error("Body capacity changed the rescue outcome");
            if(auto why=checkWallScheduling(constrained);!why.empty())throw std::runtime_error(why);
        }
        if(test=="room"){
            if(!std::ranges::any_of(trace.riseEvents,[&](const auto& e){
                    return e.step==trace.blocked&&e.status.tag==7001;
                })||
               trace.frames[trace.blocked-1].rise.tag!=7001)
                throw std::runtime_error("No reproducible obstruction");
            plan.liftStep+=25;
            const auto late=runWall(plan);
            if(!late.stood||late.cleared<=trace.cleared)throw std::runtime_error("Delayed grab did not delay relief");
            auto diff=compareWalls(trace,late);
            if(!diff||diff->step<trace.trial.liftStep||diff->step>=plan.liftStep)
                throw std::runtime_error("Missing divergence on grab");
        }
        if(test=="fatigue"){
            plan.strengths={{trace.events[0].damaged.front(),120}};
            const auto diff=compareWalls(trace,runWall(plan));
            if(!diff||diff->step!=1||!diff->field.starts_with("damage["))
                throw std::runtime_error("Divergence before first break was missed");
        }
        if(test=="impact"){
            if(trace.diagnostics[1].corrections.empty()||trace.diagnostics[1].fractures.empty())
                throw std::runtime_error("First collision lacks a trace");
            const auto bond=trace.events.front().broken.front();
            plan.strengths={{bond,1000}};
            const auto diff=compareWalls(trace,runWall(plan));
            if(!diff||diff->step!=2||diff->cell!=trace.bonds[bond].a||diff->expected==diff->actual)
                throw std::runtime_error("Missing first divergent bond");
        }
    }
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
