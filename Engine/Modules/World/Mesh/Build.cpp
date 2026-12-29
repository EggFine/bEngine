#include "Modules/World/Mesh/Assembler.hpp"
#include "Modules/World/Mesh/Ground.hpp"

#include <algorithm>
#include <climits>
#include <cmath>

namespace be::world::mesh {
namespace {

// How far the skirts hang down, metres: more than two levels differ at their
// common edge on ordinary ground.
constexpr float Skirt[Levels] = {2, 8, 30};

glm::vec3 lifted(glm::dvec2 q, double height) { return {float(q.x), float(height), -float(q.y)}; }

// What the ground of a cell is made of, from the layout at its middle and how
// steeply it lies.
Surface material(const Sample& s, const glm::vec3& normal) {
    if (s.crop == Crop::FishPond) return Surface::Grass; // The banks; the bed is an area of its own.
    if (s.water) return Surface::Dirt;          // The bed.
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
        default: return Surface::Paddy;
        }
    default: return s.height < 300 && s.height >= 0 ? Surface::Sand : Surface::Grass;
    }
}

Vertex dressed(const glm::vec3& position, const glm::vec3& normal) {
    Vertex v{position, normal, glm::vec4(1)};
    v.uv = {position.x, position.z};
    v.tangent = glm::vec4(glm::normalize(glm::vec3(1, 0, 0) - normal * normal.x), 1);
    return v;
}

// Whether an edge follows the grid, where the ground has no steps.
bool alongGrid(const Patch& p, glm::dvec2 a, glm::dvec2 b) {
    const double m = p.metres();
    const auto line = [&](double u, double v) { return std::abs(u - v) < 1e-6 && std::abs(u / m - std::round(u / m)) < 1e-6; };
    return line(a.x, b.x) || line(a.y, b.y) || line(a.x - a.y, b.x - b.y);
}

// An upright face from a to b where the ground on this side, at `ha` and
// `hb`, stands above what lies beyond.
void step(Assembler& parts, glm::dvec2 a, glm::dvec2 b, double ha, double hb, double beyondA, double beyondB, Surface made = Surface::Concrete) {
    const double la = std::min(ha, beyondA), lb = std::min(hb, beyondB);
    if (ha - la < 0.01 && hb - lb < 0.01) return;
    const glm::vec3 wall[4] = {lifted(a, la), lifted(b, lb), lifted(b, hb), lifted(a, ha)};
    parts.face(made, true, wall);
}

// One piece of ground: bare or part of an area, flat within a triangle of the
// grid. Where it stands above what lies beyond an edge, a kerb closes the step.
void piece(const Patch& p, Assembler& parts, const Polygon& ring, const Area* on, Surface bare, const std::vector<uint16_t>& over) {
    const Surface s = on ? on->surface : bare;
    const bool solid = s != Surface::Water;
    const uint64_t salt = on ? uint64_t(on - p.features.areas.data()) + 1 : 0;
    const auto vertex = [&](glm::dvec2 q) {
        // Shared between the pieces of one area, by position to the millimetre.
        const uint64_t key = (uint64_t(1) << 63) ^ (salt << 46) ^ (uint64_t(std::llround(q.x * 1000)) << 23) ^ uint64_t(std::llround(q.y * 1000));
        return parts.shared(s, solid, key, [&] {
            Vertex v = dressed(lifted(q, p.lie(on, q)), p.slope(q));
            if (on && on->road)
                v.uv1 = {float(cross(q - on->origin, on->along)), float(on->start + glm::dot(q - on->origin, on->along))};
            return v;
        });
    };
    const uint32_t first = vertex(ring[0]);
    uint32_t last = vertex(ring[1]);
    for (size_t k = 2; k < ring.size(); ++k) {
        const uint32_t next = vertex(ring[k]);
        parts.triangle(s, solid, first, last, next);
        last = next;
    }
    if (p.level > 0) return;
    const auto wall = [&](glm::dvec2 a, glm::dvec2 b, glm::dvec2 out) {
        const Area* beyond = p.area((a + b) * 0.5 + out * 0.01);
        if (beyond && beyond->pad) return; // Pads close the steps round them.
        step(parts, a, b, p.lie(on, a), p.lie(on, b), p.lie(beyond, a), p.lie(beyond, b));
    };
    std::vector<double> stops;
    for (size_t k = 0; k < ring.size(); ++k) {
        const glm::dvec2 a = ring[k], b = ring[(k + 1) % ring.size()];
        const double length = glm::length(b - a);
        if (length < 1e-3 || alongGrid(p, a, b)) continue;
        const glm::dvec2 d = (b - a) / length, out(d.y, -d.x);
        // What lies beyond may change along the edge, at the corner of an
        // area or where the side of one meets it.
        stops.assign({0, length});
        for (const uint16_t n : over) {
            const Polygon& r = p.features.areas[n].ring;
            for (size_t e = 0; e < r.size(); ++e) {
                const glm::dvec2 c = r[e], side = r[(e + 1) % r.size()] - c;
                const double turn = cross(d, side);
                if (std::abs(turn) < 1e-3 * glm::length(side)) continue; // Runs along it.
                const double t = cross(c - a, side) / turn, u = cross(c - a, d) / turn;
                if (t > 0.005 && t < length - 0.005 && u > -0.001 && u < 1.001) stops.push_back(t);
            }
        }
        std::ranges::sort(stops);
        for (size_t n = 0; n + 1 < stops.size(); ++n)
            if (stops[n + 1] - stops[n] > 1e-3) wall(a + d * stops[n], a + d * stops[n + 1], out);
    }
}

