#include "Modules/BuildingKit/Streetworks.hpp"
#include "Modules/BuildingKit/Joinery.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace be::building::kit {
namespace {

using V = glm::vec3;
enum Kind : int32_t { StreetPiece = 160, SpanPiece };
// The differences at which plainer levels take over: from about 30 and 90 metres.
constexpr float Near = .022f, Far = .068f;
constexpr float Low = 7.5f, High = 9.7f; // Heights of a pole's crossarms.

const Stuff zinc{Surface::Steel, {1.15f, 1.17f, 1.17f}}, angle{Surface::Grille, {1, 1, 1}}, cast{Surface::Concrete, {1.12f, 1.12f, 1.08f}},
    porcelain{Surface::Ceramic, {.40f, .17f, .10f}}, lens{Surface::Ceramic, {1.35f, 1.33f, 1.2f}}, rubber{Surface::Board, {.03f, .03f, .032f}},
    yellow{Surface::Board, {.62f, .43f, .05f}}, black{Surface::Board, {.035f, .035f, .035f}}, white{Surface::Board, {.62f, .62f, .59f}},
    bag{Surface::Cloth, {.03f, .032f, .036f}};

glm::mat3 turned(float by, V axis) { return glm::mat3(glm::rotate(glm::mat4(1), by, axis)); }

// How it stands, by what became of it. A fallen one lies along the street.
struct Pose {
    glm::mat3 turn{1};
    V at{};
};
Pose pose(const StreetMake& m, float tall) {
    if (m.wear == StreetWear::Sound) return {};
    const float side = m.paint & 1 ? 1.f : -1.f;
    if (m.wear == StreetWear::Struck) return {turned(side * .11f, {0, 0, 1}) * turned(-.05f, {1, 0, 0}), {}};
    return {turned(side * (1.5708f - .1f / std::max(tall, .5f)), {0, 0, 1}), {0, .14f, 0}};
}

struct Maker {
    Bench& k;
    const StreetMake& make;
    Builder& b = k.b;
    const int level = k.level;

    // Dirt collects around fastenings and unpainted edges where metal
    // has been struck. Use the same mix at every level of detail.
    Stuff exposed(Stuff s) const {
        const float wear = make.wear == StreetWear::Sound ? .17f : make.wear == StreetWear::Down ? .63f : .46f;
        s.tint = glm::mix(s.tint, V(.47f, .22f, .095f), wear + .04f * float(make.paint % 4));
        return s;
    }

    // A block whose top is another rectangle than its foot.
    void taper(Stuff s, glm::vec2 lowA, glm::vec2 highA, float y0, glm::vec2 lowB, glm::vec2 highB, float y1, bool top = true) {
        b.tint = s.tint;
        const V p[] = {{lowA.x, y0, highA.y}, {highA.x, y0, highA.y}, {highA.x, y0, lowA.y}, {lowA.x, y0, lowA.y}};
        const V q[] = {{lowB.x, y1, highB.y}, {highB.x, y1, highB.y}, {highB.x, y1, lowB.y}, {lowB.x, y1, lowB.y}};
        for (int i = 0; i < 4; ++i) {
            const int n = (i + 1) % 4;
            b.face(s.surface, p[i], p[n], q[n], q[i], glm::normalize(p[n] - p[i]));
        }
        if (top) b.face(s.surface, q[0], q[1], q[2], q[3], {1, 0, 0});
    }
    void shaft(Stuff s, V at, float low, float high, float tall, int sides) {
        const glm::vec2 line[] = {{low, 0}, {high, tall}, {0, tall}};
        k.turned(s, at, line, level ? std::max(5, sides / (level + 1)) : sides);
    }
    void insulator(V at) {
        if (level > 1) return;
        const glm::vec2 line[] = {{.018f, 0}, {.05f, .03f}, {.022f, .06f}, {.045f, .09f}, {.02f, .13f}, {0, .13f}};
        if (level) k.board(porcelain, at + V(-.03f, 0, -.03f), at + V(.03f, .12f, .03f));
        else k.turned(porcelain, at, line, 7);
    }

