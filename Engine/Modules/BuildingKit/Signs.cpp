#include "Modules/BuildingKit/Signs.hpp"
#include "Modules/BuildingKit/Joinery.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace be::building::kit {
namespace {

using V = glm::vec3;
enum Kind : int32_t { SignpostPiece = 190 };
constexpr float Near = .022f, Far = .068f;
constexpr float Clear = 2.1f; // Under a panel, so that people walk past it.

const Stuff post{Surface::Steel, {1.1f, 1.12f, 1.12f}}, back{Surface::Steel, {.8f, .82f, .82f}}, white{Surface::Board, {.62f, .62f, .59f}};
constexpr V paints[] = {{.022f, .085f, .30f}, {.018f, .17f, .075f}, {.15f, .065f, .025f}, {.60f, .60f, .57f}};
constexpr V stones[] = {{1.05f, 1.0f, .92f}, {.86f, .88f, .9f}, {1.15f, 1.0f, .8f}, {.95f, .95f, .9f}};

glm::mat3 turned(float by, V axis) { return glm::mat3(glm::rotate(glm::mat4(1), by, axis)); }

SignMake settled(SignMake m) {
    static constexpr int32_t usual[][2] = {{2400, 1600}, {1500, 400}, {2400, 1200}, {300, 200}};
    const auto& u = usual[int(m.type)];
    m.look = uint8_t(m.look % signLooks(m.type)), m.paint &= 3, m.lines = std::max<uint8_t>(m.lines, 1);
    if (m.type == SignType::House) m.width = u[0], m.height = u[1], m.lines = 1;
    m.width = m.width > 0 ? std::max(3, (m.width + 50) / 100) * 100 : u[0];
    m.height = m.height > 0 ? std::max(2, (m.height + 50) / 100) * 100 : u[1];
    // A stone does not lean, and a number is on its wall or gone.
    if (m.type == SignType::Stone || m.type == SignType::House) m.wear = StreetWear::Sound;
    return m;
}

struct Panel {
    V low{}, high{}; // The front lies at high.z.
    float edge = .05f;
    bool both = false; // Written on from behind as well.
};
Panel panel(const SignMake& m) {
    const float w = metres(m.width), h = metres(m.height);
    switch (m.type) {
    case SignType::Road: return {{-w * .5f, Clear, .06f}, {w * .5f, Clear + h, .09f}, .06f};
    case SignType::Street:
        if (m.look) return {{.05f, 2.3f, -.02f}, {.05f + w, 2.3f + h, .02f}, .03f, true};
        return {{-w * .5f, 1.75f, -.04f}, {w * .5f, 1.75f + h, .04f}, .03f, true};
    case SignType::Stone:
        if (m.look) return {{-w * .5f, .45f, -.14f}, {w * .5f, .45f + h, .14f}, .12f};
        return {{-w * .5f, .1f, -.3f}, {w * .5f, .1f + h, .3f}, .2f};
    default: return {{-w * .5f, -h * .5f, 0}, {w * .5f, h * .5f, .006f}, .015f};
    }
}

struct Pose {
    glm::mat3 turn{1};
    V at{};
};
Pose pose(const SignMake& m) {
    const float side = m.width / 100 % 2 ? 1.f : -1.f;
    if (m.wear == StreetWear::Struck) return {turned(side * .16f, {0, 0, 1}) * turned(-.12f, {1, 0, 0}), {}};
    // On its back, so that it can still be read.
    if (m.wear == StreetWear::Down) return {turned(-1.5f, {1, 0, 0}), {0, .08f, 0}};
    return {};
}

void draw(Bench& k, const SignMake& m) {
    const Panel p = panel(m);
    const V size = p.high - p.low;
    const Stuff paint{Surface::Board, paints[m.paint]};
    if (m.type == SignType::Stone) {
        const Stuff stone{Surface::Concrete, stones[m.paint]};
        if (m.look) {
            k.board(stone, {p.low.x - .25f, 0, -.4f}, {p.high.x + .25f, .2f, .4f});
            k.board(stone, {p.low.x - .1f, .2f, -.27f}, {p.high.x + .1f, p.low.y, .27f});
            k.board(stone, p.low, p.high);
        } else {
            // Rounded where rain ran off it, with a smaller one beside.
            k.pad(stone, {p.low.x, -.1f, p.low.z}, {p.high.x, p.high.y, p.high.z}, .18f);
            k.pad(stone, {p.high.x - .3f, -.1f, -.1f}, {p.high.x + .45f, size.y * .45f, .42f}, .14f);
        }
        k.solid({p.low.x, 0, p.low.z}, p.high);
        return;
    }
    if (m.type == SignType::House) {
        k.board(paint, p.low, p.high, Builder::All & ~uint32_t(Builder::Back));
        return;
    }
    const auto upright = [&](float x, float top, float radius) {
        k.rod(post, {x, 0, 0}, {x, top, 0}, radius, k.level ? 6 : 12);
        k.solid({x - radius, 0, -radius}, {x + radius, top, radius});
    };
    if (m.type == SignType::Road) {
        if (m.width > 1600) for (const float s : {-1.f, 1.f}) upright(s * size.x * .3f, p.high.y - .1f, .06f);
        else upright(0, p.high.y - .1f, .045f);
        // A white line runs round the panel, a little inside its edge.
        k.board(back, p.low, {p.high.x, p.high.y, p.high.z - .008f});
        k.board(paint, {p.low.x, p.low.y, p.high.z - .008f}, p.high, Builder::Front);
        if (k.level < 2) {
            const float a = p.edge * .45f, t = .018f, z = p.high.z + .002f;
            const V in[] = {{p.low.x + a, p.low.y + a, z}, {p.high.x - a, p.low.y + a, z}, {p.high.x - a, p.high.y - a, z}, {p.low.x + a, p.high.y - a, z}};
            k.b.tint = m.paint == 3 ? V(.02f) : white.tint;
            k.b.quad(white.surface, in[0], {1, 0, 0}, {0, 1, 0}, in[1].x - in[0].x, t);
            k.b.quad(white.surface, in[3] - V(0, t, 0), {1, 0, 0}, {0, 1, 0}, in[1].x - in[0].x, t);
            k.b.quad(white.surface, in[0], {1, 0, 0}, {0, 1, 0}, t, in[3].y - in[0].y);
            k.b.quad(white.surface, in[1] - V(t, 0, 0), {1, 0, 0}, {0, 1, 0}, t, in[3].y - in[0].y);
        }
        if (!k.level) for (const float y : {.25f, .75f}) k.board(post, {-size.x * .42f, p.low.y + size.y * y - .02f, .03f}, {size.x * .42f, p.low.y + size.y * y + .02f, .06f});
        k.solid(p.low - V(0, 0, .02f), p.high);
        return;
    }
    if (m.look) upright(0, p.high.y + .06f, .038f);
    else for (const float s : {-1.f, 1.f}) upright(s * (size.x * .5f + .04f), p.high.y + .08f, .04f);
    k.board(paint, p.low, p.high);
    k.solid(p.low, p.high);
}

} // namespace

