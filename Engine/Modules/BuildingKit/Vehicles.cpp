#include "Core/Deterministic.hpp"
#include "Modules/BuildingKit/Vehicles.hpp"
#include "Modules/BuildingKit/Joinery.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace be::building::kit {
namespace {

using V = glm::vec3;
enum Kind : int32_t { VehiclePiece = 170 };
constexpr float Near = .022f, Far = .068f; // Plainer from about 30 and 90 metres.

const Stuff tyre{Surface::Cloth, {.025f, .025f, .027f}}, hub{Surface::Steel, {.8f, .8f, .8f}}, trim{Surface::Board, {.03f, .03f, .032f}},
    lamp{Surface::Ceramic, {1.2f, 1.2f, 1.15f}}, tail{Surface::Ceramic, {.62f, .05f, .035f}}, amber{Surface::Ceramic, {.9f, .38f, .05f}},
    number{Surface::Board, {.03f, .09f, .32f}}, charred{Surface::Board, {.115f, .052f, .032f}}, soot{Surface::Cloth, {.016f, .015f, .015f}};

// From 0 to 1 and smooth, the same at the same place.
float grain(V p) {
    const V cell = glm::floor(p), f = p - cell, s = f * f * (3.f - 2.f * f);
    float sum = 0;
    for (int k = 0; k < 8; ++k) {
        const glm::ivec3 c = glm::ivec3(cell) + glm::ivec3(k & 1, k >> 1 & 1, k >> 2);
        const uint64_t h = det::child(det::child(uint64_t(uint32_t(c.x)), uint32_t(c.y)), uint32_t(c.z));
        sum += float(h >> 48) / 65535.f * (k & 1 ? s.x : 1 - s.x) * (k & 2 ? s.y : 1 - s.y) * (k & 4 ? s.z : 1 - s.z);
    }
    return sum;
}

constexpr int Rows = 9; // From the sill up to the middle of the roof.
constexpr int Belt = 4; // Side windows stand on this one and reach up to the next.
struct Station {
    float z;
    std::array<glm::vec2, Rows> p; // Across and up.
};

// A window or a doorway in one patch of a body.
struct Pane {
    int i = 0, j = 0;
    uint32_t sides = 3; // Of the two halves: 1 on the left, 2 on the right.
    std::array<glm::vec2, 4> c{}; // Its corners in the patch: along to the back, and up.
    bool screen = false, open = false; // Of laminated glass; without any.
};

// A body lofted along its length, the same on both sides, front first.
struct Hull {
    // The finish at a point, by its normal and its row.
    using Paint = std::function<Stuff(V, V, int)>;
    Builder& b;
    std::vector<Station> at;
    uint32_t creasedRows = 0, creasedStations = 0; // Where it folds instead of rounding.