    // Like a plate, with the bulb under it.
    void shade(V tip) {
        const glm::vec2 line[] = {{.19f, 0}, {.17f, .05f}, {.06f, .1f}, {.05f, .2f}, {0, .2f}};
        k.turned({Surface::Board, {.09f, .16f, .13f}}, tip - V(0, .16f, 0), line, 12);
        k.rod(lens, tip - V(0, .24f, 0), tip - V(0, .15f, 0), .05f, 8);
    }
    void lamp() {
        const bool old = make.look == 2;
        const float tall = old ? 6.6f : 8.2f;
        shaft(old ? cast : zinc, {}, old ? .145f : .1f, old ? .09f : .052f, tall, 12);
        k.solid({-.12f, 0, -.12f}, {.12f, tall, .12f});
        if (!old && !level) {
            k.board(exposed(zinc), {-.19f, 0, -.19f}, {.19f, .025f, .19f});
            for (const float x : {-.15f, .15f}) for (const float z : {-.15f, .15f}) k.rod(angle, {x, .02f, z}, {x, .07f, z}, .012f, 6);
            k.board(exposed(zinc), {-.05f, .55f, .085f}, {.05f, .85f, .1f});
        }
        for (const float s : {1.f, -1.f}) {
            if (s < 0 && make.look != 1) break;
            const float out = old ? 1.1f : 1.9f, up = old ? .25f : .75f;
            const V root{0, tall - .35f, 0}, tip{0, tall + up - .35f, s * out};
            k.rod(zinc, root, tip, old ? .024f : .034f, 8);
            if (old) {
                shade(tip);
                continue;
            }
            const float z0 = std::min(tip.z, tip.z + s * .62f), z1 = std::max(tip.z, tip.z + s * .62f);
            k.pad(zinc, {-.13f, tip.y - .03f, z0}, {.13f, tip.y + .08f, z1}, .035f);
            b.tint = lens.tint;
            if (level < 2 && make.wear == StreetWear::Sound) b.quad(lens.surface, {-.1f, tip.y - .034f, z0 + .06f}, {1, 0, 0}, {0, 0, 1}, .2f, z1 - z0 - .12f);
        }
    }

