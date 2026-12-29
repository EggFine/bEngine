#pragma once
#include "Modules/BuildingKit/Kit.hpp"
#include "Modules/Character/Motor.hpp"
#include "Modules/Physics/Fracture.hpp"
#include "Modules/Ledger/Ledger.hpp"
#include "Modules/World/Mesh/Mesh.hpp"
#include "Scene/EntityPhysics.hpp"
#include "Runtime/Town.hpp"
#include "Renderer/RoomLight.hpp"
#include <stop_token>

namespace be {
struct WorldRequest {
    world::mesh::Tile tile;
    bool collision{}, interiors{};
    bool operator==(const WorldRequest&) const = default;
};

// Tile-local, placed draws. One page fits one frame's geometry budget.
struct WorldPage {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices, lodIndices;
    std::vector<DrawRange> parts;
    std::vector<RoomLight> rooms; // Lighting-only pages have no geometry.
    size_t bytes() const;
};
struct WorldTile {
    std::vector<WorldPage> pages;
    character::Collision collision;
    size_t buildings{}, interiors{};
    std::shared_ptr<play::District> district;
    // In tile coordinates. Exclude these partitions from static mesh and collision.
    std::vector<physics::WallSpec> walls;
    size_t bytes() const;
};

// GPU adapters retain geometry on upload. place() publishes or rebases the
// draws without uploading the vertices again. Destruction retires both.
struct ResidentPage {
    virtual ~ResidentPage() = default;
    virtual void place(glm::vec3 offset) = 0;
};
struct WorldDisplay {
    virtual ~WorldDisplay() = default;
    virtual std::unique_ptr<ResidentPage> upload(const WorldPage&) = 0;
    virtual size_t availableBytes() const { return SIZE_MAX; }
};

struct WorldMaterials {
    std::array<uint32_t, world::mesh::Surfaces> ground{};
    std::array<uint32_t, building::kit::Surfaces> buildings{};
};
struct WorldObject {
    std::string prefab, data; // Game-owned payload. May include zero bytes.
    glm::vec3 halfExtent{};   // Positive on all axes for a box collider.
    physics::Motion motion = physics::Motion::Free;
    float mass{};
    // A streamed root owns this setting even when instantiate supplies a custom collider.
    physics::CollisionMode collision = physics::CollisionMode::Automatic;
};

struct WorldOptions {
    uint64_t seed{};
    // Horizontal distances in metres. Boundaries promote the whole tile.
    float viewDistance = 512, simulationDistance = 128, interiorDistance = 48;
    float detailDistance = 192, mediumDistance = 768;
    float predictionSeconds = 1, originDistance = 1024;
    unsigned maxTiles = 384, commitsPerFrame = 2;
    size_t uploadBytes = 16u << 20, gpuBytes = 512u << 20;
    double commitMilliseconds = 2; // Soft main-thread limit, checked between uploads.
    WorldMaterials materials;
    bool renderPages = true; // Disable on dedicated servers. Collision and features are unchanged.
    bool roomLighting = false; // Indoor daylight and rain shelter for detailed buildings.
    physics::WallMaterial partitionMaterial=physics::WallMaterial::Classic;
    unsigned partitionsPerTile{}; // Opt in to plain, unperforated interior partitions.
    bool interactive = false; // Generate interaction targets, furniture and navigation.
    // Called on the owning thread for new and restored roots. Add visual
    // children, assets, custom shapes or other game-specific components here.
    std::function<void(scene::Registry&, scene::Entity, const WorldObject&)> instantiate;
    // Optional alternate generator. Called serially on a worker. Results
    // must stay in the tile's frame and respect uploadBytes per page.
    std::function<WorldTile(WorldRequest, std::stop_token)> generate;
};

struct WorldStats {
    size_t tiles{}, desired{}, queued{}, buildings{}, interiors{}, simulationTiles{};
    size_t gpuBytes{}, uploadedBytes{}, commits{}, cancelled{}, rejected{}, originShifts{};
    unsigned pendingSplits{};
    double commitMilliseconds{};
    std::string lastError;
    // Longest dispatch-to-residency time among tiles committed in this update.
    double readyMilliseconds{};
};

// Absolute positions are in metres (+X east, +Z south). The runtime keeps a
// small local coordinate frame for the registry, the motor and the GPU.
std::vector<WorldRequest> planWorld(const WorldOptions&, glm::dvec3 position, glm::dvec3 velocity = {});
ledger::Origin worldOrigin(uint64_t seed);
world::ChunkPos worldChunk(glm::dvec3 position);

class WorldRuntime {
public:
    // The optional display and ledger must outlive the runtime. The ledger
    // must have worldOrigin(options.seed). Without it, changes live in RAM.
    explicit WorldRuntime(WorldOptions, WorldDisplay* = nullptr, ledger::Ledger* = nullptr);
    ~WorldRuntime();
    WorldRuntime(const WorldRuntime&) = delete;
    WorldRuntime& operator=(const WorldRuntime&) = delete;

    // Between frames. Generates asynchronously, commits on this thread.
    // When the focus chunk has collision, steps entities and physics once.
    // Supply input to step the shared player motor as well.
    void update(glm::dvec3 position, double dt, const character::Drive* input = nullptr);
    bool ready(world::ChunkPos) const; // Simulation, including local changes.
    bool settled() const; // No requests in flight. Check stats().rejected.
    void retry(); // Reconsider failed or over-budget requests.
    const WorldStats& stats() const;
    glm::dvec3 origin() const;
    glm::vec3 local(glm::dvec3 absolute) const { return glm::vec3(absolute - origin()); }
    glm::dvec3 absolute(glm::vec3 p) const { return origin() + glm::dvec3(p); }
    scene::Registry& scene();
    play::Town& town();
    character::Motor& motor();
    std::shared_ptr<physics::World> physics() const;
    std::vector<physics::WallKey> walls() const;
    // Valid until the next streaming update. Keep the key, not the pointer.
    physics::BreakableWall* wall(physics::WallKey);

    // Persistent roots migrate with their position. Use globally unique,
    // nonzero keys. Attachments are rebuilt by instantiate.
    scene::Entity spawn(scene::PersistentId, glm::dvec3 position, WorldObject = {});
    void erase(scene::Entity);
    // Snapshot live and unloaded objects together with a game's save head.
    uint64_t save(const std::filesystem::path& head, const std::function<std::string(const ledger::Table&)>& compose);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace be