    V point(int i, int j) const { return {at[size_t(i)].p[size_t(j)].x, at[size_t(i)].p[size_t(j)].y, at[size_t(i)].z}; }
    V across(int i, int j) const { return glm::cross(point(i + 1, j + 1) - point(i, j), point(i, j + 1) - point(i + 1, j)); }
    // Of the corner (i, j), for a patch at (pi, pj).
    V normal(int i, int j, int pi, int pj) const {
        V sum{};
        for (int a = std::max(0, i - 1); a <= std::min(i, int(at.size()) - 2); ++a)
            for (int c = std::max(0, j - 1); c <= std::min(j, Rows - 2); ++c) {
                if (((creasedRows >> j & 1) && c != pj) || ((creasedStations >> i & 1) && a != pi)) continue;
                sum += across(a, c);
            }
        if (j == Rows - 1) sum.x = 0;
        return glm::length(sum) > 1e-9f ? glm::normalize(sum) : V(0, 1, 0);
    }
    // Part of the patch between the rows j and k, seen from outside or from inside.
    void cell(int i, int j, int k, float side, const std::array<glm::vec2, 4>& c, const Paint& paint, bool inside) const {
        const auto blend = [](const std::array<V, 4>& q, glm::vec2 at) { return glm::mix(glm::mix(q[0], q[1], at.x), glm::mix(q[3], q[2], at.x), at.y); };
        const std::array<V, 4> corners{point(i, j), point(i + 1, j), point(i + 1, k), point(i, k)},
            normals{normal(i, j, i, j), normal(i + 1, j, i, j), normal(i + 1, k, i, k - 1), normal(i, k, i, k - 1)};
        std::array<V, 4> p, n, tints;
        Surface surface{};
        const bool forward = (side > 0) != inside;
        for (int q = 0; q < 4; ++q) {
            const size_t to = size_t(forward ? q : q ^ 1);
            p[to] = blend(corners, c[size_t(q)]), n[to] = glm::normalize(blend(normals, c[size_t(q)]));
            p[to].x *= side, n[to].x *= side;
            const Stuff s = paint(p[to], n[to], j);
            surface = s.surface, tints[to] = s.tint;
            // Both are drawn from either side, so they must not share a plane.
            if (inside) p[to] -= n[to] * .014f, n[to] = -n[to];
        }
        b.soft(surface, p, n, {0, 0, forward ? -1.f : 1.f}, tints);
    }
    // With holes, and with an inside between two of its stations.
    void draw(const Paint& paint, std::span<const Pane> holes, const Paint& inner, glm::ivec2 room, int cuts, bool plain) const {
        static constexpr int all[] = {0, 1, 2, 3, 4, 5, 6, 7, 8}, few[] = {0, 2, 4, 5, 7, 8};
        const std::span<const int> rows = plain ? std::span<const int>(few) : std::span<const int>(all);
        for (const float side : {1.f, -1.f})
            for (int i = 0; i + 1 < int(at.size()); ++i)
                for (size_t r = 0; r + 1 < rows.size(); ++r) {
                    const int j = rows[r], k = rows[r + 1];
                    const auto put = [&](std::array<glm::vec2, 4> c) {
                        if (c[1].x - c[0].x < 1e-3f || std::max(c[3].y - c[0].y, c[2].y - c[1].y) < 1e-3f) return;
                        for (int n = 0; n < cuts; ++n) {
                            const float u = float(n) / float(cuts), v = float(n + 1) / float(cuts);
                            const std::array<glm::vec2, 4> part{glm::mix(c[0], c[1], u), glm::mix(c[0], c[1], v), glm::mix(c[3], c[2], v), glm::mix(c[3], c[2], u)};
                            cell(i, j, k, side, part, paint, false);
                            if (i >= room.x && i < room.y) cell(i, j, k, side, part, inner, true);
                        }
                    };
                    std::vector<const Pane*> here;
                    for (const Pane& h : holes)
                        if (h.i == i && h.j == j && (h.sides & (side > 0 ? 1u : 2u))) here.push_back(&h);
                    std::ranges::sort(here, {}, [](const Pane* h) { return h->c[0].x; });
                    float from = 0;
                    for (const Pane* h : here) {
                        const auto& c = h->c;
                        put({{{from, 0}, {c[0].x, 0}, {c[0].x, 1}, {from, 1}}});
                        put({{{c[0].x, 0}, {c[1].x, 0}, c[1], c[0]}});
                        put({{c[3], c[2], {c[2].x, 1}, {c[3].x, 1}}});
                        from = c[1].x;
                    }
                    put({{{from, 0}, {1, 0}, {1, 1}, {from, 1}}});
                }
        // The flat ends, and what shows under it.
        for (const bool front : {true, false}) {
            const int i = front ? 0 : int(at.size()) - 1;
            const V n{0, 0, front ? 1 : -1};
            for (size_t r = 0; r + 1 < rows.size(); ++r) {
                const V p = point(i, rows[r]), q = point(i, rows[r + 1]);
                std::array<V, 4> c{V(-p.x, p.y, p.z), p, q, V(-q.x, q.y, q.z)}, tints;
                if (!front) std::swap(c[0], c[1]), std::swap(c[2], c[3]);
                Surface surface{};
                for (size_t x = 0; x < 4; ++x) {
                    const Stuff s = paint(c[x], n, rows[r]);
                    surface = s.surface, tints[x] = s.tint;
                }
                b.soft(surface, c, {n, n, n, n}, {front ? 1.f : -1.f, 0, 0}, tints);
            }
        }
        b.tint = soot.tint;
        for (int i = 0; i + 1 < int(at.size()); ++i) {
            const V p = point(i, 0), q = point(i + 1, 0);
            b.face(soot.surface, p, {-p.x, p.y, p.z}, {-q.x, q.y, q.z}, q, {-1, 0, 0});
        }
    }
    // A flat piece laid on a patch.
    void lay(Stuff s, const Pane& pane, float off = .004f) const {
        const int i = pane.i, j = pane.j;
        const V n = glm::normalize(across(i, j)) * off;
        for (const float side : {1.f, -1.f}) {
            if (!(pane.sides & (side > 0 ? 1u : 2u))) continue;
            std::array<V, 4> q;
            for (size_t k = 0; k < 4; ++k) {
                const V low = glm::mix(point(i, j), point(i + 1, j), pane.c[k].x), high = glm::mix(point(i, j + 1), point(i + 1, j + 1), pane.c[k].x);
                q[k] = glm::mix(low, high, pane.c[k].y) + n;
                q[k].x *= side;
            }
            b.tint = s.tint;
            if (side > 0) b.face(s.surface, q[0], q[1], q[2], q[3], glm::normalize(q[1] - q[0]));
            else b.face(s.surface, q[1], q[0], q[3], q[2], glm::normalize(q[0] - q[1]));
        }
    }
    // What a strip along a row covers of every patch, from z0 back to z1. Its
    // lower and upper edge run from `front` to `back`.
    std::vector<Pane> strip(int row, float z0, float z1, glm::vec2 front, glm::vec2 back, uint32_t sides = 3) const {
        std::vector<Pane> out;
        for (int i = 0; i + 1 < int(at.size()); ++i) {
            const float a = at[size_t(i)].z, c = at[size_t(i + 1)].z, from = std::min(a, z0), to = std::max(c, z1);
            if (from - to < 1e-4f) continue;
            const float u0 = (a - from) / (a - c), u1 = (a - to) / (a - c);
            const glm::vec2 v0 = glm::mix(front, back, (z0 - from) / (z0 - z1)), v1 = glm::mix(front, back, (z0 - to) / (z0 - z1));
            out.push_back({i, row, sides, {{{u0, v0.x}, {u1, v1.x}, {u1, v1.y}, {u0, v0.y}}}});
        }
        return out;
    }
    void band(Stuff s, int row, float z0, float z1, float v0, float v1, float off = .004f) const {
        for (const Pane& p : strip(row, z0, z1, {v0, v1}, {v0, v1})) lay(s, p, off);
    }
};

// Sections: with a bonnet or a boot on top, or with a cabin.
Station low(float z, float w, float sill, float y) {
    const float h = y - sill;
    return {z, {{{w * .965f, sill}, {w * .99f, sill + h * .28f}, {w, sill + h * .58f}, {w * .99f, sill + h * .80f}, {w * .955f, y - .05f}, {w * .89f, y - .018f}, {w * .74f, y + .006f}, {w * .40f, y + .032f}, {0, y + .042f}}}};
}
Station cabin(float z, float w, float sill, float belt, float roof, float top) {
    const float h = belt - sill;
    return {z, {{{w * .965f, sill}, {w * .99f, sill + h * .28f}, {w, sill + h * .58f}, {w * .995f, sill + h * .82f}, {w * .965f, belt}, {top, roof - .10f}, {top * .945f, roof - .044f}, {top * .74f, roof - .010f}, {0, roof}}}};
}

V paintOf(uint8_t paint, VehicleType t) {
    constexpr V cars[] = {{.62f, .62f, .60f}, {.36f, .37f, .38f}, {.045f, .046f, .05f}, {.13f, .135f, .145f}, {.30f, .055f, .04f}, {.06f, .10f, .20f}, {.42f, .37f, .28f}};
    constexpr V trucks[] = {{.05f, .13f, .33f}, {.58f, .58f, .56f}, {.36f, .07f, .045f}};
    constexpr V buses[] = {{.07f, .25f, .16f}, {.08f, .17f, .38f}, {.50f, .17f, .05f}};
    constexpr V scooters[] = {{.34f, .05f, .045f}, {.05f, .05f, .055f}, {.55f, .56f, .55f}, {.07f, .16f, .32f}, {.55f, .30f, .32f}};
    switch (t) {
    case VehicleType::Truck: return trucks[paint % 3];
    case VehicleType::Bus: return buses[paint % 3];
    case VehicleType::Scooter: return scooters[paint % 5];
    default: return cars[paint % 7];
    }
}

struct Smith {
    Bench& k;
    const VehicleMake& make;
    Builder& b = k.b;
    const int level = k.level;
    const bool burnt = make.wear == VehicleWear::Burnt, wrecked = make.wear == VehicleWear::Wrecked, fled = make.wear == VehicleWear::Fled, smashed = burnt || wrecked;
    const Stuff glass = smashed ? soot : dark;
    const V colour = paintOf(make.paint, make.type);
    float waist = .95f; // How high its sides are under the windows.
    std::vector<Pane> panes;

