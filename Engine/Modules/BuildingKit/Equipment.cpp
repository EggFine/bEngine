#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>

// Things bolted to walls and standing on roofs: drying racks, rain pipes,
// signboards, stair heads, tanks and cooling towers.
namespace be::building::kit {
namespace {

const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
enum Kind : int32_t { LedgePiece = 80, RackPiece, PipePiece, SignPiece, HeadPiece, TankPiece, CoolingPiece };
inline constexpr uint32_t Upright = Builder::Left | Builder::Right | Builder::Front | Builder::Back;

} // namespace

uint32_t unit(Library& library, int32_t width, int32_t height, int32_t depth) {
    const float w = metres(width), h = metres(height), d = metres(depth);
    return library.shape({LedgePiece, width, height, depth}, [&](Builder& b) {
        // A concrete ledge with a screen of slats before the unit.
        b.stop({-w * .5f, -.02f, 0}, {w * .5f, h, d});
        b.solid = false;
        b.box(Surface::Concrete, {-w * .5f, -.02f, 0}, {w * .5f, .06f, d}, Builder::All & ~uint32_t(Builder::Back));
        for (int level = 0; level < 2; ++level) {
            if (level) {
                b.plainer(NearError);
                b.quad(Surface::Concrete, {-w * .5f, -.02f, d}, X, Y, w, .08f);
            } else {
                for (const float s : {-1.f, 1.f}) b.box(Surface::WindowFrame, {s * w * .5f - (s > 0 ? .03f : 0), .06f, d - .03f}, {s * w * .5f + (s < 0 ? .03f : 0), h, d});
            }
            // What shows between them is the unit, in shade.
            b.quad(Surface::Appliance, {-w * .5f + .05f, .08f, d - .09f}, X, Y, w - .1f, h - .1f);
            const int slats = std::max(2, int(std::lround(h / (.09f * float(1 << level)))));
            const float pitch = (h - .06f) / float(slats), high = pitch * .62f;
            for (int k = 0; k < slats; ++k) {
                const float y = .06f + float(k) * pitch;
                b.quad(Surface::WindowFrame, {-w * .5f, y, d - (level ? .01f : 0)}, X, Y, w, high);
                b.quad(Surface::WindowFrame, {w * .5f, y, d}, -Z, Y, d, high);
                b.quad(Surface::WindowFrame, {-w * .5f, y, 0}, Z, Y, d, high);
            }
        }
        // The slats in one sheet, and what shows between them in another.
        b.plainer(BarError);
        const float part = h * .38f;
        b.quad(Surface::Appliance, {-w * .5f, h - part, d}, X, Y, w, part);
        b.box(Surface::WindowFrame, {-w * .5f, 0, 0}, {w * .5f, h - part, d}, Builder::Left | Builder::Right | Builder::Front);
    });
}

uint32_t rack(Library& library, int32_t width, int32_t depth, int32_t height) {
    return library.shape({RackPiece, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth), h = metres(height);
        b.stop({-w, h - .05f, 0}, {w, h, d});
        b.solid = false;
        for (const float s : {-1.f, 1.f}) b.box(Surface::Grille, {s * (w - .1f) - .012f, h - .05f, 0}, {s * (w - .1f) + .012f, h - .02f, d});
        for (const float z : {.4f, .7f, .97f}) b.rod(Surface::Steel, {-w, h - .01f, d * z}, {w, h - .01f, d * z}, .013f, 5, true);
        // Only the poles, seen from the street or from below.
        b.plainer(NearError);
        for (const float z : {.4f, .7f, .97f}) b.box(Surface::Steel, {-w, h - .023f, d * z - .012f}, {w, h + .003f, d * z + .012f}, Builder::Front | Builder::Bottom);
        b.plainer(BarError);
        b.quad(Surface::Steel, {-w, h - .04f, d * .7f}, X, Y, w * 2, .05f);
    });
}

uint32_t pipe(Library& library, int32_t width, int32_t height) {
    return library.shape({PipePiece, width, height}, [&](Builder& b) {
        const float r = metres(width) * .5f, h = metres(height), z = metres(PipeGap) + r;
        b.solid = false;
        b.rod(Surface::Pipe, {0, 0, z}, {0, h, z}, r, 8);
        // A socket at the joint and a clip into the wall.
        b.rod(Surface::Pipe, {0, .3f, z}, {0, .42f, z}, r + .009f, 8, true);
        b.box(Surface::Grille, {-r - .012f, h * .62f, 0}, {r + .012f, h * .62f + .03f, z + r + .004f});
        b.plainer(NearError);
        b.rod(Surface::Pipe, {0, 0, z}, {0, h, z}, r * 1.06f, 4);
        b.plainer(BarError);
        b.quad(Surface::Pipe, {-r, 0, z}, X, Y, r * 2, h);
    });
}