// A pad, cut at the rim of the tile, with the walls down from it and up to
// what lies higher. They follow its own outline: the ground around comes in
// pieces, and the finest are dropped.
void sheet(const Patch& p, Assembler& parts, const Area& pad) {
    const double size = p.metres() * Patch::Cells;
    const Polygon tile = {{0, 0}, {size, 0}, {size, size}, {0, size}};
    Polygon q = pad.ring;
    for (size_t k = 0; k < 4 && !q.empty(); ++k) q = leftOf(q, tile[k], tile[(k + 1) % 4]);
    if (q.empty()) return;
    std::vector<glm::vec3> corners;
    for (const glm::dvec2& c : q) corners.push_back(lifted(c, pad.level));
    parts.face(pad.surface, true, corners);
    std::vector<double> stops;
    for (size_t k = 0; k < q.size(); ++k) {
        const glm::dvec2 a = q[k], b = q[(k + 1) % q.size()];
        const double length = glm::length(b - a);
        const auto rim = [&](double u, double v) { return std::abs(u - v) < 1e-6 && (u < 1e-6 || u > size - 1e-6); };
        if (length < 0.01 || rim(a.x, b.x) || rim(a.y, b.y)) continue;
        const glm::dvec2 d = (b - a) / length, out(d.y, -d.x);
        if (pad.portal >= 0 && glm::dot(out, p.features.portals[size_t(pad.portal)].in) < -0.9) continue; // The way in.
        // What lies beyond changes where the sides of other areas cross a
        // line just outside, and its slope at every line of the grid.
        constexpr double Beside = 0.03;
        stops.assign({0, length});
        const auto stop = [&](double t) {
            if (t > 0.005 && t < length - 0.005) stops.push_back(t);
        };
        const auto grid = [&](double from, double slope) {
            if (std::abs(slope) < 1e-6) return;
            const double to = from + slope * length, m = p.metres();
            for (double line = std::ceil(std::min(from, to) / m) * m; line <= std::max(from, to); line += m) stop((line - from) / slope);
        };
        grid(a.x, d.x), grid(a.y, d.y), grid(a.x - a.y, d.x - d.y);
        const glm::dvec2 start = a + out * Beside, low = glm::min(a, b) - 0.1, high = glm::max(a, b) + 0.1;
        for (const Area& o : p.features.areas) {
            if (&o == &pad || o.low.x > high.x || o.low.y > high.y || o.high.x < low.x || o.high.y < low.y) continue;
            for (size_t e = 0; e < o.ring.size(); ++e) {
                const glm::dvec2 c = o.ring[e], side = o.ring[(e + 1) % o.ring.size()] - c;
                const double turn = cross(d, side);
                if (std::abs(turn) < 1e-9) continue;
                if (const double u = cross(c - start, d) / turn; u >= 0 && u <= 1) stop(cross(c - start, side) / turn);
            }
        }
        std::ranges::sort(stops);
        for (size_t n = 0; n + 1 < stops.size(); ++n) {
            if (stops[n + 1] - stops[n] < 1e-4) continue;
            const glm::dvec2 from = a + d * stops[n], to = a + d * stops[n + 1], beside = out * Beside;
            const Area* beyond = p.area((from + to) * 0.5 + beside);
            if (beyond == &pad) continue;
            const double ha = p.lie(beyond, from), hb = p.lie(beyond, to);
            // Round ponds they are earth, but for a bank high above a cutting.
            const bool earth = pad.surface == Surface::Dirt || (beyond && beyond->surface == Surface::Dirt && beyond->pad) || (pad.surface == Surface::Grass && pad.level - std::min(ha, hb) < 1.5);
            const Surface made = earth ? Surface::Dirt : Surface::Concrete;
            step(parts, from, to, pad.level, pad.level, ha, hb, made);
            if (!beyond || !beyond->pad) step(parts, to, from, hb, ha, pad.level, pad.level, made);
        }
    }
}

