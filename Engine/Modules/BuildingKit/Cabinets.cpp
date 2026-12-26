#include "Modules/BuildingKit/Joinery.hpp"

#include <algorithm>
#include <cmath>

// Furniture that things are kept in.
namespace be::building::kit {
namespace {
using B = Builder;
constexpr float T = .018f; // A board.
Stuff faded(Stuff s, float by) { return {s.surface, s.tint * by}; }
const Stuff inner{Surface::Board, {.44f, .36f, .25f}}, plastic{Surface::Board, {.55f, .55f, .52f}}, tiles{Surface::Tile, {1, 1, 1}};

void parcel(Bench& k, glm::vec3 low, glm::vec3 high) { // Of cardboard, taped shut.
    k.board(carton, low, high);
    const float m = (low.z + high.z) * .5f;
    k.board({Surface::Board, {.42f, .34f, .22f}}, {low.x, high.y, m - .025f}, {high.x, high.y + .001f, m + .025f}, B::Top);
}
void books(Bench& k, float x0, float x1, float y, float z0, float z1, int seed) {
    static constexpr glm::vec3 spines[] = {{.40f, .37f, .30f}, {.24f, .11f, .09f}, {.12f, .17f, .24f}, {.30f, .28f, .24f}, {.15f, .20f, .13f}};
    float x = x0;
    for (int i = seed; x < x1 - .02f; ++i) {
        const float wide = std::min(k.level ? .16f : .022f + .011f * float((i * 7) % 4), x1 - x), tall = .19f + .013f * float((i * 5) % 5);
        k.board({Surface::Board, spines[size_t(i * 3 + i / 4) % 5]}, {x, y, z0}, {x + wide - .001f, y + tall, z1 - .012f * float(i % 3)},
                B::Front | B::Top | B::Left | B::Right);
        x += wide;
    }
}
} // namespace

FurnitureModel wardrobe(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 4, 4);
    const float w = s.w, d = s.d, h = w * .5f;
    s.model.holds = true;
    const auto onTop = [&](Bench& k, float y) { // What no longer fitted inside.
        if (s.hue == 1) parcel(k, {-h + .08f, y, .1f}, {-h + .56f, y + .3f, .46f});
        if (s.hue == 2) {
            k.pad(fabric(1), {-.2f, y, .06f}, {.46f, y + .22f, .5f}, .04f);
            k.board(dark, {.08f, y + .09f, .5f}, {.2f, y + .12f, .52f});
        }
    };
    switch (s.look) {
    case 0: { // Lacquered wood on feet, a mirror on one door and two drawers under them.
        const Stuff wood = timber(s.hue);
        const float top = 1.94f, low = .09f, sill = .36f;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d - T});
            k.legs(wood, {-h, 0, 0}, {h, low, d - T}, .05f);
            k.carcass(wood, {-h, low, 0}, {h, top - .03f, d - T}, T);
            k.board(wood, {-h - .012f, top - .03f, 0}, {h + .012f, top, d + .012f});
            k.board(wood, {-h + T, sill - T, .01f}, {h - T, sill, d - T});
            k.board(faded(wood, .8f), {-h + T, 1.58f, .01f}, {h - T, 1.58f + T, d - .06f});
            k.board(wood, {-T * .5f, low + T, .01f}, {T * .5f, sill - T, d - T});
            k.rod(iron, {-h + T, 1.5f, d * .5f}, {h - T, 1.5f, d * .5f}, .012f);
            onTop(k, top);
        });
        for (const float x : {-h, 0.f}) s.drawer(x, low, d, h, sill - low - T * .5f, d - .06f, wood);
        s.door(-h, sill, d, h, top - .03f - sill, Front::Mirror, wood);
        s.door(0, sill, d, h, top - .03f - sill, Front::Panelled, wood, true);
        break;
    }
    case 1: { // Laminated board from the furniture street: three plain doors.
        const Stuff board = panelling(s.hue);
        const float top = 2.08f, low = .07f, split = h - w / 3;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d - T});
            k.board(faded(board, .7f), {-h + .01f, 0, .02f}, {h - .01f, low, d - .05f});
            k.carcass(board, {-h, low, 0}, {h, top, d - T}, T);
            k.board(inner, {split - T, low + T, .01f}, {split, top - T, d - T - .01f});
            k.board(inner, {-h + T, 1.72f, .01f}, {split - T, 1.72f + T, d - .05f});
            for (const float y : {.5f, .92f, 1.34f, 1.72f}) k.board(inner, {split, y, .01f}, {h - T, y + T, d - .05f});
            k.rod(metal, {-h + T, 1.62f, d * .5f}, {split - T, 1.62f, d * .5f}, .012f);
            onTop(k, top);
        });
        s.doors(-h, low, d, w * 2 / 3, top - low, 2, Front::Flat, board);
        s.door(split, low, d, w / 3, top - low, Front::Flat, board, true);
        break;
    }
    case 2: { // Two doors that slide past each other in an aluminium track.
        const Stuff board = panelling(s.hue + 1);
        const float top = 2.02f, low = .06f, wide = h, tall = top - low - 2 * T - .024f, by = w - 2 * T - wide;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d});
            k.board(faded(board, .7f), {-h, 0, .02f}, {h, low, d - .02f});
            k.carcass(board, {-h, low, 0}, {h, top, d}, T);
            k.board(inner, {-T * .5f, low + T, .01f}, {T * .5f, top - T, d - .08f});
            for (const float y : {.55f, 1.0f, 1.45f}) k.board(inner, {T * .5f, y, .01f}, {h - T, y + T, d - .09f});
            k.rod(metal, {-h + T, 1.7f, d * .45f}, {0, 1.7f, d * .45f}, .012f);
            for (const float y : {low + T, top - T - .012f}) k.board(metal, {-h + T, y, d - .06f}, {h - T, y + .012f, d - .004f});
            onTop(k, top);
        });
        s.sliding(-h + T, low + T + .012f, d - .034f, wide, tall, s.hue % 2 ? Front::Mirror : Front::Panelled, faded(board, 1.08f), by);
        s.sliding(h - T - wide, low + T + .012f, d - .008f, wide, tall, Front::Panelled, faded(board, 1.08f), -by);
        break;
    }
    default: { // Printed cloth over steel tubes, for people who move every year.
        const Stuff cloth = fabric(s.hue);
        const float top = 1.66f, r = .012f;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d - .04f});
            for (const float x : {-h + .02f, h - .02f})
                for (const float z : {.02f, d - .04f}) k.rod(metal, {x, 0, z}, {x, top - .02f, z}, r);
            for (const float y : {.12f, .8f, 1.46f})
                for (const float z : {.02f, d - .04f}) k.rod(metal, {-h + .02f, y, z}, {h - .02f, y, z}, r * .8f);
            k.pad(cloth, {-h, top - .03f, 0}, {h, top, d - .02f}, .014f);
            for (const float side : {-1.f, 1.f})
                k.board(cloth, {side < 0 ? -h : h - .006f, .06f, .004f}, {side < 0 ? -h + .006f : h, top - .02f, d - .02f});
            k.board(faded(cloth, .85f), {-h, .06f, 0}, {h, top - .02f, .004f});
            for (const float y : {.12f, .8f}) k.board(faded(cloth, .8f), {-h + .01f, y + r, .01f}, {.05f, y + r + .004f, d - .05f});
        });
        s.doors(-h, .05f, d, w, top - .07f, 2, Front::Cloth, cloth);
    }
    }
    return std::move(s.model);
}

