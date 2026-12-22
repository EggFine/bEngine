#include "Core/Deterministic.hpp"
#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <optional>

// What closes windows and balconies: sashes, burglar bars, glazing, fronts
// and the sheets that keep the rain off. Every shape stands on the bottom of
// its box, in the middle of the edge at the wall: X along the wall, +Z outwards.
//
// Thin bars would vanish and flicker far away. The plainer level draws half as
// many twice as wide, and the last one gathers them into a single strip each
// way, so the wall behind keeps its share of the view.
namespace be::building::kit {
namespace {

const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
enum Kind : int32_t { SashPiece = 60, GrillePiece, CagePiece, EnclosurePiece, ApronPiece, AwningPiece, CanopyPiece, CrestPiece, SliderPiece };

inline constexpr uint32_t Upright = Builder::Left | Builder::Right | Builder::Front | Builder::Back;
inline constexpr uint32_t Level = Builder::Top | Builder::Bottom | Builder::Front | Builder::Back;

// Bars in the plane from `corner` along `right`, facing `out`.
struct Sheet {
    glm::vec3 corner, right, out;
    float width = 0, height = 0;
};
void bars(Builder& b, const Sheet& s, float pitch, float size, int level) {
    const float wide = size * float(1 << level);
    const int count = std::max(1, int(std::lround(s.width / (pitch * float(1 << level)))));
    for (int k = 0; k < count; ++k) {
        const glm::vec3 foot = s.corner + s.right * ((float(k) + .5f) * s.width / float(count) - wide * .5f);
        if (level) {
            b.quad(Surface::Grille, foot + s.out * size, s.right, Y, wide, s.height);
            continue;
        }
        const glm::vec3 a = foot, c = foot + s.right * wide + s.out * size + Y * s.height;
        b.box(Surface::Grille, glm::min(a, c), glm::max(a, c), Upright);
    }
    // Rails across the bars, at the edges and between.
    const int rails = std::max(2, int(std::lround(s.height / (.5f * float(1 << level)))) + 1);
    for (int k = 0; k < rails; ++k) {
        const float high = .03f, y = (s.height - high) * float(k) / float(rails - 1);
        const glm::vec3 a = s.corner + Y * y, c = a + s.right * s.width + s.out * (size + .006f) + Y * high;
        if (level) b.quad(Surface::Grille, a + s.out * (size + .006f), s.right, Y, s.width, high);
        else b.box(Surface::Grille, glm::min(a, c), glm::max(a, c));
    }
}

// The same from far away: all bars in one strip and all rails in another,
// clear of a window that lies on the face of its wall by then.
void strips(Builder& b, const Sheet& s, float pitch, float size) {
    const int count = std::max(1, int(std::lround(s.width / 1.8f)));
    const float wide = s.width * size / pitch / float(count), rails = .03f * float(std::max(2, int(std::lround(s.height / .5f)) + 1));
    const glm::vec3 corner = s.corner + s.out * .09f;
    for (int k = 0; k < count; ++k) b.quad(Surface::Grille, corner + s.right * ((float(k) + .5f) * s.width / float(count) - wide * .5f), s.right, Y, wide, s.height);
    b.quad(Surface::Grille, corner + Y * ((s.height - rails) * .5f) + s.out * .01f, s.right, Y, s.width, rails);
}

// Panes in a frame, from `corner` along `right`. Lights above `transom`, if there are any.
void glazing(Builder& b, const Sheet& s, int panes, float frame, float transom, std::optional<Surface> glass, int level) {
    const auto strip = [&](float x, float y, float w, float h, float lift) {
        const glm::vec3 a = s.corner + s.right * x + Y * y + s.out * -.025f, c = a + s.right * w + Y * h + s.out * (.05f + lift);
        if (level) b.quad(Surface::WindowFrame, s.corner + s.right * x + Y * y + s.out * .025f, s.right, Y, w, h);
        else b.box(Surface::WindowFrame, glm::min(a, c), glm::max(a, c));
    };
    if (level == 2) {
        // One pane as large as all of them before one sheet of frame.
        const float side = frame * float(panes + 1) * .5f, sill = frame * (transom > 0 ? 1.4f : 1.f);
        b.quad(Surface::WindowFrame, s.corner, s.right, Y, s.width, s.height);
        if (glass) b.quad(*glass, s.corner + s.right * side + Y * sill + s.out * .025f, s.right, Y, s.width - 2 * side, s.height - 2 * sill);
        return;
    }
    strip(0, 0, s.width, frame, 0);
    strip(0, s.height - frame, s.width, frame, 0);
    strip(0, frame, frame, s.height - 2 * frame, 0);
    strip(s.width - frame, frame, frame, s.height - 2 * frame, 0);
    if (transom > 0) strip(frame, transom, s.width - 2 * frame, frame * .8f, 0);
    for (int k = 1; k < panes; ++k) strip(s.width * float(k) / float(panes) - frame * .45f, frame, frame * .9f, s.height - 2 * frame, .004f);
    if (glass) b.quad(*glass, s.corner + s.right * frame + Y * frame, s.right, Y, s.width - 2 * frame, s.height - 2 * frame);
}

// The three free sides of a balcony, seen from outside.
std::array<Sheet, 3> sides(float w, float d, float h, float inset) {
    return {Sheet{{-w * .5f + inset, 0, d - inset}, X, Z, w - 2 * inset, h},
            Sheet{{w * .5f - inset, 0, d - inset}, -Z, X, d - inset, h},
            Sheet{{-w * .5f + inset, 0, 0}, Z, -X, d - inset, h}};
}

// From 0 to 1, always the same for the same two.
float shake(uint64_t seed, int k) { return float(det::Rng(det::child(seed, uint64_t(k))).below(1000)) / 999.f; }
} // namespace

// A window somebody can climb through keeps its shape in a shell, which fills
// it. Then its leaves stand open into the room, or the frame is empty but for
// some glass in the corners.
uint32_t sash(Library& library, uint8_t kind, Pane pane, int32_t width, int32_t height, int32_t wall, bool opaque) {
    if (pane == Pane::Barred) pane = Pane::Shut; // The bars are a piece of their own.
    return library.shape({SashPiece, kind, width, height, wall, opaque, int32_t(pane)}, [&](Builder& b) {
        const float w = metres(width), h = metres(height), t = metres(wall) * .5f;
        const Surface glass = opaque ? Surface::Pane : Surface::Glass;
        const bool casement = kind == style::Casement, fixed = kind == style::Curtain;
        // Steel casements are narrow, with small lights above; sliding panes are wide.
        const int panes = std::max(1, int(std::lround(float(width) / (casement ? 500.f : fixed ? 1300.f : 800.f))));
        const float frame = casement ? .035f : kind == style::Replaced ? .06f : .045f;
        // A glass front has a light to open at the height of a hand.
        const float transom = fixed ? std::min(1.1f, h * .5f) : h >= 1.2f && kind != style::Replaced ? h - .4f : 0;
        const Sheet s{{-w * .5f, 0, 0}, X, Z, w, h};
        b.solid = false;
        const auto close = [&](int level) {
            if (pane == Pane::Shut) return glazing(b, s, panes, frame, transom, glass, level);
            // The frame alone, with its lights above if they are left.
            glazing(b, s, 1, frame, transom, std::nullopt, level);
            if (opaque) b.quad(glass, s.corner + X * frame + Y * frame, X, Y, w - 2 * frame, h - 2 * frame);
            const float opening = (transom > 0 ? transom : h - frame) - frame, half = w * .5f - frame;
            if (pane == Pane::Open) {
                if (transom > 0 && !opaque) b.quad(glass, s.corner + X * frame + Y * (transom + frame * .8f), X, Y, w - 2 * frame, h - transom - frame * 1.8f);
                for (const float side : {-1.f, 1.f})
                    glazing(b, {{side * (half - .03f), frame, -.03f}, -Z, X * -side, half, opening}, 1, frame, 0, glass, level);
            } else if (!opaque && !level) {
                // Jagged ends along the frame.
                for (int k = 0; k < 2 * panes; ++k) {
                    const float x = -half + 2 * half * (float(k) + .3f) / float(2 * panes), size = .07f + .05f * float((k * 7 + width / 100) % 3);
                    b.quad(glass, {x, frame, 0}, X, glm::normalize(Y + X * (k % 2 ? .9f : -.7f)), size * .8f, size);
                    b.quad(glass, {x, h - frame - size, 0}, X, glm::normalize(Y + X * (k % 2 ? -.5f : .8f)), size * .6f, size);
                }
            }
        };
        close(0);
        if (casement && h >= 1.2f && pane == Pane::Shut) // The bar across each casement.
            b.box(Surface::WindowFrame, {-w * .5f + frame, transom * .5f, -.02f}, {w * .5f - frame, transom * .5f + .025f, .02f}, Level);
        // A sill that throws the rain clear of the wall, but not under a door.
        const auto sill = [&](uint32_t faces) { if (h < 2) b.box(Surface::Concrete, {-w * .5f - .06f, -.07f, t}, {w * .5f + .06f, 0, t + .06f}, faces); };
        sill(Builder::All & ~uint32_t(Builder::Back));
        b.solid = true;
        b.drawn = false;
        if (pane == Pane::Shut || opaque) b.box(Surface::Glass, {-w * .5f, 0, -.03f}, {w * .5f, h, .03f}, Builder::Front | Builder::Back);
        b.drawn = true;
        b.plainer(NearError);
        close(1);
        sill(Builder::Front | Builder::Top);
        // The wall has lost its hole by then, so the window lies on its face.
        b.plainer(FarError);
        glazing(b, {s.corner + Z * (t + Lifted), X, Z, w, h}, panes, frame, transom, glass, 2);
    });
}

uint32_t slider(Library& library, int32_t width, int32_t height, int32_t wall, bool hand, bool opaque) {
    return library.shape({SliderPiece, width, height, wall, hand, opaque}, [&](Builder& b) {
        const float half = metres(width) * .5f - metres(Lining), h = metres(height) - metres(Lining), t = metres(wall) * .5f, over = .04f, track = .03f;
        const Surface glass = opaque ? Surface::Pane : Surface::Glass;
        const float x = hand ? -half : -over;
        b.drawn = false;
        b.box(Surface::Glass, {x, 0, -track - .025f}, {x + half + over, h, track + .025f}, Builder::Front | Builder::Back | Builder::Left | Builder::Right);
        b.drawn = true;
        b.solid = false;
        for (int level = 0; level < 2; ++level) {
            if (level) b.plainer(NearError);
            for (const float z : {track, -track}) glazing(b, {{x, .01f, z}, X, Z, half + over, h - .01f}, 1, .06f, 0, glass, level);
        }
        b.plainer(FarError);
        glazing(b, {{x, 0, t + Lifted + .01f}, X, Z, half + over, h}, 1, .06f, 0, glass, 2);
    });
}

uint32_t grille(Library& library, uint8_t kind, int32_t width, int32_t height, int32_t depth) {
    if (kind == style::Flat)
        return library.shape({GrillePiece, width, height}, [&](Builder& b) {
            const Sheet s{{-metres(width) * .5f, 0, .02f}, X, Z, metres(width), metres(height)};
            b.solid = false;
            bars(b, s, .11f, .014f, 0);
            b.plainer(NearError);
            bars(b, s, .11f, .014f, 1);
            b.plainer(BarError);
            strips(b, s, .11f, .014f);
        });
    return library.shape({CagePiece, width, height, depth}, [&](Builder& b) {
        const float w = metres(width), h = metres(height), d = metres(depth);
        b.stop({-w * .5f, 0, 0}, {w * .5f, h, d});
        b.solid = false;
        for (int level = 0; level < 2; ++level) {
            if (level) b.plainer(NearError);
            for (const Sheet& s : sides(w, d, h, .02f)) bars(b, s, .11f, .014f, level);
            // A floor of slats for flower pots, and a sheet that keeps the rain off.
            const int slats = level == 0 ? 6 : 3;
            const float wide = d * .6f / float(slats);
            for (int k = 0; k < slats; ++k) {
                const float z = (float(k) + .5f) * d / float(slats);
                if (level) b.quad(Surface::Grille, {-w * .5f, .02f, z - wide * .5f}, X, Z, w, wide);
                else b.box(Surface::Grille, {-w * .5f, 0, z - wide * .5f}, {w * .5f, .02f, z + wide * .5f});
            }
            b.quad(Surface::Awning, {-w * .5f, h + .01f, d}, X, glm::normalize(glm::vec3(0, .05f, -d)), w, d);
            b.quad(Surface::Awning, {-w * .5f, h, 0}, X, Z, w, d);
            b.quad(Surface::Awning, {-w * .5f, h, d}, X, Y, w, .01f);
        }
        b.plainer(BarError);
        strips(b, sides(w, d - .1f, h, .02f)[0], .11f, .014f);
        b.quad(Surface::Grille, {-w * .5f, .02f, d * .2f}, X, Z, w, d * .6f);
        b.quad(Surface::Awning, {-w * .5f, h + .01f, d}, X, -Z, w, d);
        b.quad(Surface::Awning, {-w * .5f, h, 0}, X, Z, w, d);
    });
}

uint32_t enclosure(Library& library, uint8_t kind, int32_t width, int32_t depth, int32_t height, bool opaque) {
    return library.shape({EnclosurePiece, kind, width, depth, height, opaque}, [&](Builder& b) {
        const float w = metres(width), d = metres(depth), h = metres(height);
        const Surface glass = opaque ? Surface::Pane : Surface::Glass;
        b.solid = false;
        for (int level = 0; level < 3; ++level) {
            if (level) b.plainer(level == 1 ? NearError : FarError);
            for (const Sheet& s : sides(w, d, h, .04f)) {
                if (level == 2 && s.right.x == 0) { // Its ends are glass alone, or nothing.
                    if (kind != style::Barred) b.quad(glass, s.corner, s.right, Y, s.width, s.height);
                } else if (kind == style::Barred && level == 2) strips(b, {s.corner - s.out * .1f, s.right, s.out, s.width, s.height}, .12f, .014f);
                else if (kind == style::Barred) bars(b, s, .12f, .014f, level);
                else glazing(b, s, std::max(1, int(std::lround(s.width / .75f))), .05f, s.height > 1.3f ? s.height - .4f : 0, glass, level);
            }
            if (level) continue;
            b.solid = true, b.drawn = false;
            for (const Sheet& s : sides(w, d, h, .04f)) b.quad(Surface::Glass, s.corner, s.right, Y, s.width, s.height);
            b.solid = false, b.drawn = true;
        }
    });
}

uint32_t apron(Library& library, uint8_t kind, int32_t width, int32_t depth, int32_t height, bool opaque) {
    return library.shape({ApronPiece, kind, width, depth, height, opaque}, [&](Builder& b) {
        const float h = metres(height), slab = metres(SlabThickness);
        if (kind == style::Glass) {
            const float w = metres(width) * .5f, d = metres(depth);
            // Panes between posts under a rail, standing on the slab.
            const Surface glass = opaque ? Surface::Pane : Surface::Glass;
            for (int level = 0; level < 3; ++level) {
                b.solid = level == 0;
                if (level) b.plainer(level == 1 ? NearError : FarError);
                for (Sheet s : sides(w * 2, d, h, .05f)) {
                    s.corner.y += slab;
                    const float up = h - slab;
                    b.quad(glass, s.corner + Y * .06f, s.right, Y, s.width, up - .1f);
                    if (level == 0) b.quad(glass, s.corner + s.right * s.width + Y * .06f, -s.right, Y, s.width, up - .1f);
                    if (level == 2) {
                        b.quad(Surface::Railing, s.corner + Y * (up - .1f) + s.out * .025f, s.right, Y, s.width, .1f);
                        continue;
                    }
                    const glm::vec3 rail = s.corner + Y * (up - .05f) - s.out * .025f, end = rail + s.right * s.width + s.out * .05f + Y * .05f;
                    b.box(Surface::Railing, glm::min(rail, end), glm::max(rail, end));
                    const int posts = std::max(1, int(std::lround(s.width / 1.2f)));
                    for (int k = 0; k <= posts; ++k) {
                        const glm::vec3 a = s.corner + s.right * (float(k) * (s.width - .04f) / float(posts)) - s.out * .02f, c = a + s.right * .04f + s.out * .04f + Y * up;
                        b.box(Surface::Railing, glm::min(a, c), glm::max(a, c), Upright);
                    }
                }
            }
            return;
        }
        // Just proud of the slab it hides.
        const float w = metres(width) * .5f + .008f, d = metres(depth) + .008f;
        const bool masonry = kind == style::Masonry;
        const Surface surface = masonry ? Surface::Facade : Surface::WindowFrame;
        const float t = masonry ? .09f : .04f;
        const uint32_t closed = Builder::Left | Builder::Right | Builder::Front | Builder::Back | Builder::Top;
        b.box(surface, {-w, 0, d - t}, {w, h, d}, closed | Builder::Bottom);
        b.box(surface, {-w, 0, 0}, {-w + t, h, d - t}, Builder::Left | Builder::Right | Builder::Top | Builder::Bottom);
        b.box(surface, {w - t, 0, 0}, {w, h, d - t}, Builder::Left | Builder::Right | Builder::Top | Builder::Bottom);
        if (masonry) {
            // A coping a little proud of the front.
            b.solid = false;
            b.box(Surface::Concrete, {-w - .02f, h - .05f, d - t - .02f}, {w + .02f, h + .01f, d + .02f});
            for (const float s : {-1.f, 1.f}) {
                const float x0 = s < 0 ? -w - .02f : w - t - .02f;
                b.box(Surface::Concrete, {x0, h - .05f, 0}, {x0 + t + .04f, h + .01f, d - t - .02f}, Upright | Builder::Top | Builder::Bottom);
            }
        }
        b.same(NearError);
        b.plainer(FarError);
        b.box(surface, {-w, 0, 0}, {w, h, d}, Builder::Left | Builder::Right | Builder::Front);
    });
}

uint32_t awning(Library& library, uint8_t kind, uint8_t make, uint8_t wear, int32_t width, int32_t depth, int32_t height) {
    if (wear == wear::Taut) make &= 3; // The third bit: which of two ways it came apart.
    return library.shape({AwningPiece, kind, width, depth, height, make, wear}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth), h = metres(height);
        const int way = make >> 2 & 1;
        b.solid = false;
        // Blue, green, or faded to grey.
        constexpr glm::vec3 colours[] = {{1, 1, 1}, {.95f, 1.05f, .62f}, {1.95f, 1.12f, .98f}};
        const glm::vec3 paint = colours[(make & 3) % 3] * (wear ? .85f : 1.f);
        if (wear == wear::Fallen) {
            // It hangs from the iron at its other end.
            const float s = way ? 1.f : -1.f;
            const glm::vec3 pivot{s * w, h, 0};
            b.turn = glm::mat3(glm::rotate(glm::mat4(1), s * std::min(.34f, .25f / w), Z));
            b.at = pivot - b.turn * pivot;
        }
        // In strips from one end to the other: how much of each is left, from the wall outwards.
        const int strips = wear == wear::Torn || wear == wear::Bare ? std::max(4, int(std::lround(w * 2 / .3f))) : 1;
        const auto left = [&](int i) {
            const float r = shake(uint64_t(401 + way), i);
            if (wear == wear::Bare) return r < .2f ? .35f : 0.f;
            return wear != wear::Torn || (r > .42f && i != strips / 2) ? 1.f : r < .2f ? .3f : r < .3f ? .65f : 0.f;
        };
        const int steps = kind == style::Arched ? 5 : 1;
        const auto profile = [&](int k, int of) {
            const float t = float(k) / float(of);
            // Straight down to the edge, or a quarter round.
            return kind == style::Arched ? glm::vec2(std::sin(t * 1.5708f) * d, .03f + std::cos(t * 1.5708f) * (h - .03f)) : glm::vec2(t * d, h - t * (h - .08f));
        };
        for (int k = 0, of = wear == wear::Bare ? 0 : std::min(steps, 2); k < of; ++k) {
            const glm::vec2 a = profile(k, of), c = profile(k + 1, of);
            b.stop({-w, a.y, a.x}, X, glm::normalize(glm::vec3(0, c.y - a.y, c.x - a.x)), w * 2, glm::length(c - a), .05f);
        }
        for (int level = 0; level < 2; ++level) {
            if (level) b.plainer(NearError);
            const int of = level ? std::min(steps, 2) : steps;
            const float wide = w * 2 / float(strips);
            b.tint = paint;
            for (int k = 0; k < of; ++k) {
                const glm::vec2 a = profile(k, of), c = profile(k + 1, of);
                const float run = glm::length(c - a);
                const glm::vec3 down = glm::normalize(glm::vec3(0, c.y - a.y, c.x - a.x));
                for (int i = 0; i < strips; ++i) {
                    const float rest = left(i) * float(of) - float(k);
                    if (rest <= 0) continue;
                    // Torn across, further on one side than on the other.
                    const float one = run * std::min(1.f, rest), other = rest < 1 ? one * (1 - .3f * shake(uint64_t(431 + way), i)) : one;
                    const glm::vec3 p{-w + float(i) * wide, a.y, a.x}, q = p + X * wide, under{0, -.012f, 0};
                    b.face(Surface::Awning, p + down * one, q + down * other, q, p, X);                                     // From above.
                    b.face(Surface::Awning, p + under, q + under, q + down * other + under, p + down * one + under, X); // And from below.
                }
            }
            const glm::vec2 lip = profile(of, of);
            for (int i = 0; i < strips; ++i) {
                if (left(i) < 1) continue;
                const float x = -w + float(i) * wide;
                b.quad(Surface::Awning, {x, lip.y - .06f, lip.x}, X, Y, wide, .06f);
                b.quad(Surface::Awning, {x + wide, lip.y - .06f, lip.x - .004f}, -X, Y, wide, .06f);
            }
            b.tint = glm::vec3(1);
            if (level) continue;
            // Angle irons at both ends and in between.
            const int irons = std::max(2, int(std::lround(w * 2 / 1.2f)) + 1);
            for (int k = 0; k < irons; ++k) {
                const float x = -w + .02f + float(k) * (2 * w - .04f) / float(irons - 1);
                b.bar(Surface::Grille, {x, .02f, .01f}, {x, .03f, d - .02f}, .025f, .025f);
                b.box(Surface::Grille, {x - .0125f, 0, 0}, {x + .0125f, h - .02f, .025f}, Upright);
            }
        }
        b.plainer(BarError);
        const glm::vec3 down = glm::normalize(glm::vec3(0, .05f - h, d));
        // As much of it as there is.
        float run = 0;
        for (int i = 0; i < strips; ++i) run += left(i) * glm::length(glm::vec2(h - .05f, d)) / float(strips);
        b.tint = paint;
        b.quad(Surface::Awning, glm::vec3(-w, h, 0) + down * run, X, -down, w * 2, run);
        b.quad(Surface::Awning, {-w, h - .012f, 0}, X, down, w * 2, run);
        b.tint = glm::vec3(1), b.turn = glm::mat3(1), b.at = {};
    });
}

