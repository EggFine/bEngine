#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>

namespace be::building::kit {
namespace {
enum Kind : int32_t { DoorwayPiece = 20, LeafPiece, RailingPiece, ShutterPiece, RailsPiece, PanelPiece, HousingPiece };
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

uint32_t rails(Library& library, int32_t length, int32_t height) {
    return library.shape({RailsPiece, length, height}, [&](Builder& b) {
        const float l = metres(length) * .5f, h = metres(height), d = .02f;
        const uint32_t sides = Builder::Front | Builder::Back | Builder::Top;
        for (const float y : {.1f, .36f, .62f, .88f}) b.box(Surface::Railing, {-l, y * h, -d * .5f}, {l, y * h + .03f, d * .5f}, sides);
        b.box(Surface::Railing, {-l, h - .05f, -d}, {l, h, d}, sides);
        // One rail as high as all of them.
        b.same(NearError);
        b.plainer(FarError);
        b.box(Surface::Railing, {-l, h - .17f, -d}, {l, h, d}, Builder::Front | Builder::Back);
    });
}

uint32_t panel(Library& library, int32_t width, int32_t height, Surface surface, int32_t wall) {
    return library.shape({PanelPiece, width, height, int32_t(surface), wall}, [&](Builder& b) {
        const auto sheet = [&](float z) { b.quad(surface, {-metres(width) * .5f, 0, z}, {1, 0, 0}, {0, 1, 0}, metres(width), metres(height)); };
        sheet(0);
        if (!wall) return;
        b.same(NearError);
        b.plainer(FarError);
        sheet(metres(wall) * .5f + Lifted);
    });
}

uint32_t shutter(Library& library, uint8_t kind, int32_t width, int32_t height, int32_t wall, bool opaque) {
    return library.shape({ShutterPiece, kind, width, height, wall, opaque}, [&](Builder& b) {
        const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
        const float w = metres(width) * .5f, h = metres(height), t = metres(wall) * .5f;
        // Within the wall, so nothing shows past its edges. `open` is where its
        // lower edge hangs; past the gap the shop is dark.
        const float open = kind == style::Down ? 0 : kind == style::Stuck ? std::min(1.25f, h * .45f) : h - .35f, back = -t + .03f, bulge = .025f;
        for (int level = 0; level < 2; ++level) {
            if (level) b.plainer(NearError);
            const int slats = level ? 1 : std::max(1, int((h - open) / .1f));
            const float pitch = (h - open) / float(slats), out = level ? 0 : bulge;
            // Each slat bulges out over the one below.
            for (int k = 0; k < slats; ++k) {
                const float y = open + float(k) * pitch;
                const bool bent=!level&&kind==style::Stuck&&k<9;
                // Keep the original collision sheet. The warped slats and
                // their trim are too thin to become separate obstacles.
                b.drawn=!bent;
                {
                    b.quad(Surface::Shutter, {-w, y, back + out}, X, glm::normalize(glm::vec3(0, pitch, -out)), 2 * w, glm::length(glm::vec2(pitch, out)));
                    if (!level) b.quad(Surface::Shutter, {-w, y, back}, X, Z, 2 * w, out);
                }
                b.drawn=true;
                if(bent){
                    b.solid=false;
                    // A buckled roller still follows its tracks. Never lower
                    // the bottom rail into the headroom used by traversal.
                    const auto on=[&](int j,int row,float lip){
                        const float u=j/9.f;
                        const float bend=(j==0||j==9)?0.f:std::exp(-12.f*(u-.32f)*(u-.32f)-.30f*row)*std::max(0.f,1.f-row/float(std::min(9,slats)));
                        return glm::vec3{w*(2*u-1),open+row*pitch+.114f*bend,back+lip+.091f*bend};
                    };
                    b.tint=glm::vec3(.79f+.05f*float((k+3)%4));
                    for(int j=0;j<9;++j){
                        b.face(Surface::Shutter,on(j,k,out),on(j+1,k,out),on(j+1,k+1,0),on(j,k+1,0),X);
                        b.face(Surface::Shutter,on(j,k,0),on(j+1,k,0),on(j+1,k,out),on(j,k,out),X);
                        if(k==0){
                            const auto p=on(j,k,out)+Y*.028f,q=on(j+1,k,out)+Y*.028f;
                            b.rod(Surface::Steel,p,q,.027f,5);
                        }
                    }
                    b.tint=glm::vec3(1);
                    b.solid=true;
                }
            }
            if (open > 0 && opaque) b.quad(Surface::Pane, {-w, 0, -t}, X, Y, 2 * w, open + .02f);
            b.quad(Surface::Concrete, {-w, .003f, t}, X, -Z, 2 * w, 2 * t);
            if (level) continue;
            b.drawn=kind!=style::Stuck;
            b.box(Surface::Shutter, {-w, open, back - .02f}, {w, open + .08f, back + bulge + .015f});
            b.drawn=true;
            for (const float s : {-1.f, 1.f}) b.box(Surface::Shutter, {s * w - .04f, 0, back - .02f}, {s * w + .04f, h, back + bulge + .03f}, Builder::Left | Builder::Right | Builder::Front);
        }
        b.plainer(FarError);
        b.quad(Surface::Shutter, {-w, open, t + Lifted}, X, Y, 2 * w, h - open);
        if (open > 0 && opaque) b.quad(Surface::Pane, {-w, 0, t + Lifted}, X, Y, 2 * w, open);
    });
}

uint32_t housing(Library& library, int32_t width, int32_t height, int32_t wall) {
    return library.shape({HousingPiece, width, height, wall}, [&](Builder& b) {
        const float w = metres(width) * .5f, h = metres(height), t = metres(wall) * .5f;
        // Its open side is behind the slats, which show from the street alone.
        b.box(Surface::Shutter, {-w, h - .38f, -t - .22f}, {w, h + .08f, -t});
        for (const float s : {-1.f, 1.f}) b.box(Surface::Shutter, {s * w - .03f, 0, -t - .05f}, {s * w + .03f, h - .38f, -t});
    });
}

} // namespace be::building::kit
