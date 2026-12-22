#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>

// Things bolted to walls and standing on roofs: outdoor units, drying racks,
// rain pipes, signboards, stair heads, water tanks and solar heaters.
namespace be::building::kit {
namespace {

const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
enum Kind : int32_t { UnitPiece = 80, LedgePiece, RackPiece, PipePiece, SignPiece, HeadPiece, TankPiece, SolarPiece, CoolingPiece };
inline constexpr float NearError = .045f, FarError = .11f;
inline constexpr uint32_t Upright = Builder::Left | Builder::Right | Builder::Front | Builder::Back;

// A flat round plate facing +Z.
void disc(Builder& b, Surface s, glm::vec3 centre, float radius, int sides) {
    const auto at = [&](int k) {
        const float t = (float(k) + .5f) * 6.2831853f / float(sides);
        return centre + X * (std::cos(t) * radius) + Y * (std::sin(t) * radius);
    };
    for (int k = 1; k + 1 < sides; k += 2) b.face(s, at(0), at(k), at(k + 1), at(std::min(k + 2, sides - 1)), X);
}

// The casing of an outdoor unit with its fan, standing `gap` off the wall.
void casing(Builder& b, float w, float h, float gap, float depth, int level) {
    const float z0 = gap, z1 = gap + depth, r = std::min(h * .42f, w * .3f), x = -w * .5f + w * .4f, y = h * .5f;
    b.box(Surface::Appliance, {-w * .5f, .03f, z0}, {w * .5f, h, z1});
    disc(b, Surface::Pane, {x, y, z1 + .003f}, r, level ? 6 : 14);
    if (level) return;
    // A guard of rings and spokes, a panel line and slots at the side.
    for (int k = 0; k < 7; ++k) {
        const float a = float(k) * 3.1415927f / 7.f;
        const glm::vec3 reach = X * (std::cos(a) * r) + Y * (std::sin(a) * r), c{x, y, z1 + .012f};
        b.face(Surface::Appliance, c - reach + glm::cross(Z, reach) * .02f, c - reach - glm::cross(Z, reach) * .02f, c + reach - glm::cross(Z, reach) * .02f,
               c + reach + glm::cross(Z, reach) * .02f, glm::normalize(reach));
    }
    disc(b, Surface::Appliance, {x, y, z1 + .014f}, r * .28f, 8);
    b.quad(Surface::Pane, {w * .27f, .06f, z1 + .002f}, X, Y, .006f, h - .09f);
    for (int k = 0; k < 5; ++k) b.quad(Surface::Pane, {w * .5f + .002f, .12f + float(k) * .06f, z1 - .05f}, -Z, Y, depth - .1f, .02f);
}

} // namespace

uint32_t unit(Library& library, uint8_t kind, int32_t width, int32_t height, int32_t depth) {
    const float w = metres(width), h = metres(height), d = metres(depth), gap = .09f;
    if (kind == style::Bracket)
        return library.shape({UnitPiece, width, height, depth}, [&](Builder& b) {
            b.solid = false;
            casing(b, w, h, gap, d - gap, 0);
            for (const float s : {-1.f, 1.f}) { // Angle irons under the feet, with a strut back to the wall.
                const float x = s * w * .32f;
                b.box(Surface::Grille, {x - .02f, 0, 0}, {x + .02f, .03f, d - .02f});
                b.box(Surface::Grille, {x - .02f, -.28f, 0}, {x + .02f, 0, .03f}, Upright | Builder::Bottom);
                b.bar(Surface::Grille, {x, -.25f, .015f}, {x, 0, d * .8f}, .025f, .025f);
            }
            // The wrapped pipes, up the wall and into it.
            b.rod(Surface::Pipe, {w * .5f + .05f, .12f, .03f}, {w * .5f + .05f, h + .12f, .03f}, .028f, 6, true);
            b.rod(Surface::Pipe, {w * .5f - .02f, .15f, gap + .06f}, {w * .5f + .05f, .13f, .03f}, .024f, 5);
            b.plainer(NearError);
            casing(b, w, h, gap, d - gap, 1);
            b.quad(Surface::Pipe, {w * .5f + .022f, .12f, .05f}, X, Y, .056f, h);
        });
    return library.shape({LedgePiece, width, height, depth}, [&](Builder& b) {
        // A concrete ledge with a screen of slats before the unit.
        b.solid = false;
        b.box(Surface::Concrete, {-w * .5f, -.02f, 0}, {w * .5f, .06f, d}, Builder::All & ~uint32_t(Builder::Back));
        for (int level = 0; level < 3; ++level) {
            if (level) {
                b.plainer(level == 1 ? NearError : FarError);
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
    });
}

uint32_t rack(Library& library, int32_t width, int32_t depth, int32_t height) {
    return library.shape({RackPiece, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth), h = metres(height);
        b.solid = false;
        for (const float s : {-1.f, 1.f}) b.box(Surface::Grille, {s * (w - .1f) - .012f, h - .05f, 0}, {s * (w - .1f) + .012f, h - .02f, d});
        for (const float z : {.4f, .7f, .97f}) b.rod(Surface::Steel, {-w, h - .01f, d * z}, {w, h - .01f, d * z}, .013f, 5, true);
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
    });
}

uint32_t sign(Library& library, int32_t width, int32_t height, int32_t depth) {
    return library.shape({SignPiece, width, height, depth}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), d = metres(depth), f = .04f;
        b.solid = false;
        b.box(Surface::Signboard, {-w + f, f, 0}, {w - f, h - f, d - .015f}, Builder::Front);
        b.box(Surface::WindowFrame, {-w, 0, 0}, {w, f, d});
        b.box(Surface::WindowFrame, {-w, h - f, 0}, {w, h, d});
        for (const float s : {-1.f, 1.f}) b.box(Surface::WindowFrame, {s > 0 ? w - f : -w, f, 0}, {s > 0 ? w : -w + f, h - f, d}, Upright);
    });
}

