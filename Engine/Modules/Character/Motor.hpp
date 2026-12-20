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
// A model's surface for collision, in the model's own frame, such as the
// triangles it is drawn with. Cooked once and shared by every placement.
struct CollisionModel {
    std::span<const glm::vec3> positions;
    std::span<const uint32_t> triangles;
};
// Where a model stands: position, turn about +Y in radians, and uniform scale.
struct Placement {
    uint32_t model{};
    glm::vec3 position{};
    float yaw{},scale=1;
};
struct CookReport {
    size_t models{},sourceTriangles{},cookedTriangles{},bodies{};
    size_t tightened{}; // Models whose first simplification strayed too far and was redone tighter.
    size_t exact{};     // Models kept as their render triangles.
    float worstError{}; // Measured bound on how far collision strays from the model, in metres.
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
    // Static triangle geometry, such as a level's render mesh, in world space.
    // Triangles are grouped into square cells of `cell` metres. Returns the
    // number of triangles kept; degenerate ones are dropped.
    size_t loadMesh(uint32_t region,std::span<const glm::vec3> positions,std::span<const uint32_t> triangles,float cell=32);
    // Static level collision cooked from render geometry. Each model is welded,
    // then simplified while it stays within `tolerance` metres of its own surface
    // at the largest scale it is placed at. The bound is measured, both ways, on
    // the result; a model that cannot meet it keeps its render triangles. Open borders such as the edge of a
    // single-sided wall are kept. One shape per model, one body per placement.
    // Placements are grouped by square cell into static compound bodies.
    CookReport loadModels(uint32_t region,std::span<const CollisionModel>,std::span<const Placement>,
                          float tolerance=.015f,float cell=32);
    bool unload(uint32_t region);
    void reset(glm::vec3 feet,float facing=0);
    // Resize vertically without changing the footprint or teleporting the feet.
    // Returns false when even the crouched height will not fit.
    bool setStature(float scale);
    void update(double dt,const Drive&);
    const Motion& state() const;
    // Other characters in the same scene, such as people or creatures the game
    // drives. They walk, turn, step up curbs and fall, and push against the
    // player and each other, but neither jump nor climb. Returns an id.
    int addAgent(glm::vec3 feet,float facing=0,float stature=1);
    void removeAgent(int id);
    // `velocity` is the wanted ground speed along world X and Z, in m/s.
    void moveAgent(int id,double dt,glm::vec2 velocity,float facing);
    const Motion& agent(int id) const;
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