FurnitureModel shoeCabinet(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f;
    s.model.holds = true;
    if (s.look == 1) { // Low, with a seat for tying laces.
        const Stuff board = panelling(s.hue);
        const float top = .44f;
        s.body(top + .05f, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top + .05f, d - T});
            k.carcass(board, {-h, .04f, 0}, {h, top, d - T}, T);
            k.board(faded(board, .7f), {-h + .01f, 0, .02f}, {h - .01f, .04f, d - .05f});
            k.board(inner, {-h + T, .23f, .01f}, {h - T, .23f + T, d - .05f});
            k.pad(fabric(s.hue + 2), {-h + .01f, top, .01f}, {h - .01f, top + .05f, d - .01f}, .022f);
        });
        s.doors(-h, .05f, d, w, top - .055f, 2, Front::Flat, board);
        return std::move(s.model);
    }
    const bool old = s.look == 0;
    const Stuff board = old ? timber(s.hue) : panelling(s.hue);
    const float top = old ? 1.02f : 1.16f, low = .08f, high = old ? top - .025f : top - .2f;
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d - T});
        if (old) k.legs(board, {-h, 0, 0}, {h, low, d - T}, .04f);
        else k.board(faded(board, .7f), {-h + .01f, 0, .02f}, {h - .01f, low, d - .05f});
        k.carcass(board, {-h, low, 0}, {h, top - .02f, d - T}, T);
        k.board(board, {-h - .01f, top - .025f, 0}, {h + .01f, top, d + .01f});
        for (float y = low + .2f; y < high - .1f; y += .2f) k.board(inner, {-h + T, y, .01f}, {h - T, y + T, d - .05f});
        if (!old) k.board(board, {-h + T, high - T, .01f}, {h - T, high, d - T});
        // On it a tray for keys, and a pair of shoes that never went back in.
        k.board(plastic, {-h + .1f, top, .1f}, {-h + .32f, top + .03f, .26f});
        if (s.hue % 2)
            for (const float x : {.1f, .21f}) {
                k.pad(fabric(1), {x, top, .06f}, {x + .09f, top + .05f, .31f}, .02f);
                k.pad(fabric(1), {x, top + .03f, .06f}, {x + .09f, top + .095f, .18f}, .025f);
            }
    });
    s.doors(-h, low, d, w, high - low, 2, old ? Front::Louvred : Front::Flat, board);
    if (!old)
        for (const float x : {-h, 0.f}) s.drawer(x, high + .004f, d, h, top - .03f - high, d - .06f, board);
    return std::move(s.model);
}