uint32_t sign(Library& library, uint8_t kind, int32_t width, int32_t height, int32_t depth) {
    return library.shape({SignPiece, kind, width, height, depth}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), d = metres(depth), f = .04f;
        // The paint of each style, on a white board. By now all of it has faded.
        static constexpr glm::vec3 paints[style::Boards] = {{.82f, .15f, .10f}, {.10f, .25f, .55f}, {.13f, .38f, .24f}, {.95f, .88f, .70f}, {.90f, .58f, .12f}, {.30f, .20f, .14f}};
        const glm::vec3 paint = paints[kind % style::Boards];
        b.stop({-w, 0, 0}, {w, h, d});
        b.solid = false;
        b.tint = paint;
        b.box(Surface::Signboard, {-w + f, f, 0}, {w - f, h - f, d - .015f}, Builder::Front);
        const glm::vec3 edging=kind==style::Cream||kind==style::Yellow?glm::vec3(.241f,.068f,.043f):glm::vec3(.65f,.594f,.456f);
        const glm::vec3 enamel=paint*.41f+glm::vec3(.016f);
        for(int level=0;level<2;++level){
            if(level){
                b.plainer(NearError);
                b.tint=paint;
                b.quad(Surface::Signboard,{-w+f,f,d-.015f},X,Y,2*(w-f),h-2*f);
            }
            b.tint=enamel;
            b.box(Surface::Steel, {-w, 0, 0}, {w, f, d});
            b.box(Surface::Steel, {-w, h - f, 0}, {w, h, d});
            for (const float s : {-1.f, 1.f}) b.box(Surface::Steel, {s > 0 ? w - f : -w, f, 0}, {s > 0 ? w : -w + f, h - f, d}, Upright);
            if(level||w<.22f||h<.2f)continue;
            b.tint=edging;
            for(float y:{.054f,h-.068f})b.quad(Surface::Signboard,{-w+.06f,y,d-.013f},X,Y,2*w-.12f,.012f);
            for(float x:{-w+.06f,w-.071f})b.quad(Surface::Signboard,{x,.055f,d-.013f},X,Y,.011f,h-.116f);
            b.tint=enamel*.73f;
            b.box(Surface::Steel,{-w-.01f,h-.016f,-.004f},{w+.01f,h+.018f,d+.076f});
            for(float side:{-1.f,1.f}){
                const float x=side*(w-.14f);
                b.tint={.235f,.116f,.043f};
                b.stain({glm::vec3(x-.055f,h*.4f,d-.012f),{x+.047f,h*.71f,d-.012f},{x+.052f,h-f,d-.012f},{x-.055f,h-f,d-.012f}},
                        {0,.04f,.45f,.23f},X);
                b.tint={.067f,.072f,.058f};
                for(float y:{.02f,h-.024f})b.rod(Surface::Steel,{x,y,d},{x,y,d+.007f},.009f,6,true);
            }
        }
        b.plainer(FarError);
        b.tint=glm::vec3(1);
        b.box(Surface::WindowFrame, {-w, 0, 0}, {w, h, d}, Builder::Left | Builder::Right | Builder::Front);
        b.tint = paint;
        b.quad(Surface::Signboard, {-w + f, f, d + Lifted}, X, Y, 2 * (w - f), h - 2 * f);
    });
}

