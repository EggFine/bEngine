#include "Modules/BuildingKit/Joinery.hpp"

#include <algorithm>
#include <cmath>

// Furniture of offices and their washrooms.
namespace be::building::kit {
namespace {
using B = Builder;
constexpr float T = .018f; // A board.
Stuff faded(Stuff s, float by) { return {s.surface, s.tint * by}; }
const Stuff black{Surface::Board, {.045f, .045f, .048f}}, white{Surface::Board, {.52f, .52f, .49f}};

void chair(Bench& k, float x, float z, float way, Stuff cloth) { // On a star of castors, its back away from the desk.
    k.pad(cloth, {x - .23f, .42f, z - .22f}, {x + .23f, .49f, z + .22f}, .03f);
    const float back = z + way * .22f;
    k.pad(cloth, {x - .21f, .58f, back - .025f}, {x + .21f, .98f, back + .025f}, .024f);
    k.board(black, {x - .025f, .44f, back - .01f}, {x + .025f, .62f, back + .012f});
    k.rod(black, {x, .1f, z}, {x, .42f, z}, .025f, 8, false);
    for (int i = 0; i < 5; ++i) {
        const float a = 1.2566f * float(i);
        k.rod(black, {x, .1f, z}, {x + std::cos(a) * .27f, .05f, z + std::sin(a) * .27f}, .016f, 4);
    }
}
} // namespace

FurnitureModel workstation(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f, top = .74f, wide = .4f;
    s.model.holds = true;
    const Stuff board = s.look == 2 ? timber(s.hue) : panelling(s.hue + 1), screen = fabric(s.hue + 1);
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d});
        k.board(board, {-h, top - .025f, 0}, {h, top, d});
        if (s.look == 1) k.legs(metal, {-h + .02f, 0, .03f}, {h - .02f, top - .025f, d - .03f}, .04f);
        else k.board(board, {-h, 0, .02f}, {-h + .025f, top - .025f, d - .03f}), k.board(board, {h - .025f, 0, .02f}, {h, top - .025f, d - .03f});
        k.board(faded(board, .9f), {-h + .03f, .3f, .03f}, {h - .03f, top - .025f, .03f + T});
        if (s.look != 2) { // A partition between the desks.
            k.board(screen, {-h, .3f, -.015f}, {h, 1.15f, .015f});
            k.board(metal, {-h, 1.15f, -.018f}, {h, 1.17f, .018f});
        }
        k.carcass(board, {h - wide - .03f, .06f, .08f}, {h - .03f, .62f, d - .06f}, T);
        // Screen, keyboard, papers, telephone.
        const float x = -.2f;
        k.board(black, {x - .11f, top, .12f}, {x + .11f, top + .012f, .28f});
        k.board(black, {x - .02f, top + .01f, .16f}, {x + .02f, top + .15f, .18f});
        k.board(black, {x - .27f, top + .12f, .18f}, {x + .27f, top + .45f, .21f});
        k.b.tint = glm::vec3(1);
        k.b.quad(Surface::Pane, {x - .255f, top + .135f, .211f}, {1, 0, 0}, {0, 1, 0}, .51f, .3f);
        k.board(faded(black, 1.4f), {x - .22f, top, .4f}, {x + .22f, top + .02f, .54f});
        k.board(white, {.28f, top, .3f}, {.5f, top + .03f + .02f * float(s.hue), .6f});
        k.board(faded(white, .8f), {.12f, top, .1f}, {.24f, top + .05f, .28f});
        chair(k, x, d - .12f, 1, s.look == 2 ? Stuff{Surface::Cloth, {.07f, .06f, .055f}} : screen);
    });
    for (int i = 0; i < 3; ++i) s.drawer(h - wide - .03f, .06f + .1866f * float(i), d - .06f + T, wide, .185f, d - .2f, board);
    return std::move(s.model);
}