uint32_t head(Library& library, uint8_t kind, int32_t width, int32_t depth, int32_t height) {
    return library.shape({HeadPiece, kind, width, depth, height}, [&](Builder& b) {
        // Its door is in the middle of the +Z side. The box is centred here.
        const float w = metres(width) * .5f, d = metres(depth) * .5f, h = metres(height), slab = metres(SlabThickness), door = .9f, up = 2.f;
        const float wall = h - slab;
        const std::array<Cut, 1> way{{{w - door * .5f, .15f, w + door * .5f, .15f + up}}};
        b.panel(Surface::Facade, Surface::Facade, 0, {-w, 0, d}, X, Y, w * 2, wall, way);
        b.quad(Surface::Facade, {w, 0, -d}, -X, Y, w * 2, wall);
        b.quad(Surface::Facade, {w, 0, d}, -Z, Y, d * 2, wall);
        b.quad(Surface::Facade, {-w, 0, -d}, Z, Y, d * 2, wall);
        // The door stands back in the wall.
        const float in = .12f, x = door * .5f;
        b.quad(Surface::DoorSteel, {-x, .15f, d - in}, X, Y, door, up);
        b.quad(Surface::Facade, {-x, .15f, d}, -Z, Y, in, up);
        b.quad(Surface::Facade, {x, .15f, d - in}, Z, Y, in, up);
        b.quad(Surface::Facade, {-x, .15f + up, d - in}, X, Z, door, in);
        b.quad(Surface::Concrete, {-x, .15f, d}, X, -Z, door, in);
        // The roof slab hangs over a little.
        const float over = .15f;
        b.box(Surface::Concrete, {-w - over, wall, -d - over}, {w + over, h, d + over}, Builder::All & ~uint32_t(Builder::Top));
        b.quad(Surface::Roof, {-w - over, h, d + over}, X, -Z, (w + over) * 2, (d + over) * 2);
        // Louvres high up, for the lift's machine or the stairwell.
        b.solid = false;
        const float vent = std::min(d * .9f, .8f);
        for (const float s : {-1.f, 1.f})
            b.quad(Surface::Pane, {s * (w + .006f), wall - .75f, s * vent * .5f}, -Z * s, Y, vent, kind == style::Plant ? .6f : .4f);
    });
}