    // Where the fire burnt longest the steel is grey with ash. Lower down it
    // rusts, and over the windows it is black.
    V seared(V p, V n) const {
        const float patch = grain(p * 1.7f + 11.f), fine = grain(p * 6.f), high = p.y / waist, up = glm::smoothstep(.35f, .85f, n.y);
        const V rust = glm::mix(V(.235f, .088f, .036f), V(.105f, .045f, .027f), fine), black = glm::mix(V(.026f, .025f, .025f), V(.062f, .052f, .047f), fine),
                ash = glm::mix(V(.27f, .262f, .25f), V(.15f, .14f, .132f), fine);
        const V side = glm::mix(rust, black, glm::clamp(high * 1.5f - .85f + (patch - .5f) * 1.5f, 0.f, 1.f));
        return glm::mix(side, glm::mix(ash, rust, glm::smoothstep(.60f, .80f, patch)), up);
    }
    // A year and a half of dust: most on top, and splashed up from the road.
    V dusty(V c, V p, V n) const {
        const float up = glm::smoothstep(.35f, .9f, n.y), low = 1 - glm::smoothstep(.2f, .85f, p.y / waist);
        const V offset(float(make.look % 7), .13f * make.paint, float(make.paint % 5));
        const float patch = grain(p * V(2.1f, .72f, 2.1f) + offset);
        const float dust = glm::clamp(.12f + .36f * low * (1 - up) + .21f * up + .24f * (patch - .5f), 0.f, .78f);
        const V paint = glm::mix(c, V(.34f, .315f, .27f), dust);
        // Road spray settles around the sills. Exposed metal on a wreck
        // corrodes higher up the panel, while intact roofs fade in the sun.
        const float rust = glm::smoothstep(.39f, .78f, patch) * (1 - up) * (wrecked ? .33f + .53f * low : .29f * low);
        return glm::mix(paint, V(.19f, .071f, .027f), rust);
    }
    Stuff coat(V c, float dust) const {
        if (burnt) return charred;
        return {Surface::Ceramic, glm::mix(c, V(.33f, .29f, .22f), dust)};
    }
    // A box of sheet metal without a bottom.
    void crate(V c, V low, V high) {
        if (!burnt || level) return k.board(burnt ? Stuff{Surface::Board, seared((low + high) * .5f, {1, 0, 0})} : coat(c, .3f), low, high);
        const V size = high - low;
        const auto side = [&](V corner, V right, V up, float wide, float tall) {
            const V n = glm::cross(right, up);
            const int across = std::max(1, int(wide / .6f)), rows = std::max(1, int(tall / .45f));
            for (int i = 0; i < across; ++i) for (int j = 0; j < rows; ++j) {
                std::array<V, 4> p, t;
                for (int q = 0; q < 4; ++q) {
                    const float u = float(i + (q == 1 || q == 2)) / float(across), v = float(j + (q >= 2)) / float(rows);
                    p[size_t(q)] = corner + right * (u * wide) + up * (v * tall), t[size_t(q)] = seared(p[size_t(q)], n);
                }
                b.soft(Surface::Board, p, {n, n, n, n}, right, t);
            }
        };
        side({low.x, low.y, high.z}, {1, 0, 0}, {0, 1, 0}, size.x, size.y);
        side({high.x, low.y, low.z}, {-1, 0, 0}, {0, 1, 0}, size.x, size.y);
        side({high.x, low.y, high.z}, {0, 0, -1}, {0, 1, 0}, size.z, size.y);
        side({low.x, low.y, low.z}, {0, 0, 1}, {0, 1, 0}, size.z, size.y);
        side({low.x, high.y, high.z}, {1, 0, 0}, {0, 0, -1}, size.x, size.z);
    }

