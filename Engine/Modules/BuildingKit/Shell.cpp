#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace be::building::kit {
namespace {

const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};

enum Kind : int32_t { WallPiece = 1, SlabPiece, BlockPiece, MassPiece };

Library::Key key(const WallSpec& w) {
    Library::Key k{WallPiece, w.length, w.thickness, w.height, w.capStart, w.capEnd, w.stepStart, w.stepEnd, w.coping, w.copingStart, w.copingEnd,
                   w.facadeOnly};
    for (const WallSpec::Face& f : w.faces)
        k.insert(k.end(), {f.base, f.start, f.end, f.band, int32_t(f.surface), int32_t(f.low)});
    for (const Hole& h : w.holes) k.insert(k.end(), {h.offset, h.width, h.bottom, h.top, h.closed});
    return k;
}

// The same wall seen from its other side.
WallSpec reversed(const WallSpec& w) {
    WallSpec r = w;
    std::swap(r.faces[0], r.faces[1]);
    for (WallSpec::Face& f : r.faces) std::swap(f.start, f.end);
    std::swap(r.capStart, r.capEnd);
    std::swap(r.stepStart, r.stepEnd);
    std::swap(r.copingStart, r.copingEnd);
    for (Hole& h : r.holes) h.offset = w.length - h.offset - h.width;
    std::ranges::sort(r.holes, {}, &Hole::offset);
    return r;
}

// The two faces, with every hole or, from far away, only with those that stand open.
void faces(Builder& b, const WallSpec& w, float top, bool far) {
    const float half = metres(w.length) * .5f, t = metres(w.thickness) * .5f;
    for (int side = 0; side < 2; ++side) {
        const WallSpec::Face& f = w.faces[size_t(side)];
        if ((w.facadeOnly || far) && f.surface != Surface::Facade) continue;
        const float s = side ? -1.f : 1.f, base = metres(f.base);
        // From the left end of the face as its viewer sees it.
        const float left = side ? half - metres(f.end) : -half + metres(f.start);
        const float width = metres(w.length - f.start - f.end);
        std::vector<Cut> cuts;
        for (const Hole& h : w.holes) {
            if (far && h.closed) continue;
            const float a = -half + metres(h.offset), c = a + metres(h.width);
            const float x0 = side ? left - c : a - left, x1 = side ? left - a : c - left;
            cuts.push_back({x0, metres(h.bottom) - base, x1, metres(h.top) - base});
        }
        const float band = f.band == INT32_MIN ? -1.f : metres(f.band) - base;
        b.panel(f.surface, f.low, band, {left, base, s * t}, X * s, Y, width, top - base, cuts);
    }
}

