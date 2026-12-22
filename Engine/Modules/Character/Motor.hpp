#pragma once
#include "Modules/Character/Vault.hpp"
#include "Platform/Analog.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <memory>
#include <span>

namespace be::physics {class World;}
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
    // What has ground behind it, such as a window sill or a railing, is gone over.
    // Climb only mounts.
    bool jump{},climb{};
    bool face{}; // Turn to the heading, also when standing or moving sideways, for example to aim.
};
// How the character of a motor gets about. The defaults speed up, brake and turn
// at constant rates. Times replace them with curves that ease in and out.
struct Movement {
    // Top speeds in m/s. Sideways and backward count while facing the heading,
    // with a smooth passage in between. `start` and `stop` are the seconds until
    // nearly at speed or at a stand. Zero uses `push` and `brake` instead.
    struct Gait {float forward,sideways,backward,start=0,stop=0;};
    Gait walk{1.175f,1.175f,1.175f}; // With the stick pushed half way.
    Gait run{2.35f,2.35f,2.35f};     // Pushed all the way.
    Gait sprint{5.22f,5.22f,5.22f};
    Gait crouch{1.47f,1.47f,1.47f};
    Gait crouchSprint{1.47f,1.47f,1.47f}; // Sprinting while crouched, which stays low.
    float push=12.6f,brake=18.5f;    // m/s².
    float turn=9.6f,turnSprinting=9.6f; // Fastest turn in rad/s, up to a walk and at a sprint.
    float turnTime=0; // Seconds until nearly come round. Zero turns at the fastest rate at once.
    float backing=1;  // Share of the speed kept while the back is still turned to the way to go.
    float drift=4.8f; // m/s² the controls give in the air.
    // Fastest turn in the air in rad/s, and how far one jump turns the body at most, in
    // rad. As they are, the air turns it like the ground.
    float turnInAir=1e3f,twistInAir=1e3f;
};
struct Motion {
    glm::vec3 feet{}, velocity{};
    float facing{}, speed{}, distance{}, stance{};
    bool grounded{}, crouched{}, blocked{};
    float takeoff{},landing{},climbProgress{};
    bool climbing{};
    glm::vec3 ledge{},climbGoal{},climbStart{},climbBase{};
    // On the way over something. Then `climbing` holds too, and `climbProgress` is the
    // share of the time. None of the places above mean anything.
    bool vaulting{};
    float vaultTime{};
    Vault vault;
};
// What a drive asks for: the ground velocity along world X and Z that the
// character is on its way to, and the seconds the curve there takes, or zero.
struct Wish {glm::vec2 velocity{};float seconds{};};
Wish wish(const Movement&,const Drive&,const Motion&);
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
// Level collision cooked from render geometry, before it stands in any scene.
// Cooking takes long and may run on any thread, so a streamed level cooks on a
// worker and a frame only pays for putting the result in place. Copies share
// the cooked shapes, which any number of motors may use at once.
class Collision final {
    struct Impl;
    std::shared_ptr<const Impl> impl;
    friend class Motor;
public:
    // Each model is welded, then simplified while it stays within `tolerance`
    // metres of its own surface at the largest scale it is placed at. The bound
    // is measured, both ways, on the result; a model that cannot meet it keeps
    // its render triangles. Open borders such as the edge of a single-sided wall
    // are kept. Placements are grouped by square cell into static compound bodies.
    static Collision cook(std::span<const CollisionModel>,std::span<const Placement>,float tolerance=.015f,float cell=32);
    explicit operator bool() const {return bool(impl);} // Cooked, though perhaps to nothing solid.
    const CookReport& report() const; // Of a cooked one.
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
    // In a world shared with everything else that moves, see Modules/Physics.
    // The game updates that world itself, once a frame after its characters.
    // They are stopped by solid bodies and doors, push them with their own
    // strength, and kick loose ones aside.
    explicit Motor(std::shared_ptr<physics::World>);
    ~Motor();
    void load(uint32_t region,std::span<const Box>);
    // Static triangle geometry, such as a level's render mesh, in world space.
    // Triangles are grouped into square cells of `cell` metres. Returns the
    // number of triangles kept; degenerate ones are dropped.
    size_t loadMesh(uint32_t region,std::span<const glm::vec3> positions,std::span<const uint32_t> triangles,float cell=32);
    // Puts cooked collision in the scene, moved by `at`.
    void load(uint32_t region,const Collision&,glm::vec3 at={});
    // Cooks and loads in one go.
    CookReport loadModels(uint32_t region,std::span<const CollisionModel>,std::span<const Placement>,
                          float tolerance=.015f,float cell=32);
    bool unload(uint32_t region);
    void reset(glm::vec3 feet,float facing=0);
    // Resize vertically without changing the footprint or teleporting the feet.
    // Returns false when even the crouched height will not fit.
    bool setStature(float scale);
    void setMovement(const Movement&); // May change at any time. Agents are not affected.
    const Movement& movement() const;
    void setVaults(const VaultLimits&); // What the jump button goes over. Agents are not affected.
    void setStrength(float newtons); // With which the character pushes what moves in a shared world. 250 at first.
    void update(double dt,const Drive&);
    const Motion& state() const;
    // Sends the character over something, the way that findVault has found. False
    // while it is climbing or in the air.
    bool vault(const Vault&);
    // Moves the origin along with that of a shared world, after World::shift.
    void shift(glm::vec3 by);
    // Other characters in the same scene, such as people or creatures the game
    // drives. They walk, turn, step up curbs and fall, and push against the
    // player and each other, but do not jump. Returns an id.
    int addAgent(glm::vec3 feet,float facing=0,float stature=1);
    void removeAgent(int id);
    // `velocity` is the wanted ground speed along world X and Z, in m/s.
    void moveAgent(int id,double dt,glm::vec2 velocity,float facing);
    const Motion& agent(int id) const;
    // The same way over things as for the character. Until it is over, moveAgent only passes the time.
    bool vaultAgent(int id,const Vault&);
    void setAgentStrength(int id,float newtons);
    // Passes by bodies that can be moved about and are nowhere longer than
    // `small` metres, as a camera should. Doors and level geometry always count.
    Sweep sweep(glm::vec3 from,glm::vec3 to,float radius,float small=0) const;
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
