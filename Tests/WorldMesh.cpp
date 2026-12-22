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
#include <stdexcept>
#include <string>
#include <thread>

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

// The ground or road triangle under a point of a level 0 tile; the highest if
// several, which is the deck on a bridge.
bool under(const TileMesh& t, float x, float z, float& y) {
    bool found = false;
    for (const Range& r : t.ranges) {
        // Far off, rivers are painted on the ground.
        const bool ground = r.solid || (t.tile.level > 0 && r.surface == Surface::Water);
        if (!ground || r.surface == Surface::Concrete) continue;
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

// The ground on either side of the common edge of two tiles is the same, all
// along it: half a millimetre inside each, their triangles are at one height.
void seams(Generator& g) {
    Mesher m(g);
    int64_t compared = 0, kerbs = 0;
    double worst = 0;
    for (const ChunkPos& c : samples(g))
        for (int level = 0; level < Levels; ++level) {
            const Tile t = tileAt(c, level);
            const TileMesh here = m.build(t), east = m.build(Tile{level, t.x + 1, t.z}), north = m.build(Tile{level, t.x, t.z + 1});
            const float size = t.size(), hair = 5e-4f;
            for (int k = 0; k < 97; ++k) {
                const float along = size * (float(k) + 0.37f) / 97;
                for (const bool side : {false, true}) {
                    float a = 0, b = 0;
                    const bool found = side ? under(here, size - hair, -along, a) && under(east, hair, -along, b)
                                            : under(here, along, -size + hair, a) && under(north, along, -hair, b);
                    check(found, "A tile has a hole at its edge");
                    ++compared;
                    if (std::abs(a - b) < 0.01f) worst = std::max(worst, double(std::abs(a - b)));
                    else ++kerbs; // The edge of a kerb or a pad falls on the edge of the tile.
                }
            }
        }
    std::printf("Seams: %lld points along the edges of neighbours, at most %.4f m apart; %lld on a step\n", (long long)compared, worst, (long long)kerbs);
    check(kerbs * 1000 < compared, "Tiles do not meet at their edges");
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
            const float x = float(p.x) / 10, z = -float(p.z) / 10;
            float mine = 0, theirs = 0;
            check(std::abs(t.height(x, z) - m.height(p)) < 0.005f && t.deck(x, z, mine) == m.deck(p, theirs) && std::abs(mine - theirs) < 0.005f, "A tile and its mesher answer differently");
            float top = m.height(p), over;
            if (m.deck(p, over)) top = std::max(top, over);
            worst = std::max(worst, double(std::abs(y - top)));
        }
    }
    // A tile answers for itself: on other threads, with the mesher at work.
    const auto places = samples(g);
    const TileMesh kept = m.build(places.front());
    std::vector<float> before, after(1000);
    const auto ask = [&](int k) { return kept.height(float(k % 64), -float(k * 7 % 64)); };
    for (int k = 0; k < 1000; ++k) before.push_back(ask(k));
    std::thread reader([&] {
        for (int round = 0; round < 20; ++round)
            for (int k = 0; k < 1000; ++k) after[size_t(k)] = ask(k);
    });
    for (const ChunkPos& c : places) m.build(c);
    reader.join();
    check(before == after, "A tile changed while its mesher worked");
    check(kept.plots.size() == m.plots(places.front()).size(), "A tile lacks its plots");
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
                // Far off, rivers are painted on the ground.
        const bool ground = r.solid || (t.tile.level > 0 && r.surface == Surface::Water);
        if (!ground || r.surface == Surface::Concrete) continue; // Walls and the undersides of bridges.
                for (uint32_t k = r.firstIndex; k < next; k += 3) {
                    const glm::vec3 &a = t.vertices[t.indices[k]].position, &b = t.vertices[t.indices[k + 1]].position, &d = t.vertices[t.indices[k + 2]].position;
                    check(glm::cross(b - a, d - a).y > -1e-3f, "Ground faces down");
                }
            }
            check(next == t.indices.size(), "Indices outside every range");
        }
    std::printf("Tiles: %lld, on average %lld vertices and %lld triangles\n", (long long)tiles, (long long)(vertices / tiles), (long long)(triangles / tiles));
}