    void window(const Hull& h, float z0, float z1, glm::vec2 front, glm::vec2 back, uint32_t sides = 3) {
        for (const Pane& p : h.strip(Belt, z0, z1, front, back, sides)) panes.push_back(p);
    }
    // Across the patches behind a station, from pillar to pillar.
    void screen(int i, float u0, float u1) {
        for (int j = Belt + 1; j + 1 < Rows; ++j) panes.push_back({i, j, 3, {{{u0, j == Belt + 1 ? .3f : 0}, {u1, j == Belt + 1 ? .3f : 0}, {u1, 1}, {u0, 1}}}, true});
    }
    // The driver's door with its window: a hole where it stands open.
    void doorway(const Hull& h, float z0, float z1) {
        if (!fled) return;
        for (int row = 1; row <= Belt; ++row)
            for (Pane p : h.strip(row, z0, z1, {0, row == Belt ? .88f : 1}, {0, row == Belt ? .88f : 1}, 1)) p.open = true, panes.push_back(p);
    }
    // The body with its windows. Between the two stations of `room` people sat.
    void build(const Hull& h, const std::function<V(int)>& base, glm::ivec2 room) {
        std::vector<Pane> holes;
        const bool close = level < 2;
        const auto gone = [&](const Pane& p) { return close && (burnt || p.open || (wrecked && !p.screen)); };
        for (const Pane& p : panes) if (gone(p)) holes.push_back(p);
        const V lining = burnt ? V(.040f, .030f, .026f) : V(.085f, .083f, .078f);
        h.draw([&](V p, V n, int row) { return burnt ? Stuff{Surface::Board, seared(p, n)} : Stuff{Surface::Ceramic, dusty(base(row), p, n)}; }, holes,
               [&](V, V, int) { return Stuff{Surface::Cloth, lining}; }, holes.empty() ? glm::ivec2(0) : room, burnt && !level ? 2 : 1, level > 1);
        // Laminated glass stays in its frame, white with cracks.
        for (const Pane& p : panes) if (!gone(p)) h.lay(p.open || burnt ? soot : p.screen && wrecked ? Stuff{Surface::Ceramic, {.34f, .37f, .37f}} : glass, p);
        if (holes.empty()) return;
        const Station &first = h.at[size_t(room.x)], &last = h.at[size_t(room.y)];
        const float wide = first.p[2].x * .97f, floor = first.p[0].y + .05f, sill = first.p[Belt].y - .03f;
        const Stuff inside{Surface::Cloth, lining};
        k.board(inside, {-wide, floor - .02f, last.z}, {wide, floor, first.z}, Builder::Top);
        k.board(inside, {-wide, floor, first.z}, {wide, sill, first.z + .01f}, Builder::Back);
        k.board(inside, {-wide, floor, last.z - .01f}, {wide, sill, last.z}, Builder::Front);
    }
    void seat(float x, float floor, float z, float wide) {
        if (level) return;
        const float a = x - wide * .5f, c = x + wide * .5f;
        if (!burnt) {
            const Stuff cover{Surface::Cloth, {.055f, .055f, .06f}};
            k.pad(cover, {a, floor + .1f, z}, {c, floor + .32f, z + .48f}, .05f);
            k.pad(cover, {a, floor + .28f, z - .13f}, {c, floor + .84f, z + .03f}, .05f);
            return;
        }
        // The frame and its springs.
        k.board(charred, {a, floor + .2f, z}, {c, floor + .23f, z + .46f});
        for (const float s : {a + .015f, c - .015f}) k.rod(charred, {s, floor + .2f, z}, {s, floor + .82f, z - .14f}, .014f, 5);
        for (const float up : {.36f, .52f, .68f, .82f}) k.rod(charred, {a, floor + up, z - .14f * (up - .2f) / .62f}, {c, floor + up, z - .14f * (up - .2f) / .62f}, .010f, 4);
    }
    void dashboard(float half, float y, float z, float wheel) {
        if (level) return;
        k.board(burnt ? charred : trim, {-half, y - .2f, z - .3f}, {half, y - .03f, z});
        const V axle{wheel, y + .02f, z - .46f};
        const auto on = [&](int n) { const float a = float(n) * .7853982f; return axle + V(std::cos(a) * .18f, std::sin(a) * .16f, std::sin(a) * .09f); };
        for (int n = 0; n < 8; ++n) k.rod(burnt ? charred : trim, on(n), on(n + 1), .012f, 4, false);
        k.rod(burnt ? charred : trim, axle, axle + V(0, -.12f, .22f), .02f, 5);
    }

    // On both sides: the tyre, its rim and the dark of the arch over it.
    void wheels(float x, float z, float r, float wide, float sill, bool arch = true) {
        const float drop = smashed && !burnt ? r * .14f : 0; // Flat: it stands in its own rubber.
        for (const float s : {1.f, -1.f}) {
            const V in{s * (x - wide), r - drop, z}, out{s * x, r - drop, z};
            const int sides = level ? 9 : 18;
            if (burnt) {
                // Nothing left but the rim, which the car stands on.
                const float rim = r * .68f;
                k.rod(charred, in, out, rim, sides);
                if (level > 1) continue;
                k.rod(soot, out, out + V(s * .003f, 0, 0), rim * .8f, sides);
                k.rod(charred, out, out + V(s * .012f, 0, 0), rim * .3f, 8);
                if (!level) for (int i = 0; i < 5; ++i) {
                    const float a = float(i) * 1.2566f + z;
                    k.rod(charred, out + V(s * .006f, 0, 0), out + V(s * .006f, std::cos(a) * rim * .85f, std::sin(a) * rim * .85f), r * .055f, 4, false);
                }
            } else {
                k.rod(tyre, in, out, r, sides);
                if (level < 2) k.rod(hub, in, out + V(s * .006f, 0, 0), r * .62f, sides);
                if (!level) for (int i = 0; i < 5; ++i) {
                    const float a = float(i) * 1.2566f;
                    k.rod(trim, out + V(s * .001f, std::cos(a) * r * .36f, std::sin(a) * r * .36f), out + V(s * .009f, std::cos(a) * r * .36f, std::sin(a) * r * .36f), r * .12f, 6);
                }
            }
            if (!arch) continue;
            // Over the sill only, a little proud of the body.
            const float big = r * 1.17f, from = std::asin(std::clamp((sill - r) / big, -1.f, 1.f));
            b.tint = soot.tint;
            const int parts = level ? 6 : 12;
            const V middle{s * (x - .012f), sill, z};
            const auto rimAt = [&](int n) {
                const float a = from + (3.1415927f - 2 * from) * float(n) / float(parts);
                return V(s * (x - .012f), r + std::sin(a) * big, z + std::cos(a) * big);
            };
            for (int n = 0; n < parts; ++n) {
                if (s > 0) b.face(soot.surface, middle, rimAt(n + 1), rimAt(n), rimAt(n), {0, 0, -1});
                else b.face(soot.surface, middle, rimAt(n), rimAt(n + 1), rimAt(n + 1), {0, 0, 1});
            }
        }
    }
    void mirror(float x, float y, float z) {
        if (level > 1 || burnt) return;
        for (const float s : {1.f, -1.f}) {
            if (make.wear == VehicleWear::Wrecked && s > 0) continue;
            k.pad(coat(colour, .2f), {std::min(s * x, s * (x + .17f)), y, z - .05f}, {std::max(s * x, s * (x + .17f)), y + .13f, z + .05f}, .03f);
        }
    }
    void numberPlates(float y, float front, float back) {
        if (level > 1 || burnt) return;
        k.board(number, {-.22f, y, front}, {.22f, y + .14f, front + .008f}, Builder::Front);
        k.board(number, {-.22f, y + .16f, back - .008f}, {.22f, y + .3f, back}, Builder::Back);
    }
    // The leaf of the driver's door, on the left, wide open.
    void openDoor(float x, float z0, float z1, float sill, float belt, float top) {
        if (!fled) return;
        const glm::mat3 before = b.turn;
        const V was = b.at, hinge{x, 0, z0};
        b.turn = before * glm::mat3(glm::rotate(glm::mat4(1), -1.05f, V(0, 1, 0)));
        b.at = was + before * hinge;
        const float wide = std::abs(z1 - z0);
        k.board(coat(colour, .25f), {0, sill + .05f, -wide}, {.06f, belt, 0});
        k.board(trim, {-.004f, sill + .12f, -wide + .06f}, {0, belt - .04f, -.06f}, Builder::Left);
        for (const float z : {-wide, -.04f}) k.board(coat(colour, .25f), {.01f, belt, z}, {.045f, top, z + .04f});
        k.board(coat(colour, .25f), {.01f, top - .04f, -wide}, {.045f, top, 0});
        if (level < 2) k.board(dark, {.02f, belt, -wide + .04f}, {.03f, top - .04f, -.04f}, Builder::Left | Builder::Right);
        b.turn = before, b.at = was;
    }