uint32_t head(Library& library, uint8_t kind, int32_t width, int32_t depth, int32_t height) {
    return library.shape({HeadPiece, kind, width, depth, height}, [&](Builder& b) {
        // Its door is in the middle of the +Z side. The box is centred here.
        // A large one carries the tank room, a smaller block on its roof.
        const float w = metres(width) * .5f, d = metres(depth) * .5f, slab = metres(SlabThickness), door = .9f, up = 2.f, over = .15f;
        const bool tiers = kind == style::Plant && width >= 5000 && height >= 5000;
        const float h = metres(height) * (tiers ? .58f : 1.f), wall = h - slab, high = metres(height);
        const std::array<Cut, 1> way{{{w - door * .5f, .15f, w + door * .5f, .15f + up}}};
        b.panel(Surface::Facade, Surface::Facade, 0, {-w, 0, d}, X, Y, w * 2, wall, way);
        b.box(Surface::Facade, {-w, 0, -d}, {w, wall, d}, Builder::Left | Builder::Right | Builder::Back);
        // The door stands back in the wall.
        const float in = .12f, x = door * .5f;
        b.quad(Surface::DoorSteel, {-x, .15f, d - in}, X, Y, door, up);
        b.quad(Surface::Facade, {-x, .15f, d}, -Z, Y, in, up);
        b.quad(Surface::Facade, {x, .15f, d - in}, Z, Y, in, up);
        b.quad(Surface::Facade, {-x, .15f + up, d - in}, X, Z, door, in);
        b.quad(Surface::Concrete, {-x, .15f, d}, X, -Z, door, in);
        // The roof slab hangs over a little.
        const auto lid = [&](float rx, float rz, float top) {
            b.box(Surface::Concrete, {-rx - over, top - slab, -rz - over}, {rx + over, top, rz + over}, Builder::All & ~uint32_t(Builder::Top));
            b.quad(Surface::Roof, {-rx - over, top, rz + over}, X, -Z, (rx + over) * 2, (rz + over) * 2);
        };
        const float tw = w * .62f, td = d * .74f;
        lid(w, d, h);
        if (tiers) b.box(Surface::Facade, {-tw, h, -td}, {tw, high - slab, td}, Upright), lid(tw, td, high);
        // Louvres high up, for the lift's machine or the stairwell.
        b.solid = false;
        const float vent = std::min(d * .9f, tiers ? 2.4f : .8f);
        for (const float s : {-1.f, 1.f})
            b.quad(Surface::Pane, {s * (w + .006f), wall - .75f, s * vent * .5f}, -Z * s, Y, vent, kind == style::Plant ? .6f : .4f);
        if (tiers) for (const float s : {-.62f, .62f}) b.quad(Surface::Pane, {s * w - .9f, 1.f, d + .006f}, X, Y, 1.8f, 1.2f);
        b.same(NearError);
        b.plainer(FarError);
        b.box(Surface::Facade, {-w, 0, -d}, {w, wall, d}, Upright);
        b.box(Surface::Concrete, {-w - over, wall, -d - over}, {w + over, h, d + over}, Upright);
        b.quad(Surface::Roof, {-w - over, h, d + over}, X, -Z, (w + over) * 2, (d + over) * 2);
        b.quad(Surface::DoorSteel, {-x, .15f, d + Lifted}, X, Y, door, up);
        if (tiers) b.box(Surface::Facade, {-tw, h, -td}, {tw, high, td}, Upright), b.quad(Surface::Roof, {-tw, high, td}, X, -Z, tw * 2, td * 2);
    });
}

uint32_t tank(Library& library, uint8_t kind, int32_t width, int32_t depth, int32_t height) {
    return library.shape({TankPiece, kind, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth) * .5f, h = metres(height);
        if (kind == style::Concrete) {
            // On stub walls, with a manhole and an overflow.
            const float foot = std::min(.6f, h * .25f);
            b.stop({-w, 0, -d}, {w, h, d});
            b.solid = false;
            for (const float s : {-1.f, 0.f, 1.f}) b.box(Surface::Concrete, {s * (w - .15f) - .12f, 0, -d + .1f}, {s * (w - .15f) + .12f, foot, d - .1f}, Upright);
            b.box(Surface::Facade, {-w, foot, -d}, {w, h - .12f, d});
            b.box(Surface::Concrete, {-w - .06f, h - .12f, -d - .06f}, {w + .06f, h, d + .06f});
            b.box(Surface::Concrete, {w - 1.f, h, -.35f}, {w - .3f, h + .15f, .35f}, Builder::All & ~uint32_t(Builder::Bottom));
            b.rod(Surface::Pipe, {-w + .4f, 0, d + .05f}, {-w + .4f, foot + .5f, d + .05f}, .04f, 6, true);
            b.same(NearError);
            b.plainer(FarError);
            b.box(Surface::Facade, {-w, foot * .5f, -d}, {w, h, d}, Upright);
            b.quad(Surface::Concrete, {-w, h, d}, X, -Z, w * 2, d * 2);
            return;
        }
        // A steel drum on a frame of angle iron.
        const float foot = kind == style::Upright ? .7f : .5f;
        const auto frame = [&] {
            for (const float s : {-1.f, 1.f})
                for (const float t : {-1.f, 1.f}) b.box(Surface::Grille, {s * (w - .05f) - .025f, 0, t * (d - .05f) - .025f}, {s * (w - .05f) + .025f, foot, t * (d - .05f) + .025f}, Upright);
            for (const float s : {-1.f, 1.f}) {
                b.box(Surface::Grille, {-w, foot - .05f, s * (d - .05f) - .025f}, {w, foot, s * (d - .05f) + .025f});
                b.box(Surface::Grille, {s * (w - .05f) - .025f, foot - .05f, -d}, {s * (w - .05f) + .025f, foot, d});
            }
        };
        const auto drum = [&](int sides) {
            if (kind == style::Upright) {
                const float r = std::min(w, d) - .06f, cone = .16f;
                b.rod(Surface::Steel, {0, foot, 0}, {0, h - cone, 0}, r, sides);
                // A low cone with its lid.
                for (int k = 0; k < sides; ++k) {
                    const auto at = [&](int i, float q, float y) {
                        const float t = (float(i) + .5f) * 6.2831853f / float(sides);
                        return glm::vec3(std::cos(t) * q, y, -std::sin(t) * q);
                    };
                    b.face(Surface::Steel, at(k, r, h - cone), at(k + 1, r, h - cone), at(k + 1, .2f, h), at(k, .2f, h), glm::normalize(at(k + 1, r, 0) - at(k, r, 0)));
                }
                b.rod(Surface::Steel, {0, h - .02f, 0}, {0, h, 0}, .2f, sides, true);
            } else {
                const float r = (h - foot) * .5f;
                b.rod(Surface::Steel, {-w + .05f, foot + r, 0}, {w - .05f, foot + r, 0}, r, sides, true);
            }
        };
        if (const float r = kind == style::Upright ? std::min(w, d) - .06f : (h - foot) * .5f; kind == style::Upright) b.stop({-r, foot, -r}, {r, h, r});
        else b.stop({-w + .05f, foot, -r}, {w - .05f, h, r});
        b.stop({-w, 0, -d}, {w, foot, d});
        b.solid = false;
        frame();
        drum(20);
        b.plainer(NearError);
        drum(10);
        b.box(Surface::Grille, {-w, foot - .05f, -d}, {w, foot, d});
        for (const float s : {-1.f, 1.f}) b.quad(Surface::Grille, {s * (w - .05f) - .025f, 0, d}, X, Y, .05f, foot);
        b.plainer(FarError);
        if (kind == style::Upright) {
            const float r = (std::min(w, d) - .06f) * .88f;
            b.box(Surface::Steel, {-r, foot, -r}, {r, h - .06f, r}, Upright | Builder::Top);
        } else b.box(Surface::Steel, {-w + .05f, foot, -(h - foot) * .44f}, {w - .05f, h, (h - foot) * .44f}, Upright | Builder::Top);
        b.quad(Surface::Grille, {-w, foot - .1f, d}, X, Y, w * 2, .1f);
    });
}

