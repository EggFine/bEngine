#include "Modules/BuildingKit/Joinery.hpp"

#include <algorithm>
#include <cmath>

// What stands about in halls and storerooms because no room wants it.
namespace be::building::kit {
namespace {
using B = Builder;
Stuff faded(Stuff s, float by) { return {s.surface, s.tint * by}; }
const Stuff rubber{Surface::Board, {.028f, .028f, .03f}}, tape{Surface::Board, {.44f, .36f, .22f}}, paper{Surface::Board, {.44f, .42f, .36f}};

void wheel(Bench& k, float x, float z, float r) {
    const int n = k.level ? 10 : 18;
    const auto at = [&](int i, float reach) {
        const float a = 6.2831853f * float(i) / float(n);
        return glm::vec3(x + std::cos(a) * reach, r + std::sin(a) * reach, z);
    };
    for (int i = 0; i < n; ++i) {
        k.rod(rubber, at(i, r - .018f), at(i + 1, r - .018f), .018f, 5, false);
        if (k.level) continue;
        k.rod(metal, at(i, r - .042f), at(i + 1, r - .042f), .009f, 4, false);
        k.rod(metal, {x, r, z + (i % 2 ? .025f : -.025f)}, at(i, r - .045f), .0018f, 3, false);
    }
    k.rod(metal, {x, r, z - .05f}, {x, r, z + .05f}, .022f, 8);
}

void box(Bench& k, float x, float y, float z, glm::vec3 size, float shade) { // A carton, taped shut.
    const Stuff s = faded(carton, shade);
    const glm::vec3 h(size.x * .5f, 0, size.z * .5f), low = glm::vec3(x, y, z) - h, high = low + size;
    k.board(s, low, high);
    if (k.level) return;
    k.board(tape, {low.x, high.y, z - .028f}, {high.x, high.y + .001f, z + .028f}, B::Top);
    for (const float side : {low.x - .001f, high.x})
        k.board(tape, {side, high.y - .09f, z - .028f}, {side + .001f, high.y, z + .028f}, B::Left | B::Right);
    k.board(faded(s, .55f), {x - h.x * .6f, y + size.y * .3f, high.z}, {x + h.x * .3f, y + size.y * .55f, high.z + .001f}, B::Front); // Its print.
}
// Of woven plastic, striped: what everybody moves house with.
void sack(Bench& k, float x, float z, glm::vec3 size, int hue) {
    static constexpr glm::vec3 stripes[] = {{.40f, .07f, .06f}, {.07f, .13f, .33f}, {.08f, .24f, .15f}, {.40f, .07f, .06f}};
    const Stuff pale{Surface::Cloth, {.46f, .45f, .43f}}, stripe{Surface::Cloth, stripes[size_t(hue) % 4]};
    const float w = size.x * .5f, d = size.z * .5f;
    k.pad(pale, {x - w, 0, z - d}, {x + w, size.y, z + d}, .05f);
    if (k.level > 1) return;
    for (const float s : {-.6f, .1f, .7f}) k.pad(stripe, {x + (s - .11f) * w, .012f, z - d - .003f}, {x + (s + .11f) * w, size.y + .003f, z + d + .003f}, .05f);
    for (const float s : {-.1f, .1f}) k.rod(stripe, {x - w * .4f, size.y, z + s}, {x + w * .4f, size.y + .02f, z + s}, .01f, 5);
}
void pail(Bench& k, float x, float y, float z, int hue) {
    static constexpr glm::vec3 colours[] = {{.42f, .06f, .05f}, {.07f, .16f, .38f}, {.08f, .27f, .17f}, {.44f, .30f, .07f}};
    const glm::vec2 side[] = {{0, 0}, {.11f, 0}, {.145f, .26f}, {.155f, .26f}, {.155f, .275f}, {.138f, .275f}, {.104f, .012f}, {0, .012f}};
    k.turned({Surface::Board, colours[size_t(hue) % 4]}, {x, y, z}, side, 16);
}
} // namespace

// Leaning on the wall. The front wheel is at the right.
FurnitureModel bicycle(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    static constexpr glm::vec3 paints[] = {{.032f, .032f, .036f}, {.04f, .12f, .09f}, {.06f, .13f, .25f}, {.24f, .045f, .04f}};
    const Stuff paint{Surface::Board, s.look == 2 ? glm::vec3(.30f, .30f, .31f) : paints[size_t(s.hue)]};
    const float r = s.look == 2 ? .30f : .34f, z = .27f, reach = std::min(s.w * .5f - r - .02f, .55f);
    s.body(.95f, [&](Bench& k) {
        k.solid({-reach - r, 0, .08f}, {reach + r, .95f, .44f});
        wheel(k, -reach, z, r);
        wheel(k, reach, z, r);
        const auto tube = [&](glm::vec2 a, glm::vec2 b, float thick, float side = 0) { k.rod(paint, {a.x, a.y, z + side}, {b.x, b.y, z + side}, thick, 7, true); };
        const glm::vec2 rear(-reach, r), hub(reach, r), pedals(-.06f, r - .04f), seat(-.2f, .80f), head(reach - .19f, .84f), neck(reach - .15f, .68f);
        tube(pedals, seat, .016f);
        tube(pedals, neck, .017f);
        if (s.look == 1) tube(pedals + glm::vec2(-.05f, .16f), neck + glm::vec2(-.01f, .06f), .015f); // To step through.
        else tube(seat - glm::vec2(-.01f, .05f), head - glm::vec2(0, .04f), .016f);
        tube(neck, head + glm::vec2(-.02f, .09f), .018f);
        for (const float side : {-.045f, .045f}) {
            tube(pedals, rear, .010f, side);
            tube(seat - glm::vec2(0, .06f), rear, .009f, side);
            tube(neck, hub, .011f, side);
        }
        // Saddle, handlebars, pedals and chain guard.
        k.rod(metal, {seat.x, seat.y, z}, {seat.x - .02f, .90f, z}, .013f, 6);
        k.pad({Surface::Cloth, {.05f, .035f, .025f}}, {seat.x - .17f, .89f, z - .085f}, {seat.x + .1f, .945f, z + .085f}, .026f);
        const float bar = head.x - .03f;
        k.rod(metal, {bar, .92f, z}, {bar - .01f, 1.0f, z}, .013f, 6);
        k.rod(metal, {bar - .01f, 1.0f, z - .2f}, {bar - .01f, 1.0f, z + .2f}, .012f, 6);
        for (const float side : {-1.f, 1.f}) {
            k.rod(metal, {bar - .01f, 1.0f, z + side * .2f}, {bar - .15f, .99f, z + side * .225f}, .012f, 6);
            k.rod(rubber, {bar - .07f, .995f, z + side * .212f}, {bar - .16f, .99f, z + side * .226f}, .017f, 7);
            k.rod(metal, {pedals.x, pedals.y, z + side * .06f}, {pedals.x + side * .12f, pedals.y - side * .11f, z + side * .07f}, .009f, 4);
            k.board(rubber, {pedals.x + side * .12f - .045f, pedals.y - side * .11f - .012f, z + side * .11f - .035f},
                    {pedals.x + side * .12f + .045f, pedals.y - side * .11f + .012f, z + side * .11f + .035f});
        }
        k.board(paint, {rear.x + .02f, r - .06f, z + .052f}, {pedals.x + .1f, r + .05f, z + .06f});
        for (const float x : {-reach, reach}) // Mudguards.
            for (int i = 0; i < 7; ++i) {
                const float a = .35f + .4f * float(i), b = a + .4f, out = r + .028f;
                k.rod(paint, {x + std::cos(a) * out, r + std::sin(a) * out, z}, {x + std::cos(b) * out, r + std::sin(b) * out, z}, .022f, 4, false);
            }
        if (s.look != 2) { // A rack to carry somebody on.
            for (const float side : {-.06f, 0.f, .06f}) k.rod(metal, {-reach - .2f, r + .39f, z + side}, {seat.x - .06f, r + .39f, z + side}, .007f, 4);
            for (const float side : {-.06f, .06f}) k.rod(metal, {rear.x, rear.y, z + side}, {rear.x - .06f, r + .39f, z + side}, .007f, 4);
        }
        if (s.look != 0) { // A basket.
            const glm::vec3 a(reach - .1f, .72f, z - .15f), b(std::min(reach + .16f, s.w * .5f), .94f, z + .15f);
            const Stuff wire = faded(metal, .8f);
            k.board(wire, a, {b.x, a.y + .006f, b.z});
            for (float y = a.y + .05f; y < b.y + .01f; y += .055f) {
                for (const float side : {a.z, b.z}) k.rod(wire, {a.x, y, side}, {b.x, y, side}, .004f, 4, false);
                for (const float x : {a.x, b.x}) k.rod(wire, {x, y, a.z}, {x, y, b.z}, .004f, 4, false);
            }
            for (int i = 0; i <= 5; ++i)
                for (const float side : {a.z, b.z}) {
                    const float x = glm::mix(a.x, b.x, float(i) / 5);
                    k.rod(wire, {x, a.y, side}, {x, b.y, side}, .004f, 4, false);
                }
        }
        k.rod(metal, {rear.x + .06f, r - .06f, z + .07f}, {rear.x + .02f, .005f, z + .17f}, .011f, 5); // Its stand.
    });
    return std::move(s.model);
}

FurnitureModel clutter(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float h = s.w * .5f, z = s.d * .5f, tall[] = {.72f, .44f, .4f};
    const int hue = s.hue;
    s.body(tall[s.look], [&](Bench& k) {
        k.solid({-h + .03f, 0, .02f}, {h - .03f, tall[s.look], s.d - .02f});
        switch (s.look) {
        case 0: // Cartons, one on another.
            box(k, -.19f, 0, z, {.48f, .38f, .36f}, 1);
            box(k, .24f, 0, z - .02f, {.36f, .3f, .32f}, .85f);
            box(k, -.21f + .03f * float(hue), .38f, z, {.4f, .34f, .3f}, hue % 2 ? 1.12f : .9f);
            if (hue > 1) box(k, .25f, .3f, z, {.27f, .2f, .24f}, 1.05f);
            break;
        case 1: // Sacks, and a carton with things in it.
            sack(k, -.17f, z, {.52f, .44f, .34f}, hue);
            box(k, .26f, 0, z, {.34f, .27f, .3f}, .95f);
            k.pad(fabric(hue), {.13f, .27f, z - .11f}, {.38f, .36f, z + .11f}, .04f);
            break;
        default: // Pails, bundled newspapers, a mop.
            pail(k, -.26f, 0, z, hue);
            pail(k, -.26f, .05f, z, hue + 1);
            for (int i = 0; i < 4 + hue % 2; ++i) {
                const float y = .085f * float(i), turn = i % 2 ? .012f : -.01f;
                k.board(faded(paper, .82f + .06f * float((i + hue) % 4)), {.04f + turn, y, z - .15f}, {.42f + turn, y + .083f, z + .13f});
            }
            k.rod(timber(1), {-.02f, .02f, .2f}, {-.05f, 1.25f, .03f}, .012f, 6);
            k.pad({Surface::Cloth, {.30f, .29f, .26f}}, {-.09f, 0, .1f}, {.03f, .07f, .32f}, .03f);
            break;
        }
    });
    return std::move(s.model);
}

} // namespace be::building::kit