    void sedan() {
        const bool hatch = make.look == 1;
        const float w = .885f, sill = .2f, roof = 1.46f, t = .60f;
        waist = .95f;
        Hull h{b, {low(2.30f, w * .74f, sill, .56f), low(2.23f, w * .87f, sill, .66f), low(2.05f, w * .955f, sill, .75f), low(1.55f, w, sill, .85f), low(.98f, w, sill, .945f),
                   cabin(.30f, w, sill, .95f, roof - .10f, t * 1.03f), cabin(.12f, w, sill, .95f, roof - .035f, t * 1.01f), cabin(-.42f, w, sill, .96f, roof, t), cabin(-.98f, w, sill, .97f, roof - .035f, t)}, 1u << Belt, 1u << 4};
        if (hatch) for (const Station& s : {cabin(-1.42f, w * .995f, sill, .975f, roof - .10f, t * .98f), cabin(-1.60f, w * .99f, sill, .98f, roof - .19f, t * .95f), low(-1.96f, w * .96f, sill, .98f), low(-2.03f, w * .90f, sill, .80f)}) h.at.push_back(s);
        else for (const Station& s : {cabin(-1.17f, w, sill, .975f, roof - .10f, t * .98f), low(-1.76f, w, sill, .985f), low(-2.14f, w * .96f, sill, .97f), low(-2.27f, w * .90f, sill, .90f), low(-2.33f, w * .80f, sill, .76f)}) h.at.push_back(s);
        const int behind = hatch ? 10 : 9; // The patch of the rear window.
        h.creasedStations |= 1u << (behind + 1);
        const uint32_t front = fled ? 2u : 3u;
        screen(4, .07f, .95f);
        screen(behind, .08f, .9f);
        window(h, .74f, .30f, {.24f, .70f}, {.1f, .88f}, front);
        window(h, .30f, -.33f, {.1f, .88f}, {.1f, .88f}, front);
        window(h, -.41f, -.99f, {.1f, .88f}, {.1f, .88f});
        if (hatch) window(h, -1.05f, -1.52f, {.1f, .88f}, {.2f, .74f});
        else window(h, -1.05f, -1.40f, {.1f, .86f}, {.2f, .66f});
        doorway(h, .74f, -.34f);
        build(h, [&](int) { return colour; }, {4, behind + 1});
        const float back = h.at.back().z;
        if (level < 2) {
            if (!burnt) {
                const Stuff beam = smashed ? trim : lamp;
                h.band(beam, 2, 2.26f, 1.90f, .35f, 1, .005f), h.band(beam, 3, 2.26f, 1.90f, 0, .75f, .005f);
                h.band(tail, 2, back + .24f, back + .02f, .2f, 1, .005f), h.band(tail, 3, back + .24f, back + .02f, 0, .8f, .005f);
            }
            const Stuff dull = burnt ? soot : trim;
            k.board(dull, {-.40f, .40f, 2.30f}, {.40f, .52f, 2.304f}, Builder::Front);
            k.board(dull, {-.60f, .2f, 2.29f}, {.60f, .33f, 2.306f}, Builder::Front);
            k.board(dull, {-.6f, .2f, back - .01f}, {.6f, .34f, back}, Builder::Back);
        }
        if (!level) {
            // The gaps of the doors, and their handles.
            for (const float z : {.76f, -.37f, hatch ? -1.24f : -1.12f}) for (int row = 1; row < Belt; ++row) h.band(soot, row, z, z - .008f, row == 1 ? .1f : 0.f, row == 3 ? .95f : 1.f, .002f);
            for (const float z : {-.16f, -.93f}) h.band(burnt ? charred : trim, 3, z, z - .13f, .25f, .6f, .012f);
        }
        if (level < 2 && (smashed || fled)) {
            const float floor = sill + .05f;
            for (const float x : {-.37f, .37f}) seat(x, floor, -.42f, .5f);
            seat(0, floor, -1.28f, 1.24f);
            dashboard(.74f, .93f, .96f, .37f);
        }
        wheels(.905f, 1.42f, .315f, .2f, sill);
        wheels(.905f, -1.33f, .315f, .2f, sill);
        mirror(.86f, .96f, .72f);
        numberPlates(.36f, 2.306f, back);
        openDoor(w, .74f, -.34f, sill, .94f, 1.36f);
        k.solid({-.88f, 0, back}, {.88f, .95f, 2.28f});
        k.solid({-.7f, .95f, hatch ? -1.8f : -1.5f}, {.7f, roof, .7f});
    }