    // One pole with its paint against cars.
    void mast(float x, float tall) {
        shaft(cast, {x, 0, 0}, .16f, .095f, tall, 14);
        k.solid({x - .15f, 0, -.15f}, {x + .15f, tall, .15f});
        if (level > 1) return;
        for (int i = 0; i < 4; ++i) {
            const glm::vec2 band[] = {{.1625f, 0}, {.1605f, .22f}};
            k.turned(i % 2 ? black : yellow, {x, .35f + float(i) * .22f, 0}, band, 14);
        }
    }
    void crossarm(float x, float y, float half, std::initializer_list<float> pins) {
        k.board(angle, {x + .1f, y - .035f, -half}, {x + .16f, y + .035f, half});
        if (!level) for (const float s : {-1.f, 1.f}) k.rod(angle, {x + .13f, y - .45f, 0}, {x + .13f, y - .03f, s * half * .6f}, .014f, 4);
        for (const float z : pins) insulator({x + .13f, y + .035f, z});
    }
    void pole() {
        const bool two = make.look == 2, high = make.look > 0;
        const float tall = high ? 10.f : 8.f;
        for (const float x : {-1.3f, 1.3f}) {
            const float at = two ? x : 0;
            mast(at, tall);
            crossarm(at, Low, .72f, {-.65f, -.25f, .25f, .65f});
            if (high) {
                crossarm(at, High, .8f, {-.72f, .72f});
                insulator({at, tall, 0});
            }
            if (!two) break;
        }
        if (make.lamp) { // Under the wires, out over the road.
            const float x = two ? 1.3f : 0;
            const V tip{x, 6.55f, 1.25f};
            k.rod(zinc, {x, 6.2f, .1f}, tip, .024f, 8);
            k.rod(zinc, {x, 5.75f, .1f}, glm::mix(V(x, 6.2f, .1f), tip, .55f), .014f, 6);
            shade(tip);
        }
        const Stuff grey{Surface::Board, {.33f, .35f, .34f}};
        if (!two) {
            // What the telephone companies left: a box, and a coil of spare cable.
            if (make.paint % 3 != 2) k.board(grey, {-.2f, 2.9f, -.36f}, {.2f, 3.45f, -.13f});
            if (!level) for (int ring = 0; ring < 3; ++ring) for (int i = 0; i < 10; ++i) {
                const auto at = [&](int n) { const float a = float(n) * .6283185f, r = .24f + .02f * float(ring); return V(std::cos(a) * r, 5.3f + std::sin(a) * r, .16f + .025f * float(ring)); };
                k.rod(rubber, at(i), at(i + 1), .011f, 4, false);
            }
            return;
        }
        // The platform, the transformer with its ribs and its oil, and a cabinet under it.
        for (const float z : {-.32f, .27f}) k.board(angle, {-1.5f, 2.75f, z}, {1.5f, 2.85f, z + .05f});
        k.board(angle, {-.75f, 2.85f, -.42f}, {.75f, 2.88f, .42f});
        const Stuff tank{Surface::Board, {.27f, .32f, .30f}};
        k.board(tank, {-.5f, 2.9f, -.26f}, {.5f, 3.75f, .26f});
        k.solid({-.6f, 2.75f, -.42f}, {.6f, 3.8f, .42f});
        if (level < 2) for (int i = 0; i < (level ? 5 : 12); ++i) {
            const float step = 1.f / (level ? 5.f : 12.f), x = -.5f + (float(i) + .35f) * step;
            for (const float s : {-1.f, 1.f}) k.board(tank, {x, 2.98f, s > 0 ? .26f : -.36f}, {x + step * .3f, 3.62f, s > 0 ? .36f : -.26f});
        }
        k.rod(tank, {-.36f, 4.02f, -.1f}, {.36f, 4.02f, -.1f}, .11f, 12);
        for (const float x : {-.3f, 0.f, .3f}) {
            k.rod(porcelain, {x, 3.75f, .12f}, {x, 4.05f, .12f}, .04f, 7);
            if (!level) k.rod(rubber, {x, 4.05f, .12f}, {x * 2.4f, High - .6f, .05f}, .008f, 4, false);
        }
        k.board(grey, {.72f, 1.15f, -.3f}, {1.14f, 1.95f, .2f});
        k.solid({.72f, 1.15f, -.3f}, {1.14f, 1.95f, .2f});
        k.board({Surface::Board, {.62f, .43f, .05f}}, {.82f, 1.5f, .2f}, {1.04f, 1.7f, .204f}, Builder::Front);
    }

    void busStop() {
        const Stuff frame = make.paint % 2 ? Stuff{Surface::Board, {.10f, .19f, .30f}} : zinc;
        if (make.look == 1) {
            k.rod(zinc, {0, 0, 0}, {0, 2.75f, 0}, .035f, 10);
            k.board(frame, {-.32f, 1.75f, -.02f}, {.32f, 2.7f, .02f});
            k.solid({-.05f, 0, -.05f}, {.05f, 2.7f, .05f});
            return;
        }
        const bool whole = make.wear == StreetWear::Sound;
        for (const float x : {-1.95f, -.05f, 1.55f}) {
            k.board(frame, {x, 0, -.62f}, {x + .09f, 2.5f, -.53f});
            k.solid({x, 0, -.62f}, {x + .09f, 2.5f, -.53f});
        }
        k.board(frame, {-2.15f, 2.5f, -.72f}, {2.15f, 2.6f, .78f});
        k.board(white, {-2.15f, 2.42f, .72f}, {2.15f, 2.72f, .8f});
        k.solid({-2.15f, 2.45f, -.72f}, {2.15f, 2.72f, .8f});
        for (const float y : {.3f, 2.2f}) k.board(y < 1 ? exposed(frame) : frame, {-1.9f, y, -.6f}, {1.6f, y + .05f, -.55f});
        b.tint = V(1);
        for (const float x : {-1.86f, .04f}) {
            if (!whole && x < 0) continue; // Somebody went through this pane.
            const float wide = x < 0 ? 1.81f : 1.51f;
            b.box(Surface::Glass, {x, .35f, -.585f}, {x + wide, 2.2f, -.575f}, Builder::Front | Builder::Back);
            k.solid({x, .35f, -.6f}, {x + wide, 2.2f, -.56f});
        }
        // The lit case for posters at the end, and the bench.
        k.board(frame, {1.88f, .25f, -.62f}, {2.06f, 2.25f, .62f});
        k.solid({1.88f, 0, -.62f}, {2.06f, 2.25f, .62f});
        k.board(whole ? lens : dark, {1.876f, .35f, -.54f}, {1.88f, 2.15f, .54f}, Builder::Left);
        k.board(whole ? lens : dark, {2.06f, .35f, -.54f}, {2.064f, 2.15f, .54f}, Builder::Right);
        for (int i = 0; i < 3; ++i) k.board({Surface::Timber, {.8f, .7f, .6f}}, {-1.5f, .43f, -.42f + float(i) * .13f}, {1.2f, .46f, -.31f + float(i) * .13f});
        for (const float x : {-1.3f, 1.f}) k.board(frame, {x, 0, -.4f}, {x + .05f, .43f, -.08f});
        k.solid({-1.5f, 0, -.42f}, {1.2f, .46f, -.05f});
    }

