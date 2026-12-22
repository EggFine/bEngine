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
            const float x = float(p.x) / 10, z = -float(p.z) / 10;
            float mine = 0, theirs = 0;
            check(std::abs(t.height(x, z) - m.height(p)) < 0.005f && t.deck(x, z, mine) == m.deck(p, theirs) && std::abs(mine - theirs) < 0.005f, "A tile and its mesher answer differently");
            // Plots and streets lie on whole decimetres. A point right on the
            // edge of one has two heights, so look a little beside it.
            const float bx = x + 0.013f, bz = z - 0.017f;
            float y, top = t.height(bx, bz), over;
            check(under(t, bx, bz, y), "The ground has a hole");
            if (t.deck(bx, bz, over)) top = std::max(top, over);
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
    double bump = 0;
    int64_t besides = 0, rough = 0, bumpX = 0, bumpZ = 0;
    int64_t points = 0, decks = 0;
    for (int64_t cell = 0; cell < 25; ++cell)
        for (const Link* l : g.links(cell % 5 - 2, cell / 5 - 2)) {
            // The ends run into towns and villages, where streets decide.
            for (size_t i = 8; i + 9 < l->points.size(); ++i) {
                if (!(l->points[i].flags & Bridge) && i % 5) continue;
                const LinkPoint a = g.laid(*l, i), b = g.laid(*l, i + 1);
                if ((a.flags & Shared) || ((a.flags | g.laid(*l, i - 1).flags | b.flags) & (Tunnel | Streets))) continue;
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
                // Near a junction the bigger road shapes the ground of both.
                const bool beside = std::ranges::any_of(g.linksNear(x - 500, z - 500, x + 500, z + 500), [&](const Link* o) {
                    return o != l && std::ranges::any_of(o->points, [&](const LinkPoint& q) { return std::abs(q.gx - x) < 500 && std::abs(q.gz - z) < 500; });
                });
                if (beside) {
                    ++besides;
                    const double off = std::abs(here - middle);
                    rough += off > 0.6;
                    if (off > bump) bump = off, bumpX = x, bumpZ = z;
                    continue;
                }
                ++points;
                worst = std::max(worst, std::abs(here - middle));
                tilt = std::max(tilt, double(std::abs(left - right)));
            }
        }
    std::printf("Roads: %lld points, at most %.2f m off their height and %.2f m between their edges; %lld decks, the lowest %.2f m over the water\n",
                (long long)points, worst, tilt, (long long)decks, -sunk);
    std::printf("Beside another road: %lld points, %lld more than 0.6 m off their height, at most %.2f m at %lld %lld\n", (long long)besides, (long long)rough, bump,
                (long long)bumpX, (long long)bumpZ);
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