    void van() {
        const float w = .81f, sill = .24f, roof = 1.9f, t = .655f, belt = 1.08f;
        waist = belt;
        Hull h{b, {low(2.0f, w * .80f, sill, .82f), low(1.94f, w * .92f, sill, .94f), low(1.76f, w * .985f, sill, 1.01f), low(1.42f, w, sill, 1.07f), cabin(.88f, w, sill, belt, roof - .13f, t * 1.03f), cabin(.70f, w, sill, belt, roof - .035f, t * 1.01f),
                   cabin(-.1f, w, sill, belt, roof, t), cabin(-1.1f, w, sill, belt, roof, t), cabin(-1.80f, w, sill, belt, roof - .02f, t), cabin(-1.94f, w * .985f, sill, belt, roof - .065f, t * .98f), cabin(-1.99f, w * .96f, sill, belt, roof - .14f, t * .94f)},
               1u << Belt, 1u << 3};
        const uint32_t front = fled ? 2u : 3u;
        screen(3, .07f, .95f);
        window(h, 1.16f, .88f, {.24f, .74f}, {.1f, .88f}, front);
        window(h, .88f, -.02f, {.1f, .88f}, {.1f, .88f}, front);
        if (make.look == 0) window(h, -.14f, -1.04f, {.1f, .88f}, {.1f, .88f}), window(h, -1.16f, -1.80f, {.1f, .88f}, {.1f, .86f});
        doorway(h, 1.08f, -.04f);
        build(h, [&](int) { return colour; }, {3, 10});
        k.board(glass, {-.56f, 1.16f, -1.995f}, {.56f, 1.64f, -1.992f}, Builder::Back);
        if (level < 2) {
            if (!burnt) {
                const Stuff beam = smashed ? trim : lamp;
                h.band(beam, 2, 1.99f, 1.72f, .5f, 1, .005f), h.band(beam, 3, 1.99f, 1.72f, 0, .8f, .005f);
                k.board(tail, {-.76f, .62f, -1.994f}, {-.65f, 1.02f, -1.99f}, Builder::Back);
                k.board(tail, {.65f, .62f, -1.994f}, {.76f, 1.02f, -1.99f}, Builder::Back);
            }
            const Stuff dull = burnt ? soot : trim;
            k.board(dull, {-.4f, .60f, 2.0f}, {.4f, .72f, 2.004f}, Builder::Front);
            for (const float z : {-2.03f, 1.99f}) k.board(burnt ? charred : trim, {-.72f, .24f, z}, {.72f, .46f, z + .04f});
        }
        if (!level) for (const float z : {1.10f, -.07f, -1.10f}) for (int row = 1; row < Belt; ++row) h.band(soot, row, z, z - .009f, row == 1 ? .1f : 0.f, row == 3 ? .95f : 1.f, .002f);
        if (level < 2 && (smashed || fled)) {
            const float floor = sill + .05f;
            for (const float x : {-.36f, .36f}) seat(x, floor + .1f, .12f, .5f);
            if (make.look == 0) for (const float z : {-.72f, -1.52f}) seat(0, floor + .1f, z, 1.2f);
            dashboard(.7f, 1.07f, 1.4f, .36f);
        }
        wheels(.83f, 1.3f, .29f, .17f, sill);
        wheels(.83f, -1.28f, .29f, .17f, sill);
        mirror(.79f, 1.12f, 1.0f);
        numberPlates(.5f, 2.035f, -2.034f);
        openDoor(w, 1.08f, -.04f, sill, 1.06f, 1.74f);
        k.solid({-.81f, 0, -1.98f}, {.81f, 1.05f, 2.0f});
        k.solid({-.75f, 1.05f, -1.98f}, {.75f, roof, 1.2f});
    }

    void truck() {
        const float w = .93f, sill = .42f, roof = 2.18f, t = .83f;
        waist = 1.24f;
        Hull h{b, {cabin(2.93f, w * .93f, sill, 1.20f, 1.33f, w * .87f), cabin(2.88f, w * .985f, sill, 1.24f, 1.45f, w * .915f), cabin(2.60f, w, sill, 1.24f, roof - .13f, t * 1.03f), cabin(2.44f, w, sill, 1.24f, roof - .035f, t * 1.01f),
                   cabin(1.9f, w, sill, 1.24f, roof, t), cabin(1.40f, w, sill, 1.24f, roof - .02f, t), cabin(1.3f, w * .985f, sill, 1.24f, roof - .07f, t * .97f)}, 1u << Belt, 1u << 1};
        const uint32_t front = fled ? 2u : 3u;
        screen(1, .06f, .95f);
        window(h, 2.72f, 2.60f, {.24f, .74f}, {.1f, .88f}, front);
        window(h, 2.60f, 1.52f, {.1f, .88f}, {.1f, .88f}, front);
        doorway(h, 2.46f, 1.5f);
        build(h, [&](int) { return colour; }, {1, 6});
        if (level < 2 && (smashed || fled)) {
            for (const float x : {-.42f, .42f}) seat(x, .72f, 1.62f, .62f);
            dashboard(.8f, 1.24f, 2.78f, .42f);
        }
        if (level < 2) {
            if (!burnt) for (const float x : {-.82f, .56f}) k.board(smashed ? trim : lamp, {x, .62f, 2.93f}, {x + .26f, .82f, 2.936f}, Builder::Front);
            k.board(burnt ? soot : trim, {-.5f, .84f, 2.93f}, {.5f, 1.08f, 2.934f}, Builder::Front);
            k.board(burnt ? charred : trim, {-.92f, .36f, 2.86f}, {.92f, .56f, 2.97f});
        }
        // The frame, and what it carries.
        for (const float x : {-.42f, .34f}) k.board(burnt ? charred : trim, {x, .5f, -2.85f}, {x + .08f, .66f, 1.4f});
        const V sheet = make.look ? colour : V(.58f, .58f, .55f);
        const Stuff box = coat(sheet, .3f);
        if (make.look == 0) {
            crate(sheet, {-1.0f, .78f, -2.95f}, {1.0f, 2.75f, 1.15f});
            if (!level && !burnt) {
                for (int i = 0; i < 9; ++i) for (const float s : {-1.f, 1.f}) k.board(box, {s > 0 ? 1.f : -1.012f, .82f, -2.75f + float(i) * .45f}, {s > 0 ? 1.012f : -1.f, 2.7f, -2.7f + float(i) * .45f});
                k.board(trim, {-.006f, .82f, -2.955f}, {.006f, 2.7f, -2.95f}, Builder::Back);
                for (const float x : {-.12f, .1f}) k.rod(zinc(), {x, .84f, -2.975f}, {x, 2.68f, -2.975f}, .014f, 5);
            }
            k.solid({-1.0f, .5f, -2.95f}, {1.0f, 2.75f, 1.15f});
        } else {
            k.board(box, {-1.0f, .78f, -2.95f}, {1.0f, .86f, 1.15f});
            for (const float x : {-1.0f, .965f}) k.board(box, {x, .86f, -2.95f}, {x + .035f, 1.24f, 1.15f});
            for (const float z : {-2.95f, 1.115f}) k.board(box, {-.965f, .86f, z}, {.965f, z > 0 ? 1.7f : 1.24f, z + .035f});
            k.solid({-1.0f, .5f, -2.95f}, {1.0f, .86f, 1.15f});
            for (const float x : {-1.0f, .965f}) k.solid({x, .86f, -2.95f}, {x + .035f, 1.24f, 1.15f});
            k.solid({-1, .86f, 1.115f}, {1, 1.7f, 1.15f});
            k.solid({-1, .86f, -2.95f}, {1, 1.24f, -2.915f});
        }
        if (level < 2 && !burnt) for (const float x : {-.86f, .66f}) k.board(tail, {x, .6f, -2.96f}, {x + .2f, .7f, -2.94f});
        if (level < 2) k.board(burnt ? charred : trim, {-.92f, .56f, -2.94f}, {.92f, .74f, -2.84f}); // What they sit on.
        wheels(.945f, 2.1f, .37f, .22f, sill);
        wheels(.93f, -1.65f, .37f, .42f, sill, false);
        mirror(.93f, 1.5f, 2.55f);
        numberPlates(.4f, 2.972f, -2.955f);
        openDoor(w, 2.46f, 1.5f, sill, 1.24f, 2.02f);
        k.solid({-.93f, 0, 1.3f}, {.93f, roof, 2.92f});
        k.solid({-.93f, 0, -2.1f}, {.93f, .78f, -1.2f});
    }
    static Stuff zinc() { return {Surface::Steel, {1.15f, 1.17f, 1.17f}}; }