FurnitureModel meetingTable(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f, top = .75f, in = .16f; // Room for the chairs' backs within its box.
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d});
        const Stuff board = s.look == 0 ? timber(s.hue) : s.look == 1 ? panelling(s.hue + 1) : dark;
        k.board(board, {-h, top - .035f, in}, {h, top, d - in});
        if (s.look == 2) k.legs(metal, {-h + .1f, 0, in + .08f}, {h - .1f, top - .035f, d - in - .08f}, .05f);
        else
            for (const float x : {-h * .55f, h * .55f}) {
                k.board(faded(board, .9f), {x - .03f, 0, in + .16f}, {x + .03f, top - .035f, d - in - .16f});
                k.board(faded(board, .8f), {x - .06f, 0, in + .1f}, {x + .06f, .04f, d - in - .1f});
            }
        if (s.look != 2) k.board(faded(board, .85f), {-h * .55f, .3f, d * .5f - .012f}, {h * .55f, top - .1f, d * .5f + .012f});
        const Stuff cloth = s.look == 0 ? Stuff{Surface::Cloth, {.07f, .06f, .055f}} : fabric(s.hue + 1);
        const int each = std::max(1, int(w / .75f));
        for (int i = 0; i < each; ++i) {
            const float x = -h + w * (float(i) + .5f) / float(each);
            if ((i + s.hue) % 4) chair(k, x, .24f, -1, cloth);
            chair(k, x, d - .24f, 1, cloth);
        }
        k.board(white, {-.3f, top, d * .5f - .1f}, {-.09f, top + .008f, d * .5f + .2f});
    });
    return std::move(s.model);
}

// A cubicle: its walls, a pan inside and a door that opens outwards.
FurnitureModel stall(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f, top = 1.95f, low = .12f, t = .02f, door = .62f, z = d - .02f;
    const Stuff board = s.look == 0 ? panelling(s.hue) : s.look == 1 ? enamel(1) : panelling(3);
    s.body(0, [&](Bench& k) {
        // Solid along the walls only, so people can go in.
        k.solid({-h, 0, 0}, {-h + t, top, d});
        k.solid({h - t, 0, 0}, {h, top, d});
        k.board(board, {-h, low, 0}, {-h + t, top, d});
        k.board(board, {h - t, low, 0}, {h, top, d});
        for (const float x : {-1.f, 1.f}) {
            k.board(board, {x < 0 ? -h + t : door * .5f, low, z - t}, {x < 0 ? -door * .5f : h - t, top, z});
            k.board(metal, {x < 0 ? -h : h - .03f, 0, d - .05f}, {x < 0 ? -h + .03f : h, low, d - .02f});
        }
        k.board(metal, {-h, top, d - .04f}, {h, top + .03f, d - .01f});
        const Stuff tile{Surface::Tile, {.95f, .95f, .95f}};
        for (const float x : {-.125f, .095f}) k.pad(china, {x, 0, .2f}, {x + .03f, .015f, .72f}, .007f);
        k.pad(china, {-.125f, 0, .18f}, {.125f, .015f, .22f}, .007f);
        k.pad(china, {-.125f, 0, .7f}, {.125f, .06f, .735f}, .014f);
        k.board(dark, {-.095f, .001f, .22f}, {.095f, .003f, .7f}, B::Top);
        k.pad(white, {-.17f, .8f, .01f}, {.17f, 1.1f, .13f}, .02f);
        k.rod(white, {0, 0, .05f}, {0, .8f, .05f}, .018f, 8, false);
    });
    s.door(-door * .5f, low, z, door, top - low, Front::Flat, board, s.hue % 2 == 1);
    return std::move(s.model);
}

FurnitureModel urinal(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float d = std::min(s.d, .36f), h = .18f, low = s.look == 0 ? .05f : .5f, high = 1.08f;
    s.body(high, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, high, d});
        k.pad(china, {-h, low, .0f}, {h, high, .07f}, .03f);
        for (const float x : {-h, h - .05f}) k.pad(china, {x, low, .02f}, {x + .05f, high - .05f, d * .75f}, .024f);
        k.pad(china, {-h, low, .02f}, {h, low + .14f, d}, .045f);
        k.rod(metal, {0, high, .04f}, {0, high + .2f, .04f}, .012f, 8, false);
        k.pad(metal, {-.05f, high + .18f, .0f}, {.05f, high + .28f, .05f}, .01f);
        if (s.look == 2) k.board(faded(white, .9f), {s.w * .5f - .015f, .45f, 0}, {s.w * .5f, 1.35f, s.d}); // A screen to the next one.
    });
    return std::move(s.model);
}

} // namespace be::building::kit