// Walls close the step all the way round a plot or a pond, corners included:
// looks at every quarter of a metre for a face over the middle of the step.
void walls(Generator& g) {
    Mesher m(g);
    int64_t points = 0, open = 0;
    double most = 0;
    const auto inside = [](const std::array<glm::dvec2, 4>& r, glm::dvec2 q) {
        for (size_t k = 0; k < 4; ++k) {
            const glm::dvec2 e = r[(k + 1) % 4] - r[k], o = q - r[k];
            if (e.x * o.y - e.y * o.x < 0) return false;
        }
        return true;
    };
    const auto round = [&](const TileMesh& t, const std::array<glm::dvec2, 4>& ring, double level) { // Metres in the tile, counter-clockwise.
        glm::dvec2 low = ring[0], high = ring[0];
        for (const glm::dvec2& c : ring) low = glm::min(low, c), high = glm::max(high, c);
        std::vector<std::array<glm::dvec3, 3>> faces; // Upright ones nearby, z to the north.
        for (size_t k = 0; k + 2 < t.indices.size(); k += 3) {
            std::array<glm::dvec3, 3> f;
            for (size_t c = 0; c < 3; ++c) f[c] = glm::dvec3(t.vertices[t.indices[k + c]].position) * glm::dvec3(1, 1, -1);
            const glm::dvec3 n = glm::cross(f[1] - f[0], f[2] - f[0]);
            if (std::abs(n.y) > 0.01 * glm::length(n)) continue;
            const glm::dvec3 a = glm::min(f[0], glm::min(f[1], f[2])), b = glm::max(f[0], glm::max(f[1], f[2]));
            if (b.x > low.x - 0.1 && a.x < high.x + 0.1 && b.z > low.y - 0.1 && a.z < high.y + 0.1) faces.push_back(f);
        }
        // The plots around. Houses in a row stand wall to wall, and as plots
        // lie on whole decimetres one may reach a little into the next: the
        // step between the two is where the higher one ends.
        std::vector<std::array<glm::dvec2, 4>> others;
        for (int n = 0; n < 9; ++n)
            for (const Plot* near : g.plots(ChunkPos{t.tile.x + n % 3 - 1, t.tile.z + n / 3 - 1})) {
                const Plot& p = *near;
                if (p.use == LandUse::Green) continue;
                const glm::dvec2 c(double(p.gx - int64_t(t.tile.x) * ChunkSize) / 10, double(p.gz - int64_t(t.tile.z) * ChunkSize) / 10);
                const glm::dvec2 u = glm::dvec2(p.dirX, p.dirZ) / double(Unit) * (p.width / 20.0), v = glm::dvec2(-p.dirZ, p.dirX) / double(Unit) * (p.depth / 20.0);
                if (glm::length(c - (ring[0] + ring[2]) * 0.5) > 0.2) others.push_back({c - u - v, c + u - v, c + u + v, c - u + v});
            }
        for (size_t e = 0; e < 4; ++e) {
            const glm::dvec2 a = ring[e], b = ring[(e + 1) % 4];
            const double length = glm::length(b - a);
            const glm::dvec2 d = (b - a) / length, out(d.y, -d.x);
            for (double at = 0.1; at < length - 0.1; at += 0.25) {
                const glm::dvec2 q = a + d * at, beside = q + out * 0.03;
                if (std::min(beside.x, beside.y) < 0.1 || std::max(beside.x, beside.y) > 63.9) continue;
                const double ground = t.height(float(beside.x), -float(beside.y));
                if (std::abs(ground - level) < 0.1) continue;
                ++points;
                double into = 0;
                for (const auto& o : others)
                    if (ground > level && inside(o, beside))
                        while (into < 0.15 && inside(o, q - out * (into + 0.01))) into += 0.01;
                most = std::max(most, into);
                const glm::dvec3 middle(q.x - out.x * into, (ground + level) / 2, q.y - out.y * into);
                const bool shut = std::ranges::any_of(faces, [&](const std::array<glm::dvec3, 3>& f) {
                    const glm::dvec3 n = glm::cross(f[1] - f[0], f[2] - f[0]);
                    const double size = glm::length(n);
                    if (size < 1e-9 || std::abs(glm::dot(middle - f[0], n)) > 0.04 * size) return false;
                    for (size_t c = 0; c < 3; ++c)
                        if (glm::dot(glm::cross(f[(c + 1) % 3] - f[c], middle - f[c]), n) < -0.03 * size * glm::length(f[(c + 1) % 3] - f[c])) return false;
                    return true;
                });
                if (shut) continue;
                ++open;
                std::printf("Open: tile %d %d at %.3f %.3f, %.2f of %.2f m along side %zu towards %.3f %.3f, ground %.3f against %.3f, %.2f m into another plot\n", t.tile.x, t.tile.z, q.x, q.y, at, length, e, d.x, d.y, ground,
                            level, into);
            }
        }
    };
    const auto centres = samples(g);
    for (size_t k = 0; k < 12; k += 3)
        for (int n = 0; n < 9; ++n) {
            const TileMesh t = m.build(ChunkPos{centres[k].x + n % 3 - 1, centres[k].z + n / 3 - 1});
            for (const Placement& at : t.plots) {
                if (at.plot.use == LandUse::Green) continue;
                const double w = at.plot.width / 10.0, d = at.plot.depth / 10.0;
                const glm::dvec2 c(at.corner.x, -at.corner.z), u(at.turn), v(-u.y, u.x);
                round(t, {c, c + u * w, c + u * w + v * d, c + v * d}, at.ground);
            }
        }
    const int64_t plots = points;
    for (int64_t cell = 0; cell < 1600 && points < plots + 2000; ++cell)
        for (const Pond& p : g.ponds(cell % 40 - 20, cell / 40 - 20)) {
            const ChunkPos c = WorldPos::at((p.x[0] + p.x[2]) / 2, (p.z[0] + p.z[2]) / 2).chunk;
            std::array<glm::dvec2, 4> ring;
            for (size_t e = 0; e < 4; ++e) ring[e] = {double(p.x[e] - int64_t(c.x) * ChunkSize) / 10, double(p.z[e] - int64_t(c.z) * ChunkSize) / 10};
            const TileMesh t = m.build(c);
            round(t, ring, t.height(float(ring[0].x + ring[2].x) / 2, -float(ring[0].y + ring[2].y) / 2));
        }
    std::printf("Walls: %lld points around plots and %lld around ponds, %lld open; plots reach at most %.2f m into the next\n", (long long)plots, (long long)(points - plots), (long long)open, most);
    check(plots > 500 && points > plots + 500, "Too few steps to tell");
    check(open == 0, "A wall has a hole in it");
    check(most < 0.12, "Plots overlap by more than their rounding");
}

