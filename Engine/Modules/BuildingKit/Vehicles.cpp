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
    number{Surface::Board, {.03f, .09f, .32f}}, charred{Surface::Board, {.062f, .046f, .040f}}, soot{Surface::Cloth, {.016f, .015f, .015f}};

constexpr int Rows = 7; // From the sill up to the middle of the roof.
struct Station {
    float z;
    std::array<glm::vec2, Rows> p; // Across and up.
};

// A body lofted along its length, the same on both sides, front first.
struct Hull {
    Builder& b;
    std::vector<Station> at;
    uint32_t creasedRows = 0, creasedStations = 0; // Where it folds instead of rounding.

    V point(int i, int j, float side = 1) const { return {side * at[size_t(i)].p[size_t(j)].x, at[size_t(i)].p[size_t(j)].y, at[size_t(i)].z}; }
    V across(int i, int j) const { return glm::cross(point(i + 1, j + 1) - point(i, j), point(i, j + 1) - point(i + 1, j)); }
    // Of the corner (i, j) of the patch (pi, pj).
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
    void draw(const std::function<Stuff(int row)>& paint) const {
        for (int i = 0; i + 1 < int(at.size()); ++i)
            for (int j = 0; j + 1 < Rows; ++j) {
                const Stuff s = paint(j);
                b.tint = s.tint;
                const std::array<V, 4> p{point(i, j), point(i + 1, j), point(i + 1, j + 1), point(i, j + 1)};
                const std::array<V, 4> n{normal(i, j, i, j), normal(i + 1, j, i, j), normal(i + 1, j + 1, i, j), normal(i, j + 1, i, j)};
                b.soft(s.surface, p, n, {0, 0, -1});
                const auto other = [](V v) { return V(-v.x, v.y, v.z); };
                b.soft(s.surface, {other(p[1]), other(p[0]), other(p[3]), other(p[2])}, {other(n[1]), other(n[0]), other(n[3]), other(n[2])}, {0, 0, 1});
            }
        // The flat ends, and what shows under it.
        for (const bool front : {true, false}) {
            const int i = front ? 0 : int(at.size()) - 1;
            for (int j = 0; j + 1 < Rows; ++j) {
                const Stuff s = paint(j);
                b.tint = s.tint;
                const V p = point(i, j), q = point(i, j + 1), op{-p.x, p.y, p.z}, oq{-q.x, q.y, q.z};
                if (front) b.face(s.surface, op, p, q, oq, {1, 0, 0});
                else b.face(s.surface, p, op, oq, q, {-1, 0, 0});
            }
        }
        b.tint = soot.tint;
        for (int i = 0; i + 1 < int(at.size()); ++i) b.face(soot.surface, point(i, 0), point(i, 0, -1), point(i + 1, 0, -1), point(i + 1, 0), {-1, 0, 0});
    }
    // A flat piece laid on a patch, by its corners in the patch: along to the back, and up.
    void lay(Stuff s, int i, int j, float side, const std::array<glm::vec2, 4>& c, float off = .004f) const {
        const V n = glm::normalize(across(i, j)) * off;
        std::array<V, 4> q;
        for (size_t k = 0; k < 4; ++k) {
            const V low = glm::mix(point(i, j), point(i + 1, j), c[k].x), high = glm::mix(point(i, j + 1), point(i + 1, j + 1), c[k].x);
            q[k] = glm::mix(low, high, c[k].y) + n;
            q[k].x *= side;
        }
        b.tint = s.tint;
        if (side > 0) b.face(s.surface, q[0], q[1], q[2], q[3], glm::normalize(q[1] - q[0]));
        else b.face(s.surface, q[1], q[0], q[3], q[2], glm::normalize(q[0] - q[1]));
    }
    void lay(Stuff s, int i, int j, float u0, float v0, float u1, float v1, float off = .004f) const {
        for (const float side : {1.f, -1.f}) lay(s, i, j, side, {{{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}}, off);
    }
};

// Sections: with a bonnet or a boot on top, or with a cabin.
Station low(float z, float w, float sill, float y) {
    return {z, {{{w * .965f, sill}, {w * .995f, sill + (y - sill) * .32f}, {w, sill + (y - sill) * .72f}, {w * .955f, y - .045f}, {w * .80f, y}, {w * .42f, y + .03f}, {0, y + .042f}}}};
}
Station cabin(float z, float w, float sill, float belt, float roof, float top) {
    return {z, {{{w * .965f, sill}, {w * .995f, sill + (belt - sill) * .34f}, {w, sill + (belt - sill) * .76f}, {w * .965f, belt}, {top, roof - .085f}, {top * .76f, roof - .012f}, {0, roof}}}};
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
    const bool burnt = make.wear == VehicleWear::Burnt, smashed = burnt || make.wear == VehicleWear::Wrecked;
    const Stuff glass = smashed ? soot : dark;
    const V colour = paintOf(make.paint, make.type);

    Stuff coat(V c, float dust) const {
        // Bare steel: rust where rain stands, and soot below it.
        if (burnt) return {charred.surface, glm::mix(V(.036f, .032f, .031f), V(.185f, .088f, .046f), std::min(1.f, dust * 1.7f))};
        return {Surface::Ceramic, glm::mix(c, V(.33f, .29f, .22f), dust)};
    }
    std::function<Stuff(int)> body(V c) const {
        return [this, c](int row) { return coat(c, row == 0 ? .55f : row == 1 ? .32f : row > 3 ? .3f : .2f); };
    }

    // On both sides: the tyre, its rim and the dark of the arch over it.
    void wheels(float x, float z, float r, float wide, float sill, bool arch = true) {
        const float drop = smashed && !burnt ? r * .14f : 0; // Flat: it stands in its own rubber.
        for (const float s : {1.f, -1.f}) {
            const V in{s * (x - wide), r - drop, z}, out{s * x, r - drop, z};
            const int sides = level ? 9 : 18;
            if (!burnt) k.rod(tyre, in, out, r, sides);
            const Stuff rim = burnt ? charred : hub;
            const float inner = burnt ? r * .68f : r * .62f;
            if (level < 2 || burnt) k.rod(rim, burnt ? in + V(0, -r * .32f, 0) : in, out + V(s * .006f, burnt ? -r * .32f : 0, 0), inner, sides);
            if (!level && !burnt) for (int i = 0; i < 5; ++i) {
                const float a = float(i) * 1.2566f;
                k.rod(trim, out + V(s * .001f, std::cos(a) * r * .36f, std::sin(a) * r * .36f), out + V(s * .009f, std::cos(a) * r * .36f, std::sin(a) * r * .36f), r * .12f, 6);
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
    // The driver's door, on the left, wide open; and the dark behind it.
    void openDoor(float x, float z0, float z1, float sill, float belt, float top) {
        if (make.wear != VehicleWear::Fled) return;
        b.tint = soot.tint;
        b.face(soot.surface, {x + .012f, sill + .05f, z0}, {x + .012f, sill + .05f, z1}, {x + .012f, belt, z1}, {x + .012f, belt, z0}, {0, 0, z1 < z0 ? -1.f : 1.f});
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
        Hull h{b, {low(2.28f, w * .80f, sill, .60f), low(2.12f, w * .95f, sill, .72f), low(1.55f, w, sill, .85f), low(.98f, w, sill, .95f),
                   cabin(.22f, w, sill, .95f, roof - .035f, t), cabin(-.40f, w, sill, .96f, roof, t), cabin(-1.05f, w, sill, .97f, roof - .045f, t)}, 1u << 3, 1u << 3};
        if (hatch) h.at.push_back(cabin(-1.62f, w * .99f, sill, .98f, roof - .16f, t * .96f)), h.at.push_back(low(-1.95f, w * .96f, sill, .98f)), h.at.push_back(low(-2.02f, w * .9f, sill, .78f));
        else h.at.push_back(low(-1.72f, w, sill, .99f)), h.at.push_back(low(-2.2f, w * .94f, sill, .96f)), h.at.push_back(low(-2.32f, w * .84f, sill, .74f));
        h.creasedStations |= 1u << (hatch ? 8 : 7);
        h.draw(body(colour));
        for (const int j : {4, 5}) h.lay(glass, 3, j, .1f, j == 4 ? .12f : 0.f, .95f, 1);
        for (const int j : {4, 5}) h.lay(glass, hatch ? 7 : 6, j, .1f, j == 4 ? .14f : 0.f, .9f, 1);
        for (const float s : {1.f, -1.f}) h.lay(glass, 3, 3, s, {{{.42f, .16f}, {1, .1f}, {1, .9f}, {.42f, .74f}}});
        h.lay(glass, 4, 3, 0, .1f, .84f, .9f);
        h.lay(glass, 5, 3, 0, .1f, .96f, .9f);
        if (hatch) h.lay(glass, 6, 3, .06f, .14f, .72f, .84f);
        else for (const float s : {1.f, -1.f}) h.lay(glass, 6, 3, s, {{{.05f, .1f}, {.55f, .16f}, {.55f, .7f}, {.05f, .88f}}});
        const float back = h.at.back().z;
        if (level < 2) {
            if (!burnt) {
                h.lay(smashed ? trim : lamp, 1, 2, .0f, .15f, .3f, .95f, .006f);
                h.lay(tail, int(h.at.size()) - 2, 2, .15f, .1f, .98f, .95f, .006f);
            }
            k.board(trim, {-.44f, .42f, 2.28f}, {.44f, .56f, 2.284f}, Builder::Front);
            k.board(trim, {-.62f, .2f, 2.27f}, {.62f, .34f, 2.29f}, Builder::Front);
            k.board(trim, {-.6f, .2f, back - .01f}, {.6f, .34f, back}, Builder::Back);
        }
        if (!level) {
            // The gaps of the doors, and their handles.
            for (const auto& [i, u] : {std::pair{3, .3f}, std::pair{4, .93f}, std::pair{6, hatch ? .4f : .2f}}) for (const int j : {1, 2}) h.lay(trim, i, j, u, j == 1 ? .1f : 0.f, u + .008f, j == 2 ? .95f : 1.f, .002f);
            for (const int i : {4, 5}) h.lay(burnt ? charred : trim, i, 2, i == 4 ? .62f : .7f, .62f, i == 4 ? .82f : .92f, .74f, .012f);
        }
        wheels(.905f, 1.42f, .315f, .2f, sill);
        wheels(.905f, -1.33f, .315f, .2f, sill);
        mirror(.86f, .96f, .72f);
        numberPlates(.36f, 2.288f, back);
        openDoor(w, .74f, -.34f, sill, .94f, 1.36f);
        k.solid({-.88f, 0, back}, {.88f, .95f, 2.28f});
        k.solid({-.7f, .95f, hatch ? -1.8f : -1.5f}, {.7f, roof, .7f});
    }

    void van() {
        const float w = .81f, sill = .24f, roof = 1.9f, t = .655f;
        Hull h{b, {low(2.0f, w * .86f, sill, .86f), low(1.88f, w * .97f, sill, .98f), low(1.42f, w, sill, 1.07f), cabin(.78f, w, sill, 1.08f, roof - .05f, t),
                   cabin(-.1f, w, sill, 1.08f, roof, t), cabin(-1.1f, w, sill, 1.08f, roof, t), cabin(-1.86f, w, sill, 1.08f, roof - .03f, t), cabin(-1.98f, w * .97f, sill, 1.08f, roof - .1f, t * .95f)}, 1u << 3, 1u << 2};
        h.draw(body(colour));
        for (const int j : {4, 5}) h.lay(glass, 2, j, .1f, j == 4 ? .1f : 0.f, .95f, 1);
        for (const float s : {1.f, -1.f}) h.lay(glass, 2, 3, s, {{{.5f, .14f}, {1, .1f}, {1, .9f}, {.5f, .72f}}});
        h.lay(glass, 3, 3, .0f, .1f, .92f, .9f);
        if (make.look == 0) h.lay(glass, 4, 3, .04f, .1f, .96f, .9f), h.lay(glass, 5, 3, .06f, .1f, .88f, .9f);
        k.board(glass, {-.56f, 1.14f, -1.985f}, {.56f, 1.68f, -1.982f}, Builder::Back);
        if (level < 2) {
            if (!burnt) {
                h.lay(smashed ? trim : lamp, 0, 2, .3f, .1f, 1, .95f, .006f);
                k.board(tail, {-.78f, .62f, -1.984f}, {-.66f, 1.02f, -1.98f}, Builder::Back);
                k.board(tail, {.66f, .62f, -1.984f}, {.78f, 1.02f, -1.98f}, Builder::Back);
            }
            k.board(trim, {-.4f, .62f, 2.0f}, {.4f, .74f, 2.004f}, Builder::Front);
            for (const float z : {-2.03f, 1.99f}) k.board(trim, {-.74f, .24f, z}, {.74f, .46f, z + .04f});
        }
        if (!level) for (const auto& [i, u] : {std::pair{2, .5f}, std::pair{3, .97f}, std::pair{5, .0f}}) for (const int j : {1, 2}) h.lay(trim, i, j, u, j == 1 ? .1f : 0.f, u + .009f, j == 2 ? .95f : 1.f, .002f);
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
        Hull h{b, {cabin(2.92f, w * .95f, sill, 1.24f, 1.36f, w * .9f), cabin(2.84f, w * .99f, sill, 1.24f, 1.5f, w * .93f), cabin(2.5f, w, sill, 1.24f, roof - .07f, t),
                   cabin(1.9f, w, sill, 1.24f, roof, t), cabin(1.3f, w, sill, 1.24f, roof - .02f, t)}, 1u << 3, 0};
        h.draw(body(colour));
        for (const int j : {4, 5}) h.lay(glass, 1, j, .0f, j == 4 ? .08f : 0.f, .96f, 1);
        h.lay(glass, 2, 3, .06f, .12f, .92f, .9f);
        if (level < 2) {
            if (!burnt) for (const float x : {-.82f, .56f}) k.board(smashed ? trim : lamp, {x, .62f, 2.925f}, {x + .26f, .82f, 2.93f}, Builder::Front);
            k.board(trim, {-.5f, .84f, 2.922f}, {.5f, 1.08f, 2.927f}, Builder::Front);
            k.board(trim, {-.92f, .36f, 2.86f}, {.92f, .56f, 2.97f});
        }
        // The frame, and what it carries.
        for (const float x : {-.42f, .34f}) k.board(burnt ? charred : trim, {x, .5f, -2.85f}, {x + .08f, .66f, 1.4f});
        const Stuff box = coat(make.look ? colour : V(.58f, .58f, .55f), .3f);
        if (make.look == 0) {
            k.board(box, {-1.0f, .78f, -2.95f}, {1.0f, 2.75f, 1.15f});
            if (!level) {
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
        Hull h{b, {cabin(5.25f, w * .95f, sill, belt, roof - .2f, t * .93f), cabin(5.12f, w, sill, belt, roof - .04f, t)}, 1u << 3, 0};
        constexpr int Bays = 7;
        for (int i = 1; i <= Bays; ++i) h.at.push_back(cabin(5.12f - float(i) * 1.45f, w, sill, belt, roof, t));
        h.at.push_back(cabin(-5.25f, w * .97f, sill, belt, roof - .12f, t * .95f));
        const V cream{.56f, .55f, .50f};
        h.draw([&](int row) { return coat(row < 2 ? colour : cream, row == 0 ? .5f : row > 3 ? .35f : .2f); });
        for (int i = 1; i <= Bays; ++i) {
            // Doors on the right, first and in the middle: glass down to the step.
            const bool door = i == 1 || i == 4;
            h.lay(glass, i, 3, 1, {{{.04f, .08f}, {.96f, .08f}, {.96f, .84f}, {.04f, .84f}}});
            if (!door) { h.lay(glass, i, 3, -1, {{{.04f, .08f}, {.96f, .08f}, {.96f, .84f}, {.04f, .84f}}}); continue; }
            const bool open = make.wear == VehicleWear::Fled || smashed;
            const float z0 = h.at[size_t(i)].z - .16f, z1 = z0 - 1.1f;
            k.board(open ? soot : trim, {-w - .012f, sill + .06f, z1}, {-w + .1f, 2.55f, z0}, Builder::Left);
            for (const float z : {z1, (z0 + z1) * .5f, z0}) k.board(trim, {-w - .02f, sill + .06f, z - .02f}, {-w, 2.55f, z + .02f});
            if (!open) for (const float z : {z1 + .06f, (z0 + z1) * .5f + .06f}) k.board(dark, {-w - .016f, sill + .3f, z}, {-w, 2.45f, z + .43f}, Builder::Left);
        }
        // The windscreen and the board over it.
        k.board(glass, {-1.02f, 1.18f, 5.252f}, {1.02f, 2.42f, 5.256f}, Builder::Front);
        k.board(trim, {-.86f, 2.5f, 5.252f}, {.86f, 2.8f, 5.258f}, Builder::Front);
        k.board(glass, {-.9f, 1.5f, -5.256f}, {.9f, 2.4f, -5.252f}, Builder::Back);
        if (level < 2 && !burnt) {
            for (const float x : {-1.1f, .78f}) k.board(smashed ? trim : lamp, {x, .62f, 5.252f}, {x + .32f, .84f, 5.258f}, Builder::Front);
            for (const float x : {-1.14f, .98f}) k.board(tail, {x, .8f, -5.258f}, {x + .16f, 1.3f, -5.252f}, Builder::Back);
        }
        k.board(trim, {-1.16f, .3f, 5.2f}, {1.16f, .52f, 5.3f});
        k.board(trim, {-1.16f, .3f, -5.3f}, {1.16f, .52f, -5.2f});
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
float vehicleReach(const VehicleMake& m) { return m.type == VehicleType::Scooter ? 90.f : m.type == VehicleType::Bus ? 350.f : 220.f; }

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
    case VehicleType::Sedan: return pair(.36f, 2.296f, m.look ? -2.028f : -2.328f);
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