void build(Builder& b, const WallSpec& w) {
    const float half = metres(w.length) * .5f, t = metres(w.thickness) * .5f, top = metres(w.height);
    faces(b, w, top, false);
    // The faces of the openings, each half made of what its side of the wall is.
    for (const Hole& h : w.holes) {
        const float x0 = -half + metres(h.offset), x1 = x0 + metres(h.width), y0 = metres(h.bottom), y1 = metres(h.top);
        for (int side = 0; side < 2; ++side) {
            const WallSpec::Face& f = w.faces[size_t(side)];
            if (w.facadeOnly && f.surface != Surface::Facade) continue;
            const float z0 = side ? -t : 0.f, z1 = side ? 0.f : t;
            b.quad(f.surface, {x0, y0, z1}, -Z, Y, t, y1 - y0);
            b.quad(f.surface, {x1, y0, z0}, Z, Y, t, y1 - y0);
            b.quad(f.surface, {x0, y1, z0}, X, Z, x1 - x0, t);
            // Below a window lies a sill. A doorway shows the room's floor,
            // which ends under the middle of the wall, so only the half past
            // it, on a facade, needs a threshold.
            const bool window = h.bottom > 0, facade = f.surface == Surface::Facade;
            if (window || facade) b.quad(Surface::Concrete, {x0, y0, z1}, X, -Z, x1 - x0, t);
        }
    }
    const float base = metres(std::min(w.faces[0].base, w.faces[1].base));
    // The bare end of a wall round the building is outside too.
    const Surface end = w.faces[1].surface == Surface::Facade ? Surface::Facade : w.faces[0].surface;
    const auto caps = [&](float high, bool far) {
        for (const bool start : {true, false}) {
            if (!(start ? w.capStart : w.capEnd)) continue;
            if (!(start ? w.stepStart : w.stepEnd)) {
                start ? b.quad(end, {-half, base, -t}, Z, Y, t * 2, high - base) : b.quad(end, {half, base, t}, -Z, Y, t * 2, high - base);
                continue;
            }
            for (int side = 0; side < 2; ++side) {
                const Surface s = w.faces[size_t(side)].surface;
                if ((w.facadeOnly || far) && s != Surface::Facade) continue;
                const float z0 = side ? -t : 0.f, z1 = side ? 0.f : t;
                start ? b.quad(s, {-half, base, z0}, Z, Y, t, high - base) : b.quad(s, {half, base, z1}, -Z, Y, t, high - base);
            }
        }
    };
    caps(top, false);
    if (w.coping) {
        const float lip = .03f;
        b.box(Surface::Concrete, {-half - metres(w.copingStart), top, -t - lip},
              {half + metres(w.copingEnd), top + metres(CopingHeight), t + lip});
    }
    if (w.faces[0].surface != Surface::Facade && w.faces[1].surface != Surface::Facade) return;
    // From far away plain sheets, as high as the wall with its coping.
    const float high = top + (w.coping ? metres(CopingHeight) : 0);
    b.same(NearError);
    b.plainer(WallError);
    faces(b, w, high, true);
    caps(high, true);
}

} // namespace

namespace {
// A door nobody can open, on the face of a wall at `z`.
void shutDoor(Builder& b, float half, float high, float z) {
    const uint32_t seen = Builder::All & ~uint32_t(Builder::Back | Builder::Bottom);
    b.solid = false;
    const bool roller = half >= 1.5f;
    const Surface leaf = roller ? Surface::Shutter : Surface::DoorSteel;
    for (const float side : {-1.f, 1.f}) b.box(Surface::Concrete, {side * (half + .06f) - .06f, 0, z}, {side * (half + .06f) + .06f, high + .12f, z + .06f}, seen);
    b.box(Surface::Concrete, {-half, high, z}, {half, high + .12f, z + .06f}, seen);
    if (roller) {
        const int slats = int(high / .2f);
        const float pitch = high / float(slats);
        for (int k = 0; k < slats; ++k) b.box(leaf, {-half, float(k) * pitch, z}, {half, float(k + 1) * pitch - .03f, z + .035f}, seen);
        b.quad(leaf, {-half, 0, z + .01f}, X, Y, half * 2, high);
    } else {
        for (const float side : {-1.f, 1.f}) {
            const float x0 = side < 0 ? -half : .01f, x1 = side < 0 ? -.01f : half;
            b.box(leaf, {x0, .01f, z}, {x1, high, z + .03f}, seen);
            for (const auto& [low, top] : {std::pair{.15f, high * .45f}, std::pair{high * .52f, high - .15f}})
                b.box(leaf, {x0 + .12f, low, z + .03f}, {x1 - .12f, top, z + .038f}, seen);
            b.box(Surface::Steel, {side * .09f - .015f, .85f, z + .03f}, {side * .09f + .015f, 1.35f, z + .07f}, seen);
        }
    }
    b.box(Surface::Concrete, {-half - .3f, high + .3f, z}, {half + .3f, high + .4f, z + .3f}, Builder::All & ~uint32_t(Builder::Back));
    b.solid = true;
}
} // namespace