FurnitureModel fridge(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float h = std::min(s.w * .5f - .02f, .29f), d = s.d - .06f, foot = .05f;
    s.model.holds = true;
    const float top = s.look == 0 ? 1.46f : s.look == 1 ? 1.2f : 1.72f;
    // Where one compartment ends and the next begins, from below.
    const std::vector<float> at = s.look == 0 ? std::vector{foot, .96f, top} : s.look == 1 ? std::vector{foot, .92f, top} : std::vector{foot, .42f, .74f, top};
    const Stuff paint = enamel(s.look == 2 ? 2 : s.look == 1 ? s.hue % 2 * 3 : s.hue);
    const float front = d - .055f;
    s.body(top, [&](Bench& k) {
        const float t = .035f, end = front - .01f;
        k.solid({-h, 0, .02f}, {h, top, d});
        for (const float side : {-1.f, 1.f}) k.pad(paint, {side < 0 ? -h : h - t, foot, .02f}, {side < 0 ? -h + t : h, top, end}, .01f);
        k.board(paint, {-h + t, foot, .02f}, {h - t, top - .005f, .05f}, B::Back | B::Top);
        k.board(plastic, {-h + t, foot, .05f}, {h - t, top - t, .06f}, B::Front);
        k.board(iron, {-h + .02f, .01f, .05f}, {h - .02f, foot, front - .03f});
        for (size_t i = 0; i < at.size(); ++i) {
            const bool last = i + 1 == at.size();
            const float y = last ? top - t : at[i], high = last ? top : at[i] + (i ? t : .02f);
            k.board(last ? paint : plastic, {-h + t, y, .05f}, {h - t, high, end}, B::Top | B::Bottom | B::Front);
            if (last || (s.look == 2 && i < 2)) continue;
            for (float r = high + .24f; r + .1f < at[i + 1]; r += .24f) k.board(metal, {-h + t, r, .06f}, {h - t, r + .006f, front - .09f});
        }
        // The lining of its sides.
        k.board(plastic, {-h + t, foot, .06f}, {-h + t + .002f, top - t, end}, B::Right);
        k.board(plastic, {h - t - .002f, foot, .06f}, {h - t, top - t, end}, B::Left);
        // A cover against the dust and whatever ended up on it.
        if (s.hue != 2) {
            k.board(fabric(s.hue + 2), {-h + .02f, top, .08f}, {h - .02f, top + .004f, end});
            if (s.look < 2) parcel(k, {-.18f, top + .004f, .12f}, {.12f, top + .18f, .36f});
        }
    });
    for (size_t i = 0; i + 1 < at.size(); ++i) {
        const float tall = at[i + 1] - at[i];
        if (s.look == 2 && i < 2) s.drawer(-h, at[i], d, 2 * h, tall, d - .16f, paint);
        else s.door(-h, at[i], front, 2 * h, tall, Front::Fridge, paint, s.hue != 3);
    }
    return std::move(s.model);
}

