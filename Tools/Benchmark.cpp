#include "Runtime/Simulation.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>

// Fixed workloads. Wall times are diagnostic, only invariants gate CI.
namespace {
using Timer=std::chrono::steady_clock;
double elapsed(Timer::time_point t){return std::chrono::duration<double,std::milli>(Timer::now()-t).count();}
}
int main(int argc,char** argv) try {
    using namespace be;
    using namespace be::play;
    const bool quick=argc==2 && std::string_view(argv[1])=="--quick";
    const unsigned side=quick?80:320,queries=quick?40:500;
    auto district=std::make_shared<District>();
    for(unsigned z=0;z<side;++z) for(unsigned x=0;x<side;++x) {
        auto k=district->node({x*2.,0.,z*2.},Area::Room);
        if(x)district->link(k,k-1);
        if(z)district->link(k,k-side);
    }
    Town town;
    town.publish(district);
    auto t=Timer::now();
    auto nodes=town.navigation().size();
    double build=elapsed(t);
    t=Timer::now();
    double total=0;
    for(unsigned i=0;i<queries;++i) {
        glm::dvec3 at{2.*((i*19)%(side-12)),0.,2.*((i*61)%side)};
        total+=town.route(at,at+glm::dvec3(24,0,0)).length;
    }
    double routes=elapsed(t);
    if(total!=24.*queries) throw std::runtime_error("Route mismatch");
    Population sim;
    sim.people.resize(nodes);
    for(size_t i=0;i<nodes;++i) {
        auto& c=sim.people[i];
        c.actor.id=i+1;
        c.home=c.work=c.actor.feet=district->nodes[i].position;
    }
    t=Timer::now();
    for(unsigned i=0;i<1000;++i) sim.step(town,{},{},128);
    auto updates=elapsed(t);
    if(!sim.people.back().updated)throw std::runtime_error("Resident skipped");
    WorldOptions o;
    o.viewDistance=16384;o.maxTiles=1024;
    t=Timer::now();
    for(int i=0;i<64;++i) {
        const auto plan=planWorld(o,{i*130.,0.,i*-70.},{5,0,0});
        if(plan.empty() || !plan.front().interiors || plan.size()>o.maxTiles) throw std::runtime_error("Tile cap");
    }
    auto plans=elapsed(t);
    std::cout<<"{\"nodes\":"<<nodes<<",\"build_ms\":"<<build<<",\"routes\":"<<queries<<",\"routes_ms\":"<<routes
             <<",\"resident_steps_128k_ms\":"<<updates<<",\"plans_64_ms\":"<<plans<<"}\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