uint32_t tank(Library& library, uint8_t kind, int32_t width, int32_t depth, int32_t height) {
    return library.shape({TankPiece, kind, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth) * .5f, h = metres(height);
        if (kind == style::Concrete) {
            // On stub walls, with a manhole and an overflow.
            const float foot = std::min(.6f, h * .25f);
            for (const float s : {-1.f, 0.f, 1.f}) b.box(Surface::Concrete, {s * (w - .15f) - .12f, 0, -d + .1f}, {s * (w - .15f) + .12f, foot, d - .1f}, Upright);
            b.box(Surface::Facade, {-w, foot, -d}, {w, h - .12f, d});
            b.box(Surface::Concrete, {-w - .06f, h - .12f, -d - .06f}, {w + .06f, h, d + .06f});
            b.box(Surface::Concrete, {w - 1.f, h, -.35f}, {w - .3f, h + .15f, .35f}, Builder::All & ~uint32_t(Builder::Bottom));
            b.solid = false;
            b.rod(Surface::Pipe, {-w + .4f, 0, d + .05f}, {-w + .4f, foot + .5f, d + .05f}, .04f, 6, true);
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
        frame();
        drum(20);
        b.plainer(NearError);
        drum(10);
        b.box(Surface::Grille, {-w, foot - .05f, -d}, {w, foot, d});
        for (const float s : {-1.f, 1.f}) b.quad(Surface::Grille, {s * (w - .05f) - .025f, 0, d}, X, Y, .05f, foot);
    });
}

uint32_t solar(Library& library, int32_t width, int32_t depth, int32_t height) {
    return library.shape({SolarPiece, width, depth, height}, [&](Builder& b) {
        // Glass tubes sloping down towards +Z from a drum along the top. The box is centred here.
        const float w = metres(width) * .5f, d = metres(depth) * .5f, h = metres(height), r = .23f;
        const glm::vec3 top{0, h - 2 * r + .05f, -d + 2 * r}, foot{0, .18f, d - .05f}, down = glm::normalize(foot - top);
        const float run = glm::length(foot - top);
        const glm::vec3 out = glm::normalize(glm::cross(X, -down));
        b.solid = false;
        for (int level = 0; level < 2; ++level) {
            if (level) b.plainer(NearError);
            b.rod(Surface::Steel, {-w, h - r, -d + r}, {w, h - r, -d + r}, r, level ? 8 : 16, true);
            // A bright sheet lies behind the tubes and shows between them.
            b.quad(Surface::Appliance, foot - X * (w - .08f) - out * .05f, X, -down, w * 2 - .16f, run);
            const int tubes = level ? 6 : 18;
            const float pitch = (w * 2 - .2f) / float(tubes), size = pitch * .62f;
            for (int k = 0; k < tubes; ++k) {
                const glm::vec3 x = X * (-w + .1f + (float(k) + .5f) * pitch);
                if (level) b.quad(Surface::Collector, x - X * size * .5f + foot, X, -down, size, run);
                else b.rod(Surface::Collector, x + foot, x + top, size * .5f, 6);
            }
            if (level) continue;
            for (const float s : {-1.f, 1.f}) {
                const glm::vec3 x = X * s * (w - .06f);
                b.bar(Surface::Grille, x + foot - Y * .06f, x + top - Y * .06f, .03f, .03f);
                b.box(Surface::Grille, x + glm::vec3(-.015f, 0, -d + r - .015f), x + glm::vec3(.015f, h - 2 * r, -d + r + .015f), Upright);
                b.box(Surface::Grille, x + glm::vec3(-.015f, 0, -d + r), x + glm::vec3(.015f, .03f, d - .05f));
            }
        }
    });
}

uint32_t coolingTower(Library& library, int32_t width, int32_t depth, int32_t height) {
    return library.shape({CoolingPiece, width, depth, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth) * .5f, h = metres(height), foot = .3f, ring = .5f, r = std::min(w, d) * .78f;
        const auto shell = [&](int sides) {
            b.box(Surface::Appliance, {-w, foot, -d}, {w, h - ring, d});
            b.rod(Surface::Appliance, {0, h - ring, 0}, {0, h, 0}, r, sides, true);
        };
        for (const float s : {-1.f, 1.f})
            for (const float t : {-1.f, 1.f}) b.box(Surface::Concrete, {s * (w - .2f) - .15f, 0, t * (d - .2f) - .15f}, {s * (w - .2f) + .15f, foot, t * (d - .2f) + .15f}, Upright);
        shell(20);
        // Louvres on two sides, where the air goes in, and the fan's guard.
        b.solid = false;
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
        b.solid = true;
        b.plainer(NearError);
        shell(10);
        for (const float s : {-1.f, 1.f}) b.quad(Surface::Grille, {s * (w + .02f), low, s < 0 ? -d + .1f : d - .1f}, {0, 0, -s}, {0, 1, 0}, 2 * d - .2f, (high - low) * .56f);
    });
}

} // namespace be::building::kit