// The stove and the sink: units of one kitchen, alike in height.
FurnitureModel kitchenUnit(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const bool stove = m.type == FurnitureType::Stove;
    const float w = s.w, d = s.d, h = w * .5f, top = .8f, high = top - .05f;
    s.model.holds = true;
    const bool masonry = s.look == 0, hung = !m.window;
    const Stuff board = panelling(s.hue), shell = masonry ? tiles : s.look == 1 ? board : metal, slab = s.look == 1 ? metal : tiles;
    const Stuff wall = masonry ? board : shell; // The cupboard over the sink.
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d - T});
        if (masonry) { // Laid in brick and tiled, open below.
            for (const float x : {-h, h - .07f}) k.board(tiles, {x, 0, 0}, {x + .07f, high, d - .03f});
            k.board(faded(tiles, .8f), {-h + .07f, .002f, 0}, {h - .07f, high, .004f}, B::Front);
        } else {
            k.board(faded(shell, .6f), {-h, 0, .02f}, {h, .08f, d - .06f});
            k.carcass(shell, {-h, .08f, 0}, {h, high, d - T}, T, false);
            k.board(inner, {-h + T, .4f, .01f}, {h - T, .4f + T, d - .12f});
        }
        if (stove) {
            k.board(slab, {-h, high, 0}, {h, top, d});
            // A gas hob with two burners.
            k.board(faded(metal, .85f), {-.35f, top, .14f}, {.35f, top + .06f, d - .06f});
            for (const float x : {-.18f, .18f}) {
                const glm::vec3 at(x, top + .06f, .34f);
                const glm::vec2 ring[] = {{.075f, 0}, {.075f, .012f}, {.045f, .024f}, {0, .024f}};
                k.turned(iron, at, ring, 12);
                for (int leg = 0; leg < 4 && !k.level; ++leg) {
                    const float a = .785f + 1.571f * float(leg);
                    const glm::vec3 way(std::cos(a), 0, std::sin(a)), up(0, .03f, 0);
                    k.b.tint = glm::vec3(1);
                    k.b.bar(Surface::Railing, at + up + way * .05f, at + up + way * .12f, .008f, .012f);
                    k.rod(iron, at + way * .118f, at + up + way * .118f, .005f, 4, false);
                }
                k.rod(dark, {x, top + .032f, d - .06f}, {x, top + .032f, d - .035f}, .018f, 10);
            }
            if (s.hue != 1) { // The wok never leaves it.
                const glm::vec2 wok[] = {{0, 0}, {.09f, .012f}, {.15f, .05f}, {.185f, .105f}, {.18f, .105f}, {.145f, .055f}, {.088f, .018f}, {0, .006f}};
                k.turned(iron, {-.18f, top + .092f, .34f}, wok, 18);
                k.rod(timber(2), {-.18f, top + .185f, .53f}, {-.18f, top + .215f, .68f}, .013f);
            }
            if (s.look != 1) { // The bottle that feeds it.
                const glm::vec2 bottle[] = {{.13f, 0}, {.15f, .03f}, {.15f, .36f}, {.125f, .43f}, {.05f, .47f}, {.05f, .5f}, {0, .5f}};
                k.turned({Surface::Appliance, {.62f, .60f, .55f}}, {.17f, masonry ? 0.f : .1f, .3f}, bottle, 14);
            }
            if (hung) { // The hood and its duct.
                const Stuff hood = masonry ? enamel(0) : metal;
                k.board(hood, {-.36f, 1.5f, .02f}, {.36f, 1.56f, .46f});
                k.board(faded(hood, .95f), {-.24f, 1.56f, .02f}, {.24f, 1.78f, .32f});
                // Bend the vent back into the wall. Hose collars hide the joints.
                k.rod(metal, {0, 1.78f, .14f}, {0, 2.16f, .14f}, .075f, 12, false);
                k.rod(metal, {0, 2.119f, .154f}, {0, 2.25f, .058f}, .076f, 12);
                k.rod(metal, {0, 2.225f, .106f}, {0, 2.225f, .002f}, .078f, 12);
                k.board(faded(hood,.61f), {-.119f,2.11f,0}, {.119f,2.34f,.023f});
                k.board(faded(hood,.29f), {-.358f,1.502f,.46f}, {.358f,1.549f,.463f},B::Front);
                if(!k.level){
                    for(float y:{1.81f,1.84f,2.086f,2.115f})
                        k.rod(faded(metal,.51f),{0,y,.14f},{0,y+.012f,.14f},.078f,12,false);
                    for(int i=0;i<5;++i){
                        const float x=-.081f+.038f*float(i);
                        k.board(i==4?Stuff{Surface::Board,{.31f,.043f,.021f}}:metal,
                                {x,1.515f,.463f},{x+.027f,1.537f,.468f});
                    }
                }
                k.board(dark, {-.3f, 1.498f, .08f}, {.3f, 1.5f, .42f}, B::Bottom);
                // The utensils hang off a narrow rail behind the burners.
                k.rod(iron,{-.30f,1.378f,.072f},{.3f,1.378f,.072f},.009f,8);
                for(float x:{-.276f,.276f})k.rod(metal,{x,1.378f,0},{x,1.378f,.072f},.013f);
                for(int i=0;i<3;++i){
                    const float x=-.166f+.15f*float(i),y=1.157f+.018f*float(i);
                    k.rod(timber(i),{x,1.38f,.084f},{x,y,.096f},.012f,7);
                    if(i==1)k.pad(metal,{x-.044f,y-.106f,.091f},{x+.044f,y,.101f},.004f);
                    else k.rod(faded(metal,.72f),{x,y-.042f,.08f},{x,y-.042f,.119f},.052f,14);
                }
            }
        } else {
            // A steel bowl let into the top, its tap, and the washing-up.
            const glm::vec2 a(-.27f, .12f), z(.13f, d - .1f);
            const float floor = top - .17f, rim = top + .003f, e = .002f, x = (a.x + z.x) * .5f;
            k.top(slab, {-h, high, 0}, {h, top, d}, a, z);
            k.board(metal, {a.x, floor, a.y}, {z.x, floor + e, z.y}, B::Top | B::Bottom);
            k.board(metal, {a.x - e, floor, a.y}, {a.x, rim, z.y});
            k.board(metal, {z.x, floor, a.y}, {z.x + e, rim, z.y});
            k.board(metal, {a.x, floor, a.y - e}, {z.x, rim, a.y});
            k.board(metal, {a.x, floor, z.y}, {z.x, rim, z.y + e});
            k.rod(metal, {x, top, .07f}, {x, top + .24f, .07f}, .011f);
            k.rod(metal, {x, top + .24f, .065f}, {x, top + .22f, .25f}, .010f);
            k.rod(metal, {x - .05f, top + .06f, .07f}, {x + .05f, top + .06f, .07f}, .009f);
            const glm::vec2 soap[] = {{.032f, 0}, {.034f, .1f}, {.03f, .15f}, {.012f, .17f}, {.012f, .2f}, {0, .2f}};
            k.turned({Surface::Board, s.hue % 2 ? glm::vec3(.16f, .34f, .17f) : glm::vec3(.50f, .42f, .12f)}, {z.x + .06f, top, .09f}, soap, 10);
            // A wire rack with bowls, upside down.
            for (int i = 0; i < 5; ++i) k.rod(metal, {.2f, top + .06f, .16f + .06f * float(i)}, {h - .02f, top + .06f, .16f + .06f * float(i)}, .003f, 4, false);
            for (const float at : {.2f, h - .02f}) {
                k.rod(metal, {at, top + .06f, .14f}, {at, top + .06f, .42f}, .004f, 4, false);
                for (const float back : {.15f, .41f}) k.rod(metal, {at, top, back}, {at, top + .06f, back}, .004f, 4, false);
            }
            const glm::vec2 bowl[] = {{.056f, 0}, {.06f, 0}, {.045f, .035f}, {.025f, .055f}, {0, .055f}};
            for (int i = 0; i < 3 + s.hue % 2; ++i) k.turned(china, {.29f, top + .064f + .016f * float(i), .28f}, bowl, 12);
            if (hung) {
                k.board(tiles, {-h, top, 0}, {h, 1.42f, .008f}, B::Front | B::Top | B::Left | B::Right);
                k.carcass(wall, {-h, 1.45f, 0}, {h, 2.05f, .32f - T}, T);
                k.board(inner, {-h + T, 1.74f, .01f}, {h - T, 1.74f + T, .28f});
            }
        }
    }, hung);
    if (masonry) {
        // A curtain on a wire hides the pots.
        const float x = -h + .07f, wide = (w - .14f) * .5f;
        s.sliding(x, .03f, d - .045f, wide, high - .05f, Front::Cloth, fabric(s.hue), wide * .84f);
        s.sliding(x + wide, .03f, d - .032f, wide, high - .05f, Front::Cloth, fabric(s.hue), -wide * .84f);
    } else {
        s.doors(-h, .08f, d, w, high - .085f, 2, s.look == 1 ? Front::Flat : Front::Glazed, shell);
    }
    if (hung && !stove) s.doors(-h, 1.45f, .32f, w, .6f, 2, s.look == 1 ? Front::Flat : Front::Glazed, wall);
    return std::move(s.model);
}

