#pragma once
#include "Modules/Physics/World.hpp"
#include <compare>
#include <string>
#include <utility>

namespace be::physics {
// Stable identity of the original partition. Cell numbers start at the
// bottom left and run along local +X, then up. A running Id is never saved.
struct WallKey {
    uint64_t building{};
    int32_t floor{}, source{};
    auto operator<=>(const WallKey&) const = default;
};
struct WallSpec {
    WallKey key;
    Pose base; // Centre of the bottom edge in world space. Thickness along Z.
    glm::vec3 size{4,3,.15f};
    uint16_t columns=8,rows=6;
    float density=900, strength=100, anchorStrength=35; // kg/m³ and two impulse thresholds in Ns.
    unsigned maxDebris=64; // Budget in moving or sleeping groups, excluding the attached wall.
    glm::vec3 cellSize() const;
    glm::vec3 debrisSize() const; // Fired brick without the mortar on its four sides.
    glm::vec3 cellCentre(uint16_t cell) const; // In the wall's frame.
};
inline constexpr uint16_t Foundation=0xffff;
struct Bond {
    uint16_t a{},b{}; // b == Foundation for a ground anchor
    float strength{};
};
struct WallBlow {
    uint64_t serial{};
    glm::vec3 point{},impulse{}; // Wall-local metres and Ns.
};
struct DebrisState {
    std::vector<uint16_t> cells;
    Pose pose; // Centroid and rotation relative to the base.
    glm::vec3 velocity{},spin{};
    bool asleep{};
};
struct WallState {
    uint64_t serial{};
    std::vector<uint16_t> broken; // Bond indices.
    std::vector<std::pair<uint16_t,float>> strengths;
    std::vector<DebrisState> debris;
    std::vector<WallBlow> queued;
};
struct Fracture {
    uint64_t step{};
    WallKey wall;
    std::vector<uint16_t> broken;
    std::vector<std::vector<uint16_t>> detached;
    unsigned anchors{},supported{},merged{};
    std::string error; // On failure nothing broke and no impulse was applied.
};
struct WallPiece {
    uint16_t cell{};
    Id body=Id::None;
    Pose pose;
    bool attached{};
};

// Owns its fixed collider and all detached bodies. The World must outlive it.
// A released group moves as one solid for the rest of its lifetime.
class BreakableWall {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    BreakableWall(World&,WallSpec,const WallState& = {});
    ~BreakableWall();
    const WallSpec& spec() const;
    glm::vec3 cellSize() const;
    glm::vec3 centre(uint16_t cell) const; // Original world position.
    std::span<const Bond> bonds() const;
    void strength(uint16_t bond,float newtonsSeconds);
    // Queue a world-space impact for the next fixed step. Serials increase
    // per wall. A repeated/older serial or a miss returns false.
    bool hit(uint64_t serial,glm::vec3 point,glm::vec3 impulse);
    std::span<const Fracture> events() const; // All steps of the latest update.
    Id fixed() const;
    unsigned anchors() const;
    unsigned supported() const;
    unsigned groups() const;
    Id groupBody(unsigned index) const; // In save().debris order. The wall retains ownership.
    std::vector<WallPiece> pieces(bool interpolate=true) const;
    WallState save() const;
};
} // namespace be::physics
