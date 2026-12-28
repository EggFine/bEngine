#include "Runtime/WallTrial.hpp"
#include <iostream>
#include <stdexcept>

using namespace be::play;
int main() try {
    for(auto name:{"impact","supports","knockdown","determinism"}){
        auto plan=wallCase(name);
        const auto trace=runWall(plan);
        std::cout<<name<<" events="<<trace.events.size()<<" hit="<<trace.knocked<<" blocked="<<trace.blocked
                 <<" restarted="<<trace.restarted<<" stood="<<trace.stood<<'\n';
        if(auto reason=checkWall(name,trace);!reason.empty())throw std::runtime_error(reason);
        if(compareWalls(trace,runWall(plan)))throw std::runtime_error("Identical replay diverged");
        if(std::string_view(name)=="impact"){
            const auto bond=trace.events.front().broken.front();
            plan.strengths={{bond,1000}};
            const auto diff=compareWalls(trace,runWall(plan));
            if(!diff||diff->step!=2||diff->cell!=trace.bonds[bond].a||diff->expected==diff->actual)
                throw std::runtime_error("Missing first divergent bond");
        }
    }
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
