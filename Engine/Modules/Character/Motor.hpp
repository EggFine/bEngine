#pragma once
#include "Platform/Analog.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <memory>
#include <span>

namespace be::character {
struct Box {
    glm::vec3 center, half;
    glm::quat rotation{1,0,0,0};
    float toughness{}; // Zero for permanent structures. Positive for detachable pieces.
};
struct Drive {
    glm::vec2 movement{}; // Right, forward
    float heading{};
    bool sprint{}, crouch{};
    // One-shot requests, buffered until the next physics tick. Jump is the
    // traversal action. Each press checks once for a reachable ledge in the
    // travel direction, or ahead of a standing character, and jumps otherwise.
    // Pressed again in the air, it mounts a ledge within the standing reach.
    // Climb only mounts.
    bool jump{},climb{};
    bool face{}; // Turn to the heading, also when standing or moving sideways, for example to aim.
};
struct Motion {
    glm::vec3 feet{}, velocity{};
    float facing{}, speed{}, distance{}, stance{};
    bool grounded{}, crouched{}, blocked{};
    float takeoff{},landing{},climbProgress{};
    bool climbing{};
    glm::vec3 ledge{},climbGoal{},climbStart{},climbBase{};
};
struct Fragment {
    glm::vec3 center;
    glm::quat rotation;
    float damage;
    bool detached;
};
struct Sweep {
    float fraction=1;
    glm::vec3 point{};
    glm::vec3 normal{0,1,0};
};

// Metres, seconds, Y up, heading zero faces -Z. No SDK types exposed to games.
class Motor final {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    Motor();
    ~Motor();
    void load(uint32_t region,std::span<const Box>);
    bool unload(uint32_t region);
    void reset(glm::vec3 feet,float facing=0);
    // Resize vertically without changing the footprint or teleporting the feet.
    // Returns false when even the crouched height will not fit.
    bool setStature(float scale);
    void update(double dt,const Drive&);
    const Motion& state() const;
    Sweep sweep(glm::vec3 from,glm::vec3 to,float radius) const;
    // Damage falls off with the distance from the impact to each oriented piece.
    unsigned impact(uint32_t region,glm::vec3 point,glm::vec3 direction,float reach,float energy);
    Fragment fragment(uint32_t region,size_t index) const;
private:
    bool beginClimb(float heading);
};
inline glm::vec2 stick(glm::vec2 axes, float deadzone=.17f) {
    return axes * be::stickScale(axes.x, axes.y, deadzone);
}
}