    void rubbish(V at, int count) {
        for (int i = 0; i < count; ++i) {
            const float r = .2f + .04f * float(i * 5 % 3), a = float(i) * 2.4f, away = .16f * std::sqrt(float(i));
            const V c = at + V(std::cos(a) * away * 1.6f, r * .7f, std::sin(a) * away);
            k.pad(bag, c - V(r, r * .7f, r * .9f), c + V(r, r * .75f, r * .9f), r * .6f);
        }
    }
    void bin() {
        constexpr V paints[] = {{.06f, .20f, .11f}, {.07f, .13f, .26f}, {.20f, .20f, .20f}, {.36f, .07f, .05f}};
        const Stuff first{Surface::Board, paints[make.paint % 4]}, other{Surface::Board, paints[(make.paint + 1) % 4]};
        const bool down = make.wear == StreetWear::Down;
        if (make.look == 0) {
            for (const float s : {-1.f, 1.f}) {
                const Stuff& own = s < 0 ? first : other;
                k.pad(own, {s * .27f - .21f, .16f, -.19f}, {s * .27f + .21f, .92f, .19f}, .04f);
                for (const float z : {-.192f, .19f}) k.board(dark, {s * .27f - .14f, .7f, z}, {s * .27f + .14f, .84f, z + .002f}, Builder::Front | Builder::Back);
            }
            for (const float x : {-.54f, .5f}) k.board(zinc, {x, 0, -.05f}, {x + .04f, 1.12f, .05f});
            k.board(zinc, {-.58f, 1.1f, -.24f}, {.58f, 1.13f, .24f});
            k.solid({-.54f, 0, -.2f}, {.54f, 1.13f, .2f});
        } else if (make.look == 1) {
            taper(first, {-.23f, -.27f}, {.23f, .24f}, .07f, {-.29f, -.36f}, {.29f, .32f}, .98f, false);
            k.board(dark, {-.27f, .9f, -.33f}, {.27f, .905f, .29f}, Builder::Top);
            k.solid({-.29f, 0, -.36f}, {.29f, 1.05f, .34f});
            if (down) b.tint = first.tint, b.quad(first.surface, {-.3f, .98f, -.36f}, {1, 0, 0}, {0, .94f, -.34f}, .6f, .66f),
                      b.quad(first.surface, {.3f, .98f, -.36f}, {-1, 0, 0}, {0, .94f, -.34f}, .6f, .66f);
            else k.pad(first, {-.3f, .97f, -.37f}, {.3f, 1.05f, .35f}, .03f);
            k.rod(first, {-.25f, .93f, -.41f}, {.25f, .93f, -.41f}, .017f, 6);
            for (const float x : {-.29f, .24f}) k.rod(rubber, {x, .1f, -.29f}, {x + .05f, .1f, -.29f}, .1f, 12);
        } else {
            const Stuff steel{Surface::Appliance, make.paint % 2 ? V(.55f, .30f, .16f) : V(.22f, .38f, .28f)};
            taper(steel, {-.75f, -.45f}, {.75f, .45f}, .12f, {-.98f, -.58f}, {.98f, .58f}, 1.15f, false);
            // Its inside, seen over the rim.
            b.tint = steel.tint * .5f;
            const V in[] = {{-.95f, 1.15f, .55f}, {.95f, 1.15f, .55f}, {.95f, 1.15f, -.55f}, {-.95f, 1.15f, -.55f}};
            const V deep[] = {{-.85f, .7f, .5f}, {.85f, .7f, .5f}, {.85f, .7f, -.5f}, {-.85f, .7f, -.5f}};
            for (int i = 0; i < 4; ++i) b.face(steel.surface, in[i], in[(i + 1) % 4], deep[(i + 1) % 4], deep[i], glm::normalize(in[(i + 1) % 4] - in[i]));
            k.board(dark, {-.86f, .69f, -.51f}, {.86f, .7f, .51f}, Builder::Top);
            for (const float z : {-.6f, .56f}) k.board(steel, {-1.02f, 1.1f, z}, {1.02f, 1.16f, z + .04f});
            for (const float x : {-1.02f, .98f}) k.board(steel, {x, 1.1f, -.58f}, {x + .04f, 1.16f, .58f});
            for (const float x : {-.6f, .5f}) k.board(angle, {x, 0, -.4f}, {x + .1f, .13f, .4f});
            k.solid({-.95f, 0, -.56f}, {.95f, 1.12f, .56f});
            rubbish({.1f, .72f, 0}, level > 1 ? 2 : 6);
        }
    }