uint32_t canopy(Library& library, int32_t width, int32_t depth) {
    return library.shape({CanopyPiece, width, depth}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth), t = metres(SlabThickness);
        b.box(Surface::Concrete, {-w, 0, 0}, {w, t, d}, Builder::All & ~uint32_t(Builder::Back));
        b.same(NearError);
        b.plainer(FarError);
        b.box(Surface::Concrete, {-w, 0, 0}, {w, t, d}, Builder::Front | Builder::Top | Builder::Bottom);
    });
}

uint32_t crest(Library& library, uint8_t kind, int32_t width, int32_t height, int32_t depth) {
    return library.shape({CrestPiece, kind, width, height, depth}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), d = metres(depth), base = metres(ParapetHeight), rise = h - base;
        // The outline along the top, from left to right.
        std::vector<glm::vec2> top{{-w, base + .06f}};
        if (kind == style::Gable) {
            top.push_back({-w * .85f, base + .06f});
            top.push_back({0, h});
            top.push_back({w * .85f, base + .06f});
        } else if (kind == style::Round) {
            for (int k = 0; k <= 10; ++k) {
                const float a = 3.1415927f * (1 - float(k) / 10);
                top.push_back({std::cos(a) * w * .72f, base + .06f + std::sin(a) * (rise - .06f)});
            }
        } else {
            for (const glm::vec2 q : {glm::vec2(.75f, .06f), glm::vec2(.75f, rise * .5f), glm::vec2(.45f, rise * .5f), glm::vec2(.45f, rise)}) top.push_back({-w * q.x, base + q.y});
            for (const glm::vec2 q : {glm::vec2(.45f, rise), glm::vec2(.45f, rise * .5f), glm::vec2(.75f, rise * .5f), glm::vec2(.75f, .06f)}) top.push_back({w * q.x, base + q.y});
        }
        top.push_back({w, base + .06f});
        for (size_t k = 0; k + 1 < top.size(); ++k) {
            const glm::vec2 p = top[k], q = top[k + 1];
            if (q.x - p.x > 1e-4f) {
                b.face(Surface::Facade, {p.x, 0, d}, {q.x, 0, d}, {q.x, q.y, d}, {p.x, p.y, d}, X);
                b.face(Surface::Facade, {q.x, 0, 0}, {p.x, 0, 0}, {p.x, p.y, 0}, {q.x, q.y, 0}, -X);
            }
            b.face(Surface::Concrete, {p.x, p.y, d}, {q.x, q.y, d}, {q.x, q.y, 0}, {p.x, p.y, 0}, glm::normalize(glm::vec3(q - p, 0)));
        }
        b.quad(Surface::Facade, {-w, 0, 0}, Z, Y, d, base + .06f);
        b.quad(Surface::Facade, {w, 0, d}, -Z, Y, d, base + .06f);
        // A moulded frame where the year or the shop's name used to be.
        b.solid = false;
        const float pw = w * (kind == style::Stepped ? .36f : .42f), py = base * .55f, ph = std::min(.6f, rise * .6f + base * .35f), t = .05f;
        for (const float y : {py, py + ph - t}) b.box(Surface::Concrete, {-pw, y, d}, {pw, y + t, d + .03f}, Upright | Level);
        for (const float x : {-pw, pw - t}) b.box(Surface::Concrete, {x, py + t, d}, {x + t, py + ph - t, d + .03f}, Upright);
        // From far away its outline alone, before and behind.
        b.same(NearError);
        b.plainer(FarError);
        const auto piece = [&](float x0, float y0, float x1, float y1) {
            b.face(Surface::Facade, {x0, 0, d}, {x1, 0, d}, {x1, y1, d}, {x0, y0, d}, X);
            b.face(Surface::Facade, {x1, 0, 0}, {x0, 0, 0}, {x0, y0, 0}, {x1, y1, 0}, -X);
        };
        const float low = base + .06f;
        if (kind == style::Gable) piece(-w * .85f, low, 0, h), piece(0, h, w * .85f, low);
        else if (kind == style::Round) piece(-w * .72f, low, -w * .4f, low + (h - low) * .85f), piece(-w * .4f, low + (h - low) * .92f, w * .4f, low + (h - low) * .92f), piece(w * .4f, low + (h - low) * .85f, w * .72f, low);
        else piece(-w * .75f, base + rise * .5f, w * .75f, base + rise * .5f), piece(-w * .45f, h, w * .45f, h);
    });
}

} // namespace be::building::kit
