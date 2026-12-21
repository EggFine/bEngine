// Geometry of the world layout: tiles meet, the ground height answers as the
// triangles lie. `bEngineWorldMeshTests --obj <directory>` writes tiles around
// a town for a look in any 3D viewer.
#include "Modules/World/Mesh/Mesh.hpp"
#include "Core/Deterministic.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>

namespace {
using namespace be::world;
using namespace be::world::mesh;
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
constexpr uint64_t Seed = 20261221;

// The middle of the first city or town of a region, nearest the origin first.
Settlement place(Generator& g, Region region, SettlementKind kind) {
    for (int64_t r = 0; r < 40; ++r)
        for (int64_t z = -r; z <= r; ++z)
            for (int64_t x = -r; x <= r; ++x)
                if (std::max(std::abs(x), std::abs(z)) == r)
                    for (const Settlement& s : g.settlements(x, z))
                        if (s.kind == kind && (kind == SettlementKind::Village || g.sample(s.gx, s.gz).region == region)) return s;
    throw std::runtime_error("No such place");
}

// Places that exercise everything: a city, a town, a village and open country.
std::vector<ChunkPos> samples(Generator& g) {
    std::vector<ChunkPos> out;
    for (const Settlement& s : {place(g, Region::OldCity, SettlementKind::City), place(g, Region::NewCity, SettlementKind::City),
                                place(g, Region::Town, SettlementKind::Town), place(g, Region::Jungle, SettlementKind::Village)}) {
        const ChunkPos c = WorldPos::at(s.gx, s.gz).chunk;
        out.insert(out.end(), {c, {c.x + 3, c.z - 2}, {c.x - 7, c.z + 5}});
    }
    be::det::Rng rng(be::det::child(Seed, 9));
    for (int i = 0; i < 8; ++i) out.push_back({rng.range(-300, 300), rng.range(-300, 300)});
    return out;
}

// Heights of the solid triangles along one edge of a tile, by position.
std::map<int, std::pair<float, float>> rim(const TileMesh& t, bool alongX, float at) {
    std::map<int, std::pair<float, float>> out;
    for (const Range& r : t.ranges) {
        if (!r.solid) continue;
        for (uint32_t k = r.firstIndex; k < r.firstIndex + r.indexCount; ++k) {
            const glm::vec3& p = t.vertices[t.indices[k]].position;
            if (std::abs((alongX ? p.z : p.x) - at) > 1e-3f) continue;
            const int key = int(std::lround((alongX ? p.x : p.z) * 1000));
            const auto [it, added] = out.try_emplace(key, p.y, p.y);
            if (!added) it->second = {std::min(it->second.first, p.y), std::max(it->second.second, p.y)};
        }
    }
    return out;
}

void seams(Generator& g) {
    Mesher m(g);
    int64_t compared = 0;
    for (const ChunkPos& c : samples(g))
        for (int level = 0; level < Levels; ++level) {
            const Tile t = tileAt(c, level);
            const TileMesh here = m.build(t), east = m.build(Tile{level, t.x + 1, t.z}), north = m.build(Tile{level, t.x, t.z + 1});
            const auto same = [&](const auto& a, const auto& b) {
                // Points of one side that the other also has must agree; grid points are on both.
                int64_t found = 0;
                for (const auto& [key, y] : a) {
                    const auto it = b.find(key);
                    if (it == b.end()) continue;
                    ++found;
                    check(std::abs(it->second.first - y.first) < 2e-3f && std::abs(it->second.second - y.second) < 2e-3f, "Tiles do not meet at their edge");
                }
                check(found >= 33, "Tiles share too few points along their edge");
                compared += found;
            };
            same(rim(here, false, t.size()), rim(east, false, 0));
            same(rim(here, true, -t.size()), rim(north, true, 0));
        }
    std::printf("Seams: %lld points on the edges of neighbours agree\n", (long long)compared);
}

// The solid triangle under a point of a level 0 tile; the highest if several.
bool under(const TileMesh& t, float x, float z, float& y) {
    bool found = false;
    for (const Range& r : t.ranges) {
        if (!r.solid) continue;
        for (uint32_t k = r.firstIndex; k < r.firstIndex + r.indexCount; k += 3) {
            const glm::vec3 &a = t.vertices[t.indices[k]].position, &b = t.vertices[t.indices[k + 1]].position, &c = t.vertices[t.indices[k + 2]].position;
            const float den = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
            if (std::abs(den) < 1e-7f) continue; // Upright.
            const float u = ((x - a.x) * (c.z - a.z) - (c.x - a.x) * (z - a.z)) / den, w = ((b.x - a.x) * (z - a.z) - (x - a.x) * (b.z - a.z)) / den;
            if (u < -1e-4f || w < -1e-4f || u + w > 1.0001f) continue;
            const float h = a.y + (b.y - a.y) * u + (c.y - a.y) * w;
            y = found ? std::max(y, h) : h;
            found = true;
        }
    }
    return found;
}

void heights(Generator& g) {
    Mesher m(g);
    be::det::Rng rng(be::det::child(Seed, 10));
    double worst = 0;
    int64_t tried = 0;
    for (const ChunkPos& c : samples(g)) {
        const TileMesh t = m.build(c);
        for (int k = 0; k < 60; ++k, ++tried) {
            const WorldPos p{c, rng.range(0, ChunkSize - 1), rng.range(0, ChunkSize - 1)};
            float y;
            check(under(t, float(p.x) / 10, -float(p.z) / 10, y), "The ground has a hole");
            worst = std::max(worst, double(std::abs(y - m.height(p))));
        }
    }
    std::printf("Heights: %lld points, at most %.4f m between the mesh and height()\n", (long long)tried, worst);
    check(worst < 0.005, "The ground height differs from the mesh");
}

void shape(Generator& g) {
    Mesher m(g);
    int64_t vertices = 0, triangles = 0, tiles = 0;
    for (const ChunkPos& c : samples(g))
        for (int level = 0; level < Levels; ++level) {
            const TileMesh t = m.build(c, level);
            ++tiles, vertices += int64_t(t.vertices.size()), triangles += int64_t(t.indices.size() / 3);
            uint32_t next = 0;
            for (const Range& r : t.ranges) {
                check(r.firstIndex == next && r.indexCount > 0 && r.indexCount % 3 == 0, "Ranges do not cover the indices in order");
                next += r.indexCount;
                for (uint32_t k = r.firstIndex; k < next; ++k) {
                    const be::Vertex& v = t.vertices.at(t.indices[k]);
                    check(glm::distance(v.position, r.centre) <= r.radius + 0.01f, "A range is bigger than its sphere");
                    check(std::abs(glm::length(v.normal) - 1) < 1e-3f, "A normal is not of length one");
                }
                if (!r.solid) continue;
                for (uint32_t k = r.firstIndex; k < next; k += 3) {
                    const glm::vec3 &a = t.vertices[t.indices[k]].position, &b = t.vertices[t.indices[k + 1]].position, &d = t.vertices[t.indices[k + 2]].position;
                    check(glm::cross(b - a, d - a).y > -1e-3f, "Ground faces down");
                }
            }
            check(next == t.indices.size(), "Indices outside every range");
        }
    std::printf("Tiles: %lld, on average %lld vertices and %lld triangles\n", (long long)tiles, (long long)(vertices / tiles), (long long)(triangles / tiles));
}

void timing(Generator& g) {
    Mesher m(g);
    const Settlement town = place(g, Region::OldCity, SettlementKind::City);
    const ChunkPos c = WorldPos::at(town.gx, town.gz).chunk;
    for (int level = 0; level < Levels; ++level) {
        const Tile first = tileAt(c, level);
        m.build(first);
        const auto start = std::chrono::steady_clock::now();
        for (int k = 0; k < 9; ++k) m.build(Tile{level, first.x + k % 3, first.z + 1 + k / 3});
        std::printf("Level %d: %.1f ms a tile in an old city\n", level,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 9);
    }
}

// Tiles around a point as one OBJ per level, materials named by surface.
void obj(Generator& g, const std::string& directory, const std::string& tag, const Settlement& at) {
    Mesher m(g);
    const ChunkPos c = WorldPos::at(at.gx, at.gz).chunk;
    std::ofstream f(directory + "/" + tag + ".obj");
    uint32_t base = 1;
    for (int z = -3; z <= 3; ++z)
        for (int x = -3; x <= 3; ++x) {
            const TileMesh t = m.build(ChunkPos{c.x + x, c.z + z});
            for (const be::Vertex& v : t.vertices) f << "v " << v.position.x + float(x) * 64 << ' ' << v.position.y << ' ' << v.position.z - float(z) * 64 << '\n';
            for (const Range& r : t.ranges) {
                f << "usemtl " << name(r.surface) << '\n';
                for (uint32_t k = r.firstIndex; k < r.firstIndex + r.indexCount; k += 3)
                    f << "f " << base + t.indices[k] << ' ' << base + t.indices[k + 1] << ' ' << base + t.indices[k + 2] << '\n';
            }
            base += uint32_t(t.vertices.size());
        }
}

} // namespace

int main(int argc, char** argv) {
    try {
        Generator g(Seed);
        if (argc > 2 && std::string(argv[1]) == "--obj") {
            obj(g, argv[2], "old_city", place(g, Region::OldCity, SettlementKind::City));
            obj(g, argv[2], "new_city", place(g, Region::NewCity, SettlementKind::City));
            obj(g, argv[2], "town", place(g, Region::Town, SettlementKind::Town));
            obj(g, argv[2], "village", place(g, Region::Jungle, SettlementKind::Village));
            return 0;
        }
        shape(g);
        seams(g);
        heights(g);
        timing(g);
        std::printf("World mesh tests passed.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
