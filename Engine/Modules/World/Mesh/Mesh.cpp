#include "Modules/World/Mesh/Ground.hpp"
#include "Modules/World/Noise.hpp"

#include <algorithm>
#include <cmath>

namespace be::world::mesh {

const char* name(Surface s) {
    constexpr const char* names[Surfaces] = {"grass", "jungle", "paddy", "field", "orchard", "dirt", "rock", "sand",
                                             "asphalt", "lane", "pavement", "yard", "pad", "concrete", "ballast", "water"};
    return names[size_t(s)];
}

const Patch& Mesher::ground(ChunkPos c) {
    const uint64_t key = cellKey(c.x, c.z);
    auto it = patches_.find(key);
    if (it == patches_.end()) {
        if (patches_.size() >= 256) patches_.clear(); // A few megabytes; asked again, a patch comes out the same.
        it = patches_.emplace(key, std::make_shared<Patch>(patch(*world_, Tile{0, c.x, c.z}))).first;
    }
    return *it->second;
}

float Mesher::height(const WorldPos& at) { return float(ground(at.chunk).at({double(at.x) / 10, double(at.z) / 10})); }

bool Mesher::deck(const WorldPos& at, float& height) {
    const glm::dvec2 q(double(at.x) / 10, double(at.z) / 10);
    bool found = false;
    for (const Deck& d : ground(at.chunk).features.decks) {
        if (!contains(d.ring(), q)) continue;
        const float h = float(d.height(q));
        height = found ? std::max(height, h) : h;
        found = true;
    }
    return found;
}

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