    void bus() {
        const float w = 1.25f, sill = .32f, roof = 3.05f, t = 1.12f, belt = 1.28f;
        waist = belt;
        Hull h{b, {cabin(5.25f, w * .93f, sill, belt, roof - .22f, t * .91f), cabin(5.20f, w * .98f, sill, belt, roof - .10f, t * .965f), cabin(5.08f, w, sill, belt, roof - .02f, t)}, 1u << Belt, 0};
        constexpr int Bays = 7;
        for (int i = 1; i <= Bays; ++i) h.at.push_back(cabin(5.08f - float(i) * 1.44f, w, sill, belt, roof, t));
        for (const Station& s : {cabin(-5.17f, w * .985f, sill, belt, roof - .07f, t * .975f), cabin(-5.25f, w * .95f, sill, belt, roof - .18f, t * .93f)}) h.at.push_back(s);
        const V cream{.56f, .55f, .50f};
        for (int i = 1; i <= Bays; ++i) {
            const float z = h.at[size_t(i + 1)].z;
            window(h, z - .06f, z - 1.38f, {.08f, .84f}, {.08f, .84f}, i == 1 || i == 4 ? 1u : 3u);
        }
        build(h, [&](int row) { return row < 3 ? colour : cream; }, {2, 9});
        if (!level && smashed) for (int row = 0; row < 8; ++row) for (const float x : {-.78f, .78f}) if (x > 0 || (row != 3 && row != 4)) seat(x, .72f, 2.9f - float(row) * .95f, .8f);
        for (const int i : {1, 4}) {
            // The doors on the right, first and in the middle: glass down to the step.
            const bool open = make.wear == VehicleWear::Fled || smashed;
            const float z0 = h.at[size_t(i + 1)].z - .16f, z1 = z0 - 1.1f;
            k.board(open ? soot : trim, {-w - .012f, sill + .06f, z1}, {-w + .1f, 2.55f, z0}, Builder::Left);
            for (const float z : {z1, (z0 + z1) * .5f, z0}) k.board(burnt ? charred : trim, {-w - .02f, sill + .06f, z - .02f}, {-w, 2.55f, z + .02f});
            if (!open) for (const float z : {z1 + .06f, (z0 + z1) * .5f + .06f}) k.board(dark, {-w - .016f, sill + .3f, z}, {-w, 2.45f, z + .43f}, Builder::Left);
        }
        // The windscreen and the board over it.
        k.board(glass, {-1.02f, 1.18f, 5.252f}, {1.02f, 2.42f, 5.256f}, Builder::Front);
        k.board(burnt ? soot : trim, {-.86f, 2.5f, 5.252f}, {.86f, 2.8f, 5.258f}, Builder::Front);
        k.board(glass, {-.9f, 1.5f, -5.256f}, {.9f, 2.4f, -5.252f}, Builder::Back);
        if (level < 2 && !burnt) {
            for (const float x : {-1.1f, .78f}) k.board(smashed ? trim : lamp, {x, .62f, 5.252f}, {x + .32f, .84f, 5.258f}, Builder::Front);
            for (const float x : {-1.14f, .98f}) k.board(tail, {x, .8f, -5.258f}, {x + .16f, 1.3f, -5.252f}, Builder::Back);
        }
        for (const float z : {-5.3f, 5.2f}) k.board(burnt ? charred : trim, {-1.16f, .3f, z}, {1.16f, .52f, z + .1f});
        k.board(coat(cream, .4f), {-.7f, roof - .02f, -2.6f}, {.7f, roof + .16f, .2f});
        wheels(1.265f, 3.05f, .48f, .28f, sill);
        wheels(1.265f, -2.75f, .48f, .5f, sill);
        mirror(1.24f, 2.2f, 5.2f);
        numberPlates(.34f, 5.305f, -5.305f);
        k.solid({-1.25f, 0, -5.25f}, {1.25f, roof, 5.25f});
    }