Instance mass(Library& library, const Mass& s) {
    const Library::Key key{MassPiece, s.width, s.depth, s.storeys, s.storey, s.bay, s.window, s.sill, s.head, s.footing, s.door};
    const uint32_t shape = library.shape(key, [&](Builder& b) {
        const float w = metres(s.width) * .5f, d = metres(s.depth) * .5f, top = metres(s.storeys * s.storey), base = -metres(s.footing);
        struct Side {
            glm::vec3 out, right;
            float half, reach;
        };
        for (const Side& side : {Side{Z, X, w, d}, Side{-Z, -X, w, d}, Side{X, -Z, d, w}, Side{-X, Z, d, w}}) {
            const glm::vec3 corner = side.out * side.reach - side.right * side.half;
            b.panel(Surface::Facade, Surface::Plinth, -base + .45f, corner + Y * base, side.right, Y, side.half * 2, top - base, {});
            // The windows lie on the wall: there is nothing behind them.
            b.solid = false;
            const int32_t bays = std::max(1, int32_t(side.half * 2000) / s.bay);
            const float pitch = side.half * 2 / float(bays), width = std::min(metres(s.window), pitch), lift = .02f;
            const float kept = side.out == Z && s.door ? metres(s.door) * .5f + .35f : 0;
            for (int32_t k = 0; k < s.storeys; ++k)
                for (int32_t n = 0; n < bays; ++n) {
                    const float middle = (float(n) + .5f) * pitch - side.half;
                    if (!k && std::abs(middle) < width * .5f + kept) continue;
                    b.quad(Surface::Pane, corner + side.out * lift + side.right * ((float(n) + .5f) * pitch - width * .5f) + Y * metres(k * s.storey + s.sill),
                           side.right, Y, width, metres(s.head - s.sill));
                }
            b.solid = true;
        }
        if (s.door) shutDoor(b, metres(s.door) * .5f, std::min(metres(s.storey) - .5f, s.door < 3000 ? 2.4f : 3.6f), d);
        b.quad(Surface::Roof, {-w, top, d}, X, -Z, w * 2, d * 2);
    });
    return {shape, 0, -1, {}, {1, 0}, 600};
}

Placed wall(Library& library, const WallSpec& spec) {
    const WallSpec other = reversed(spec);
    const Library::Key k = key(spec), r = key(other);
    const bool flip = r < k;
    return {library.shape(flip ? r : k, [&](Builder& b) { build(b, flip ? other : spec); }), flip};
}

uint32_t slab(Library& library, const SlabSpec& s) {
    const Library::Key k{SlabPiece, s.width, s.depth, int32_t(s.top), int32_t(s.bottom), s.ground, s.edge, s.fronted};
    return library.shape(k, [&](Builder& b) {
        const float w = metres(s.width) * .5f, d = metres(s.depth) * .5f;
        b.quad(s.top, {-w, 0, d}, X, -Z, w * 2, d * 2);
        if (!s.ground) b.quad(s.bottom, {-w, -metres(SlabThickness), -d}, X, Z, w * 2, d * 2);
        if (s.edge > 0)
            b.box(Surface::Concrete, {-w, -metres(s.edge), -d}, {w, 0, d}, Builder::Left | Builder::Right | Builder::Front | Builder::Back);
        // From far away a roof shows its top and a balcony's floor its sides.
        const bool roof = s.top == Surface::Roof, balcony = s.edge > 0 && !s.ground;
        if (!roof && !balcony) return;
        b.same(NearError);
        b.plainer(FarError);
        b.quad(s.top, {-w, 0, d}, X, -Z, w * 2, d * 2);
        if (!roof) b.quad(s.bottom, {-w, -metres(SlabThickness), -d}, X, Z, w * 2, d * 2);
        if (balcony && !s.fronted)
            b.box(Surface::Concrete, {-w, -metres(s.edge), -d}, {w, 0, d}, Builder::Left | Builder::Right | Builder::Front | Builder::Back);
    });
}

uint32_t block(Library& library, int32_t width, int32_t height, int32_t depth, Surface surface) {
    return library.shape({BlockPiece, width, height, depth, int32_t(surface)}, [&](Builder& b) {
        const float w = metres(width) * .5f, d = metres(depth) * .5f;
        b.box(surface, {-w, 0, -d}, {w, metres(height), d}, Builder::All & ~uint32_t(Builder::Bottom));
    });
}

} // namespace be::building::kit
