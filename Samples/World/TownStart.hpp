#pragma once
#include "Runtime/Session.hpp"
#include <thread>
#include <chrono>

namespace town {
using namespace be;
constexpr glm::dvec3 center{-83*64.+32,0,-21*64.-32};
constexpr uint64_t seed=20261221;
inline WorldOptions options(bool compact=false) {
    WorldOptions o;
    o.seed=seed;
    o.interactive=true;
    o.renderPages=false;
    o.viewDistance=o.simulationDistance=o.interiorDistance=compact?16.f:76.f;
    o.maxTiles=compact?1:16;
    return o;
}
struct Start {
    glm::dvec3 feet{};
    play::Id door{};
};
inline Start prepare(WorldRuntime& w) {
    using namespace std::chrono_literals;
    auto until=std::chrono::steady_clock::now()+90s;
    do {
        w.update(center,0);
        if(w.stats().rejected || std::chrono::steady_clock::now()>until) throw std::runtime_error("Could not prepare town: "+w.stats().lastError);
        std::this_thread::sleep_for(1ms);
    }while(!w.settled());
    Start start;
    double best=100;
    for(auto& [key,d]:w.town().districts()) for(auto& f:d->features) {
        if(!f.exterior || f.kind!=play::Kind::Door) continue;
        for(auto k:d->nodes.at(f.node).links) {
            auto& n=d->nodes.at(k);
            if(n.area!=play::Area::Entry || worldChunk(n.position)!=worldChunk(center)) continue;
            const auto dist=glm::length(glm::dvec2(n.position.x-center.x,n.position.z-center.z));
            if(dist<best) {best=dist;start={n.position+glm::dvec3(0,.1,0),f.id};}
        }
    }
    if(!start.door) throw std::runtime_error("No entrance in the spawn tile");
    return start;
}
} // namespace town