int signLooks(SignType t) { return t == SignType::Street || t == SignType::Stone ? 2 : 1; }

float signReach(const SignMake& m) { return m.type == SignType::House ? 40.f : m.type == SignType::Road ? 260.f : 120.f; }

uint32_t signShape(Library& library, const SignMake& asked) {
    const SignMake m = settled(asked);
    return library.shape({SignpostPiece, int32_t(m.type), m.look, m.paint, int32_t(m.wear), m.width, m.height}, [&](Builder& b) {
        b.solid = false;
        const Pose p = pose(m);
        b.turn = p.turn, b.at = p.at;
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? Near : Far);
            Bench bench(b, level);
            draw(bench, m);
        }
        b.turn = glm::mat3(1), b.at = {}, b.tint = V(1);
    });
}

std::vector<Plate> plates(const SignMake& asked) {
    const SignMake m = settled(asked);
    const Panel p = panel(m);
    const Pose stands = pose(m);
    const float width = p.high.x - p.low.x - p.edge * 2, height = (p.high.y - p.low.y - p.edge * 2) / float(m.lines);
    constexpr float Off = .003f;
    std::vector<Plate> out;
    for (const bool behind : {false, true}) {
        if (behind && !p.both) break;
        for (int i = 0; i < m.lines; ++i) {
            const float y = p.high.y - p.edge - height * float(i + 1);
            const V corner = behind ? V(p.high.x - p.edge, y, p.low.z - Off) : V(p.low.x + p.edge, y, p.high.z + Off);
            out.push_back({stands.at + stands.turn * corner, stands.turn * V(behind ? -1 : 1, 0, 0), stands.turn * V(0, 1, 0), width, height});
        }
    }
    return out;
}

V ink(const SignMake& m) {
    if (m.type == SignType::Stone) return {.38f, .02f, .015f};
    return (m.paint & 3) == 3 ? V(.02f) : V(.72f, .72f, .69f);
}

std::vector<ShopBoard> shopBoards(std::span<const Fitting> fittings) {
    // On white and yellow boards red or black, on the others white or cream.
    static constexpr V inks[style::Boards] = {{.80f, .66f, .30f}, {.72f, .72f, .69f}, {.72f, .72f, .69f}, {.42f, .025f, .02f}, {.30f, .02f, .015f}, {.70f, .56f, .30f}};
    std::vector<ShopBoard> out;
    for (const Fitting& x : fittings) {
        if (x.type != Fixture::Signboard) continue;
        const bool along = x.facing == Side::Front || x.facing == Side::Back;
        const float width = metres(along ? x.box.width() : x.box.depth()) - .16f, height = metres(x.top - x.bottom) - .16f;
        if (width <= .2f || height <= .1f) continue;
        const auto at = [&](int32_t px, int32_t py) { return V(metres(px), metres(x.bottom) + .08f, -metres(py)); };
        // The board lies a little behind the front of its frame.
        constexpr float In = .011f;
        ShopBoard b{x.floor, x.source, {}, inks[x.style % style::Boards]};
        V right, away;
        switch (x.facing) {
        case Side::Front: b.plate.corner = at(x.box.x0, x.box.y0), right = {1, 0, 0}, away = {0, 0, 1}; break;
        case Side::Back: b.plate.corner = at(x.box.x1, x.box.y1), right = {-1, 0, 0}, away = {0, 0, -1}; break;
        case Side::Right: b.plate.corner = at(x.box.x1, x.box.y0), right = {0, 0, -1}, away = {1, 0, 0}; break;
        default: b.plate.corner = at(x.box.x0, x.box.y1), right = {0, 0, 1}, away = {-1, 0, 0}; break;
        }
        b.plate.corner += right * .08f - away * In;
        b.plate.right = right, b.plate.up = {0, 1, 0}, b.plate.width = width, b.plate.height = height;
        out.push_back(b);
    }
    return out;
}

} // namespace be::building::kit
