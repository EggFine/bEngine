#include "Runtime/Playtest.hpp"

namespace be::play {
Playtest::Playtest(const Town& source, glm::dvec3 spawn, std::string_view script) {
    if (!script.empty()) logic_.compile(script);
    for (auto& [key,d]:source.districts()) town_.publish(std::make_shared<District>(*d));
    guard_.id=1;
    guard_.feet=spawn;
    guard_.hearing=2;
}

Route Playtest::route(glm::dvec3 from, glm::dvec3 to, bool openDoors) {
    return town_.route(from,to,openDoors);
}

bool Playtest::act(Id id, Action action) {
    if (failed_) throw std::logic_error("Start a fresh playtest after a script fault");
    return town_.act(id,action,&hand_,0,99);
}

PlaytestReport Playtest::advance(unsigned ticks) {
    if (failed_) throw std::logic_error("Start a fresh playtest after a script fault");
    PlaytestReport report;
    try {
        for (unsigned i=0;i<ticks;++i) {
            auto sounds=town_.events();
            ++clock_.tick;
            dispatchInteractions(logic_,sounds,Clock::Step,[&](const Signal& signal){
                if (report.signals.size()<256) report.signals.push_back({clock_.tick,signal});
                else report.truncated=true;
            });
            report.sounds+=sounds.size();
            Senses senses;
            senses.sounds=sounds;
            report.paths+=crowd_.tick({&guard_,1},town_,senses,Clock::Step);
        }
    } catch (...) {
        failed_=true;
        throw;
    }
    return report;
}
} // namespace be::play
