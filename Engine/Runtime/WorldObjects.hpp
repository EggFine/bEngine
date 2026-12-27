#pragma once
#include "Runtime/WorldRuntime.hpp"
#include <set>

namespace be::world {
struct ChunkOrder {
    bool operator()(ChunkPos a, ChunkPos b) const { return std::tie(a.x, a.z) < std::tie(b.x, b.z); }
};
using Chunks = std::set<ChunkPos, ChunkOrder>;

// Only roots explicitly spawned through WorldRuntime participate. Characters
// and UI entities owned directly by the game are never retired by streaming.
class Objects {
    struct Tracked { scene::Entity entity; ledger::Key key; };
    struct State {
        WorldObject object;
        glm::dvec3 position{};
        glm::quat rotation{1, 0, 0, 0};
        glm::vec3 scale{1}, velocity{}, spin{};
        bool asleep{};
    };
    std::map<scene::PersistentId, Tracked> live_;
    std::map<ledger::Key, std::string> memory_;
    std::shared_ptr<physics::World> physics_;
    const WorldOptions& options_;
    ledger::Ledger* ledger_;
    static std::string encode(const State&);
    static State decode(const std::string&);
    scene::Entity create(scene::PersistentId, const State&, glm::dvec3 origin);
    void forget(const ledger::Key&);
public:
    scene::Registry scene;
    Objects(std::shared_ptr<physics::World> physics, const WorldOptions& options, ledger::Ledger* ledger)
        : physics_(std::move(physics)), options_(options), ledger_(ledger) {}
    scene::Entity spawn(scene::PersistentId, glm::dvec3, WorldObject, glm::dvec3 origin);
    void erase(scene::Entity);
    void activate(ChunkPos, glm::dvec3 origin);
    void sync(const Chunks& keep, glm::dvec3 origin, int64_t time, bool saving = false);
};
} // namespace be::world