FurnitureModel tvStand(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f, middle = d * .5f;
    s.model.holds = true;
    const auto flat = [&](Bench& k, float y) {
        const Stuff black{Surface::Board, {.03f, .03f, .032f}};
        k.board(black, {-.13f, y, middle - .09f}, {.13f, y + .012f, middle + .09f});
        k.board(black, {-.03f, y + .012f, middle - .02f}, {.03f, y + .07f, middle});
        k.board(black, {-.47f, y + .06f, middle - .03f}, {.47f, y + .61f, middle + .012f});
        k.b.tint = glm::vec3(1);
        k.b.quad(Surface::Pane, {-.455f, y + .078f, middle + .013f}, {1, 0, 0}, {0, 1, 0}, .91f, .517f);
        k.board(faded(black, 1.4f), {.3f, y, middle + .06f}, {.52f, y + .035f, d - .06f}); // The box of the cable company.
    };
    if (s.look == 1) { // Wood, and the set they never threw away.
        const Stuff wood = timber(s.hue), grey{Surface::Board, {.085f, .085f, .09f}};
        const float top = .58f, row = top - .2f, third = w / 3;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d - T});
            k.legs(wood, {-h, 0, 0}, {h, .08f, d - T}, .05f);
            k.carcass(wood, {-h, .08f, 0}, {h, top - .02f, d - T}, T);
            k.board(wood, {-h - .01f, top - .025f, 0}, {h + .01f, top, d + .01f});
            k.board(wood, {-h + T, row, .01f}, {h - T, row + T, d - T});
            for (const float x : {-h + third, h - third}) k.board(wood, {x - T * .5f, .1f, .01f}, {x + T * .5f, top - .03f, d - T});
            k.pad(grey, {-.32f, top + .02f, d - .16f}, {.32f, top + .5f, d - .04f}, .02f);
            k.pad(grey, {-.25f, top + .02f, .05f}, {.25f, top + .43f, d - .15f}, .05f);
            k.b.tint = glm::vec3(1.6f);
            k.b.quad(Surface::Pane, {-.28f, top + .09f, d - .038f}, {1, 0, 0}, {0, 1, 0}, .47f, .36f);
            for (int i = 0; i < 4; ++i) k.board(metal, {.23f, top + .12f + .05f * float(i), d - .04f}, {.27f, top + .13f + .05f * float(i), d - .036f});
            k.board(fabric(s.hue + 1), {-.34f, top + .5f, .1f}, {.34f, top + .504f, d - .06f});
        });
        s.doors(-h, .08f, d, w, row - .085f, 3, Front::Panelled, wood);
        for (int i = 0; i < 3; ++i) s.drawer(-h + third * float(i), row, d, third, .17f, d - .07f, wood);
        return std::move(s.model);
    }
    if (s.look == 2) { // Black glass on steel, with one row of drawers.
        const float top = .48f;
        const Stuff wood = panelling(4);
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d - T});
            for (const float x : {-h + .04f, h - .04f})
                for (const float z : {.05f, d - .05f}) k.rod(metal, {x, 0, z}, {x, top - .01f, z}, .018f, 10);
            k.board(dark, {-h, top - .01f, 0}, {h, top, d});
            k.board(dark, {-h + .02f, .26f, .02f}, {h - .02f, .268f, d - .03f});
            k.carcass(wood, {-h + .06f, .06f, .02f}, {h - .06f, .24f, d - .05f}, T);
            k.board(wood, {-T * .5f, .07f, .03f}, {T * .5f, .23f, d - .05f});
            books(k, -h + .1f, -h + .35f, .268f, .1f, .26f, s.hue);
            flat(k, top);
        });
        for (const float x : {-h + .06f, 0.f}) s.drawer(x, .06f, d - .05f + T, h - .06f, .18f, d - .12f, wood);
        return std::move(s.model);
    }
    const Stuff board = panelling(s.hue);
    const float top = .46f, low = .05f, side = w * .3f;
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d - T});
        k.board(faded(board, .7f), {-h + .02f, 0, .02f}, {h - .02f, low, d - .06f});
        k.carcass(board, {-h, low, 0}, {h, top, d - T}, T);
        for (const float x : {-h + side, h - side}) k.board(board, {x - T * .5f, low + T, .01f}, {x + T * .5f, top - T, d - T});
        k.board(board, {-h + side, .26f, .01f}, {h - side, .26f + T, d - .04f});
        k.board({Surface::Board, {.05f, .05f, .055f}}, {-.2f, .26f + T, .08f}, {.18f, .33f, d - .08f}); // A disc player.
        flat(k, top);
    });
    s.door(-h, low, d, side, top - low, Front::Flat, board);
    s.door(h - side, low, d, side, top - low, Front::Flat, board, true);
    s.drawer(-h + side, low, d, w - 2 * side, .26f - low, d - .07f, board);
    return std::move(s.model);
}

