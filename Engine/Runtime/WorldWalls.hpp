#pragma once
#include "Runtime/WorldRuntime.hpp"
#include <map>

namespace be::world {
size_t wallBytes(const physics::WallSpec&);
std::string encodeWall(const physics::WallSpec&,const physics::WallState&);
physics::WallState decodeWall(const physics::WallSpec&,const std::string&);

struct ResidentWall {
    std::unique_ptr<physics::BreakableWall> wall;
    std::unique_ptr<ResidentPage> page;
    std::vector<physics::Pose> visible; // One tile-local pose per debris group.
    std::vector<physics::Pose> members;
    uint64_t revision{};
    bool dirty{};
    void stage(WorldDisplay&, const physics::WallSpec&, const physics::WallState&, const WorldOptions&);
    bool draw(WorldDisplay&, const physics::World&, glm::vec3 offset, const WorldOptions&, WorldStats&);
};

// Fragments remain with the tile that owns their wall. They never also
// enter the ordinary persistent-entity or World::take paths.
class WallStore {
    ledger::Ledger* ledger_;
    std::map<ledger::Key,std::string> memory_;
public:
    explicit WallStore(ledger::Ledger* book) : ledger_(book) {}
    physics::WallState load(ChunkPos, const physics::WallSpec&) const;
    void store(ChunkPos, const ResidentWall&, int64_t tick);
};
} // namespace be::world