// Cuts a triangle of the grid along the areas on it.
void cut(const Patch& p, Assembler& parts, const Polygon& triangle, const std::vector<uint16_t>& over, Surface bare) {
    std::vector<Polygon> left{triangle}, rest;
    for (const uint16_t k : over) {
        const Area& a = p.features.areas[k];
        rest.clear();
        for (const Polygon& q : left)
            if (const Polygon in = split(q, a.ring, rest); !in.empty() && !a.pad) piece(p, parts, in, &a, bare, over);
        left.swap(rest);
    }
    for (const Polygon& q : left) piece(p, parts, q, nullptr, bare, over);
}

// A slab with a parapet on either side, cut at the rim of the tile.
void bridge(const Patch& p, Assembler& parts, const Deck& deck) {
    constexpr double Thick = 0.7, Wall = 0.25, Tall = 0.9;
    const double size = p.metres() * Patch::Cells;
    const Polygon tile = {{0, 0}, {size, 0}, {size, size}, {0, size}};
    const glm::dvec2 along = glm::normalize(deck.b - deck.a), side(-along.y, along.x);
    // From one offset to the other across the bridge, up from the deck.
    const auto box = [&](double from, double to, double low, double high, Surface top) {
        Polygon q = {deck.a + side * from, deck.b + side * from, deck.b + side * to, deck.a + side * to};
        for (size_t k = 0; k < 4 && !q.empty(); ++k) q = leftOf(q, tile[k], tile[(k + 1) % 4]);
        if (q.empty()) return;
        std::vector<glm::vec3> above, below;
        for (const glm::dvec2& c : q) above.push_back(lifted(c, deck.height(c) + high)), below.push_back(lifted(c, deck.height(c) + low));
        for (size_t k = 0; k < q.size(); ++k) {
            const size_t n = (k + 1) % q.size();
            // Not where the rim of the tile cuts it.
            const auto rim = [&](double u, double v) { return std::abs(u - v) < 1e-6 && (std::abs(u) < 1e-6 || std::abs(u - size) < 1e-6); };
            if (rim(q[k].x, q[n].x) || rim(q[k].y, q[n].y)) continue;
            const glm::vec3 upright[4] = {below[k], below[n], above[n], above[k]};
            parts.face(Surface::Concrete, true, upright);
        }
        parts.face(top, true, above);
        std::ranges::reverse(below);
        parts.face(Surface::Concrete, true, below);
    };
    box(-deck.half, deck.half, -Thick, 0, deck.surface);
    if (p.level > 0) return;
    box(-deck.half, -deck.half + Wall, 0, Tall, Surface::Concrete);
    box(deck.half - Wall, deck.half, 0, Tall, Surface::Concrete);
}

// The mouth of a tunnel: a wall across the cutting with the opening in it, and
// a few metres of tube behind, closed where the layout ends its road. It
// belongs to the tile its middle lies in.
void mouth(const Patch& p, Assembler& parts, const Portal& t) {
    const double size = p.metres() * Patch::Cells;
    if (t.at.x < 0 || t.at.y < 0 || t.at.x >= size || t.at.y >= size) return;
    const glm::dvec2 side(-t.in.y, t.in.x);
    const double clear = t.half + PortalGap, wide = clear + 5, top = PortalHeight + 3.5;
    const auto at = [&](double across, double in, double up) { return lifted(t.at + side * across + t.in * in, t.height + up); };
    const auto quad = [&](Surface s, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d) {
        const glm::vec3 corners[4] = {a, b, c, d};
        parts.face(s, true, corners);
    };
    // Seen from the road, `side` points left. The wall stands half a metre
    // out from the hill and goes down below the road.
    constexpr double Out = -0.5;
    const auto front = [&](double left, double right, double low, double high) {
        quad(Surface::Concrete, at(left, Out, low), at(right, Out, low), at(right, Out, high), at(left, Out, high));
    };
    front(wide, clear, -2, top);
    front(-clear, -wide, -2, top);
    front(clear, -clear, PortalHeight, top);
    quad(Surface::Concrete, at(wide, Out, top), at(-wide, Out, top), at(-wide, 1, top), at(wide, 1, top));
    quad(Surface::Concrete, at(wide, 1, -2), at(wide, Out, -2), at(wide, Out, top), at(wide, 1, top));
    quad(Surface::Concrete, at(-wide, Out, -2), at(-wide, 1, -2), at(-wide, 1, top), at(-wide, Out, top));
    // Inside: road, walls, ceiling and the end.
    const double in = PortalDepth, rise = t.rise * in;
    quad(t.surface, at(clear, 0, 0), at(-clear, 0, 0), at(-clear, in, rise), at(clear, in, rise));
    quad(t.surface, at(clear, 0, -1), at(-clear, 0, -1), at(-clear, 0, 0), at(clear, 0, 0)); // Down to the road, which may lie a hair lower.
    quad(Surface::Concrete, at(clear, Out, 0), at(clear, in, rise), at(clear, in, PortalHeight), at(clear, Out, PortalHeight));
    quad(Surface::Concrete, at(-clear, in, rise), at(-clear, Out, 0), at(-clear, Out, PortalHeight), at(-clear, in, PortalHeight));
    quad(Surface::Concrete, at(-clear, Out, PortalHeight), at(clear, Out, PortalHeight), at(clear, in, PortalHeight), at(-clear, in, PortalHeight));
    quad(Surface::Rock, at(clear, in, rise), at(-clear, in, rise), at(-clear, in, PortalHeight), at(clear, in, PortalHeight));
}