// Roads between settlements lie on the ground: level across, at the height
// the layout gave them, and on a deck over water.
void roads(Generator& g) {
    Mesher m(g);
    double worst = 0, tilt = 0, sunk = -100;
    int64_t besides = 0;
    int64_t points = 0, decks = 0;
    for (int64_t cell = 0; cell < 25; ++cell)
        for (const Link* l : g.links(cell % 5 - 2, cell / 5 - 2)) {
            // The ends run into towns and villages, where streets decide.
            for (size_t i = 8; i + 9 < l->points.size(); ++i) {
                const LinkPoint &a = l->points[i], &b = l->points[i + 1];
                if ((a.flags | l->points[i - 1].flags | b.flags) & (Tunnel | Streets)) continue;
                if (!(a.flags & Bridge) && i % 5) continue;
                const glm::dvec2 d = glm::normalize(glm::dvec2(double(b.gx - a.gx), double(b.gz - a.gz)));
                const int64_t x = (a.gx + b.gx) / 2, z = (a.gz + b.gz) / 2;
                const double middle = double(a.height + b.height) / 200;
                const WorldPos at = WorldPos::at(x, z);
                float over;
                if (a.flags & Bridge) {
                    ++decks;
                    check(m.deck(at, over), "A bridge has no deck");
                    check(std::abs(over - middle) < 0.05, "A deck lies at another height than its road");
                    const Sample s = g.sample(x, z);
                    if (s.water) sunk = std::max(sunk, double(s.level) / 100 - over);
                    continue;
                }
                const double w = l->kind == LinkKind::Highway ? 5.5 : 2.5;
                const float here = m.height(at), left = m.height(WorldPos::at(x - int64_t(d.y * w * 10), z + int64_t(d.x * w * 10))),
                            right = m.height(WorldPos::at(x + int64_t(d.y * w * 10), z - int64_t(d.x * w * 10)));
                // Where two roads run side by side the bigger one shapes the ground.
                const bool beside = std::ranges::any_of(g.linksNear(x - 500, z - 500, x + 500, z + 500), [&](const Link* o) {
                    return o != l && std::ranges::any_of(o->points, [&](const LinkPoint& q) { return std::abs(q.gx - x) < 500 && std::abs(q.gz - z) < 500; });
                });
                if (beside) {
                    ++besides;
                    continue;
                }
                ++points;
                worst = std::max(worst, std::abs(here - middle));
                tilt = std::max(tilt, double(std::abs(left - right)));
            }
        }
    std::printf("Roads: %lld points (%lld more beside another road), at most %.2f m off their height and %.2f m between their edges; %lld decks, the lowest %.2f m over the water\n",
                (long long)points, (long long)besides, worst, tilt, (long long)decks, -sunk);
    check(points > 200 && decks > 3, "Too few roads to tell");
    check(worst < 0.6 && tilt < 0.6, "A road hangs in the air or lies in the ground");
    check(sunk < 0, "A bridge lies under water");
}