uint32_t coolingTower(Library& library, int32_t width, int32_t depth, int32_t height) {
    return library.shape({CoolingPiece, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth) * .5f, h = metres(height), foot = .3f, ring = .5f, r = std::min(w, d) * .78f;
        b.stop({-w, 0, -d}, {w, h - ring, d});
        b.stop({-r, h - ring, -r}, {r, h, r});
        b.solid = false;
        const auto shell = [&](int sides) {
            b.box(Surface::Appliance, {-w, foot, -d}, {w, h - ring, d});
            b.rod(Surface::Appliance, {0, h - ring, 0}, {0, h, 0}, r, sides, true);
        };
        for (const float s : {-1.f, 1.f})
            for (const float t : {-1.f, 1.f}) b.box(Surface::Concrete, {s * (w - .2f) - .15f, 0, t * (d - .2f) - .15f}, {s * (w - .2f) + .15f, foot, t * (d - .2f) + .15f}, Upright);
        shell(20);
        // Louvres on two sides, where the air goes in, and the fan's guard.
        const float low = foot + .35f, high = h - ring - .25f;
        const int slats = std::max(1, int((high - low) / .16f));
        for (const float s : {-1.f, 1.f})
            for (int k = 0; k < slats; ++k) {
                const float y = low + (high - low) * float(k) / float(slats);
                b.box(Surface::Grille, {s < 0 ? -w - .03f : w, y, -d + .1f}, {s < 0 ? -w : w + .03f, y + .09f, d - .1f});
            }
        for (const float s : {-.6f, -.2f, .2f, .6f}) {
            const float reach = std::sqrt(1 - s * s) * r;
            b.box(Surface::Grille, {s * r - .015f, h, -reach}, {s * r + .015f, h + .02f, reach});
        }
        b.plainer(NearError);
        shell(10);
        for (const float s : {-1.f, 1.f}) b.quad(Surface::Grille, {s * (w + .02f), low, s < 0 ? -d + .1f : d - .1f}, {0, 0, -s}, {0, 1, 0}, 2 * d - .2f, (high - low) * .56f);
        b.plainer(FarError);
        b.box(Surface::Appliance, {-w, foot * .5f, -d}, {w, h - ring, d}, Upright | Builder::Top);
        b.box(Surface::Appliance, {-r * .88f, h - ring, -r * .88f}, {r * .88f, h, r * .88f}, Upright);
        for (const float s : {-1.f, 1.f}) b.quad(Surface::Grille, {s * (w + Lifted), low, s < 0 ? -d + .1f : d - .1f}, {0, 0, -s}, {0, 1, 0}, 2 * d - .2f, (high - low) * .56f);
    });
}

} // namespace be::building::kit
