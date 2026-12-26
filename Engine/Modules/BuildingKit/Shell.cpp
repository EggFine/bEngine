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
    k.insert(k.end(), {w.shade, w.railLow, w.railHigh, w.post});
    for (const WallSpec::Face& f : w.faces)
        k.insert(k.end(), {f.base, f.start, f.end, f.band, int32_t(f.surface), int32_t(f.low), f.glassFrom, f.glassTo, f.inset});
    for (const Hole& h : w.holes) k.insert(k.end(), {h.offset, h.width, h.bottom, h.top, h.closed + 2 * h.pane});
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
    if (w.post >= 0) r.post = ((w.length - w.post) % PostPitch + PostPitch) % PostPitch;
    for (Hole& h : r.holes) h.offset = w.length - h.offset - h.width;
    std::ranges::sort(r.holes, {}, &Hole::offset);
    return r;
}

// From the middle of the wall to its face on one side.
float reach(const WallSpec& w, int side) { return metres(w.thickness) * .5f - metres(w.faces[size_t(side)].inset); }

// The two faces, with every hole or, from far away, only with those that stand open.
void faces(Builder& b, const WallSpec& w, float top, int level) {
    const bool far = level == 2;
    const float half = metres(w.length) * .5f;
    for (int side = 0; side < 2; ++side) {
        const WallSpec::Face& f = w.faces[size_t(side)];
        const float t = reach(w, side);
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
        const glm::vec3 foot{left, base, s * t};
        if (f.glassTo <= f.glassFrom) {
            // A party wall sometimes faces an empty plot. Put its painted
            // dado and floor joint in the wall plane. No trim, equipment or
            // foliage may jut into the next plot if a neighbour stands there.
            if(f.inset>0 && f.surface==Surface::Facade && cuts.empty() && top>1.65f && base<=0){
                const bool street=f.low==Surface::Plinth;
                const float line=street?1.05f:.032f;
                const auto saved=b.tint;
                const auto strip=[&](float lo,float hi,Surface material,glm::vec3 tone){
                    b.tint=saved*tone;
                    b.quad(material,foot+Y*(lo-base),X*s,Y,width,hi-lo);
                };
                strip(base,line,f.low,street?glm::vec3(.74f,.82f,.75f):glm::vec3(.81f,.835f,.85f));
                strip(line,line+.071f,f.surface,{.39f,.52f,.47f});
                strip(line+.071f,line+.106f,f.surface,{1.15f,1.11f,.97f});
                strip(line+.106f,top,f.surface,{1,1,1});
                b.tint=saved;
                continue;
            }
            b.panel(f.surface, f.low, band, foot, X * s, Y, width, top - base, cuts);
            continue;
        }
        // In three rows, of which the middle one is glass.
        const float rows[] = {0, metres(f.glassFrom) - base, std::min(metres(f.glassTo), top) - base, top - base};
        for (int k = 0; k < 3; ++k) {
            if (rows[k + 1] - rows[k] < 1e-4f) continue;
            std::vector<Cut> own = cuts;
            for (Cut& c : own) c.y0 -= rows[k], c.y1 -= rows[k];
            std::erase_if(own, [&](const Cut& c) { return c.y1 <= 0 || c.y0 >= rows[k + 1] - rows[k]; });
            if (k == 1) b.paint(shade(w.shade).pane);
            b.panel(k == 1 ? Surface::Pane : f.surface, f.low, band - rows[k], foot + Y * rows[k], X * s, Y, width, rows[k + 1] - rows[k], own);
            b.paint(glm::vec4(1));
        }
        if (w.post < 0) continue;
        // The grid that holds the glass, a little proud of it. From far away
        // one strip takes up as much of the view.
        const float proud = .045f, post = .05f, rail = .06f, grid = metres(PostPitch);
        const bool was = std::exchange(b.solid, false);
        const auto bar = [&](float x0, float y0, float x1, float y1) {
            const glm::vec3 p = foot + X * (s * x0) + Y * y0, q = foot + X * (s * x1) + Y * y1 + Z * (s * proud);
            const bool tall = y1 - y0 > x1 - x0;
            if (level) b.quad(Surface::WindowFrame, p + Z * (s * proud), X * s, Y, x1 - x0, y1 - y0);
            else b.box(Surface::WindowFrame, glm::min(p, q), glm::max(p, q), (s > 0 ? Builder::Front : Builder::Back) | (tall ? Builder::Left | Builder::Right : Builder::Top | Builder::Bottom));
        };
        const float from = std::max(0.f, metres(f.glassFrom) - base), high = top - base;
        if (far) {
            const float share = 2 * rail + (high - from) * post / grid;
            bar(0, std::max(from, metres(w.railLow) - base - share), width, std::max(from, metres(w.railLow) - base - share) + share);
        } else {
            for (const int32_t y : {w.railLow, w.railHigh}) bar(0, metres(y) - base - rail * .5f, width, metres(y) - base + rail * .5f);
            for (float at = -half + metres(w.post); at < half; at += grid) {
                const float x = side ? left - at : at - left;
                if (x < post || x > width - post) continue;
                // Down to a door, if there is one.
                float over = from;
                for (const Hole& h : w.holes)
                    if (!h.pane && at > -half + metres(h.offset) - post && at < -half + metres(h.offset + h.width) + post) over = std::max(over, metres(h.top) - base);
                bar(x - post * .5f, over, x + post * .5f, high);
            }
        }
        b.solid = was;
    }
}