    void barrier() {
        const float half = metres(make.length) * .5f;
        if (make.look == 0) {
            for (const float y : {.18f, .92f}) k.board(white, {-half, y, -.018f}, {half, y + .035f, .018f});
            for (const float x : {-half, half - .05f}) {
                k.board(white, {x, 0, -.025f}, {x + .05f, 1.06f, .025f});
                k.board(rubber, {x - .06f, 0, -.16f}, {x + .11f, .05f, .16f});
            }
            const int bars = std::max(2, int(half * 2 / (level ? .24f : .12f)));
            const float step = half * 2 / float(bars), thick = level ? .024f : .012f;
            for (int i = 1; i < bars; ++i) {
                const V at{-half + float(i) * step, .2f, 0};
                b.tint = white.tint;
                if (level < 2) b.box(white.surface, at - V(thick * .5f, 0, .006f), at + V(thick * .5f, .73f, .006f), level ? Builder::Front | Builder::Back : Builder::Left | Builder::Right | Builder::Front | Builder::Back);
            }
            k.solid({-half, 0, -.03f}, {half, 1, .03f});
        } else if (make.look == 1) {
            const Stuff paint = make.paint % 2 ? cast : Stuff{Surface::Concrete, {.9f, .88f, .8f}};
            taper(paint, {-half, -.3f}, {half, .3f}, 0, {-half, -.27f}, {half, .27f}, .1f, false);
            taper(paint, {-half, -.27f}, {half, .27f}, .1f, {-half, -.13f}, {half, .13f}, .36f, false);
            taper(paint, {-half, -.13f}, {half, .13f}, .36f, {-half, -.08f}, {half, .08f}, .84f);
            k.solid({-half, 0, -.2f}, {half, .84f, .2f});
        } else if (make.look == 3) {
            // A beam folded into two waves, on posts behind it.
            const Stuff beam{Surface::Steel, make.paint % 3 ? V(1.05f, 1.07f, 1.07f) : V(.8f, .72f, .62f)};
            const glm::vec2 fold[] = {{.10f, .44f}, {.16f, .50f}, {.16f, .54f}, {.09f, .59f}, {.16f, .64f}, {.16f, .68f}, {.10f, .74f}};
            b.tint = beam.tint;
            for (int i = 0; i + 1 < 7; ++i) {
                if (level > 1) { // Flat.
                    if (!i) b.quad(beam.surface, {-half, .44f, .14f}, {1, 0, 0}, {0, 1, 0}, half * 2, .3f), b.quad(beam.surface, {half, .44f, .1f}, {-1, 0, 0}, {0, 1, 0}, half * 2, .3f);
                    continue;
                }
                const V p{-half, fold[i].y, fold[i].x}, q{-half, fold[i + 1].y, fold[i + 1].x}, along{half * 2, 0, 0}, thick{0, 0, .006f};
                b.face(beam.surface, p, p + along, q + along, q, {1, 0, 0});
                b.face(beam.surface, p + along - thick, p - thick, q - thick, q + along - thick, {-1, 0, 0});
            }
            const int posts = std::max(1, int(std::lround(half * 2 / 4)));
            for (int i = 0; i < posts; ++i) {
                const float x = -half + (float(i) + .5f) * half * 2 / float(posts);
                k.rod(exposed(beam), {x, 0, 0}, {x, .78f, 0}, .057f, 10);
                if (level < 2) k.board(exposed(beam), {x - .05f, .52f, .04f}, {x + .05f, .66f, .1f});
            }
            k.solid({-half, 0, -.05f}, {half, .78f, .16f});
        } else {
            const Stuff red{Surface::Board, make.paint % 3 ? V(.50f, .10f, .035f) : V(.60f, .58f, .54f)};
            k.pad(red, {-half, 0, -.22f}, {half, .3f, .22f}, .05f);
            k.pad(red, {-half + .02f, .24f, -.13f}, {half - .02f, .82f, .13f}, .05f);
            if (level < 2) k.board(white, {-half + .12f, .5f, -.133f}, {half - .12f, .64f, .133f}, Builder::Front | Builder::Back);
            k.solid({-half, 0, -.18f}, {half, .82f, .18f});
        }
    }
};

float height(const StreetMake& m) {
    switch (m.type) {
    case StreetThing::Lamp: return 8.4f;
    case StreetThing::Pole: return 10;
    case StreetThing::BusStop: return 2.7f;
    default: return 1;
    }
}
StreetMake settled(StreetMake m) {
    m.look = uint8_t(m.look % streetLooks(m.type));
    if (m.type != StreetThing::Barrier) m.length = 0;
    if (m.type != StreetThing::Pole) m.lamp = false;
    // Neither a shelter nor a platform between two poles falls over whole.
    if (m.wear == StreetWear::Down && ((m.type == StreetThing::BusStop && !m.look) || (m.type == StreetThing::Pole && m.look == 2))) m.wear = StreetWear::Struck;
    return m;
}
bool stiff(const StreetMake& m) { // Stands as it was built, whatever happened to it.
    return (m.type == StreetThing::BusStop && !m.look) || (m.type == StreetThing::Pole && m.look == 2) || (m.type == StreetThing::Bin && m.look == 2);
}

} // namespace

