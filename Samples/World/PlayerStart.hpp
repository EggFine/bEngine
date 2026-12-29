#pragma once
#include "TownStart.hpp"
#include "Runtime/PlayerControl.hpp"

namespace town {
// The approach begins out of reach, looking back along the entry axis.
inline Start approach(WorldRuntime& w) {
    auto spawn=prepare(w);
    auto door=w.town().find(spawn.door)->center;
    auto axis=spawn.feet-door;
    axis.y=0;
    axis=glm::normalize(axis);
    auto p=w.local(spawn.feet+axis*2.5);
    auto hit=w.physics()->cast(p+glm::vec3(0,.8,0),p-glm::vec3(0,2,0),0,physics::SeeLevel);
    if (!hit || hit.normal.y<.65f) throw std::runtime_error("No level ground on the approach");
    const float heading=float(std::atan2(-axis.x,axis.z));
    w.motor().reset(hit.point+glm::vec3(0,.04f,0),heading);
    character::Drive rest;
    rest.heading=heading;
    for (int i=0;i<12;++i) w.update(w.absolute(w.motor().state().feet),play::Clock::Step,&rest);
    spawn.feet=w.absolute(w.motor().state().feet);
    if (!w.motor().state().grounded) throw std::runtime_error("Player spawn is not grounded");
    return spawn;
}

// Keep simulation time fixed while a door or cabinet's collision is recooked.
inline void settle(WorldRuntime& w,const auto& observe) {
    using namespace std::chrono_literals;
    auto until=std::chrono::steady_clock::now()+30s;
    while (!w.settled() || w.stats().rejected) {
        w.update(w.absolute(w.motor().state().feet),0);
        observe(w.stats());
        if (w.stats().rejected || std::chrono::steady_clock::now()>until)
            throw std::runtime_error("Could not settle player tile: "+w.stats().lastError);
        if (!w.settled()) std::this_thread::sleep_for(1ms);
    }
}
inline void settle(WorldRuntime& w) { settle(w,[](const WorldStats&){}); }
} // namespace town
