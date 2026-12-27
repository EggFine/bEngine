#pragma once
#include "Environment/Climate.hpp"
#include "Runtime/Actors.hpp"

namespace be::play {
struct Conditions {
    Date date;
    float hour{},temperature{};
    WeatherSample weather;
};
// The same tick selects the same sky on a server, client or replay.
struct Clock {
    static constexpr int Hz=30;
    static constexpr double Step=1./Hz;
    uint64_t tick{};
    Conditions sample() const;
};
struct Citizen {
    Agent actor;
    glm::dvec3 home{},work{};
    uint64_t updated{};
    double energy=1;
    bool working{};
};
// Nearby residents walk a route. Distant residents catch up lazily from
// their individual schedule. A bounded batch is serviced each fixed step.
class Population {
    size_t cursor_{};
    Crowd crowd_;
    std::vector<Agent> active_;
    std::vector<size_t> indices_;
public:
    std::vector<Citizen> people;
    Clock time;
    size_t step(Town&,std::span<const glm::dvec3> observers,std::span<const Event> sounds={},size_t budget=128);
    std::string save() const;
    static Population load(std::string_view);
};
} // namespace be::play