int streetLooks(StreetThing t) { return t == StreetThing::BusStop ? 2 : t == StreetThing::Barrier ? 4 : 3; }

float streetReach(const StreetMake& m) {
    switch (m.type) {
    case StreetThing::Lamp:
    case StreetThing::Pole: return 260;
    case StreetThing::BusStop: return 200;
    default: return 200; // Down a straight street one misses them from nearer.
    }
}

uint32_t streetShape(Library& library, const StreetMake& asked) {
    const StreetMake m = settled(asked);
    return library.shape({StreetPiece, int32_t(m.type), m.look, m.paint % 12, int32_t(m.wear), m.length, m.lamp}, [&](Builder& b) {
        b.solid = false;
        if (!stiff(m)) {
            const Pose p = pose(m, height(m));
            b.turn = p.turn, b.at = p.at;
            if (m.wear == StreetWear::Down && m.type == StreetThing::Bin) b.turn = turned(m.paint & 1 ? 1.48f : -1.48f, {1, 0, 0}), b.at = {0, m.look ? .33f : .2f, 0};
            if (m.wear == StreetWear::Down && m.type == StreetThing::Barrier) b.turn = turned(m.paint & 1 ? 1.5f : -1.5f, {1, 0, 0}), b.at = {0, m.look ? .24f : .04f, 0};
        }
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? Near : Far);
            Bench bench(b, level);
            Maker k{bench, m};
            switch (m.type) {
            case StreetThing::Lamp: k.lamp(); break;
            case StreetThing::Pole: k.pole(); break;
            case StreetThing::BusStop: k.busStop(); break;
            case StreetThing::Bin: k.bin(); break;
            default: k.barrier(); break;
            }
        }
        b.turn = glm::mat3(1), b.at = {}, b.tint = V(1);
    });
}

