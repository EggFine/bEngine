#pragma once
#include "Runtime/Logic.hpp"
#include "Runtime/Simulation.hpp"
#include <algorithm>

namespace be::play {
// The sandbox and automation share the event mapping and hearing modifiers.
inline void dispatchInteractions(Logic& logic, std::span<Event> events, double dt,
                                 const std::function<void(const Signal&)>& emit = {}) {
    for (auto& e:events) {
        const char* action=e.action==Action::Take?"take":e.action==Action::Break?"break":"use";
        for (auto& signal:logic.dispatch(action,1)) {
            if (signal.name=="investigate") e.audible*=1+float(std::clamp(signal.value,0.,2.));
            if (emit) emit(signal);
        }
    }
    for (auto& signal:logic.dispatch("tick",-dt*.05)) if (emit) emit(signal);
}

struct PlaytestReport {
    struct Output { uint64_t tick; Signal signal; };
    std::vector<Output> signals;
    size_t sounds{}, paths{};
    bool truncated{};
};

// An isolated navigation, behavior and inventory test. Clone the districts
// so a test can use the live layout without changing the game or its ledger.
class Playtest {
    Town town_;
    Logic logic_;
    inventory::Item hand_;
    Crowd crowd_;
    Agent guard_;
    Clock clock_;
    bool failed_{};
public:
    Playtest(const Town& source, glm::dvec3 spawn, std::string_view script);
    const Town& town() const { return town_; }
    const Agent& npc() const { return guard_; }
    uint64_t tick() const { return clock_.tick; }
    int items() const { return hand_.count; }
    const Variables& variables() const { return logic_.variables(); }
    Route route(glm::dvec3 from, glm::dvec3 to, bool openDoors);
    // Direct interaction, independent of character proximity. Events are
    // consumed on the next advance. Discard a test if a script faults.
    bool act(Id, Action);
    PlaytestReport advance(unsigned ticks);
};
} // namespace be::play