// Plots are level from corner to corner, at the height of the street outside
// the door, and each belongs to one chunk.
void plots(Generator& g) {
    Mesher m(g);
    int64_t count = 0, tall = 0;
    double worst = 0, sill = 0, wall = 0;
    std::vector<ChunkPos> chunks;
    const auto centres = samples(g);
    for (size_t k = 0; k < 12; k += 3) // The middle of each place.
        for (int n = 0; n < 25; ++n) chunks.push_back({centres[k].x + n % 5 - 2, centres[k].z + n / 5 - 2});
    for (const ChunkPos& c : chunks) {
        const auto here = m.plots(c);
        for (const Placement& at : here) {
            const Plot& p = at.plot;
            check(WorldPos::at(p.gx, p.gz).chunk == c, "A plot came with the wrong chunk");
            check(std::abs(glm::length(at.turn) - 1) < 1e-3f && std::abs(std::cos(at.yaw) - at.turn.x) < 1e-3f, "The turn and the yaw of a plot differ");
            if (p.use == LandUse::Green) continue;
            ++count;
            // In the frame of the building: x along the front, -z into the plot.
            const auto world = [&](float x, float in) {
                const glm::vec3 q = at.corner + glm::vec3(x * at.turn.x - in * at.turn.y, 0, -x * at.turn.y - in * at.turn.x);
                return WorldPos::at(int64_t(c.x) * ChunkSize + std::llround(q.x * 10), int64_t(c.z) * ChunkSize - std::llround(q.z * 10));
            };
            const float w = float(p.width) / 10, d = float(p.depth) / 10;
            for (const auto& [x, in] : {std::pair{0.5f, 0.5f}, {w - 0.5f, 0.5f}, {w - 0.5f, d - 0.5f}, {0.5f, d - 0.5f}, {w / 2, d / 2}})
                worst = std::max(worst, double(std::abs(m.height(world(x, in)) - at.ground)));
            const float step = std::abs(m.height(world(w / 2, -1.5f)) - at.ground);
            sill = std::max(sill, double(step));
            // The ground next to it on every side, or the wall up or down to it.
            for (const auto& [x, in] : {std::pair{-0.6f, 0.5f}, {-0.6f, d / 2}, {-0.6f, d + 0.6f}, {w / 2, d + 0.6f}, {w + 0.6f, d + 0.6f}, {w + 0.6f, d / 2}, {w + 0.6f, 0.5f}}) {
                const float beside = std::abs(m.height(world(x, in)) - at.ground);
                wall = std::max(wall, double(beside));
                tall += beside > 1;
            }
        }
    }
    std::printf("Plots: %lld, level to %.3f m, at most %.2f m between door and street; steps around them up to %.2f m, %lld over 1 m\n",
                (long long)count, worst, sill, wall, (long long)tall);
    check(count > 500, "Too few plots to tell");
    check(worst < 0.01, "A plot is not level");
    check(sill < 0.15, "A door does not open on its street");
    check(wall <= 2.5, "A wall around a plot is taller than 2.5 m");
}

// Every tunnel has a mouth at both ends: the road runs level into it and the
// hill stands over it.
void tunnels(Generator& g) {
    Mesher m(g);
    int64_t mouths = 0, besides = 0;
    double gap = 0;
    for (int64_t cell = 0; cell < 225 && mouths < 12; ++cell)
        for (const Link* l : g.links(cell % 15 - 7, cell / 15 - 7))
            for (size_t i = 1; i + 1 < l->points.size(); ++i) {
                const bool in = l->points[i].flags & Tunnel, was = l->points[i - 1].flags & Tunnel;
                if (in == was || ((in ? l->points[i - 1] : l->points[i]).flags & (Bridge | Streets))) continue;
                const LinkPoint &at = l->points[i], &road = l->points[in ? i - 1 : i + 1];
                const TileMesh t = m.build(WorldPos::at(at.gx, at.gz).chunk);
                // Half way back to the last open point the ground is the road.
                const WorldPos out = WorldPos::at(at.gx + (road.gx - at.gx) / 4, at.gz + (road.gz - at.gz) / 4);
                // Where a bigger road runs beside it, that one shapes the ground.
                const bool beside = std::ranges::any_of(g.linksNear(at.gx - 600, at.gz - 600, at.gx + 600, at.gz + 600), [&](const Link* o) {
                    return o != l && std::ranges::any_of(o->points, [&](const LinkPoint& q) { return std::abs(q.gx - at.gx) < 600 && std::abs(q.gz - at.gz) < 600; });
                });
                if (beside) ++besides;
                else gap = std::max(gap, std::abs(double(m.height(out)) - (at.height * 0.75 + road.height * 0.25) / 100));
                int64_t walls = 0;
                const glm::vec3 centre(float(at.gx - int64_t(t.tile.x) * ChunkSize) / 10, float(at.height) / 100 + 3, -float(at.gz - int64_t(t.tile.z) * ChunkSize) / 10);
                for (const Range& r : t.ranges)
                    if (r.surface == Surface::Concrete)
                        for (uint32_t k = r.firstIndex; k < r.firstIndex + r.indexCount; ++k) walls += glm::distance(t.vertices[t.indices[k]].position, centre) < 14;
                check(walls >= 30, "A tunnel has no mouth");
                ++mouths;
            }
    std::printf("Tunnels: %lld mouths (%lld beside another road), the road at most %.2f m off in front of them\n", (long long)mouths, (long long)besides, gap);
    check(mouths - besides > 3, "Too few tunnels to tell");
    check(gap < 0.6, "The ground blocks the way into a tunnel");
}