// Every tunnel has a mouth at both ends: the road runs level into it and the
// hill stands over it.
void tunnels(Generator& g) {
    Mesher m(g);
    int64_t mouths = 0, besides = 0, blocked = 0;
    double most = 0, step = 0;
    for (int64_t cell = 0; cell < 225 && mouths < 40; ++cell)
        for (const Link* l : g.links(cell % 15 - 7, cell / 15 - 7))
            for (size_t i = 1; i + 1 < l->points.size(); ++i) {
                const LinkPoint before = g.laid(*l, i - 1), at = g.laid(*l, i);
                const bool in = at.flags & Tunnel, was = before.flags & Tunnel;
                // On a shared stretch the mouth is the other road's.
                if (in == was || ((in ? before : at).flags & (Bridge | Streets)) || (before.flags & at.flags & Shared)) continue;
                check(!((in ? before : at).flags & Shared), "A road leaves another by a tunnel in the open");
                const LinkPoint road = in ? before : g.laid(*l, i + 1);
                const TileMesh t = m.build(WorldPos::at(at.gx, at.gz).chunk);
                besides += std::ranges::any_of(g.linksNear(at.gx - 600, at.gz - 600, at.gx + 600, at.gz + 600), [&](const Link* o) {
                    return o != l && std::ranges::any_of(o->points, [&](const LinkPoint& q) { return std::abs(q.gx - at.gx) < 600 && std::abs(q.gz - at.gz) < 600; });
                });
                // Metre by metre over the last 20 m to the mouth the ground is
                // the road, whatever other roads run there.
                const double dx = double(road.gx - at.gx), dz = double(road.gz - at.gz), span = std::hypot(dx, dz);
                double off = 0, last = 0;
                for (int k = 1; k <= 20 && k * 10 < span; ++k) {
                    const double u = k * 10 / span, ground = m.height(WorldPos::at(at.gx + std::llround(dx * u), at.gz + std::llround(dz * u)));
                    off = std::max(off, std::abs(ground - (at.height + (road.height - at.height) * u) / 100));
                    if (k > 1) step = std::max(step, std::abs(ground - last));
                    last = ground;
                }
                if (off >= 0.6) ++blocked, std::printf("Blocked mouth at %lld %lld: the ground is %.2f m off the road\n", (long long)at.gx, (long long)at.gz, off);
                most = std::max(most, off);
                int64_t walls = 0;
                const glm::vec3 centre(float(at.gx - int64_t(t.tile.x) * ChunkSize) / 10, float(at.height) / 100 + 3, -float(at.gz - int64_t(t.tile.z) * ChunkSize) / 10);
                for (const Range& r : t.ranges)
                    if (r.surface == Surface::Concrete)
                        for (uint32_t k = r.firstIndex; k < r.firstIndex + r.indexCount; ++k) walls += glm::distance(t.vertices[t.indices[k]].position, centre) < 14;
                check(walls >= 30, "A tunnel has no mouth");
                ++mouths;
            }
    std::printf("Tunnels: %lld mouths (%lld beside another road), in the 20 m before them the road at most %.2f m off and %.2f m from one metre to the next; %lld blocked\n",
                (long long)mouths, (long long)besides, most, step, (long long)blocked);
    check(mouths > 10 && besides > 0, "Too few tunnels to tell");
    check(blocked == 0, "The ground blocks the way into a tunnel");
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

// What lies around a corner of a pond that does not hold its water.
void lowBank(Generator& g, Mesher& m, const Pond& p, size_t e, double above) {
    std::printf("  A bank %.2f m above the water, side %zu from %lld %lld, level %.2f m; bare ground there %.2f m, corners", above, e, (long long)(p.x[e] / 10), (long long)(p.z[e] / 10), p.level / 100.0,
                g.sample(p.x[e], p.z[e]).height / 100.0);
    for (size_t k = 0; k < 4; ++k) std::printf(" %.2f", double(m.height(WorldPos::at(p.x[k], p.z[k]))));
    std::printf("\n");
    for (const Link* l : g.linksNear(p.x[e] - 1000, p.z[e] - 1000, p.x[e] + 1000, p.z[e] + 1000))
        for (size_t k = 0; k < l->points.size(); ++k) {
            const LinkPoint q = g.laid(*l, k);
            const double away = std::hypot(double(q.gx - p.x[e]), double(q.gz - p.z[e])) / 10;
            if (away < 60) std::printf("    Link of kind %d, %.0f m away at %.2f m, flags %d, ground %.2f m\n", int(l->kind), away, q.height / 100.0, int(q.flags), g.sample(q.gx, q.gz).height / 100.0);
        }
}

// Ponds hold water between their bed and their banks.
void ponds(Generator& g) {
    Mesher m(g);
    int64_t count = 0;
    double off = 0, freeboard = 1e9;
    size_t dry = 0; // Which has the lowest bank.
    int64_t banks = 0; // Ponds with a bank built.
    // Those between the fields, and those of villages.
    std::vector<Pond> all;
    for (int64_t cell = 0; cell < 1600 && all.size() < 40; ++cell) all.append_range(g.ponds(cell % 40 - 20, cell / 40 - 20));
    for (int64_t cell = 0; cell < 81; ++cell)
        for (const Settlement& s : g.settlements(cell % 9 - 4, cell / 9 - 4))
            if (s.kind == SettlementKind::Village) all.append_range(g.village(s).ponds);
    for (const Pond& p : all) {
        const int64_t cx = (p.x[0] + p.x[2]) / 2, cz = (p.z[0] + p.z[2]) / 2;
        const WorldPos centre = WorldPos::at(cx, cz);
        const TileMesh t = m.build(centre.chunk);
        float y;
        check(afloat(t, float(centre.x) / 10, -float(centre.z) / 10, y), "A pond without water");
        off = std::max(off, double(std::abs(y - float(p.level) / 100)));
        check(m.height(centre) < y - 1, "A pond is not dug out");
        check(g.surface(cx, cz).crop == Crop::FishPond && g.surface(cx, cz).level == p.level, "The layout and the mesh disagree on a pond");
        bool made = false;
        for (size_t e = 0; e < 4; ++e) { // A metre outside, all the way round.
            const size_t next = (e + 1) % 4;
            const glm::dvec2 a(p.x[e] - cx, p.z[e] - cz), b(p.x[next] - cx, p.z[next] - cz), d = glm::normalize(b - a), out(d.y, -d.x);
            const int steps = int(glm::length(b - a) / 20) + 1;
            double low = 1e9;
            for (int k = 0; k <= steps; ++k) {
                const glm::dvec2 q = a + (b - a) * (double(k) / steps) + out * 10.0;
                const double above = double(m.height(WorldPos::at(cx + std::llround(q.x), cz + std::llround(q.y)))) - double(y);
                low = std::min(low, above), made = made || std::abs(above - 0.3) < 0.002;
            }
            if (low < 0) lowBank(g, m, p, e, low);
            if (low < freeboard) freeboard = low, dry = size_t(count);
        }
        banks += made;
        ++count;
    }
    std::printf("Ponds: %lld, the water at most %.3f m off its level, the lowest bank %.2f m above it, at %lld %lld; %lld with a bank built\n", (long long)count, off, freeboard, (long long)(all[dry].x[0] / 10),
                (long long)(all[dry].z[0] / 10), (long long)banks);
    check(count > 40, "Too few ponds to tell");
    check(off < 0.01 && freeboard > 0, "A pond does not hold its water");
}

// Somebody walks into a place from open country, 64 m a step. How long the
// tiles that come into view take on one thread, and which part of the work.
void arrival(Generator& g, const char* what, Region region, SettlementKind kind) {
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    const Settlement at = place(g, region, kind);
    const ChunkPos c = WorldPos::at(at.gx, at.gz).chunk;
    constexpr int Ring = 3, Steps = 48;
    Generator fresh(Seed);
    Mesher m(fresh);
    double roads = 0, plots = 0, mesh = 0, worst = 0, first = 0, worstTile = 0;
    int worstStep = 0;
    for (int step = 0; step <= Steps; ++step) {
        const double before = roads + plots + mesh;
        for (int side = -Ring; side <= Ring; ++side)
            for (int ahead = step ? Ring : -Ring; ahead <= Ring; ++ahead) {
                const ChunkPos t{c.x - Steps + step + ahead, c.z + side};
                const int64_t x = int64_t(t.x) * ChunkSize, z = int64_t(t.z) * ChunkSize;
                const auto t0 = Clock::now();
                fresh.links(t);
                for (const Link* l : fresh.linksNear(x - ChunkSize, z - ChunkSize, x + 2 * ChunkSize, z + 2 * ChunkSize)) fresh.laid(*l, 0);
                const auto t1 = Clock::now();
                fresh.plots(t);
                const auto t2 = Clock::now();
                m.build(t);
                const auto t3 = Clock::now();
                roads += ms(t0, t1), plots += ms(t1, t2), mesh += ms(t2, t3);
                worstTile = std::max(worstTile, ms(t0, t3));
            }
        const double took = roads + plots + mesh - before;
        if (!step) {
            std::printf("Outside %s, the 49 tiles at the start: %.0f ms roads, %.0f ms plots, %.0f ms the rest\n", what, roads, plots, mesh);
            first = took, roads = plots = mesh = 0;
        }
        else if (took > worst) worst = took, worstStep = step;
    }
    std::printf("Into %s: %.0f ms for the 49 tiles at the start, then %d steps of 7 tiles: %.0f ms roads, %.0f ms plots, %.0f ms the rest; the worst step %.0f ms, %d m before the centre, the worst tile %.0f ms\n", what,
                first, Steps, roads, plots, mesh, worst, (Steps - worstStep) * 64, worstTile);
}

void timing(Generator& g) {
    arrival(g, "a new city", Region::NewCity, SettlementKind::City);
    arrival(g, "an old city", Region::OldCity, SettlementKind::City);
    arrival(g, "a town", Region::Town, SettlementKind::Town);
    {
        // What a player waits for the first time: one tile, then the ring round it.
        const Settlement town = place(g, Region::Town, SettlementKind::Town);
        const ChunkPos c = WorldPos::at(town.gx, town.gz).chunk;
        Generator fresh(Seed);
        Mesher first(fresh);
        const auto t0 = std::chrono::steady_clock::now();
        fresh.links(c);
        const auto roads = std::chrono::steady_clock::now();
        fresh.plots(c);
        const auto blocks = std::chrono::steady_clock::now();
        first.build(c);
        const auto t1 = std::chrono::steady_clock::now();
        for (int k = 0; k < 49; ++k) first.build(ChunkPos{c.x + k % 7 - 3, c.z + k / 7 - 3});
        const auto t2 = std::chrono::steady_clock::now();
        for (int k = 0; k < 9; ++k) first.build(Tile{2, tileAt(c, 2).x + k % 3 - 1, tileAt(c, 2).z + k / 3 - 1});
        const auto t3 = std::chrono::steady_clock::now();
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        std::printf("From nothing: %.0f ms for the first chunk of a town, %.0f ms for the 48 around it, %.0f ms for 3 by 3 km at level 2\n", ms(t0, t1), ms(t1, t2), ms(t2, t3));
        std::printf("Of the first chunk %.0f ms go to its roads, %.0f ms to its plots\n", ms(t0, roads), ms(roads, blocks));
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
        // One part that fails does not hide what the others find.
        int failed = 0;
        // Names on the command line run only those parts.
        const std::pair<const char*, void (*)(Generator&)> parts[] = {{"shape", shape}, {"seams", seams}, {"heights", heights}, {"roads", roads}, {"plots", plots},
                                                                      {"walls", walls}, {"tunnels", tunnels}, {"water", water}, {"ponds", ponds}, {"timing", timing}};
        for (const auto& [what, part] : parts) try {
                if (argc > 1 && std::none_of(argv + 1, argv + argc, [&](const char* a) { return std::string_view(a) == what; })) continue;
                part(g);
            } catch (const std::exception& e) {
                std::printf("FAIL %s\n", e.what());
                ++failed;
            }
        if (failed) return 1;
        std::printf("World mesh tests passed.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
