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
// Normalised impulse below onset does no damage. A zero rate preserves
// single-hit fracture. The curve only applies to subcritical impacts.
struct DamageLaw {
    float onset=.4f,rate{},exponent=1.f;
    bool operator==(const DamageLaw&) const = default;
};
enum class WallMaterial { Classic,Brick,Wood };
enum class MemberKind { Beam,Slab };
// A member spans its supports. It remains fixed as long as at least one
// named cell or earlier member still has a path to the foundation.
struct MemberSpec {
    uint64_t tag{};
    MemberKind kind{};
    glm::vec3 centre{},size{}; // In the wall's frame, full dimensions.
    float mass{};
    std::vector<uint16_t> cells,parents;
    bool operator==(const MemberSpec&) const = default;
};
struct WallSpec {
    WallKey key;
    Pose base; // Centre of the bottom edge in world space. Thickness along Z.
    glm::vec3 size{4,3,.15f};
    uint16_t columns=8,rows=6;
    float density=900, strength=100, anchorStrength=35; // kg/m³ and two impulse thresholds in Ns.
    unsigned maxDebris=64; // Budget in moving or sleeping groups, excluding the attached wall.
    WallMaterial material=WallMaterial::Classic;
    DamageLaw fatigue;
    bool secondary{};
    unsigned splitsPerStep=2; // Secondary recooks per wall and fixed step.
    std::vector<MemberSpec> members;
    void preset(WallMaterial); // Sets density, strengths, fatigue and secondary.
    glm::vec3 cellSize() const;
    glm::vec3 debrisSize() const; // Fired brick without the mortar on its four sides.
    glm::vec3 cellCentre(uint16_t cell) const; // In the wall's frame.
};
inline constexpr uint16_t Foundation=0xffff;
struct Bond {
    uint16_t a{},b{}; // b == Foundation for a ground anchor
    float strength{},damage{}; // Fraction in [0,1], 1 means broken.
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
struct MemberState {
    uint64_t tag{};
    Pose pose;
    glm::vec3 velocity{},spin{};
    bool released{},asleep{};
};
struct PendingSplit {
    uint16_t source{}; // Lowest original cell of the moving group.
    std::vector<uint16_t> bonds;
    bool operator==(const PendingSplit&) const = default;
};
struct WallState {
    uint64_t serial{};
    std::vector<uint16_t> broken; // Bond indices.
    std::vector<std::pair<uint16_t,float>> strengths;
    std::vector<DebrisState> debris;
    std::vector<WallBlow> queued;
    std::vector<std::pair<uint16_t,float>> damage; // Sparse, intact bonds only.
    std::vector<PendingSplit> pending;
    std::vector<MemberState> members;
};
struct Fracture {
    uint64_t step{};
    WallKey wall;
    std::vector<uint16_t> broken;
    std::vector<std::vector<uint16_t>> detached;
    unsigned anchors{},supported{},merged{};
    std::string error; // On failure nothing broke and no impulse was applied.
    uint16_t source=Foundation; // Otherwise the original moving group's lowest cell.
    std::vector<uint16_t> damaged;
    std::vector<uint64_t> released; // Stable member tags in dependency order.
    bool deferred{};
    unsigned pending{};
};
struct WallPiece {
    uint16_t cell{};
    Id body=Id::None;
    Pose pose;
    bool attached{};
};

// Owns its fixed collider and all detached bodies. The World must outlive it.
// Group and body IDs can change on fracture. Use cell IDs and member tags for replay.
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
    Id memberBody(unsigned index) const; // In spec().members order.
    bool attached(uint16_t cell) const;
    unsigned pending() const;
    uint64_t revision() const; // Changes to bonds, independent of body motion.
    // Cut selected intact seams of one moving group at the next step.
    // For tools and controlled demolition. This command supplies no impulse.
    bool separate(uint16_t cell,std::span<const uint16_t> bonds);
    std::vector<WallPiece> pieces(bool interpolate=true) const;
    WallState save() const;
};
} // namespace be::physics