// The water surface over a point of a level 0 tile; the highest if several.
bool afloat(const TileMesh& t, float x, float z, float& y) {
    bool found = false;
    for (const Range& r : t.ranges) {
        if (r.surface != Surface::Water) continue;
        for (uint32_t k = r.firstIndex; k < r.firstIndex + r.indexCount; k += 3) {
            const glm::vec3 &a = t.vertices[t.indices[k]].position, &b = t.vertices[t.indices[k + 1]].position, &c = t.vertices[t.indices[k + 2]].position;
            const float den = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
            if (std::abs(den) < 1e-7f) continue;
            const float u = ((x - a.x) * (c.z - a.z) - (c.x - a.x) * (z - a.z)) / den, w = ((b.x - a.x) * (z - a.z) - (x - a.x) * (b.z - a.z)) / den;
            if (u < -1e-4f || w < -1e-4f || u + w > 1.0001f) continue;
            const float h = a.y + (b.y - a.y) * u + (c.y - a.y) * w;
            y = found ? std::max(y, h) : h;
            found = true;
        }
    }
    return found;
}

// Where the layout has water there is a surface at its level with the bed
// under it, and just outside the banks stand above it.
void water(Generator& g) {
    Mesher m(g);
    int64_t wet = 0, shores = 0, high = 0, lakes = 0;
    double worst = 0;
    const auto look = [&](int64_t gx, int64_t gz) {
        const WorldPos centre = WorldPos::at(gx, gz);
        const TileMesh t = m.build(centre.chunk);
        be::det::Rng rng(be::det::child(uint64_t(gx), uint64_t(gz)));
        for (int k = 0; k < 40; ++k) {
            const WorldPos p{centre.chunk, rng.range(0, ChunkSize - 1), rng.range(0, ChunkSize - 1)};
            const Sample s = g.sample(p);
            float y;
            const bool over = afloat(t, float(p.x) / 10, -float(p.z) / 10, y);
            const float ground = m.height(p);
            if (s.water) {
                ++wet, lakes += s.still;
                check(over, "Water without a surface");
                worst = std::max(worst, double(std::abs(y - float(s.level) / 100)));
            } else if (over) {
                ++shores;
                high += y > ground + 0.05f; // Water over ground the layout calls dry.
            }
        }
    };
    const auto segments = g.rivers(-20, -20, 20, 20);
    for (size_t k = 0; k < segments.size(); k += std::max<size_t>(1, segments.size() / 40)) {
        int64_t x[5], z[5];
        g.riverLine(segments[k], x, z);
        look(x[2], z[2]);
    }
    for (int64_t z = -20, found = 0; z <= 20 && found < 20; ++z)
        for (int64_t x = -20; x <= 20 && found < 20; ++x)
            if (g.sample(x * 12000, z * 12000).still) ++found, look(x * 12000, z * 12000);
    std::printf("Water: %lld points in rivers and lakes (%lld in lakes), the surface at most %.2f m off its level; %lld of %lld shore points flooded\n",
                (long long)wet, (long long)lakes, worst, (long long)high, (long long)shores);
    check(wet > 100 && lakes > 20, "Too little water to tell");
    check(worst < 0.4, "Water stands at the wrong level");
    check(high * 5 < std::max<int64_t>(shores, 5), "Water spills over its banks");
}

