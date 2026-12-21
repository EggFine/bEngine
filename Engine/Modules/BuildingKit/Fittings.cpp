#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>

namespace be::building::kit {
namespace {
enum Kind : int32_t { DoorwayPiece = 20, LeafPiece, WindowPiece, RailingPiece, ShutterPiece, PanePiece, RailsPiece, PanelPiece };
} // namespace

uint32_t doorway(Library& library, int32_t width, int32_t height, int32_t wall, Surface surface) {
    return library.shape({DoorwayPiece, width, height, wall, int32_t(surface)}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), t = metres(wall) * .5f, l = metres(Lining);
        const uint32_t ends = Builder::Top | Builder::Bottom;
        b.box(surface, {-w, 0, -t}, {-w + l, h, t}, Builder::All & ~(ends | Builder::Left));
        b.box(surface, {w - l, 0, -t}, {w, h, t}, Builder::All & ~(ends | Builder::Right));
        b.box(surface, {-w + l, h - l, -t}, {w - l, h, t}, Builder::Bottom | Builder::Front | Builder::Back);
        // Casings on both faces of the wall, too thin to matter underfoot.
        b.solid = false;
        const float c = .055f, p = .014f;
        for (const float s : {-1.f, 1.f}) {
            const float z0 = s < 0 ? -t - p : t, z1 = s < 0 ? -t : t + p;
            const uint32_t hidden = s < 0 ? Builder::Front : Builder::Back;
            b.box(surface, {-w - c, 0, z0}, {-w, h + c, z1}, Builder::All & ~(hidden | Builder::Bottom));
            b.box(surface, {w, 0, z0}, {w + c, h + c, z1}, Builder::All & ~(hidden | Builder::Bottom));
            b.box(surface, {-w, h, z0}, {w, h + c, z1}, Builder::All & ~(hidden | Builder::Left | Builder::Right));
        }
    });
}

uint32_t leaf(Library& library, int32_t width, int32_t height, Leaf kind, bool hand) {
    return library.shape({LeafPiece, width, height, int32_t(kind), hand}, [&](Builder& b) {
        const float w = metres(width), h = metres(height), t = .04f, gap = .008f;
        const float z0 = hand ? 0.f : -t, z1 = hand ? t : 0.f;
        const Surface surface = kind == Leaf::Wood ? Surface::DoorWood : kind == Leaf::Steel ? Surface::DoorSteel : Surface::WindowFrame;
        if (kind == Leaf::Glazed) {
            // Two stiles, three rails and two panes.
            const float s = .085f, middle = .85f;
            b.solid = false;
            b.box(surface, {0, gap, z0}, {s, h, z1});
            b.box(surface, {w - s, gap, z0}, {w, h, z1});
            for (const float y : {gap, middle, h - s}) b.box(surface, {s, y, z0}, {w - s, y + s, z1}, Builder::All & ~(Builder::Left | Builder::Right));
            const float z = (z0 + z1) * .5f;
            b.quad(Surface::Glass, {s, gap + s, z}, {1, 0, 0}, {0, 1, 0}, w - 2 * s, middle - s - gap);
            b.quad(Surface::Glass, {s, middle + s, z}, {1, 0, 0}, {0, 1, 0}, w - 2 * s, h - middle - 2 * s);
            b.solid = true;
            b.drawn = false;
            b.box(surface, {0, gap, z0}, {w, h, z1});
            b.drawn = true;
        } else {
            b.box(surface, {0, gap, z0}, {w, h, z1});
            b.solid = false;
            // Raised panels on both faces: two on a wooden door, three pressed into steel.
            const int count = kind == Leaf::Wood ? 2 : 3;
            const float edge = .11f, raise = .007f, pitch = (h - edge) / float(count);
            for (int k = 0; k < count; ++k) {
                const float y0 = gap + edge + float(k) * pitch, y1 = y0 + pitch - edge;
                b.box(surface, {edge, y0, z1}, {w - edge, y1, z1 + raise}, Builder::All & ~uint32_t(Builder::Back));
                b.box(surface, {edge, y0, z0 - raise}, {w - edge, y1, z0}, Builder::All & ~uint32_t(Builder::Front));
            }
        }
        // A handle on both faces.
        b.solid = false;
        for (const float s : {-1.f, 1.f}) {
            const float z = s < 0 ? z0 - .045f : z1;
            b.box(Surface::Railing, {w - .16f, .98f, z}, {w - .05f, 1.0f, z + .045f});
        }
    });
}