FurnitureModel desk(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f, top = .75f, wide = w * .36f;
    s.model.holds = true;
    const Stuff board = s.look == 0 ? timber(s.hue) : panelling(s.hue);
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d});
        k.board(board, {-h, top - .025f, 0}, {h, top, d});
        if (s.look == 1) { // A board on steel legs with a drawer under it.
            for (const float x : {-h + .03f, h - .03f}) {
                for (const float z : {.04f, d - .04f}) k.rod(iron, {x, 0, z}, {x, top - .025f, z}, .014f);
                k.rod(iron, {x, .12f, .04f}, {x, .12f, d - .04f}, .01f);
            }
            k.carcass(board, {-.22f, top - .15f, .02f}, {h - .06f, top - .025f, d - .03f}, .012f);
        } else {
            k.carcass(board, {h - wide, .05f, .01f}, {h, top - .025f, d - T}, T);
            k.board(board, {-h, 0, .01f}, {-h + T, top - .025f, d - .02f});
            k.board(board, {-h + T, .35f, .01f}, {h - wide, top - .025f, .01f + T});
        }
        if (s.look == 2) { // The family computer.
            const Stuff black{Surface::Board, {.045f, .045f, .048f}};
            k.board(board, {h - wide + T, .5f, .02f}, {h - T, .5f + T, d - T});
            k.board(black, {-.3f, top, .1f}, {-.1f, top + .012f, .24f});
            k.board(black, {-.215f, top + .01f, .13f}, {-.185f, top + .13f, .15f});
            k.board(black, {-.44f, top + .1f, .15f}, {.04f, top + .4f, .185f});
            k.b.tint = glm::vec3(1);
            k.b.quad(Surface::Pane, {-.425f, top + .118f, .186f}, {1, 0, 0}, {0, 1, 0}, .45f, .265f);
            k.board(faded(black, 1.3f), {-.42f, top, .3f}, {0, top + .02f, .43f});
            k.board(faded(black, 2), {-h + .03f, .02f, .04f}, {-h + .2f, .42f, .42f});
        } else {
            books(k, h - .32f, h - .03f, top, .03f, .18f, s.hue * 3);
            const float x = -h + .16f;
            const glm::vec2 foot[] = {{.07f, 0}, {.07f, .015f}, {.012f, .025f}, {0, .025f}}, shade[] = {{.015f, .095f}, {.07f, 0}, {.075f, 0}, {.02f, .1f}, {0, .1f}};
            k.turned(enamel(s.hue), {x, top, .12f}, foot, 12);
            // Keep the arm at the same detail levels as the lamp shade.
            k.b.tint=metal.tint;
            k.b.rod(metal.surface, {x, top + .02f, .12f}, {x, top + .34f, .1f}, .008f, k.level?4:7, false);
            k.b.rod(metal.surface, {x, top + .34f, .1f}, {x, top + .4f, .26f}, .008f, k.level?4:7, false);
            k.turned(enamel(s.hue), {x, top + .31f, .26f}, shade, 14);
            // A plastic stool, pushed in under it.
            const Stuff red{Surface::Board, s.hue % 2 ? glm::vec3(.42f, .07f, .06f) : glm::vec3(.09f, .19f, .36f)};
            const float sx = -h + .3f, sz = d - .22f;
            k.pad(red, {sx - .15f, .43f, sz - .15f}, {sx + .15f, .46f, sz + .15f}, .012f);
            for (const float a : {-1.f, 1.f})
                for (const float b : {-1.f, 1.f}) k.rod(red, {sx + a * .16f, 0, sz + b * .16f}, {sx + a * .12f, .44f, sz + b * .12f}, .018f, 4, false);
        }
        k.board({Surface::Board, {.52f, .50f, .44f}}, {-.06f, top, .24f}, {.13f, top + .012f, .42f}); // An exercise book.
    });
    if (s.look == 0)
        for (int i = 0; i < 3; ++i) s.drawer(h - wide, .05f + .225f * float(i), d, wide, .222f, d - .06f, board);
    if (s.look == 1) s.drawer(-.21f, top - .14f, d - .02f, h + .14f, .105f, d - .09f, board);
    if (s.look == 2) {
        s.drawer(h - wide, .51f, d, wide, .21f, d - .06f, board);
        s.door(h - wide, .05f, d, wide, .455f, Front::Flat, board, true);
    }
    return std::move(s.model);
}

