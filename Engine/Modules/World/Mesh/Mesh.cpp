#include "Modules/World/Mesh/Mesh.hpp"
#include "Modules/World/Mesh/Assembler.hpp"
#include "Modules/World/Mesh/Ground.hpp"
#include "Modules/World/Noise.hpp"

#include <cmath>

namespace be::world::mesh {

const char* name(Surface s) {
    constexpr const char* names[Surfaces] = {"grass", "jungle", "paddy", "field", "orchard", "dirt", "rock", "sand",
                                             "asphalt", "lane", "pavement", "yard", "pad", "concrete", "ballast", "water"};
    return names[size_t(s)];
}

namespace {

// How far the skirts hang down, metres: more than two levels can differ at
// their common edge on ordinary ground.
constexpr float Skirt[Levels] = {2, 8, 30};

// What the ground of a cell is made of, from the layout at its middle and how
// steeply it lies.
Surface material(const Sample& s, const glm::vec3& normal) {
    if (s.water) return Surface::Dirt; // The bed.
    if (normal.y < 0.80f) return Surface::Rock; // Steeper than 37 degrees.
    switch (s.region) {
    case Region::NewCity:
    case Region::OldCity:
    case Region::Town:
    case Region::Suburb: return Surface::Yard;
    case Region::Jungle: return Surface::Jungle;
    case Region::Farmland:
        switch (s.crop) {
        case Crop::Field: return Surface::Field;
        case Crop::Orchard: return Surface::Orchard;
        default: return Surface::Paddy; // Fish ponds too: their water lies on top.
        }
    default: return s.height < 300 && s.height >= 0 ? Surface::Sand : Surface::Grass;
    }
}

Vertex groundVertex(const Patch& p, int i, int j) {
    Vertex v{p.position(i, j), p.normal(i, j), glm::vec4(1)};
    v.uv = {v.position.x, v.position.z};
    v.tangent = glm::vec4(glm::normalize(glm::vec3(1, 0, 0) - v.normal * v.normal.x), 1);
    return v;
}

} // namespace

TileMesh Mesher::build(Tile tile) {
    TileMesh out;
    out.tile = tile;
    const Patch p = patch(*world_, tile);
    Assembler parts;
    // The layout is read every second cell at level 0, whose cells are finer
    // than anything it says about the ground.
    const int coarse = tile.level == 0 ? 2 : 1;
    std::array<Surface, size_t(Patch::Cells * Patch::Cells)> surfaces;
    for (int j = 0; j < Patch::Cells; j += coarse)
        for (int i = 0; i < Patch::Cells; i += coarse) {
            const Sample s = world_->surface(p.ox + (2 * i + coarse) * p.step / 2, p.oz + (2 * j + coarse) * p.step / 2);
            const Surface m = material(s, p.normal(i + coarse / 2, j + coarse / 2));
            for (int b = 0; b < coarse; ++b)
                for (int a = 0; a < coarse; ++a) surfaces[size_t((j + b) * Patch::Cells + i + a)] = m;
        }
    for (int j = 0; j < Patch::Cells; ++j)
        for (int i = 0; i < Patch::Cells; ++i) {
            const Surface s = surfaces[size_t(j * Patch::Cells + i)];
            const auto corner = [&](int a, int b) { return parts.shared(s, true, Patch::index(a, b), groundVertex(p, a, b)); };
            const uint32_t sw = corner(i, j), se = corner(i + 1, j), ne = corner(i + 1, j + 1), nw = corner(i, j + 1);
            parts.triangle(s, true, sw, se, ne);
            parts.triangle(s, true, sw, ne, nw);
        }
    // Skirts hang from the rim, facing out, in the colour of the cell inside.
    const auto skirt = [&](int ai, int aj, int bi, int bj, int ci, int cj) {
        const Surface s = surfaces[size_t(cj * Patch::Cells + ci)];
        const Vertex a = groundVertex(p, ai, aj), b = groundVertex(p, bi, bj);
        Vertex c = b, d = a;
        c.position.y -= Skirt[tile.level], d.position.y -= Skirt[tile.level];
        // Keeps the normals of the ground above, so the seam is not shaded.
        const uint32_t n = parts.loose(s, false, a);
        parts.loose(s, false, b), parts.loose(s, false, c), parts.loose(s, false, d);
        parts.triangle(s, false, n, n + 3, n + 2);
        parts.triangle(s, false, n, n + 2, n + 1);
    };
    constexpr int last = Patch::Cells;
    for (int k = 0; k < last; ++k) {
        skirt(k, 0, k + 1, 0, k, 0);                   // South.
        skirt(k + 1, last, k, last, k, last - 1);      // North.
        skirt(last, k, last, k + 1, last - 1, k);      // East.
        skirt(0, k + 1, 0, k, 0, k);                   // West.
    }
    parts.finish(out);
    return out;
}

float Mesher::height(const WorldPos& at) {
    const Tile tile{0, at.chunk.x, at.chunk.z};
    auto it = patches_.find(cellKey(tile.x, tile.z));
    if (it == patches_.end()) {
        if (patches_.size() >= 256) patches_.clear(); // About 1.3 MB; asked again, a patch comes out the same.
        it = patches_.emplace(cellKey(tile.x, tile.z), std::make_shared<Patch>(patch(*world_, tile))).first;
    }
    return it->second->at(float(at.x) / 10.0f, float(at.z) / 10.0f);
}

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
