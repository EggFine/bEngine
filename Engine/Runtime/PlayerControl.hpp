#pragma once
#include "Runtime/Playtest.hpp"

namespace be::play {
// Same crosshair, level occlusion and range used by the town sandbox.
std::optional<Id> pick(WorldRuntime&, glm::dvec3 eye, glm::vec3 forward, double reach = 3.);

struct Controls {
    character::Drive drive;
    float pitch{}; // Radians. Heading 0 looks north (-Z), positive pitch looks up.
    std::optional<Action> action;
    Id expected{}; // Optional safety check, never selects the target.
};
struct Seen {
    Feature feature;
    double distance{};
    bool inReach{};
};
struct PlayerFrame {
    enum class Outcome { Moved, Accepted, NoTarget, WrongTarget, Rejected };
    Outcome outcome{};
    Id picked{};
    std::vector<Signal> signals;
};

// Borrows the running game. The host chooses spawn, script, save policy and
// lifetime. Step replaces the host's world update for one fixed simulation tick.
class PlayerControl {
    WorldRuntime& world_;
    Logic& logic_;
    inventory::Item& hand_;
    float yaw_{},pitch_{};
    uint64_t tick_{};
public:
    static constexpr float fov=1.f, aspect=4.f/3.f;
    PlayerControl(WorldRuntime&, Logic&, inventory::Item&, float heading=0);
    PlayerFrame step(Controls);
    const character::Motion& motion() const { return world_.motor().state(); }
    glm::dvec3 feet() const { return world_.absolute(motion().feet); }
    glm::dvec3 eye() const { return feet()+glm::dvec3(0,1.55,0); }
    glm::vec3 forward() const;
    float yaw() const { return yaw_; }
    float pitch() const { return pitch_; }
    uint64_t tick() const { return tick_; }
    int items() const { return hand_.count; }
    std::optional<Id> target() const;
    std::vector<Seen> visible() const;
    Controls idle() const;
    Controls lookAt(glm::dvec3 position) const;
};
} // namespace be::play