FurnitureModel shelf(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    // Goods in a shop, files at work, anything at home.
    if (m.room == RoomType::Shop) s.look = s.look % 2 * 2;
    else if (m.room == RoomType::Office) s.look = 3;
    const float w = s.w, d = s.d, h = w * .5f;
    s.model.holds = true;
    switch (s.look) {
    case 0: { // Slotted angles and steel boards, the kind every storeroom has.
        const float top = 1.8f, t = .003f, leg = .035f;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d});
            const Stuff frame{Surface::Appliance, s.hue % 2 ? glm::vec3(.62f, .66f, .68f) : glm::vec3(.40f, .52f, .60f)};
            for (const bool right : {false, true})
                for (const bool near : {false, true}) {
                    const float x = right ? h : -h, z = near ? d : 0;
                    k.board(frame, {right ? x - t : x, 0, near ? z - leg : z}, {right ? x : x + t, top, near ? z : z + leg});
                    k.board(frame, {right ? x - leg : x, 0, near ? z - t : z}, {right ? x : x + leg, top, near ? z : z + t});
                }
            for (const float y : {.12f, .66f, 1.2f, 1.74f}) k.board(frame, {-h + t, y, t}, {h - t, y + .035f, d - t});
            parcel(k, {-h + .06f, 1.775f, .04f}, {-h + .5f, 2.02f, d - .03f});
            if (s.hue > 1) parcel(k, {.1f, .155f, .03f}, {.5f, .43f, d - .04f});
        });
        break;
    }
    case 1: { // A bookcase with doors below.
        const Stuff wood = timber(s.hue);
        const float top = 1.86f, mid = .72f;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d - T});
            k.board(faded(wood, .8f), {-h + .01f, 0, .02f}, {h - .01f, .07f, d - .05f});
            k.carcass(wood, {-h, .07f, 0}, {h, top, d - T}, T);
            for (const float y : {mid - T, 1.09f, 1.46f}) k.board(wood, {-h + T, y, .01f}, {h - T, y + T, d - T - .005f});
            k.board(wood, {-h + T, .38f, .01f}, {h - T, .38f + T, d - .06f});
            books(k, -h + .03f, .12f, mid, .05f, .24f, s.hue);
            books(k, -.1f, h - .16f, 1.09f + T, .05f, .24f, s.hue + 5);
            books(k, .2f, h - .04f, 1.46f + T, .05f, .24f, s.hue + 9);
        });
        s.doors(-h, .07f, d, w, mid - .07f - T * .5f, 2, Front::Panelled, wood);
        break;
    }
    case 2: { // A shop's, with strips for the prices.
        const float top = 1.7f;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d});
            const Stuff white{Surface::Appliance, {.95f, .94f, .88f}}, strip{Surface::Board, s.hue % 2 ? glm::vec3(.42f, .1f, .08f) : glm::vec3(.5f, .42f, .13f)};
            k.board(white, {-h, 0, 0}, {h, top, .02f});
            for (const float x : {-h, h - .025f}) k.board(white, {x, 0, .02f}, {x + .025f, top, .05f});
            k.board(white, {-h, 0, .02f}, {h, .16f, d});
            for (const float y : {.52f, .88f, 1.24f, 1.58f}) {
                k.board(white, {-h, y, .02f}, {h, y + .012f, d - .06f});
                k.board(strip, {-h, y - .02f, d - .06f}, {h, y + .016f, d - .055f});
            }
        });
        break;
    }
    default: { // Files behind steel doors.
        const Stuff steel{Surface::Appliance, {.80f, .83f, .82f}};
        const float top = 1.8f, mid = .84f;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d - T});
            k.carcass(steel, {-h, .04f, 0}, {h, top, d - T}, .012f);
            for (const float y : {.44f, mid, 1.16f, 1.48f}) k.board(steel, {-h + .012f, y, .01f}, {h - .012f, y + .012f, d - .05f});
            books(k, -h + .03f, .1f, mid + .012f, .05f, .3f, s.hue);
            books(k, -.2f, h - .1f, 1.172f, .05f, .3f, s.hue + 4);
        });
        s.doors(-h, .04f, d, w, mid - .04f, 2, Front::Flat, steel);
        s.doors(-h, mid, d, w, top - mid, 2, Front::Glazed, steel);
    }
    }
    return std::move(s.model);
}

