#include "Modules/World/Mesh/Mesh.hpp"

#include <cmath>

namespace be::world::mesh {

const char* name(Surface s) {
    constexpr const char* names[Surfaces] = {"grass", "jungle", "paddy", "field", "orchard", "dirt", "rock", "sand",
                                             "asphalt", "lane", "pavement", "yard", "pad", "concrete", "ballast", "water"};
    return names[size_t(s)];
}

TileMesh Mesher::build(Tile tile) {
    TileMesh out;
    out.tile = tile;
    return out;
}

float Mesher::height(const WorldPos& p) { return float(world_->sample(p).height) / 100.0f; }

bool Mesher::deck(const WorldPos&, float&) { return false; }

std::vector<Placement> Mesher::plots(ChunkPos c) {
    std::vector<Placement> out;
    const int64_t ox = int64_t(c.x) * ChunkSize, oz = int64_t(c.z) * ChunkSize;
    for (const Plot* p : world_->plots(c)) {
        Placement at;
        at.plot = *p;
        at.turn = glm::vec2(float(p->dirX), float(p->dirZ)) / float(Unit);
        at.yaw = std::atan2(at.turn.y, at.turn.x);
        at.ground = float(p->height) / 100.0f;
        at.centre = {float(p->gx - ox) / 10.0f, at.ground, -float(p->gz - oz) / 10.0f};
        // From the centre back along the front and out to the street.
        const float w = float(p->width) / 20.0f, d = float(p->depth) / 20.0f;
        at.corner = at.centre + glm::vec3(-at.turn.x * w + at.turn.y * d, 0, at.turn.y * w + at.turn.x * d);
        out.push_back(at);
    }
    return out;
}

} // namespace be::world::mesh