// The surface of a river, cut at the rim of the tile. A finger's breadth
// under its level, so that it does not flicker where it runs into a lake.
void river(const Patch& p, Assembler& parts, const Stream& w) {
    const double size = p.metres() * Patch::Cells;
    const Polygon tile = {{0, 0}, {size, 0}, {size, size}, {0, size}};
    Polygon q = w.ring;
    for (size_t k = 0; k < 4 && !q.empty(); ++k) q = leftOf(q, tile[k], tile[(k + 1) % 4]);
    if (q.empty()) return;
    const glm::dvec2 along = glm::normalize(w.b - w.a);
    uint32_t first = 0;
    for (size_t k = 0; k < q.size(); ++k) {
        Vertex v = dressed(lifted(q[k], w.height(q[k]) - 0.01), {0, 1, 0});
        v.uv1 = {float(cross(q[k] - w.a, along)), float(w.start + glm::dot(q[k] - w.a, along))};
        const uint32_t n = parts.loose(Surface::Water, false, v);
        if (k == 0) first = n;
        if (k >= 2) parts.triangle(Surface::Water, false, first, n - 1, n);
    }
}

// The water of a pond, cut at the rim of the tile.
void pool(const Patch& p, Assembler& parts, const Pond& pond) {
    const double size = p.metres() * Patch::Cells;
    const Polygon tile = {{0, 0}, {size, 0}, {size, size}, {0, size}};
    Polygon q;
    for (size_t e = 0; e < 4; ++e) q.push_back({double(pond.x[e] - p.ox) / 10, double(pond.z[e] - p.oz) / 10});
    for (size_t k = 0; k < 4 && !q.empty(); ++k) q = leftOf(q, tile[k], tile[(k + 1) % 4]);
    std::vector<glm::vec3> corners;
    for (const glm::dvec2& c : q) corners.push_back(lifted(c, double(pond.level) / 100));
    parts.face(Surface::Water, false, corners);
}

// Lakes and the sea lie level over every cell that has a wet corner; the
// shore is where the ground comes up through them.
void lakes(const Patch& p, Assembler& parts) {
    for (int j = 0; j < Patch::Cells; ++j)
        for (int i = 0; i < Patch::Cells; ++i) {
            const int32_t level = std::max({p.still[Patch::index(i, j)], p.still[Patch::index(i + 1, j)], p.still[Patch::index(i, j + 1)], p.still[Patch::index(i + 1, j + 1)]});
            if (level == INT32_MIN) continue;
            const auto corner = [&](int a, int b) {
                const auto key = (uint64_t(uint32_t(level)) << 32) | Patch::index(a, b);
                return parts.shared(Surface::Water, false, key, [&] {
                    glm::vec3 at = p.position(a, b);
                    at.y = float(level) / 100.0f;
                    return dressed(at, {0, 1, 0});
                });
            };
            const uint32_t sw = corner(i, j), se = corner(i + 1, j), ne = corner(i + 1, j + 1), nw = corner(i, j + 1);
            parts.triangle(Surface::Water, false, sw, se, ne);
            parts.triangle(Surface::Water, false, sw, ne, nw);
        }
}

} // namespace