FurnitureModel counter(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f;
    s.model.holds = true;
    if (s.look == 0) { // The glass case where cigarettes and phone cards were sold.
        const float top = .95f, base = .3f, r = .022f, wide = h - r + .02f, by = w - 2 * r - wide;
        s.body(top, [&](Bench& k) {
            k.solid({-h, 0, 0}, {h, top, d});
            k.board(panelling(s.hue), {-h, 0, 0}, {h, base, d - .01f});
            for (const float x : {-h, h - r}) {
                for (const float z : {0.f, d - r}) k.board(metal, {x, base, z}, {x + r, top, z + r});
                k.board(metal, {x, top - r, r}, {x + r, top, d - r});
            }
            for (const float y : {base, top - r})
                for (const float z : {0.f, d - r}) k.board(metal, {-h + r, y, z}, {h - r, y + r, z + r});
            k.board(metal, {-h + r, .612f, d - .085f}, {h - r, .624f, d - .075f});
            k.b.tint = glm::vec3(1);
            k.b.quad(Surface::Glass, {-h, top + .003f, d}, {1, 0, 0}, {0, 0, -1}, w, d);
            k.b.quad(Surface::Glass, {-h + .003f, base, 0}, {0, 0, 1}, {0, 1, 0}, d, top - base);
            k.b.quad(Surface::Glass, {h - .003f, base, d}, {0, 0, -1}, {0, 1, 0}, d, top - base);
            k.b.quad(Surface::Glass, {-h + r, .62f, d - .08f}, {1, 0, 0}, {0, 0, -1}, w - 2 * r, d - .1f);
            parcel(k, {-h + .1f, base, .1f}, {-h + .42f, base + .2f, .34f});
        });
        s.sliding(-h + r, base + r, d - .026f, wide, top - base - 2 * r, Front::Glazed, metal, by);
        s.sliding(h - r - wide, base + r, d - .004f, wide, top - base - 2 * r, Front::Glazed, metal, -by);
        return std::move(s.model);
    }
    const Stuff board = s.look == 1 ? timber(s.hue) : panelling(s.hue), grey{Surface::Board, {.12f, .12f, .125f}};
    const float top = s.look == 1 ? .92f : 1.f, row = top - .2f, third = w / 3;
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d - T});
        k.board(faded(board, .7f), {-h + .01f, 0, .02f}, {h - .01f, .07f, d - .06f});
        k.carcass(board, {-h, .07f, 0}, {h, top - .025f, d - T}, T, false);
        k.board(s.look == 1 ? board : dark, {-h - .015f, top - .025f, 0}, {h + .015f, top, d + .015f});
        k.board(board, {-h + T, row, .01f}, {h - T, row + T, d - T});
        for (const float x : {-h + third, h - third}) k.board(board, {x - T * .5f, .09f, .01f}, {x + T * .5f, top - .03f, d - T});
        k.board(inner, {-h + T, .4f, .01f}, {h - T, .4f + T, d - .06f});
        // The till and a calculator.
        k.pad(grey, {-h + .12f, top, .08f}, {-h + .5f, top + .1f, .46f}, .012f);
        k.board(faded(grey, 1.6f), {-h + .2f, top + .1f, .1f}, {-h + .42f, top + .24f, .13f});
        k.board(faded(grey, .8f), {.05f, top, .3f}, {.17f, top + .018f, .46f});
    });
    for (int i = 0; i < 3; ++i) s.drawer(-h + third * float(i), row, d, third, top - .03f - row, d - .07f, board);
    s.doors(-h, .07f, d, w, row - .075f, 3, s.look == 1 ? Front::Panelled : Front::Flat, board);
    return std::move(s.model);
}

} // namespace be::building::kit
