#pragma once
#include "Runtime/WorldRuntime.hpp"

namespace be::world {
// One builder per worker. Reset distant generator caches on a long journey.
class TileBuilder {
public:
    explicit TileBuilder(const WorldOptions&);
    WorldTile build(WorldRequest, std::stop_token = {}, const play::Changes& = {});

private:
    uint64_t seed_;
    WorldMaterials materials_;
    size_t pageBytes_;
    unsigned partitions_;
    physics::WallMaterial material_;
    bool interactive_, lighting_, render_;
    ChunkPos base_{};
    std::unique_ptr<Generator> generator_;
    std::unique_ptr<mesh::Mesher> mesher_;
};
} // namespace be::world