    void scooter() {
        const Stuff shell = coat(colour, .25f), seat = burnt ? soot : Stuff{Surface::Cloth, {.04f, .038f, .037f}}, bar = burnt ? charred : trim;
        for (const float z : {.62f, -.58f}) {
            if (!burnt) k.rod(tyre, {-.05f, .22f, z}, {.05f, .22f, z}, .22f, 14);
            k.rod(burnt ? charred : hub, {-.056f, .22f, z}, {.056f, .22f, z}, .14f, 12);
        }
        k.pad(shell, {-.14f, .24f, -.22f}, {.14f, .34f, .36f}, .03f); // Where the feet go.
        k.pad(shell, {-.17f, .3f, -.78f}, {.17f, .68f, -.18f}, .07f);
        k.pad(seat, {-.15f, .66f, -.74f}, {.15f, .78f, -.12f}, .05f);
        for (const float s : {-1.f, 1.f}) k.rod(bar, {s * .07f, .22f, .62f}, {s * .05f, .62f, .46f}, .022f, 6);
        k.rod(bar, {0, .55f, .47f}, {0, .98f, .34f}, .03f, 8);
        k.pad(shell, {-.2f, .34f, .36f}, {.2f, .84f, .47f}, .05f);
        k.pad(shell, {-.12f, .84f, .3f}, {.12f, 1.02f, .46f}, .05f);
        if (!burnt) k.pad(smashed ? trim : lamp, {-.075f, .86f, .44f}, {.075f, .97f, .475f}, .02f);
        k.rod(bar, {-.32f, 1.02f, .27f}, {.32f, 1.02f, .27f}, .014f, 6);
        if (!level) for (const float s : {-1.f, 1.f}) {
            k.rod(bar, {s * .2f, 1.02f, .28f}, {s * .3f, 1.2f, .3f}, .006f, 4);
            k.pad(bar, {s * .32f - .05f, 1.18f, .285f}, {s * .32f + .05f, 1.25f, .305f}, .01f);
        }
        k.pad(shell, {-.06f, .4f, .5f}, {.06f, .47f, .8f}, .02f);
        if (!burnt) k.board(tail, {-.09f, .56f, -.79f}, {.09f, .62f, -.775f}, Builder::Back);
        if (make.look == 1) k.pad(burnt ? soot : Stuff{Surface::Cloth, make.paint & 1 ? V(.62f, .42f, .03f) : V(.05f, .22f, .52f)}, {-.23f, .8f, -.98f}, {.23f, 1.22f, -.5f}, .03f);
        k.solid({-.17f, 0, -.8f}, {.17f, .8f, .82f});
    }
};

VehicleMake settled(VehicleMake m) {
    m.look = uint8_t(m.look % vehicleLooks(m.type));
    m.paint = uint8_t(m.paint % (m.type == VehicleType::Scooter ? 5 : m.type == VehicleType::Truck || m.type == VehicleType::Bus ? 3 : 7));
    if (m.wear == VehicleWear::Burnt) m.paint = 0; // It shows no colour any more.
    return m;
}
// The body sinks on flat tyres, and to the rims once they have burnt.
float sunk(const VehicleMake& m) { return m.wear == VehicleWear::Burnt ? (m.type == VehicleType::Bus ? .15f : .1f) : 0.f; }

} // namespace

int vehicleLooks(VehicleType t) { return t == VehicleType::Bus ? 1 : 2; }

glm::vec3 vehicleSize(const VehicleMake& m) {
    switch (m.type) {
    case VehicleType::Sedan: return {1.8f, 1.46f, m.look % 2 ? 4.3f : 4.6f};
    case VehicleType::Van: return {1.66f, 1.9f, 4.07f};
    case VehicleType::Truck: return {2.02f, m.look % 2 ? 2.18f : 2.75f, 5.93f};
    case VehicleType::Scooter: return m.wear == VehicleWear::Fled ? V(1.25f, .4f, 1.65f) : V(.64f, 1.25f, 1.65f);
    default: return {2.54f, 3.2f, 10.6f};
    }
}
float vehicleReach(const VehicleMake& m) { return m.type == VehicleType::Scooter ? 180.f : m.type == VehicleType::Bus ? 350.f : 220.f; }

uint32_t vehicleShape(Library& library, const VehicleMake& asked) {
    const VehicleMake m = settled(asked);
    return library.shape({VehiclePiece, int32_t(m.type), m.look, m.paint, int32_t(m.wear)}, [&](Builder& b) {
        b.solid = false;
        b.at = {0, -sunk(m), 0};
        if (m.type == VehicleType::Scooter) {
            // On its stand it leans a little.
            const bool down = m.wear == VehicleWear::Fled || m.wear == VehicleWear::Burnt;
            b.turn = glm::mat3(glm::rotate(glm::mat4(1), down ? 1.38f : .1f, V(0, 0, 1)));
            b.at = {down ? .5f : .02f, down ? .1f : 0.f, 0};
        } else if (m.wear == VehicleWear::Wrecked) b.turn = glm::mat3(glm::rotate(glm::mat4(1), .012f, V(0, 0, 1)));
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? Near : Far);
            Bench bench(b, level);
            Smith smith{bench, m};
            switch (m.type) {
            case VehicleType::Sedan: smith.sedan(); break;
            case VehicleType::Van: smith.van(); break;
            case VehicleType::Truck: smith.truck(); break;
            case VehicleType::Scooter: smith.scooter(); break;
            default: smith.bus(); break;
            }
        }
        b.turn = glm::mat3(1), b.at = {}, b.tint = V(1);
    });
}

std::vector<Plate> plates(const VehicleMake& asked) {
    const VehicleMake m = settled(asked);
    if (m.wear == VehicleWear::Burnt || m.type == VehicleType::Scooter) return {};
    const auto pair = [](float y, float front, float back) {
        return std::vector<Plate>{{{-.22f, y, front + .001f}, {1, 0, 0}, {0, 1, 0}, .44f, .14f}, {{.22f, y + .16f, back - .001f}, {-1, 0, 0}, {0, 1, 0}, .44f, .14f}};
    };
    switch (m.type) {
    case VehicleType::Sedan: return pair(.36f, 2.314f, m.look ? -2.038f : -2.338f);
    case VehicleType::Van: return pair(.5f, 2.043f, -2.042f);
    case VehicleType::Truck: {
        auto out = pair(.4f, 2.98f, -2.963f);
        if (!m.look) out.push_back({{1.013f, 1.5f, .9f}, {0, 0, -1}, {0, 1, 0}, 3.6f, .7f}), out.push_back({{-1.013f, 1.5f, -2.7f}, {0, 0, 1}, {0, 1, 0}, 3.6f, .7f});
        return out;
    }
    default: {
        auto out = pair(.34f, 5.313f, -5.313f);
        out.push_back({{-.82f, 2.53f, 5.259f}, {1, 0, 0}, {0, 1, 0}, 1.64f, .24f});
        return out;
    }
    }
}

} // namespace be::building::kit