// Ponds hold water between their bed and their banks.
void ponds(Generator& g) {
    Mesher m(g);
    int64_t count = 0;
    double off = 0, freeboard = 1e9;
    for (int64_t cell = 0; cell < 1600 && count < 40; ++cell)
        for (const Pond& p : g.ponds(cell % 40 - 20, cell / 40 - 20)) {
            const int64_t cx = (p.x[0] + p.x[2]) / 2, cz = (p.z[0] + p.z[2]) / 2;
            const WorldPos centre = WorldPos::at(cx, cz);
            const TileMesh t = m.build(centre.chunk);
            float y;
            check(afloat(t, float(centre.x) / 10, -float(centre.z) / 10, y), "A pond without water");
            off = std::max(off, double(std::abs(y - float(p.level) / 100)));
            check(m.height(centre) < y - 1, "A pond is not dug out");
            check(g.surface(cx, cz).crop == Crop::FishPond && g.surface(cx, cz).level == p.level, "The layout and the mesh disagree on a pond");
            for (size_t e = 0; e < 4; ++e) // A metre outside each corner.
                freeboard = std::min(freeboard, double(m.height(WorldPos::at(p.x[e] + (p.x[e] > cx ? 10 : -10), p.z[e] + (p.z[e] > cz ? 10 : -10)))) - double(y));
            ++count;
        }
    std::printf("Ponds: %lld, the water at most %.3f m off its level, the lowest bank %.2f m above it\n", (long long)count, off, freeboard);
    check(count > 10, "Too few ponds to tell");
    check(off < 0.01 && freeboard > 0, "A pond does not hold its water");
}

void timing(Generator& g) {
    {
        // What a player waits for the first time: one tile, then the ring round it.
        const Settlement town = place(g, Region::Town, SettlementKind::Town);
        const ChunkPos c = WorldPos::at(town.gx, town.gz).chunk;
        Generator fresh(Seed);
        Mesher first(fresh);
        const auto t0 = std::chrono::steady_clock::now();
        first.build(c);
        const auto t1 = std::chrono::steady_clock::now();
        for (int k = 0; k < 49; ++k) first.build(ChunkPos{c.x + k % 7 - 3, c.z + k / 7 - 3});
        const auto t2 = std::chrono::steady_clock::now();
        for (int k = 0; k < 9; ++k) first.build(Tile{2, tileAt(c, 2).x + k % 3 - 1, tileAt(c, 2).z + k / 3 - 1});
        const auto t3 = std::chrono::steady_clock::now();
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        std::printf("From nothing: %.0f ms for the first chunk of a town, %.0f ms for the 48 around it, %.0f ms for 3 by 3 km at level 2\n", ms(t0, t1), ms(t1, t2), ms(t2, t3));
    }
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
            // Where a road bridges a river, and a lake shore.
            Settlement at;
            for (int64_t k = 0; k < 400 && !at.gx; ++k)
                for (const Link* l : g.links(k % 20 - 10, k / 20 - 10))
                    for (size_t i = 1; i + 1 < l->points.size(); ++i)
                        if ((l->points[i].flags & Bridge) && g.sample((l->points[i].gx + l->points[i + 1].gx) / 2, (l->points[i].gz + l->points[i + 1].gz) / 2).stream > 12)
                            at.gx = l->points[i].gx, at.gz = l->points[i].gz;
            obj(g, argv[2], "bridge", at);
            at = {};
            for (int64_t k = 0; k < 225 && !at.gx; ++k)
                for (const Link* l : g.links(k % 15 - 7, k / 15 - 7))
                    for (size_t i = 1; i + 1 < l->points.size(); ++i)
                        if ((l->points[i].flags & Tunnel) && !(l->points[i - 1].flags & Tunnel) && l->points[i].gz - l->points[i - 1].gz > std::abs(l->points[i].gx - l->points[i - 1].gx)) at.gx = l->points[i].gx, at.gz = l->points[i].gz;
            obj(g, argv[2], "tunnel", at);
            // Fish ponds between fields.
            at = {};
            for (int64_t k = 0; k < 1600 && !at.gx; ++k)
                if (const auto& ponds = g.ponds(k % 40 - 20, k / 40 - 20); ponds.size() > 3) at.gx = ponds[0].x[2], at.gz = ponds[0].z[2];
            obj(g, argv[2], "ponds", at);
            at = {};
            for (int64_t k = 0; k < 40000 && !at.gx; ++k) {
                const int64_t x = (k % 200 - 100) * 3000, z = (k / 200 - 100) * 3000;
                if (g.sample(x, z).still && !g.sample(x + 1500, z).water) at.gx = x + 700, at.gz = z;
            }
            obj(g, argv[2], "lake", at);
            return 0;
        }
        shape(g);
        seams(g);
        heights(g);
        roads(g);
        plots(g);
        tunnels(g);
        water(g);
        ponds(g);
        timing(g);
        std::printf("World mesh tests passed.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