uint32_t window(Library& library, int32_t width, int32_t height, int32_t wall) {
    return library.shape({WindowPiece, width, height, wall}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), t = metres(wall) * .5f;
        const float frame = .045f, d = .03f;
        b.solid = false;
        const uint32_t sides = Builder::Left | Builder::Right | Builder::Front | Builder::Back;
        const uint32_t rails = Builder::Top | Builder::Bottom | Builder::Front | Builder::Back;
        b.box(Surface::WindowFrame, {-w, 0, -d}, {-w + frame, h, d}, sides & ~uint32_t(Builder::Left));
        b.box(Surface::WindowFrame, {w - frame, 0, -d}, {w, h, d}, sides & ~uint32_t(Builder::Right));
        b.box(Surface::WindowFrame, {-w + frame, 0, -d}, {w - frame, frame, d}, rails);
        b.box(Surface::WindowFrame, {-w + frame, h - frame, -d}, {w - frame, h, d}, rails);
        // Casements about 600 mm wide, under a row of small lights where the window is tall.
        const int panes = std::max(1, int(std::lround(float(width) / 600.f)));
        const float transom = height >= 1200 ? h - .4f : h - frame, bar = .035f;
        if (height >= 1200) b.box(Surface::WindowFrame, {-w + frame, transom, -d}, {w - frame, transom + bar, d}, rails);
        for (int k = 1; k < panes; ++k) {
            const float x = -w + float(k) * 2 * w / float(panes);
            b.box(Surface::WindowFrame, {x - bar * .5f, frame, -d}, {x + bar * .5f, h - frame, d}, sides);
        }
        b.quad(Surface::Glass, {-w + frame, frame, 0}, {1, 0, 0}, {0, 1, 0}, 2 * (w - frame), h - 2 * frame);
        // A sill that throws the rain clear of the wall.
        b.box(Surface::Concrete, {-w - .06f, -.07f, t}, {w + .06f, 0, t + .06f}, Builder::All & ~uint32_t(Builder::Back));
        b.solid = true;
        b.drawn = false;
        b.box(Surface::Glass, {-w, 0, -d}, {w, h, d}, Builder::Front | Builder::Back);
        b.drawn = true;
    });
}

uint32_t railing(Library& library, int32_t length, int32_t height) {
    return library.shape({RailingPiece, length, height}, [&](Builder& b) {
        const float l = metres(length) * .5f, h = metres(height), d = .022f;
        b.solid = false;
        b.box(Surface::Railing, {-l, h - .04f, -d}, {l, h, d});
        b.box(Surface::Railing, {-l, .07f, -.012f}, {l, .095f, .012f});
        const int bars = std::max(2, int(std::ceil(metres(length) / .12f)));
        for (int k = 0; k <= bars; ++k) {
            // Every eighth is a post that stands on the slab.
            const bool post = k == 0 || k == bars || k % 8 == 0;
            const float r = post ? .018f : .007f, x = std::clamp(-l + float(k) * 2 * l / float(bars), -l + r, l - r);
            b.box(Surface::Railing, {x - r, post ? 0.f : .095f, -r}, {x + r, h - .04f, r},
                  Builder::Left | Builder::Right | Builder::Front | Builder::Back);
        }
        b.solid = true;
        b.drawn = false;
        b.box(Surface::Railing, {-l, 0, -d}, {l, h, d});
        b.drawn = true;
    });
}

uint32_t pane(Library& library, int32_t width, int32_t height) {
    return library.shape({PanePiece, width, height}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), frame = .05f;
        const glm::vec3 x{1, 0, 0}, y{0, 1, 0};
        b.quad(Surface::WindowFrame, {-w, 0, 0}, x, y, w * 2, h);
        b.solid = false;
        const int panes = std::max(1, int(std::lround(float(width) / 600.f)));
        const float pitch = (2 * w - frame) / float(panes);
        for (int k = 0; k < panes; ++k)
            b.quad(Surface::Pane, {-w + frame + float(k) * pitch, frame, .012f}, x, y, pitch - frame, h - 2 * frame);
    });
}

uint32_t rails(Library& library, int32_t length, int32_t height) {
    return library.shape({RailsPiece, length, height}, [&](Builder& b) {
        const float l = metres(length) * .5f, h = metres(height), d = .02f;
        const uint32_t sides = Builder::Front | Builder::Back | Builder::Top;
        for (const float y : {.1f, .36f, .62f, .88f}) b.box(Surface::Railing, {-l, y * h, -d * .5f}, {l, y * h + .03f, d * .5f}, sides);
        b.box(Surface::Railing, {-l, h - .05f, -d}, {l, h, d}, sides);
    });
}

uint32_t panel(Library& library, int32_t width, int32_t height, Surface surface) {
    return library.shape({PanelPiece, width, height, int32_t(surface)}, [&](Builder& b) {
        b.quad(surface, {-metres(width) * .5f, 0, 0}, {1, 0, 0}, {0, 1, 0}, metres(width), metres(height));
    });
}

uint32_t shutter(Library& library, int32_t width, int32_t height, int32_t wall) {
    return library.shape({ShutterPiece, width, height, wall}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), t = metres(wall) * .5f;
        b.box(Surface::Shutter, {-w, h - .3f, -t - .22f}, {w, h + .08f, -t});
        for (const float s : {-1.f, 1.f}) b.box(Surface::Shutter, {s * w - .03f, 0, -t - .05f}, {s * w + .03f, h - .3f, -t});
        // The last slat hangs below its housing.
        b.solid = false;
        b.box(Surface::Shutter, {-w + .03f, h - .42f, -t - .035f}, {w - .03f, h - .3f, -t - .015f});
    });
}

} // namespace be::building::kit
