#include "Modules/World/Mesh/Ground.hpp"
#include "Modules/World/Noise.hpp"

#include <algorithm>
#include <cmath>

namespace be::world::mesh {
namespace {

int cell(double v, double metres) { return std::clamp(int(std::floor(v / metres)), 0, Patch::Cells - 1); }

// Pulls the ground to a road: level with it across its width and a little
// beyond, then no steeper than two in three up or down from there. The limit
// grows faster further out, so nothing is left to do at `Shoulder`. At the
// mouth of a tunnel the points up to `behind` it still lie at the road, or
// the slope up to the hill would begin in front of the mouth.
int32_t shaped(int32_t ground, const std::vector<Corridor>& road, int64_t gx, int64_t gz, int64_t behind) {
    int64_t nearest = INT64_MAX, height = 0;
    const Corridor* by = nullptr;
    for (const Corridor& c : road) {
        const int64_t dx = c.bx - c.ax, dz = c.bz - c.az;
        const int64_t run = ((gx - c.ax) * dx + (gz - c.az) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz);
        if ((run < 0 && c.stopA) || (run > One && c.stopB)) {
            const int64_t length = std::max<int64_t>(1, int64_t(isqrt(uint64_t(dx * dx + dz * dz))));
            const int64_t past = (run < 0 ? -run : run - One) * length / One, aside = std::abs((gx - c.ax) * dz - (gz - c.az) * dx) / length;
            if (past > behind || aside > c.half + behind) continue;
        }
        const int64_t t = clampFixed(run, 0, One);
        const int64_t ex = c.ax + dx * t / One - gx, ez = c.az + dz * t / One - gz;
        const int64_t d2 = ex * ex + ez * ez;
        // On a tie the stretch that fills wins: a bridge ends on the bank.
        if (d2 < nearest || (d2 == nearest && c.fills && !by->fills)) nearest = d2, by = &c, height = c.ha + (c.hb - c.ha) * t / One;
    }
    if (!by) return ground;
    const int64_t off = std::max<int64_t>(0, int64_t(isqrt(uint64_t(nearest))) - by->half - 30);
    if (off >= Shoulder) return ground;
    const int64_t give = off * 20 / 3 + off * off * off * 100 / (80 * 80 * 80);
    const int64_t cut = std::min<int64_t>(ground, height + give);
    return int32_t(by->fills ? std::max(cut, height - give) : cut);
}

} // namespace

glm::vec3 Patch::normal(int i, int j) const {
    const float run = float(step) / 5.0f;
    const float east = (height(i + 1, j) - height(i - 1, j)) / run, north = (height(i, j + 1) - height(i, j - 1)) / run;
    return glm::normalize(glm::vec3(-east, 1, north)); // +Z is south.
}

double Patch::bare(glm::dvec2 p) const {
    const double m = metres();
    const int i = cell(p.x, m), j = cell(p.y, m);
    const double u = p.x / m - i, w = p.y / m - j;
    const double a = height(i, j), c = height(i + 1, j + 1);
    if (u >= w) {
        const double b = height(i + 1, j);
        return a + (b - a) * u + (c - b) * w;
    }
    const double d = height(i, j + 1);
    return a + (d - a) * w + (c - d) * u;
}

glm::vec3 Patch::slope(glm::dvec2 p) const {
    const double m = metres();
    const int i = cell(p.x, m), j = cell(p.y, m);
    const float u = float(p.x / m - i), w = float(p.y / m - j);
    return glm::normalize(glm::mix(glm::mix(normal(i, j), normal(i + 1, j), u), glm::mix(normal(i, j + 1), normal(i + 1, j + 1), u), w));
}

const Area* Patch::area(glm::dvec2 p) const {
    const double m = metres();
    for (const uint16_t k : over[size_t(cell(p.y, m) * Cells + cell(p.x, m))])
        if (contains(features.areas[k].ring, p)) return &features.areas[k];
    return nullptr;
}

Patch patch(Generator& world, Tile tile) {
    Patch p;
    p.level = tile.level;
    const ChunkPos c = tile.origin();
    p.ox = int64_t(c.x) * ChunkSize, p.oz = int64_t(c.z) * ChunkSize;
    p.step = int64_t(Spacing[tile.level]) * Decimetres;
    const int64_t span = p.step * Patch::Cells;
    p.features = gather(world, p.ox, p.oz, p.ox + span, p.oz + span, tile.level);
    p.heights.resize(size_t(Patch::Stride * Patch::Stride));
    p.still.resize(p.heights.size());
    for (int j = -1; j <= Patch::Points; ++j)
        for (int i = -1; i <= Patch::Points; ++i) {
            const int64_t x = p.ox + i * p.step, z = p.oz + j * p.step;
            const Sample s = world.sample(x, z);
            int32_t h = s.height;
            p.still[Patch::index(i, j)] = s.still ? s.level : INT32_MIN;
            for (const auto& road : p.features.corridors) h = shaped(h, road, x, z, tile.level == 0 ? 29 : 0); // A grid cell corner to corner.
            p.heights[Patch::index(i, j)] = h;
        }
    sort(p);
    return p;
}

void sort(Patch& p) {
    p.over.assign(size_t(Patch::Cells * Patch::Cells), {});
    const double m = p.metres();
    for (size_t k = 0; k < p.features.areas.size(); ++k) {
        const Area& a = p.features.areas[k];
        for (int j = cell(a.low.y, m); j <= cell(a.high.y, m); ++j)
            for (int i = cell(a.low.x, m); i <= cell(a.high.x, m); ++i) {
                Polygon in = {{i * m, j * m}, {(i + 1) * m, j * m}, {(i + 1) * m, (j + 1) * m}, {i * m, (j + 1) * m}};
                for (size_t e = 0; e < a.ring.size() && !in.empty(); ++e) in = leftOf(in, a.ring[e], a.ring[(e + 1) % a.ring.size()]);
                if (!in.empty()) p.over[size_t(j * Patch::Cells + i)].push_back(uint16_t(k));
            }
    }
}

} // namespace be::world::mesh