TileMesh Mesher::build(Tile tile) {
    TileMesh out;
    out.tile = tile;
    trim();
    const std::shared_ptr<const Patch> held = tile.level == 0 ? ground(tile.origin()) : std::make_shared<const Patch>(patch(*world_, tile));
    const Patch& p = *held;
    const double m = p.metres();
    Assembler parts;
    // The layout is read every second cell at level 0, whose cells are finer
    // than anything it says about the ground.
    const int coarse = tile.level == 0 ? 2 : 1;
    std::array<Surface, size_t(Patch::Cells * Patch::Cells)> surfaces;
    for (int j = 0; j < Patch::Cells; j += coarse)
        for (int i = 0; i < Patch::Cells; i += coarse) {
            const Sample s = world_->surface(p.ox + (2 * i + coarse) * p.step / 2, p.oz + (2 * j + coarse) * p.step / 2);
            const Surface made = material(s, p.normal(i + coarse / 2, j + coarse / 2));
            const bool fields = tile.level == 0 && s.region == Region::Farmland && !s.water;
            for (int b = 0; b < coarse; ++b)
                for (int a = 0; a < coarse; ++a) {
                    const int64_t x = p.ox + (2 * (i + a) + 1) * p.step / 2, z = p.oz + (2 * (j + b) + 1) * p.step / 2;
                    surfaces[size_t((j + b) * Patch::Cells + i + a)] = fields && world_->fieldBank(x, z) ? Surface::Grass : made;
                }
        }
    for (int j = 0; j < Patch::Cells; ++j)
        for (int i = 0; i < Patch::Cells; ++i) {
            const Surface s = surfaces[size_t(j * Patch::Cells + i)];
            const auto& over = p.over[size_t(j * Patch::Cells + i)];
            if (over.empty()) {
                const auto corner = [&](int a, int b) {
                    return parts.shared(s, true, Patch::index(a, b), [&] { return dressed(p.position(a, b), p.normal(a, b)); });
                };
                const uint32_t sw = corner(i, j), se = corner(i + 1, j), ne = corner(i + 1, j + 1), nw = corner(i, j + 1);
                parts.triangle(s, true, sw, se, ne);
                parts.triangle(s, true, sw, ne, nw);
            } else {
                const glm::dvec2 sw(i * m, j * m), se(sw.x + m, sw.y), ne(sw.x + m, sw.y + m), nw(sw.x, sw.y + m);
                cut(p, parts, {sw, se, ne}, over, s);
                cut(p, parts, {sw, ne, nw}, over, s);
            }
        }
    for (const Area& a : p.features.areas)
        if (a.pad) sheet(p, parts, a);
    for (const Deck& d : p.features.decks) bridge(p, parts, d);
    if (tile.level == 0)
        for (const Portal& t : p.features.portals) mouth(p, parts, t);
    for (const Stream& w : p.features.streams) river(p, parts, w);
    for (const Pond& pond : p.features.ponds) pool(p, parts, pond);
    lakes(p, parts);

    // Skirts hang from the rim, facing out, in the colour of the cell inside.
    const auto skirt = [&](int ai, int aj, int bi, int bj, int ci, int cj) {
        const Surface s = surfaces[size_t(cj * Patch::Cells + ci)];
        // They keep the normals of the ground above, so the seam is not shaded.
        Vertex a = dressed(p.position(ai, aj), p.normal(ai, aj)), b = dressed(p.position(bi, bj), p.normal(bi, bj));
        // Under a pad cut into the ground, or they would stand up through it.
        for (const uint16_t k : p.over[size_t(cj * Patch::Cells + ci)])
            if (const Area& over = p.features.areas[k]; over.pad)
                a.position.y = std::min(a.position.y, float(over.level) - 0.02f), b.position.y = std::min(b.position.y, float(over.level) - 0.02f);
        Vertex c = b, d = a;
        c.position.y -= Skirt[tile.level], d.position.y -= Skirt[tile.level];
        const uint32_t n = parts.loose(s, false, a);
        parts.loose(s, false, b), parts.loose(s, false, c), parts.loose(s, false, d);
        parts.triangle(s, false, n, n + 3, n + 2);
        parts.triangle(s, false, n, n + 2, n + 1);
    };
    constexpr int Last = Patch::Cells;
    for (int k = 0; k < Last; ++k) {
        skirt(k, 0, k + 1, 0, k, 0);              // South.
        skirt(k + 1, Last, k, Last, k, Last - 1); // North.
        skirt(Last, k, Last, k + 1, Last - 1, k); // East.
        skirt(0, k + 1, 0, k, 0, k);              // West.
    }
    parts.finish(out);
    out.ground = held;
    if (tile.level == 0) out.plots = plots(tile.origin());
    return out;
}

} // namespace be::world::mesh