std::vector<V> hooks(const StreetMake& asked) {
    const StreetMake m = settled(asked);
    if (m.type != StreetThing::Pole || m.wear == StreetWear::Down) return {};
    const float x = (m.look == 2 ? 1.3f : 0) + .13f;
    std::vector<V> out;
    for (const float z : {-.65f, -.25f, .25f, .65f}) out.push_back({x, Low + .165f, z});
    if (m.look) for (const float z : {-.72f, 0.f, .72f}) out.push_back({z ? x : x - .13f, z ? High + .165f : 10.13f, z});
    if (!stiff(m)) {
        const Pose p = pose(m, height(m));
        for (V& h : out) h = p.at + p.turn * h;
    }
    return out;
}

std::vector<Plate> plates(const StreetMake& asked) {
    const StreetMake m = settled(asked);
    if (m.type != StreetThing::BusStop) return {};
    if (!m.look) return {{{-2.05f, 2.45f, .802f}, {1, 0, 0}, {0, 1, 0}, 4.1f, .24f}};
    std::vector<Plate> out{{{-.3f, 1.78f, .022f}, {1, 0, 0}, {0, 1, 0}, .6f, .89f}, {{.3f, 1.78f, -.022f}, {-1, 0, 0}, {0, 1, 0}, .6f, .89f}};
    const Pose p = pose(m, height(m));
    for (Plate& x : out) x.corner = p.at + p.turn * x.corner, x.right = p.turn * x.right, x.up = p.turn * x.up;
    return out;
}

float spanReach(const SpanMake& m) { return m.lines == SpanMake::Single ? 70.f : 220.f; }

uint32_t spanShape(Library& library, const SpanMake& m) {
    return library.shape({SpanPiece, int32_t(m.lines), m.length, m.rise, m.sag}, [&](Builder& b) {
        std::vector<V> from{{}};
        if (m.lines != SpanMake::Single) from = hooks({.type = StreetThing::Pole, .look = uint8_t(m.lines == SpanMake::Both)});
        const V to{metres(m.length), metres(m.rise), 0};
        const float radius = m.lines == SpanMake::Single ? .007f : .009f;
        b.solid = false;
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? Near : Far);
            b.tint = rubber.tint;
            const int parts = std::max(3, std::min(8, m.length / 5000 + 3) >> level);
            for (size_t w = 0; w < from.size(); ++w) {
                // No two of them were ever pulled equally tight.
                const float sag = metres(m.sag) * (1 + .13f * float(w * 5 % 7) / 7);
                const auto at = [&](int k) {
                    const float t = float(k) / float(parts);
                    return from[w] + to * t - V(0, 4 * sag * t * (1 - t), 0);
                };
                for (int k = 0; k < parts; ++k) {
                    if (!level) { b.rod(rubber.surface, at(k), at(k + 1), radius, 3); continue; }
                    // Farther off a ribbon on edge, thick enough not to flicker.
                    const V p = at(k), q = at(k + 1), up{0, radius * (level > 1 ? 2 : 1.2f), 0}, right = glm::normalize(q - p);
                    b.face(rubber.surface, p - up, q - up, q + up, p + up, right);
                    b.face(rubber.surface, q - up, p - up, p + up, q + up, -right);
                }
            }
        }
        b.tint = V(1);
    });
}

} // namespace be::building::kit