void build(Builder& b, const WallSpec& w) {
    const float half = metres(w.length) * .5f, front = reach(w, 0), back = reach(w, 1), top = metres(w.height);
    faces(b, w, top, 0);
    // The faces of the openings, each half made of what its side of the wall is.
    for (const Hole& h : w.holes) {
        const float x0 = -half + metres(h.offset), x1 = x0 + metres(h.width), y0 = metres(h.bottom), y1 = metres(h.top);
        for (int side = 0; side < 2; ++side) {
            const WallSpec::Face& f = w.faces[size_t(side)];
            const float t = side ? back : front;
            if (t <= 0 || (w.facadeOnly && f.surface != Surface::Facade)) continue;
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
                start ? b.quad(end, {-half, base, -back}, Z, Y, back + front, high - base) : b.quad(end, {half, base, front}, -Z, Y, back + front, high - base);
                continue;
            }
            for (int side = 0; side < 2; ++side) {
                const Surface s = w.faces[size_t(side)].surface;
                const float t = side ? back : front;
                if (t <= 0 || ((w.facadeOnly || far) && s != Surface::Facade)) continue;
                const float z0 = side ? -t : 0.f, z1 = side ? 0.f : t;
                start ? b.quad(s, {-half, base, z0}, Z, Y, t, high - base) : b.quad(s, {half, base, z1}, -Z, Y, t, high - base);
            }
        }
    };
    caps(top, false);
    if (w.coping) {
        const float lip = .03f; // Over a face of its own.
        b.box(Surface::Concrete, {-half - metres(w.copingStart), top, -back - (w.faces[1].inset ? 0 : lip)},
              {half + metres(w.copingEnd), top + metres(CopingHeight), front + (w.faces[0].inset ? 0 : lip)});
    }
    if (w.faces[0].surface != Surface::Facade && w.faces[1].surface != Surface::Facade) return;
    // From far away plain sheets, as high as the wall with its coping.
    const float high = top + (w.coping ? metres(CopingHeight) : 0);
    if (w.post < 0) b.same(NearError);
    else b.plainer(NearError), faces(b, w, high, 1), caps(high, true);
    b.plainer(WallError);
    faces(b, w, high, 2);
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
            // A factory has high strip windows. Public wings have vertical
            // piers, ribbon glazing wraps around commercial buildings.
            const bool industrial=s.bay>=5000,glazed=s.bay<2600;
            const int group=industrial?2:glazed?5:3;
            const glm::vec3 trim=industrial?glm::vec3(.145f,.188f,.20f):
                                  glazed?glm::vec3(.074f,.107f,.118f):glm::vec3(.207f,.249f,.22f);
            const auto rail=[&](float x0,float x1,float y0,float y1,float deep){
                const auto lo=corner+side.right*x0+Y*y0,hi=corner+side.right*x1+Y*y1+side.out*deep;
                b.box(Surface::Ceramic,glm::min(lo,hi),glm::max(lo,hi));
            };
            b.tint=trim;
            rail(0.f,2*side.half,top-.24f,top+.074f,.175f);
            for(int i=1;i<bays;i+=group){
                const float x=float(i)*pitch;
                if(std::abs(x-side.half)<kept+.19f)continue;
                const float half=glazed?.067f:.142f;
                rail(x-half,x+half,0,top-.24f,.116f);
            }
            for (int32_t k = 0; k < s.storeys; ++k) {
                const float y=metres(k*s.storey);
                if(k>0){
                    b.tint=trim*(k%3==0?1.19f:.84f);
                    rail(0,2*side.half,y-.085f,y+.045f,glazed?.075f:.136f);
                }
                for (int32_t n = 0; n < bays; ++n) {
                    const float middle = (float(n) + .5f) * pitch - side.half;
                    if (!k && std::abs(middle) < width * .5f + kept) continue;
                    const float left=middle+side.half-width*.5f,low=y+metres(s.sill),high=y+metres(s.head);
                    const auto bay=corner+side.right*left+Y*low;
                    // Tint and the state of blinds repeat by bay rather than
                    // cloning one dark rectangle across the whole block.
                    const int draw=(n*17+k*23+n*k*5+s.storeys)%19;
                    b.tint=glm::vec3(.64f+.056f*draw)*(glazed?glm::vec3(.95f,1.16f,1.38f):glm::vec3(1));
                    b.quad(Surface::Pane,bay+side.out*lift,side.right,Y,width,high-low);
                    b.tint=trim*.62f;
                    const int panes=industrial?4:glazed?2:3;
                    for(int j=1;j<panes;++j)
                        b.quad(Surface::Steel,bay+side.right*(width*j/panes-.026f)+side.out*.041f,side.right,Y,.052f,high-low);
                    b.quad(Surface::Steel,bay+Y*((high-low)*.73f)+side.out*.042f,side.right,Y,width,.05f);
                    if(!glazed){
                        b.tint=trim*1.18f;
                        rail(left,left+width,low-.084f,low,.14f);
                    }
                    if(draw%7==0){
                        b.tint=glm::vec3(.281f,.278f,.235f);
                        const float drop=(high-low)*(draw==0?.66f:.39f);
                        b.quad(Surface::Cloth,bay+side.out*.026f+Y*(high-low-drop),side.right,Y,width,drop);
                    }
                }
            }
            b.tint=glm::vec3(1);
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
