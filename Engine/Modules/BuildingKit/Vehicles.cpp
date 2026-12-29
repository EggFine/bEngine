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

const Stuff tyre{Surface::Rubber, {.025f, .025f, .027f}}, hub{Surface::Steel, {.8f, .8f, .8f}}, trim{Surface::Board, {.03f, .03f, .032f}},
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
    bool screen = false, open = false, broken = false;
};

// A body lofted along its length, the same on both sides, front first.
struct Hull {
    // The finish at a point, by its normal and its row.
    using Paint = std::function<Stuff(V, V, int)>;
    Builder& b;
    std::vector<Station> at;
    uint32_t creasedRows = 0, creasedStations = 0; // Where it folds instead of rounding.
    // Flat end windows, in metres (half width, bottom, top).
    V frontWindow{}, rearWindow{};
    int lid = -1;
    float angle{};

    glm::mat3 lift() const { return glm::mat3(glm::rotate(glm::mat4(1), angle, V(1,0,0))); }
    V raised(V p) const {
        V hinge = point(lid, Rows - 1);
        return hinge + lift() * (p - hinge);
    }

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
            if (lid >= 0 && i >= lid && j > Belt) p[to] = raised(p[to]), n[to] = lift() * n[to];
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
            const V aperture = front ? frontWindow : rearWindow;
            for (size_t r = 0; r + 1 < rows.size(); ++r) {
                const V p = point(i, rows[r]), q = point(i, rows[r + 1]);
                if (!plain && aperture.x > 0 && q.y > aperture.y && p.y < aperture.z) {
                    const auto edge = [&](float y) { return glm::mix(p, q, (y - p.y) / (q.y - p.y)); };
                    const V a = edge(std::max(p.y, aperture.y)), d = edge(std::min(q.y, aperture.z));
                    const Stuff frame = paint(p, n, rows[r]);
                    const auto panel = [&](V l, V h, float from, float to) {
                        if (h.y <= l.y || (from >= l.x && to >= h.x)) return;
                        b.tint = frame.tint;
                        V ll{from,l.y,l.z}, ul{to,h.y,h.z};
                        if (front) b.face(frame.surface,ll,l,h,ul,{1,0,0});
                        else b.face(frame.surface,l,ll,ul,h,{-1,0,0});
                    };
                    panel(p,a,-p.x,-a.x);
                    panel(d,q,-d.x,-q.x);
                    panel(a,d,aperture.x,aperture.x);
                    panel({-aperture.x,a.y,a.z},{-aperture.x,d.y,d.z},-a.x,-d.x);
                    continue;
                }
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
        // A windshield spans several adjoining pieces. Offset all of them
        // together, otherwise the bonnet shines through hairline gaps.
        V normalAtPane = across(i, pane.screen ? Rows - 2 : j);
        if (pane.screen) normalAtPane.x = 0;
        const V n = glm::normalize(normalAtPane) * off;
        for (const float side : {1.f, -1.f}) {
            if (!(pane.sides & (side > 0 ? 1u : 2u))) continue;
            std::array<V, 4> q;
            for (size_t k = 0; k < 4; ++k) {
                const V low = glm::mix(point(i, j), point(i + 1, j), pane.c[k].x), high = glm::mix(point(i, j + 1), point(i + 1, j + 1), pane.c[k].x);
                q[k] = glm::mix(low, high, pane.c[k].y) + n;
                q[k].x *= side;
                if (lid >= 0 && i >= lid && j > Belt) q[k] = raised(q[k]);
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
    void band(Stuff s, int row, float z0, float z1, float v0, float v1, float off = .004f, uint32_t sides = 3) const {
        for (const Pane& p : strip(row, z0, z1, {v0, v1}, {v0, v1}, sides)) lay(s, p, off);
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
    const VehiclePose& pose;
    Builder& b = k.b;
    const int level = k.level;
    const bool burnt = make.wear == VehicleWear::Burnt, wrecked = make.wear == VehicleWear::Wrecked, smashed = burnt || wrecked;
    const Stuff glass = burnt || level > 1 ? soot : Stuff{Surface::CarGlass, {.046f,.086f,.098f}};
    const V colour = paintOf(make.paint, make.type);
    float waist = .95f; // How high its sides are under the windows.
    std::vector<Pane> panes{};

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
        return {Surface::CarPaint, glm::mix(c, V(.33f, .29f, .22f), dust)};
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

    uint32_t closed(int first) const {
        return (pose.swing[first] ? 0u : 1u) | (pose.swing[first+1] ? 0u : 2u);
    }
    void window(const Hull& h, float z0, float z1, glm::vec2 front, glm::vec2 back, int first = -1, uint32_t sides = 3) {
        for (int n = 0; n < 2; ++n) {
            if (!(sides & (1u << n)) || (first >= 0 && pose.swing[first+n])) continue;
            for (Pane p : h.strip(Belt, z0, z1, front, back, 1u << n)) {
                p.broken = wrecked || (first >= 0 && (pose.broken & (1u << (first+n))));
                panes.push_back(p);
            }
        }
    }
    // Across the patches behind a station, from pillar to pillar.
    void screen(int i, float u0, float u1) {
        for (int j = Belt + 1; j + 1 < Rows; ++j) panes.push_back({i, j, 3, {{{u0, j == Belt + 1 ? .3f : 0}, {u1, j == Belt + 1 ? .3f : 0}, {u1, 1}, {u0, 1}}}, true});
    }
    void doorways(const Hull& h) {
        for (int n = 0; n < Boot; ++n) {
            const auto d = vehicleDoor(make,n);
            if (!d.side || !pose.swing[n]) continue;
            for (int row = 1; row <= Belt; ++row) {
                const glm::vec2 edges{0, row == Belt ? .88f : 1};
                for (Pane p : h.strip(row,d.front,d.back,edges,edges,1u << (n & 1))) {
                    p.open = true;
                    panes.push_back(p);
                }
            }
        }
    }
    // The body with its windows. Between the two stations of `room` people sat.
    void build(const Hull& h, const std::function<V(int)>& base, glm::ivec2 room) {
        doorways(h);
        const bool close = level < 2;
        const auto holes = close ? std::span<const Pane>(panes) : std::span<const Pane>();
        const V lining = burnt ? V(.040f, .030f, .026f) : V(.085f, .083f, .078f);
        h.draw([&](V p, V n, int row) { return burnt ? Stuff{Surface::Board, seared(p, n)} : Stuff{Surface::CarPaint, dusty(base(row), p, n)}; }, holes,
               [&](V, V, int) { return Stuff{Surface::Cloth, lining}; }, holes.empty() ? glm::ivec2(0) : room, burnt && !level ? 2 : 1, level > 1);
        // Laminated glass stays in its frame, white with cracks.
        for (const Pane& p : panes) {
            if (close && (p.open || burnt)) continue;
            if (!close || !p.broken)
                h.lay(p.screen && wrecked ? Stuff{Surface::CarGlass, {.30f, .33f, .33f}} : glass, p, close ? .0006f : .005f);
            if (level || burnt || p.open) continue;
            if (p.broken) {
                // Short, scattered fragments still caught in the bottom seal.
                det::Rng rng(det::child(make.paint+make.look*31u,p.i*7u+p.sides));
                for (int t = 0; t < 14; ++t) {
                    if (!rng.below(3)) continue;
                    Pane chip=p;
                    const float a=(t+rng.below(5)*.1f)/14.f,d=a+.009f+.004f*rng.below(9);
                    const float height=.024f+.004f*rng.below(12)+(t==13?.04f:0.f);
                    chip.c[0]=glm::mix(p.c[0],p.c[1],a);
                    chip.c[1]=glm::mix(p.c[0],p.c[1],d);
                    chip.c[2]=chip.c[1]+glm::vec2(0,height*(.33f+.09f*rng.below(8)));
                    chip.c[3]=chip.c[0]+glm::vec2(0,height);
                    h.lay({Surface::CarGlass,{.25f,.42f,.41f}},chip,.007f);
                }
            }
            // Side windows span adjacent body sections. Bind just the two
            // continuous edges, never a line down the middle of a pane.
            for (bool upper : {false, true}) {
                const int a = upper ? 0 : 3, c = upper ? 1 : 2;
                Pane seal = p;
                if (p.screen) {
                    seal.c[0].x = seal.c[3].x = glm::mix(p.c[0].x, p.c[1].x, upper ? .973f : 0.f);
                    seal.c[1].x = seal.c[2].x = glm::mix(p.c[0].x, p.c[1].x, upper ? 1.f : .027f);
                } else {
                    seal.c[a] = glm::mix(p.c[3-a], p.c[a], .041f);
                    seal.c[c] = glm::mix(p.c[3-c], p.c[c], .041f);
                }
                h.lay(trim, seal, .006f);
            }
        }
        if (holes.empty()) return;
        const Station &first = h.at[size_t(room.x)], &last = h.at[size_t(room.y)];
        const float wide = first.p[2].x * .97f, floor = first.p[0].y + .05f, sill = first.p[Belt].y - .03f;
        const Stuff inside{Surface::Cloth, lining};
        k.board(inside, {-wide, floor - .02f, last.z}, {wide, floor, first.z}, Builder::Top);
        k.board(inside, {-wide, floor, first.z}, {wide, sill, first.z + .01f}, Builder::Back);
        k.board(inside, {-wide, floor, last.z - .01f}, {wide, sill, last.z}, Builder::Front);
    }
    void seat(float x, float floor, float z, float wide) {
        if (level > 1 || (level && burnt)) return;
        const float a = x - wide * .5f, c = x + wide * .5f;
        if (!burnt) {
            const bool bench=wide>.95f, bus=make.type==VehicleType::Bus;
            const V dye=(make.paint%3==1) ? V(.205f,.144f,.098f) : V(.111f,.116f,.113f);
            const Stuff cloth{Surface::Textile,dye}, bolster{Surface::Textile,dye*.56f};
            k.pad(bolster,{a,floor+.13f,z},{c,floor+.31f,z+.48f},.067f);
            k.pad(cloth,{a+.065f,floor+.242f,z+.02f},{c-.065f,floor+.326f,z+.451f},.041f);
            const glm::mat3 before=b.turn;
            const V was=b.at;
            b.at=was+before*V(0,floor+.28f,z);
            b.turn=before*glm::mat3(glm::rotate(glm::mat4(1),-.17f,V(1,0,0)));
            k.pad(bolster,{a,-.03f,-.10f},{c,.526f,.047f},.056f);
            k.pad(cloth,{a+.053f,.016f,.013f},{c-.053f,.49f,.067f},.026f);
            if (!level && !bus) {
                for (float edge:{a+.048f,c-.048f}) {
                    k.pad(bolster,{edge-.047f,.018f,.012f},{edge+.047f,.48f,.102f},.043f);
                    k.rod({Surface::Cloth,dye*1.55f},{edge,.09f,.103f},{edge,.41f,.103f},.0025f,4);
                }
                for (int n=1;n<=3;++n) {
                    const float y=.09f+float(n)*.094f;
                    k.rod(bolster,{a+.09f,y,.067f},{c-.09f,y,.067f},.003f,4);
                }
                k.pad(trim,{a+.038f,.04f,-.113f},{c-.038f,.28f,-.095f},.008f);
            }
            for (int j=0;j<(bench?2:1);++j) {
                const float mid=x+(bench?(j?.285f:-.285f)*wide:0);
                if(!level)for(float dx:{-.069f,.069f})
                    k.rod(hub,{mid+dx,.50f,-.022f},{mid+dx,.62f,-.022f},.008f,6);
                const float height = bench && make.type==VehicleType::Sedan ? .659f : .744f;
                k.pad(bolster,{mid-.137f,height-.168f,-.10f},{mid+.137f,height,.051f},.060f);
            }
            b.at=was;b.turn=before;
            if (!level && !bus) {
                for (float edge:{a+.055f,c-.055f}) {
                    k.board(trim,{edge-.023f,floor,z},{edge+.023f,floor+.155f,z+.41f});
                    k.pad(bolster,{edge-.052f,floor+.245f,z+.02f},{edge+.052f,floor+.375f,z+.42f},.046f);
                }
                if(!bench) {
                    const float buckle=x>0 ? a-.02f : c+.02f;
                    k.rod(trim,{buckle,floor+.16f,z+.1f},{buckle,floor+.35f,z+.16f},.023f,6);
                    k.pad(tail,{buckle-.022f,floor+.345f,z+.145f},{buckle+.022f,floor+.36f,z+.18f},.006f);
                }
            }
            return;
        }
        // The frame and its springs.
        k.board(charred, {a, floor + .2f, z}, {c, floor + .23f, z + .46f});
        for (const float s : {a + .015f, c - .015f}) k.rod(charred, {s, floor + .2f, z}, {s, floor + .82f, z - .14f}, .014f, 5);
        for (const float up : {.36f, .52f, .68f, .82f}) k.rod(charred, {a, floor + up, z - .14f * (up - .2f) / .62f}, {c, floor + up, z - .14f * (up - .2f) / .62f}, .010f, 4);
    }
    void dashboard(float half, float y, float z, float wheel) {
        const Stuff shell = burnt ? charred : trim;
        const Stuff soft{Surface::Textile,{.085f,.077f,.065f}},steel{Surface::Steel,{.56f,.55f,.48f}};
        k.pad(shell, {-half, y-.24f, z-.32f}, {half, y-.026f, z},.054f);
        if (level) return;
        const V axle{wheel, y-.008f, z-.535f};
        const auto on = [&](int n) { const float a = float(n) * .3926991f; return axle + V(std::cos(a)*.174f,std::sin(a)*.154f,std::sin(a)*.082f); };
        for (int n=0;n<16;++n) k.rod(shell,on(n),on(n+1),.018f,7,false);
        k.rod(shell, axle, axle+V(0,-.12f,.26f),.041f,8);
        for (int n:{0,8,12}) k.rod(shell,axle,on(n),.021f,6);
        k.pad(shell,axle-V(.078f,.054f,.051f),axle+V(.078f,.052f,.021f),.027f);
        if(burnt)return;
        k.board(steel,axle-V(.026f,.009f,.054f),axle+V(.026f,.009f,-.051f),Builder::Back);
        k.pad(soft,{-half+.045f,y-.225f,z-.336f},{-.19f,y-.117f,z-.293f},.021f);
        k.board(steel,{-half+.06f,y-.111f,z-.34f},{-.186f,y-.101f,z-.313f});
        k.pad(shell,{wheel-.18f,y-.086f,z-.36f},{wheel+.18f,y+.066f,z-.1f},.05f);
        for (float dx:{-.077f,.077f}) {
            const V c{wheel+dx,y-.025f,z-.361f};
            k.rod(steel,c,c-V(0,0,.007f),.069f,20);
            k.rod(tyre,c-V(0,0,.007f),c-V(0,0,.011f),.062f,20);
            for (int n=0;n<11;++n) {
                const float a=2.25f-float(n)*.45f;
                const V v{std::sin(a),std::cos(a),0};
                k.rod(hub,c+.049f*v-V(0,0,.012f),c+.057f*v-V(0,0,.012f),.002f,4);
            }
            k.rod(tail,c-V(0,0,.013f),c+V(.041f,-.027f,-.013f),.003f,5);
        }
        // Dark instrument display, vent louvers and the transmission tunnel.
        k.pad(shell,{-.157f,y-.41f,z-.377f},{.157f,y+.026f,z-.20f},.03f);
        k.board(steel,{-.119f,y-.135f,z-.38f},{.119f,y+.002f,z-.37f},Builder::Back);
        k.board({Surface::Ceramic,{.016f,.023f,.026f}},{-.111f,y-.127f,z-.383f},{.111f,y-.006f,z-.379f},Builder::Back);
        for (float x:{-.081f,.081f}) {
            for (int j=0;j<4;++j) {
                const float y0=y-.198f+.012f*j;
                k.board(soft,{x-.055f,y0,z-.385f},{x+.055f,y0+.005f,z-.377f});
            }
            k.rod(steel,{x,y-.25f,z-.377f},{x,y-.25f,z-.398f},.023f,10);
        }
        k.pad(shell,{-.106f,y-.648f,z-1.21f},{.106f,y-.383f,z-.315f},.044f);
        k.pad(soft,{-.102f,y-.39f,z-1.20f},{.102f,y-.297f,z-.86f},.033f);
        k.pad(steel,{-.085f,y-.394f,z-.756f},{.085f,y-.373f,z-.52f},.009f);
        k.rod(trim,{0,y-.38f,z-.62f},{0,y-.207f,z-.673f},.018f,9);
        k.pad(soft,{-.04f,y-.234f,z-.715f},{.04f,y-.159f,z-.635f},.03f);
        if (make.type==VehicleType::Sedan || make.type==VehicleType::Van) {
            const float floor=make.type==VehicleType::Sedan?.253f:.293f;
            for (float seatX:{-wheel,wheel}) {
                k.pad(tyre,{seatX-.21f,floor,z-.87f},{seatX+.21f,floor+.014f,z-.09f},.006f);
                for(int i=0;i<9;++i){
                    const float line=z-.68f+.061f*i;
                    k.board(trim,{seatX-.18f,floor+.014f,line},{seatX+.18f,floor+.017f,line+.011f});
                }
            }
            for (float x:{wheel-.117f,wheel+.072f}) {
                const float size=x<wheel?.057f:.031f;
                k.rod(trim,{x,y-.16f,z-.15f},{x,floor+.126f,z-.263f},.012f,6);
                k.pad(tyre,{x-size,floor+.095f,z-.29f},{x+size,floor+.185f,z-.254f},.013f);
                for (int j=0;j<4;++j) {
                    const float h=floor+.112f+.017f*j;
                    k.board(soft,{x-size+.008f,h,z-.294f},{x+size-.008f,h+.006f,z-.289f});
                }
            }
        }
        const float mirrorY=make.type==VehicleType::Sedan ? 1.265f : 1.705f;
        k.rod(trim,{0,mirrorY,z-.61f},{0,mirrorY+.053f,z-.61f},.012f,6);
        k.pad(trim,{-.119f,mirrorY-.046f,z-.635f},{.119f,mirrorY+.046f,z-.595f},.018f);
        k.board(steel,{-.11f,mirrorY-.038f,z-.637f},{.11f,mirrorY+.038f,z-.635f},Builder::Back);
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
                if (level) {
                    k.rod(tyre, in, out, r, sides);
                    if (level < 2) k.rod(hub, in, out + V(s * .006f, 0, 0), r * .62f, sides);
                } else {
                    // The bevels around the tread and the retaining lip give
                    // the rubber and rim separate, moving highlights.
                    const V axis{s,0,0};
                    const auto at = [&](float by) {return out + axis * (r * by);};
                    k.rod(tyre, in, at(-.077f), r, 24);
                    const auto ring = [&](Stuff material, float inner, float start, float outer, float end) {
                        b.tint = material.tint;
                        for (int j = 0; j < 24; ++j) {
                            const auto radial = [&](int i) {
                                const float a = s * float(i % 24) * .26179939f;
                                return V(0, std::cos(a), std::sin(a));
                            };
                            const V a = radial(j), z = radial(j + 1);
                            b.face(material.surface, at(start) + a*r*inner, at(end) + a*r*outer,
                                   at(end) + z*r*outer, at(start) + z*r*inner, glm::normalize(z-a));
                        }
                    };
                    ring(tyre,.61f,.003f,.77f,.040f);
                    ring(tyre,.77f,.040f,.89f,.031f);
                    ring(tyre,.89f,.031f,.97f,-.006f);
                    ring(tyre,.97f,-.006f,1.f,-.077f);
                    k.rod(hub, in, out, r*.62f, 24);
                    ring(hub,.544f,0,.589f,.032f);
                    ring(hub,.589f,.032f,.63f,0);
                    k.rod(trim,out,at(.014f),r*.215f,16);
                    k.rod(hub,at(.014f),at(.042f),r*.138f,12);
                    for (int i = 0; i < 5; ++i) {
                        const float a = float(i)*1.256637f;
                        const V dir{0,std::cos(a),std::sin(a)};
                        k.rod(trim, out + dir*r*.387f, at(.012f) + dir*r*.387f, r*.118f, 8);
                        k.rod(hub, at(.013f) + dir*r*.174f, at(.047f) + dir*r*.174f, r*.026f, 6);
                    }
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
            const float cx=s*(x+.111f);
            k.rod(trim,{s*(x-.055f),y-.025f,z+.045f},{cx,y+.034f,z},.032f,8);
            k.pad(trim,{cx-.11f,y,z-.054f},{cx+.11f,y+.126f,z+.053f},.045f);
            k.pad(coat(colour,.18f),{cx-.109f,y+.041f,z-.042f},{cx+.109f,y+.133f,z+.057f},.043f);
            if (!level) {
                k.pad({Surface::Steel,{.41f,.49f,.53f}},{cx-.088f,y+.015f,z-.06f},{cx+.088f,y+.113f,z-.052f},.004f);
                k.rod(hub,{cx-.075f,y+.046f,z+.055f},{cx+.075f,y+.046f,z+.055f},.004f,5);
            }
        }
    }
    void numberPlates(float y, float front, float back) {
        if (level > 1 || burnt) return;
        const Stuff plate = make.electric ? Stuff{Surface::Board,{.22f,.53f,.34f}} : number;
        for (float s : {-1.f,1.f}) {
            const float z = s > 0 ? front : back, bottom = y + (s < 0 ? .16f : 0.f);
            k.board(trim,{-.232f,bottom-.012f,z-.005f},{.232f,bottom+.152f,z+.005f});
            k.board(plate,{-.22f,bottom,z-.008f},{.22f,bottom+.14f,z+.008f},s > 0 ? Builder::Front : Builder::Back);
            if (!level) for (float x : {-.208f,.208f})
                k.rod(hub,{x,bottom+.113f,z+s*.008f},{x,bottom+.113f,z+s*.012f},.006f,6);
        }
    }
    void doorPanels() {
        if (level > 1) return;
        for (int n=0; n<Boot; ++n) {
            const auto [x,z0,z1,sill,belt,top] = vehicleDoor(make,n);
            if (!x || (!pose.swing[n] && level)) continue;
            const float wide=z0-z1, s=x>0 ? 1.f : -1.f;
            const glm::mat3 before = b.turn;
            const V was = b.at;
            b.turn = before * glm::mat3(glm::rotate(glm::mat4(1), -s*1.05f*pose.swing[n]/FullSwing, V(0,1,0)));
            b.at = was + before * V(x-(pose.swing[n]?0:.028f*s),0,z0);
            const Stuff enamel=coat(colour,.22f);
            const float low = sill+(belt-sill)*.27f;
            if (pose.swing[n]) k.pad(enamel,{-.037f,low,-wide},{.037f,belt,0},.022f);
            const auto panel = [&](Stuff material,float offset,float y,float z,float high,float length) {
                k.pad(material,{s*offset-.015f,y,z},{s*offset+.015f,high,z+length},.012f);
            };
            panel(trim,-.04f,low+.03f,-wide+.04f,belt-.02f,wide-.08f);
            if (!level) {
                panel({Surface::Textile,{.13f,.115f,.10f}},-.063f,belt-.28f,-wide+.08f,belt-.16f,wide-.16f);
                panel(trim,-.094f,belt-.31f,-wide+.10f,belt-.24f,wide-.24f);
                panel(hub,-.08f,belt-.16f,-.30f,belt-.13f,.16f);
                if (pose.swing[n]) panel(trim,.045f,belt-.134f,-wide+.06f,belt-.10f,.14f);
                k.rod(trim,{-s*.115f,belt-.265f,-.37f},{-s*.086f,belt-.171f,-.262f},.017f,7);
                k.rod(tyre,{-s*.058f,low+.137f,-.15f},{-s*.067f,low+.137f,-.15f},.082f,12);
                panel(trim,-.079f,low+.078f,-wide+.11f,low+.122f,wide-.39f);
            }
            if (!pose.swing[n]) {
                b.turn=before;
                b.at=was;
                continue;
            }
            for (const float z : {-wide, -.04f}) k.board(enamel,{-.02f,belt,z},{.02f,top,z+.04f});
            k.board(enamel,{-.02f,top-.04f,-wide},{.02f,top,0});
            k.board(trim,{-.022f,belt-.015f,-wide},{.022f,belt+.015f,0});
            if (!(pose.broken & (1u<<n)))
                k.board(glass,{-.002f,belt,-wide+.04f},{.002f,top-.04f,-.04f},Builder::Right);
            b.turn=before;
            b.at=was;
        }
    }

    // A continuous lens follows the nose around the fenders. Each station
    // carries the bottom and top of the housing and its local outward normal.
    void wrapLights(bool van) {
        struct Section {float x,z,low,high,nx,nz;};
        constexpr Section saloon[]{
            {.318f,2.301f,.437f,.503f,0,1}, {.346f,2.301f,.409f,.533f,0,1},
            {.494f,2.301f,.405f,.551f,0,1}, {.622f,2.301f,.411f,.560f,.1f,.995f},
            {.657f,2.300f,.419f,.568f,.38f,.93f}, {.720f,2.266f,.445f,.596f,.62f,.78f},
            {.773f,2.225f,.477f,.625f,.86f,.51f}, {.817f,2.118f,.526f,.646f,.94f,.33f},
            {.846f,2.036f,.573f,.655f,.99f,.15f}, {.852f,1.983f,.622f,.649f,1,0}};
        constexpr Section delivery[]{
            {.337f,2.001f,.627f,.714f,0,1}, {.361f,2.001f,.593f,.746f,0,1},
            {.492f,2.001f,.584f,.752f,0,1}, {.619f,2.001f,.594f,.764f,.1f,.995f},
            {.649f,2.000f,.597f,.769f,.38f,.93f}, {.699f,1.971f,.614f,.784f,.62f,.78f},
            {.747f,1.938f,.632f,.802f,.86f,.51f}, {.777f,1.847f,.674f,.814f,.94f,.33f},
            {.800f,1.756f,.731f,.821f,.99f,.15f}, {.804f,1.728f,.792f,.81f,1,0}};
        const auto& section=van?delivery:saloon;
        const Stuff silver{Surface::Steel,{1.18f,1.21f,1.21f}},chrome{Surface::Steel,{.52f,.55f,.55f}};
        for (float side : {1.f,-1.f}) {
            const bool missing=smashed&&side>0;
            const auto point=[&](int j,float along,float t,float delta){
                const auto end=[&](Section e){return V(side*(e.x+delta*e.nx),glm::mix(e.low,e.high,t),e.z+e.nz*delta);};
                return glm::mix(end(section[j]),end(section[j+1]),along);
            };
            const auto strip=[&](Stuff s,int j,float low,float high,float offset,float start=0.f,float finish=1.f){
                const V a=point(j,start,low,offset),c=point(j,finish,low,offset),
                        d=point(j,finish,high,offset),e=point(j,start,high,offset);
                b.tint=s.tint;
                if(side>0)b.face(s.surface,a,c,d,e,glm::normalize(c-a));
                else b.face(s.surface,c,a,e,d,glm::normalize(a-c));
            };
            for (int j=0;j<9;++j) {
                strip(trim,j,0,1,.004f);
                if (missing) continue;
                strip(level?silver:chrome,j,.06f,.94f,.008f);
                if(level)continue;
                strip(j>=4?chrome:tyre,j,.13f,.87f,.010f);
                strip(silver,j,.849f,.927f,.013f);
                if(j>=4) {
                    strip(trim,j,.22f,.66f,.014f);
                    strip(amber,j,.30f,.51f,.016f);
                    if(j<8)for(int flute=0;flute<6;++flute)
                        strip(silver,j,.56f,.75f,.016f,flute/6.f,(flute+.43f)/6.f);
                }
                strip({Surface::CarGlass,{.044f,.071f,.084f}},j,.07f,.93f,j<4?.031f:.022f);
            }
            if(level||missing)continue;
            for (int n=0;n<2;++n) {
                const V centre{side*(n?.561f:.418f),van?.667f:(n?.485f:.469f),van?2.013f:2.313f};
                const float radius=(n?.057f:.049f)*(van?1.09f:1.f);
                const auto at=[&](int j,float r,float z){
                    const float t=.3926991f*float(j);
                    return centre+V(radius*r*std::cos(t),radius*r*std::sin(t),z);
                };
                for (int j=0;j<16;++j) {
                    b.tint=j%2?silver.tint:chrome.tint;
                    b.face(Surface::Steel,at(j,1,.012f),at(j+1,1,.012f),
                        at(j+1,.47f,.001f),at(j,.47f,.001f),glm::normalize(at(j+1,1,0)-at(j,1,0)));
                }
                k.rod(trim,centre,centre+V(0,0,.009f),radius*.58f,16);
                k.rod(n?Stuff{Surface::Ceramic,{.09f,.16f,.21f}}:silver,
                      centre+V(0,0,.009f),centre+V(0,0,.014f),radius*.44f,14);
                k.rod(hub,at(3,.28f,.015f),at(6,.28f,.015f),.0027f,5);
            }
        }
    }

    // An unlit optical assembly. The reflector, dark aperture and projector
    // sit behind a common sloping lens, with a separate outboard indicator.
    void lights(float x,float y,float z,float width,float height) {
        if (burnt || level > 1) return;
        const Stuff rim{Surface::Steel,{.60f,.64f,.67f}}, silver{Surface::Steel,{1.28f,1.31f,1.32f}};
        const Stuff optic{Surface::Ceramic,{.085f,.135f,.164f}};
        const V was=b.at;
        const glm::mat3 before=b.turn;
        for (float side : {1.f,-1.f}) {
            b.at=was+before*V(side*x,y,z);
            const float tilt=.09f;
            b.turn=before*glm::mat3(glm::rotate(glm::mat4(1),tilt*side,V(0,1,0)));
            const float a=width*.5f, h=height*.5f;
            k.pad(trim,{-a,-h,-.067f},{a,h,.016f},.024f);
            if (smashed && side>0) continue;
            if (level) {
                k.board(rim,{-a+.012f,-h+.012f,.016f},{a-.012f,h-.012f,.020f},Builder::Front);
                continue;
            }
            k.pad(rim,{-a+.009f,-h+.008f,.015f},{a-.009f,h-.008f,.025f},.005f);
            k.pad(tyre,{-a+.015f,-h+.014f,.024f},{a-.015f,h-.014f,.028f},.002f);
            for (int n : {0,1}) {
                const float cx=side*a*(n?.26f:-.46f),r=std::min(h*.75f,a*.345f)*(n?1.f:.84f);
                const auto disc=[&](Stuff s,float radius,float depth){
                    k.rod(s,{cx,0,depth-.005f},{cx,0,depth},r*radius,16);
                };
                disc(silver,1,.033f);
                disc(trim,.88f,.035f);
                disc(rim,.77f,.037f);
                disc(n?optic:silver,.62f,.039f);
                disc(n?tyre:trim,.39f,.041f);
                disc(n?optic:lamp,.24f,.043f);
                k.rod(silver,{cx-r*.35f,r*.44f,.044f},{cx+r*.18f,r*.48f,.044f},.0036f,5);
            }
            const float edge=a*.76f*side;
            for(int j=-2;j<=2;++j)
                k.rod(amber,{edge-.011f,j*h*.23f,.03f},{edge+.011f,j*h*.23f,.03f},.005f,5);
            k.rod(silver,{-a+.025f,h-.016f,.033f},{a-.025f,h-.016f,.033f},.0045f,6);
            b.tint={.21f,.30f,.34f};
            b.face(Surface::CarGlass,{-a+.01f,-h+.01f,.053f},{a-.01f,-h+.01f,.053f},
                {a-.01f,h-.01f,.046f},{-a+.01f,h-.01f,.046f},{1,0,0});
        }
        b.turn=before;
        b.at=was;
    }

    void luggage(const Hull& h,float rear) {
        if (h.lid < 0) return;
        const V hinge=h.point(h.lid,Rows-1);
        k.board(soot,{-.68f,.35f,rear+.03f},{.68f,.41f,hinge.z});
        k.board(trim,{-.69f,.40f,hinge.z-.04f},{.69f,.89f,hinge.z});
        for (float s : {-1.f,1.f}) {
            const float x=s*.66f;
            k.board(trim,{x-.025f,.38f,rear+.02f},{x+.025f,.84f,hinge.z});
            k.rod(trim,{x,.71f,hinge.z-.23f},h.raised({x,.92f,rear+.16f}),.017f,8);
            k.rod(hub,{x,.81f,hinge.z-.24f},h.raised({x,.92f,rear+.16f}),.009f,8);
        }
        k.board(trim,{-.65f,.40f,rear+.008f},{.65f,.72f,rear+.032f});
        const V was=b.at;
        const glm::mat3 before=b.turn;
        b.at=was+before*h.raised({0,0,0});
        b.turn=before*h.lift();
        k.pad(trim,{-.56f,.81f,rear+.04f},{.56f,.86f,rear+.25f},.02f);
        k.board(hub,{-.045f,.78f,rear+.08f},{.045f,.825f,rear+.12f});
        b.at=was;b.turn=before;
    }

    void vanHatch(float angle) {
        const V was=b.at;
        const glm::mat3 before=b.turn;
        const V hinge{0,1.64f,-1.99f};
        b.at=was+before*hinge;
        b.turn=before*glm::mat3(glm::rotate(glm::mat4(1),angle,V(1,0,0)));
        k.board(glass,{-.56f,-.48f,-.005f},{.56f,0,-.002f},Builder::Back);
        if (angle>0) {
            k.pad(coat(colour,.2f),{-.57f,-.83f,-.013f},{.57f,-.47f,.03f},.012f);
            for (float x:{-.55f,.55f})k.board(trim,{x-.018f,-.48f,-.01f},{x+.018f,.01f,.02f});
            k.board(trim,{-.57f,-.016f,-.01f},{.57f,.016f,.02f});
            k.board(trim,{-.54f,-.80f,.025f},{.54f,-.51f,.045f});
            k.board(hub,{-.05f,-.85f,0},{.05f,-.80f,.035f});
        }
        b.turn=before;
        b.at=was;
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
        const uint32_t front = closed(0);
        if (pose.swing[Boot] && level<2 && !make.electric) {
            h.lid=hatch ? behind : behind+1;
            h.angle=(hatch?1.84f:1.51f)*pose.swing[Boot]/FullSwing;
        }
        screen(4, .07f, .95f);
        screen(behind, .08f, .9f);
        window(h, .74f, .30f, {.24f, .70f}, {.1f, .88f}, 0);
        window(h, .30f, -.33f, {.1f, .88f}, {.1f, .88f}, 0);
        window(h, -.41f, -.99f, {.1f, .88f}, {.1f, .88f}, 2);
        if (hatch) window(h, -1.05f, -1.52f, {.1f, .88f}, {.2f, .74f});
        else window(h, -1.05f, -1.40f, {.1f, .86f}, {.2f, .66f});
        build(h, [&](int) { return colour; }, {4, behind + 1});
        const float back = h.at.back().z;
        luggage(h,back);
        if (level < 2) {
            if (!burnt) {
                wrapLights(false);
                const Stuff red{Surface::Ceramic,{.35f,.018f,.013f}};
                h.band(red,2,back+.245f,back,.22f,1,.005f);
                h.band(red,3,back+.245f,back,0,.74f,.005f);
                h.band(tail,2,back+.216f,back,.43f,.62f,.008f);
                h.band(tail,3,back+.216f,back,.12f,.31f,.008f);
                for (float s : {1.f,-1.f}) {
                    const float cx=.493f*s;
                    k.pad(trim,{cx-.146f,.538f,back-.014f},{cx+.146f,.684f,back+.017f},.015f);
                    k.pad(red,{cx-.138f,.548f,back-.022f},{cx+.138f,.675f,back-.01f},.006f);
                    for (float y : {.568f,.639f,.656f})
                        k.board(tail,{cx-.125f,y,back-.026f},{cx+.125f,y+.009f,back-.021f},Builder::Back);
                    k.board(hub,{cx-.124f,.594f,back-.026f},{cx+.124f,.619f,back-.023f},Builder::Back);
                    k.board(amber,{cx+.084f*s-.04f,.594f,back-.028f},{cx+.084f*s+.04f,.619f,back-.025f},Builder::Back);
                }
                k.board(trim,{-.29f,.695f,back-.011f},{.29f,.722f,back+.001f});
                k.board(hub,{-.273f,.712f,back-.015f},{.273f,.722f,back-.01f});
                k.rod(trim,{-.552f,.435f,back-.005f},{.552f,.435f,back-.005f},.004f,5);
                for (float x : {-.535f,.535f})
                    k.rod(tail,{x-.053f,.3f,back-.014f},{x+.053f,.3f,back-.014f},.011f,6);
            }
            const Stuff dull = burnt ? soot : trim;
            k.board(dull, {-.40f, .40f, 2.30f}, {.40f, .52f, 2.304f}, Builder::Front);
            k.board(dull, {-.60f, .2f, 2.29f}, {.60f, .33f, 2.306f}, Builder::Front);
            k.board(dull, {-.6f, .2f, back - .01f}, {.6f, .34f, back}, Builder::Back);
        }
        if (!level) {
            // The gaps of the doors, and their handles.
            for (const float z : {.76f, -.37f, hatch ? -1.24f : -1.12f}) for (int row = 1; row < Belt; ++row) h.band(soot, row, z, z - .008f, row == 1 ? .1f : 0.f, row == 3 ? .95f : 1.f, .002f);
            if (!burnt) {
                // Lower rub strip, inset grille slats and the trim below
                // the side windows sit on the same curved skin as the doors.
                h.band(trim, 0, 1.02f, -.925f, .20f, .30f, .005f);
                h.band(trim, 3, .74f, -.34f, .886f, .973f, .005f, front);
                h.band(trim, 3, -.34f, -1.35f, .886f, .973f, .005f, closed(2));
                for (float y : {.229f,.266f,.303f})
                    k.board(hub, {-.50f,y,2.306f}, {.50f,y+.008f,2.312f}, Builder::Front);
                for(float y:{.426f,.459f,.492f})
                    k.board(hub,{-.36f,y,2.304f},{.36f,y+.006f,2.308f},Builder::Front);
                for (float x:{-.59f,.02f}) {
                    k.rod(trim,{x,.967f,.97f},{x+.29f,1.02f,.89f},.009f,6);
                    k.rod(tyre,{x+.04f,1.035f,.89f},{x+.53f,1.035f,.89f},.013f,6);
                }
            }
            for (const float z : {-.16f, -.93f}) {
                const uint32_t sides = z > -.34f ? front : closed(2);
                h.band(burnt ? charred : trim, 3, z, z - .13f, .25f, .6f, .012f, sides);
                if (!burnt) h.band(hub, 3, z-.01f, z-.12f, .44f, .59f, .019f, sides);
            }
        }
        if (level < 2) {
            const float floor = sill + .05f;
            for (const float x : {-.37f, .37f}) seat(x, floor, -.42f, .5f);
            seat(0, floor, -1.16f, 1.24f);
            dashboard(.74f, .93f, .96f, .37f);
        }
        wheels(.905f, 1.42f, .315f, .2f, sill);
        wheels(.905f, -1.33f, .315f, .2f, sill);
        mirror(.86f, .96f, .72f);
        numberPlates(.36f, 2.306f, back);
        doorPanels();
        k.solid({-.88f, 0, back}, {.88f, .95f, 2.28f});
        k.solid({-.7f, .95f, hatch ? -1.8f : -1.5f}, {.7f, roof, .7f});
    }

    void van() {
        const float w = .81f, sill = .24f, roof = 1.9f, t = .655f, belt = 1.08f;
        waist = belt;
        Hull h{b, {low(2.0f, w * .80f, sill, .82f), low(1.94f, w * .92f, sill, .94f), low(1.76f, w * .985f, sill, 1.01f), low(1.42f, w, sill, 1.07f), cabin(.88f, w, sill, belt, roof - .13f, t * 1.03f), cabin(.70f, w, sill, belt, roof - .035f, t * 1.01f),
                   cabin(-.1f, w, sill, belt, roof, t), cabin(-1.1f, w, sill, belt, roof, t), cabin(-1.80f, w, sill, belt, roof - .02f, t), cabin(-1.94f, w * .985f, sill, belt, roof - .065f, t * .98f), cabin(-1.99f, w * .96f, sill, belt, roof - .14f, t * .94f)},
               1u << Belt, 1u << 3};
        screen(3, .07f, .95f);
        window(h, 1.16f, .88f, {.24f, .74f}, {.1f, .88f}, 0);
        window(h, .88f, -.02f, {.1f, .88f}, {.1f, .88f}, 0);
        if (make.look == 0) window(h, -.14f, -1.04f, {.1f, .88f}, {.1f, .88f}, 2), window(h, -1.16f, -1.80f, {.1f, .88f}, {.1f, .86f});
        const float angle=level<2&&!make.electric ? 1.54f*pose.swing[Boot]/FullSwing : 0.f;
        h.rearWindow = {.56f,angle>0 ? .81f : 1.16f,1.64f};
        build(h, [&](int) { return colour; }, {3, 10});
        vanHatch(angle);
        if (level < 2) {
            if (!burnt) {
                wrapLights(true);
                k.board(trim,{-.27f,.64f,-2.034f},{.27f,.81f,-1.985f});
                k.board(tail, {-.76f, .62f, -1.994f}, {-.65f, 1.02f, -1.99f}, Builder::Back);
                k.board(tail, {.65f, .62f, -1.994f}, {.76f, 1.02f, -1.99f}, Builder::Back);
            }
            const Stuff dull = burnt ? soot : trim;
            k.board(dull, {-.4f, .60f, 2.0f}, {.4f, .72f, 2.004f}, Builder::Front);
            for (const float z : {-2.03f, 1.99f}) k.board(burnt ? charred : trim, {-.72f, .24f, z}, {.72f, .46f, z + .04f});
        }
        if (!level) for (const float z : {1.10f, -.07f, -1.10f}) for (int row = 1; row < Belt; ++row) h.band(soot, row, z, z - .009f, row == 1 ? .1f : 0.f, row == 3 ? .95f : 1.f, .002f);
        if (level < 2) {
            const float floor = sill + .05f;
            for (const float x : {-.36f, .36f}) seat(x, floor + .1f, .12f, .5f);
            if (make.look == 0) for (const float z : {-.72f, -1.52f}) seat(0, floor + .1f, z, 1.2f);
            dashboard(.7f, 1.07f, 1.4f, .36f);
        }
        wheels(.83f, 1.3f, .29f, .17f, sill);
        wheels(.83f, -1.28f, .29f, .17f, sill);
        mirror(.79f, 1.12f, 1.0f);
        numberPlates(.5f, 2.035f, -2.034f);
        doorPanels();
        k.solid({-.81f, 0, -1.98f}, {.81f, 1.05f, 2.0f});
        k.solid({-.75f, 1.05f, -1.98f}, {.75f, roof, 1.2f});
    }

    void truck() {
        const float w = .93f, sill = .42f, roof = 2.18f, t = .83f;
        waist = 1.24f;
        Hull h{b, {cabin(2.93f, w * .93f, sill, 1.20f, 1.33f, w * .87f), cabin(2.88f, w * .985f, sill, 1.24f, 1.45f, w * .915f), cabin(2.60f, w, sill, 1.24f, roof - .13f, t * 1.03f), cabin(2.44f, w, sill, 1.24f, roof - .035f, t * 1.01f),
                   cabin(1.9f, w, sill, 1.24f, roof, t), cabin(1.40f, w, sill, 1.24f, roof - .02f, t), cabin(1.3f, w * .985f, sill, 1.24f, roof - .07f, t * .97f)}, 1u << Belt, 1u << 1};
        screen(1, .06f, .95f);
        window(h, 2.72f, 2.60f, {.24f, .74f}, {.1f, .88f}, 0);
        window(h, 2.60f, 1.52f, {.1f, .88f}, {.1f, .88f}, 0);
        build(h, [&](int) { return colour; }, {1, 6});
        if (level < 2) {
            for (const float x : {-.42f, .42f}) seat(x, .72f, 1.62f, .62f);
            dashboard(.8f, 1.24f, 2.78f, .42f);
        }
        if (level < 2) {
            lights(.69f,.72f,2.929f,.3f,.19f);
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
        doorPanels();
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
            window(h, z - .06f, z - 1.38f, {.08f, .84f}, {.08f, .84f}, -1, i == 1 || i == 4 ? 1u : 3u);
        }
        h.frontWindow = {1.02f,1.18f,2.42f};
        h.rearWindow = {.9f,1.5f,2.4f};
        for (int n : {1,3}) {
            const auto d = vehicleDoor(make,n);
            if (d.side) window(h,d.front,d.back,{.01f,.84f},{.01f,.84f},n-1,2);
        }
        build(h, [&](int row) { return row < 3 ? colour : cream; }, {2, 9});
        if (!level) for (int row = 0; row < 8; ++row) for (const float x : {-.78f, .78f}) if (x > 0 || (row != 3 && row != 4)) seat(x, .72f, 2.9f - float(row) * .95f, .8f);
        for (const int i : {1, 4}) {
            // The doors on the right, first and in the middle: glass down to the step.
            if (pose.swing[i == 1 ? 1 : 3]) continue;
            const float z0 = h.at[size_t(i + 1)].z - .16f, z1 = z0 - 1.1f;
            k.board(trim, {-w - .012f, sill + .06f, z1}, {-w + .1f, belt, z0}, Builder::Left);
            for (const float z : {z1, (z0 + z1) * .5f, z0}) k.board(burnt ? charred : trim, {-w - .02f, sill + .06f, z - .02f}, {-w, 2.55f, z + .02f});
        }
        doorPanels();
        // The windscreen and the board over it.
        k.board(glass, {-1.02f, 1.18f, 5.252f}, {1.02f, 2.42f, 5.256f}, Builder::Front);
        k.board(burnt ? soot : trim, {-.86f, 2.5f, 5.252f}, {.86f, 2.8f, 5.258f}, Builder::Front);
        k.board(glass, {-.9f, 1.5f, -5.256f}, {.9f, 2.4f, -5.252f}, Builder::Back);
        if (level < 2 && !burnt) {
            lights(.94f,.73f,5.25f,.32f,.21f);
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
        if (!burnt) {
            k.pad(trim, {-.075f, .86f, .44f}, {.075f, .97f, .475f}, .02f);
            if (!smashed) {
                k.rod(hub,{0,.915f,.474f},{0,.915f,.482f},.048f,14);
                k.rod(trim,{0,.915f,.482f},{0,.915f,.487f},.035f,14);
                k.rod(lamp,{0,.915f,.487f},{0,.915f,.492f},.021f,12);
                k.board(glass,{-.058f,.87f,.493f},{.058f,.96f,.498f},Builder::Front);
            }
        }
        k.rod(bar, {-.32f, 1.02f, .27f}, {.32f, 1.02f, .27f}, .014f, 6);
        if (!level) for (const float s : {-1.f, 1.f}) {
            k.rod(bar, {s * .2f, 1.02f, .28f}, {s * .3f, 1.2f, .3f}, .006f, 4);
            k.pad(bar, {s * .32f - .05f, 1.18f, .285f}, {s * .32f + .05f, 1.25f, .305f}, .01f);
        }
        k.pad(shell, {-.06f, .4f, .5f}, {.06f, .47f, .8f}, .02f);
        if (!burnt) k.board(tail, {-.09f, .56f, -.79f}, {.09f, .62f, -.775f}, Builder::Back);
        if (!burnt && level < 2) {
            k.board(trim,{-.127f,.422f,-.803f},{.127f,.528f,-.775f});
            k.board({Surface::Board,{.22f,.53f,.34f}},{-.12f,.43f,-.807f},{.12f,.52f,-.803f},Builder::Back);
        }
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

VehicleDoor vehicleDoor(const VehicleMake& m, int index) {
    if (index < 0 || index >= Boot || m.wear == VehicleWear::Burnt) return {};
    const float s = (index & 1) ? -1.f : 1.f;
    switch (m.type) {
    case VehicleType::Sedan:
        if (index < 2) return {s*.885f,.74f,-.34f,.20f,.95f,1.36f};
        return {s*.885f,-.41f,-1.01f,.20f,.96f,1.36f};
    case VehicleType::Van:
        if (index < 2) return {s*.81f,1.16f,-.04f,.24f,1.08f,1.74f};
        if (!(m.look % 2)) return {s*.81f,-.14f,-1.04f,.24f,1.08f,1.74f};
        break;
    case VehicleType::Truck:
        if (index < 2) return {s*.93f,2.72f,1.5f,.42f,1.24f,2.02f};
        break;
    case VehicleType::Bus:
        if (s < 0) return {-1.25f,index == 1 ? 4.92f : .6f,index == 1 ? 3.82f : -.5f,.32f,1.28f,2.55f};
        break;
    default: break;
    }
    return {};
}
bool vehicleBoot(const VehicleMake& m) {
    return m.wear != VehicleWear::Burnt && (m.type == VehicleType::Sedan || m.type == VehicleType::Van);
}
VehiclePose parkedPose(const VehicleMake& m) {
    VehiclePose pose;
    for (int n = 0; n < Boot; ++n) {
        if (!vehicleDoor(m,n).side) continue;
        if (m.wear == VehicleWear::Wrecked) pose.broken |= uint8_t(1u << n);
        if (m.wear == VehicleWear::Fled && (!n || m.type == VehicleType::Bus)) pose.swing[n] = FullSwing;
    }
    return pose;
}
uint32_t vehicleShape(Library& library, const VehicleMake& asked) {
    return vehicleShape(library,asked,parkedPose(asked));
}
uint32_t vehicleShape(Library& library, const VehicleMake& asked, const VehiclePose& pose) {
    const VehicleMake m = settled(asked);
    Library::Key key{VehiclePiece, int32_t(m.type), m.look, m.paint, int32_t(m.wear), int32_t(m.electric), pose.broken};
    key.insert(key.end(),pose.swing.begin(),pose.swing.end());
    return library.shape(key, [&](Builder& b) {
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
            Smith smith{bench, m, pose};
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
    if (m.wear == VehicleWear::Burnt) return {};
    if (m.type == VehicleType::Scooter) {
        const bool down=m.wear==VehicleWear::Fled;
        const glm::mat3 roll(glm::rotate(glm::mat4(1),down?1.38f:.1f,V(0,0,1)));
        const V offset=down ? V(.5f,.1f,0) : V(.02f,0,0);
        return {{offset+roll*V(.12f,.43f,-.808f),roll*V(-1,0,0),roll*V(0,1,0),.24f,.09f}};
    }
    const auto pair = [&](float y, float front, float back) {
        std::vector<Plate> out{{{-.22f, y, front + .001f}, {1, 0, 0}, {0, 1, 0}, .44f, .14f}, {{.22f, y + .16f, back - .001f}, {-1, 0, 0}, {0, 1, 0}, .44f, .14f}};
        if (m.wear == VehicleWear::Wrecked) {
            const glm::mat3 roll(glm::rotate(glm::mat4(1), .012f, V(0,0,1)));
            for (auto& p : out) p.corner=roll*p.corner,p.right=roll*p.right,p.up=roll*p.up;
        }
        return out;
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
