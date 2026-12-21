#include "Modules/World/Mesh/Ground.hpp"

#include <algorithm>

namespace be::world::mesh {

glm::vec3 Patch::normal(int i, int j) const {
    const float run = float(step) / 5.0f;
    const float east = (height(i + 1, j) - height(i - 1, j)) / run, north = (height(i, j + 1) - height(i, j - 1)) / run;
    return glm::normalize(glm::vec3(-east, 1, north)); // +Z is south.
}

float Patch::at(float east, float north) const {
    const float metres = float(step) / 10.0f;
    const int i = std::clamp(int(east / metres), 0, Cells - 1), j = std::clamp(int(north / metres), 0, Cells - 1);
    const float u = east / metres - float(i), w = north / metres - float(j);
    const float a = height(i, j), c = height(i + 1, j + 1);
    if (u >= w) {
        const float b = height(i + 1, j);
        return a + (b - a) * u + (c - b) * w;
    }
    const float d = height(i, j + 1);
    return a + (d - a) * w + (c - d) * u;
}

int32_t shaped(Generator& world, int64_t gx, int64_t gz) { return world.sample(gx, gz).height; }

Patch patch(Generator& world, Tile tile) {
    Patch p;
    const ChunkPos c = tile.origin();
    p.ox = int64_t(c.x) * ChunkSize, p.oz = int64_t(c.z) * ChunkSize;
    p.step = int64_t(Spacing[tile.level]) * Decimetres;
    p.heights.resize(size_t(Patch::Stride * Patch::Stride));
    for (int j = -1; j <= Patch::Points; ++j)
        for (int i = -1; i <= Patch::Points; ++i) p.heights[Patch::index(i, j)] = shaped(world, p.ox + i * p.step, p.oz + j * p.step);
    return p;
}

} // namespace be::world::mesh
