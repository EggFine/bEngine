#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>
#include <utility>

namespace be::world {
namespace {

enum Key : uint64_t { Layout = 501, OneBlock, Core };

constexpr int32_t LaneGrade = 120; // Parts per thousand; over `StreetGrade` they are stairs.

using Point = std::array<int64_t, 2>;
using Line = std::vector<Point>;
struct Heading { int64_t x, z; }; // Length `Unit`.

// Turned to the left by steps of five degrees, up to a half turn.
Heading turned(Heading h, int steps) {
    constexpr int64_t cosines[19] = {16384, 16322, 16135, 15826, 15396, 14849, 14189, 13421, 12551, 11585, 10531, 9397, 8192, 6924, 5604, 4240, 2845, 1428, 0};
    const int64_t sign = steps < 0 ? -1 : 1;
    int64_t k = steps * sign;
    if (k > 18) h = {-h.z * sign, h.x * sign}, k -= 18;
    const int64_t c = cosines[k], s = cosines[18 - k] * sign;
    Heading out;
    direction((h.x * c - h.z * s) / Unit, (h.x * s + h.z * c) / Unit, out.x, out.z); // It squares them.
    return out;
}

int64_t apart(Point a, Point b) {
    const int64_t dx = b[0] - a[0], dz = b[1] - a[1];
    return int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
}

int64_t length(const Line& l) {
    int64_t sum = 0;
    for (size_t k = 0; k + 1 < l.size(); ++k) sum += apart(l[k], l[k + 1]);
    return sum;
}

// The point `t` along a line, and which way the line runs there.
Point pointAt(const Line& l, int64_t t, Heading* way = nullptr) {
    for (size_t k = 0;; ++k) {
        const int64_t run = apart(l[k], l[k + 1]);
        if (t > run && k + 2 < l.size()) {
            t -= run;
            continue;
        }
        const int64_t dx = l[k + 1][0] - l[k][0], dz = l[k + 1][1] - l[k][1];
        if (way) direction(dx, dz, way->x, way->z);
        return {l[k][0] + dx * t / std::max<int64_t>(run, 1), l[k][1] + dz * t / std::max<int64_t>(run, 1)};
    }
}

// How far a point is from a line, and the nearest point `t` along it.
std::pair<int64_t, int64_t> nearest(const Line& l, Point p) {
    int64_t best = INT64_MAX, run = 0, t = 0;
    for (size_t k = 0; k + 1 < l.size(); ++k) {
        const int64_t dx = l[k + 1][0] - l[k][0], dz = l[k + 1][1] - l[k][1], span = apart(l[k], l[k + 1]);
        const int64_t f = clampFixed(((p[0] - l[k][0]) * dx + (p[1] - l[k][1]) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
        const int64_t d = apart(p, {l[k][0] + dx * f / One, l[k][1] + dz * f / One});
        if (d < best) best = d, t = run + span * f / One;
        run += span;
    }
    return {best, t};
}

// A stretch of road as a rectangle, to test against others.
Plot strip(Point a, Point b, int32_t width) {
    Plot p;
    int64_t ux, uz;
    direction(b[0] - a[0], b[1] - a[1], ux, uz);
    p.gx = (a[0] + b[0]) / 2, p.gz = (a[1] + b[1]) / 2;
    p.dirX = int32_t(ux), p.dirZ = int32_t(uz);
    p.width = int32_t(apart(a, b)), p.depth = width;
    return p;
}

// A rectangle beside a line: its front `t` to `t + width` along it, at
// `offset` from the middle of the road, on the left (+1) or right (-1). On the
// inside of a bend it stands back until the road is clear.
Plot beside(const Line& l, int side, int64_t t, int64_t width, int64_t offset, int64_t depth) {
    const Point a = pointAt(l, t), b = pointAt(l, t + width);
    int64_t ux, uz;
    direction(b[0] - a[0], b[1] - a[1], ux, uz);
    const int64_t nx = -uz * side, nz = ux * side; // Away from the road.
    int64_t run = 0, bulge = 0;
    for (size_t k = 0; k < l.size(); ++k) {
        if (k > 0) run += apart(l[k - 1], l[k]);
        if (run > t && run < t + width) bulge = std::max(bulge, ((l[k][0] - a[0]) * nx + (l[k][1] - a[1]) * nz) / Unit);
    }
    const int64_t out = offset + bulge + depth / 2;
    Plot p;
    p.gx = (a[0] + b[0]) / 2 + nx * out / Unit, p.gz = (a[1] + b[1]) / 2 + nz * out / Unit;
    // The front faces the road: along -normal, where normal = (-dirZ, dirX).
    p.dirX = int32_t(ux * side), p.dirZ = int32_t(uz * side);
    p.width = int32_t(width), p.depth = int32_t(depth);
    p.frontage = Front;
    p.use = LandUse::Residential, p.building = BuildingType::SelfBuilt;
    p.south = southSide(p.dirX, p.dirZ);
    return p;
}

// The same rectangle reaching further to the front, or one behind it.
Plot reaching(Plot p, int64_t by) {
    p.gx += int64_t(p.dirZ) * by / 2 / Unit, p.gz -= int64_t(p.dirX) * by / 2 / Unit;
    p.depth += int32_t(by);
    return p;
}
Plot behind(const Plot& p, int64_t width, int64_t depth, int64_t gap) {
    Plot out = p;
    const int64_t by = (p.depth + depth) / 2 + gap;
    out.gx -= int64_t(p.dirZ) * by / Unit, out.gz += int64_t(p.dirX) * by / Unit;
    out.width = int32_t(width), out.depth = int32_t(depth);
    return out;
}

// Its corners from the front left, counter-clockwise; the back may be narrower.
void corners(const Plot& p, int64_t backTenths, std::array<int64_t, 4>& x, std::array<int64_t, 4>& z) {
    for (size_t e = 0; e < 4; ++e) {
        const int64_t w = (e == 0 || e == 3 ? -1 : 1) * int64_t(p.width) / 2 * (e < 2 ? 10 : backTenths) / 10, d = (e < 2 ? -1 : 1) * int64_t(p.depth) / 2;
        x[e] = p.gx + (p.dirX * w - p.dirZ * d) / Unit, z[e] = p.gz + (p.dirZ * w + p.dirX * d) / Unit;
    }
}

// Whether a link as it is laid passes within `clear` of a rectangle.
bool crosses(Generator& g, const Plot& p, const Link& l, int64_t clear) {
    const int64_t reach = (p.width + p.depth) / 2 + clear + 400; // It may move that far to join another road.
    for (size_t i = 0; i + 1 < l.points.size(); ++i) {
        const LinkPoint &ra = l.points[i], &rb = l.points[i + 1];
        if (std::max(ra.gx, rb.gx) < p.gx - reach || std::min(ra.gx, rb.gx) > p.gx + reach || std::max(ra.gz, rb.gz) < p.gz - reach || std::min(ra.gz, rb.gz) > p.gz + reach) continue;
        const LinkPoint a = g.laid(l, i), b = g.laid(l, i + 1);
        if (a.flags & (Streets | Tunnel | Shared)) continue;
        if (urban::touches(p, strip({a.gx, a.gz}, {b.gx, b.gz}, 0), clear)) return true;
    }
    return false;
}

} // namespace

// Lays out one village. The steps share what already stands.
struct VillageBuilder {
    // A lane or path, and what it leads to: the furthest of these is where
    // it ends.
    struct Way {
        Line line;
        int32_t width = 0;
        int parent = -1;
        int64_t start = 0; // Along the parent.
        int ring = -1;     // The lane its far end runs into.
        int64_t meets = 0; // Along that one.
        bool gone = false;
        std::vector<int64_t> used{};
    };

    Generator& g;
    const Settlement& v;
    det::Rng rng;
    std::vector<Way> ways{};
    std::vector<Plot> taken{}, houses{}; // The hall, open ground and ponds; and the houses.
    std::vector<const Link*> roads{};
    const urban::VillageStyle& look = urban::villageStyle();

    bool within(const Plot& p, int64_t margin) const {
        const int64_t most = v.radius + VillageReach - margin - (p.width + p.depth) / 2;
        return std::max(std::abs(p.gx - v.gx), std::abs(p.gz - v.gz)) <= most;
    }
    bool byRoad(const Plot& p, int64_t gap) const {
        return std::ranges::any_of(roads, [&](const Link* l) { return crosses(g, p, *l, LinkWidth[int(l->kind)] / 2 + gap); });
    }
    static bool hits(const Plot& p, const std::vector<Plot>& others, int64_t gap) {
        return std::ranges::any_of(others, [&](const Plot& o) { return urban::touches(p, o, gap); });
    }
    // Whether a rectangle comes within `gap` of a lane. The one it starts
    // from, `own`, may come within `ownGap`, or has no say when that is negative.
    bool onWay(const Plot& p, int64_t gap, int own = -1, int64_t ownGap = 0) const {
        for (size_t n = 0; n < ways.size(); ++n) {
            const Way& w = ways[n];
            const int64_t near = int(n) == own ? ownGap : gap;
            if (w.gone || (int(n) == own && ownGap < 0)) continue;
            for (size_t k = 0; k + 1 < w.line.size(); ++k)
                if (urban::touches(p, strip(w.line[k], w.line[k + 1], w.width), near)) return true;
        }
        return false;
    }
    // Dry, and rising by no more than so many parts per thousand across it.
    bool level(const Plot& p, int64_t most, int64_t& rise) const {
        std::array<int64_t, 4> x, z;
        corners(p, 10, x, z);
        int32_t low = INT32_MAX, high = INT32_MIN;
        for (size_t e = 0; e < 5; ++e) {
            const Sample s = e < 4 ? g.sample(x[e], z[e]) : g.sample(p.gx, p.gz);
            if (s.water) return false;
            low = std::min(low, s.height), high = std::max(high, s.height);
        }
        rise = int64_t(high - low) * 100 / std::max<int64_t>(1, apart({x[0], z[0]}, {x[2], z[2]}));
        return rise <= most;
    }
    bool stands(Plot& p) const { return g.plotFits(p) && g.terraced(p) && g.plotFits(p); }

    // One more stretch of a road. Of the turns it may take it prefers those
    // that keep level, bend the way it has been bending and lead on towards
    // `goal`. False where every way is wet, too steep or not clear.
    template <class Clear> bool advance(Line& l, Heading& h, Heading goal, int64_t step, int bend, int most, int32_t steepest, const Clear& clear) {
        const Point from = l.back();
        int64_t best = INT64_MAX;
        Heading way{};
        Point end{};
        for (int k = -most; k <= most; ++k) {
            const Heading t = turned(h, k);
            const int64_t ahead = (t.x * goal.x + t.z * goal.z) / Unit, whim = rng.range(0, 40);
            if (ahead < Unit * 6 / 10) continue;
            const Point to{from[0] + t.x * step / Unit, from[1] + t.z * step / Unit};
            const Street s = street(from, to, StreetKind::Alley, look.laneWidth);
            if (s.bridge || s.grade > steepest || !clear(from, to)) continue;
            const int64_t cost = int64_t(s.grade) * 4 + whim + (k * bend < 0 ? 40 : k * bend > 0 ? 0 : 20) + (Unit - ahead) * 200 / Unit;
            if (cost < best) best = cost, way = t, end = to;
        }
        if (best == INT64_MAX) return false;
        h = way;
        l.push_back(end);
        return true;
    }
    Street street(Point a, Point b, StreetKind kind, int32_t width) const {
        Street s{a[0], a[1], b[0], b[1], kind, width, 0, false, false, false};
        g.measure(s);
        return s;
    }

    VillageCore core(Heading towards);
    void lane(int parent, int64_t start, Heading h, int64_t most);
    void path(int parent, int64_t start, Heading h, int64_t most);
    void close(Way& w, Heading h);
    void threshing(Superblock& out);
    void settle(size_t way, uint64_t block, Superblock& out);
    void build(const VillageCore&, uint64_t block, Superblock& out);
};

// The main street winds through the centre, from the side the nearest
// neighbour lies on to the other. Beside it stands the hall behind an open
// yard, and across from the hall lies a pond, as the old rules want it.
VillageCore VillageBuilder::core(Heading towards) {
    VillageCore out;
    const auto half = [&](Heading goal) {
        Line l{{v.gx, v.gz}};
        Heading h = goal;
        int bend = rng.chance(1, 2) ? 1 : -1;
        for (int64_t gone = 0; gone < v.radius;) {
            const int64_t step = rng.range(200, 280);
            if (rng.chance(1, 4)) bend = -bend;
            if (!advance(l, h, goal, step, bend, 2, StreetGrade, [](Point, Point) { return true; })) break;
            gone += step;
        }
        return l;
    };
    Line& l = out.street;
    l = half(towards);
    const Line back = half({-towards.x, -towards.z});
    std::ranges::reverse(l);
    const int64_t middle = length(l);
    l.insert(l.end(), back.begin() + 1, back.end());
    if (l.size() < 2) l.push_back({v.gx - towards.x * 100 / Unit, v.gz - towards.z * 100 / Unit});
    const int64_t total = length(l);

    const int64_t yardWidth = look.yardWidth.pick(rng), yardDepth = look.yardDepth.pick(rng), hallWidth = look.hallWidth.pick(rng), hallDepth = look.hallDepth.pick(rng);
    const int64_t pondLength = look.pondLength.pick(rng), pondDepth = look.pondDepth.pick(rng);
    const int first = rng.chance(1, 2) ? 1 : -1;
    int64_t rise;
    const auto pondAt = [&](int side, int64_t t, Plot& bed) {
        if (t < 0 || t + pondLength > total) return false;
        bed = beside(l, side, t, pondLength, look.mainWidth / 2 + 30, pondDepth);
        return level(bed, 60, rise) && !hits(bed, taken, 30);
    };
    int found = 0;
    Plot yard, hall, bed;
    for (const int64_t shift : {0, 120, -120, 240, -240, 400, -400})
        for (const int side : {first, -first}) {
            const int64_t t = middle + shift - yardWidth / 2;
            if (found == 2 || t < 0 || t + yardWidth > total) continue;
            const Plot y = beside(l, side, t, yardWidth, look.mainWidth / 2, yardDepth);
            Plot h = behind(y, hallWidth, hallDepth, 5), b;
            h.use = LandUse::Public, h.building = BuildingType::Temple;
            if (!level(y, 60, rise) || !stands(h)) continue;
            const int now = pondAt(-side, middle + shift - pondLength / 2, b) ? 2 : 1;
            if (now > found) found = now, yard = y, hall = h, bed = b;
        }
    if (found) {
        out.hall.push_back(hall);
        Court c;
        corners(reaching(yard, look.mainWidth / 2), 10, c.x, c.z);
        out.courts.push_back(c);
        taken.push_back(yard), taken.push_back(hall);
    }
    // Without room for the pond there, wherever else along the street.
    for (int64_t t = 40; found != 2 && t + pondLength < total; t += 120)
        for (const int side : {first, -first})
            if (found != 2 && pondAt(side, t, bed)) found = 2;
    if (found == 2) {
        Pond pond;
        corners(bed, 7, pond.x, pond.z);
        pond.level = INT32_MAX;
        for (size_t e = 0; e < 4; ++e) pond.level = std::min(pond.level, g.sample(pond.x[e], pond.z[e]).height - 30);
        out.ponds.push_back(pond);
        taken.push_back(bed);
    }
    out.taken = taken;
    return out;
}

// A lane grows away from another, a stretch at a time, and keeps its distance
// from the rest.
void VillageBuilder::lane(int parent, int64_t start, Heading h, int64_t most) {
    Way w;
    w.line = {pointAt(ways[size_t(parent)].line, start)};
    w.width = look.laneWidth, w.parent = parent, w.start = start;
    const Heading goal = h;
    int bend = rng.chance(1, 2) ? 1 : -1;
    for (int64_t gone = 0; gone < most;) {
        const int64_t step = rng.range(130, 220);
        if (rng.chance(1, 3)) bend = -bend;
        const int64_t own = w.line.size() == 1 ? -1 : 60;
        const bool on = advance(w.line, h, goal, step, bend, 3, LaneGrade, [&](Point a, Point b) {
            const Plot s = strip(a, b, look.laneWidth);
            return within(s, look.apart() + 30) && !byRoad(s, 40) && !hits(s, taken, 15) && !onWay(s, look.apart(), parent, own);
        });
        if (!on) break;
        gone += step;
    }
    if (w.line.size() < 3) return;
    if (rng.chance(2, 3)) close(w, h);
    ways.push_back(std::move(w));
}

// Runs on into another lane close ahead, which makes a ring.
void VillageBuilder::close(Way& w, Heading h) {
    const Point end = w.line.back();
    int64_t best = 450, t = 0;
    int target = -1;
    for (size_t n = 0; n < ways.size(); ++n) {
        if (int(n) == w.parent) continue;
        const auto [d, at] = nearest(ways[n].line, end);
        if (d >= best || d < 60) continue;
        const Point to = pointAt(ways[n].line, at);
        if ((to[0] - end[0]) * h.x + (to[1] - end[1]) * h.z < d * Unit / 2) continue;
        best = d, target = int(n), t = at;
    }
    if (target < 0) return;
    const Point to = pointAt(ways[size_t(target)].line, t);
    const Plot s = strip(end, to, look.laneWidth);
    const Street last = street(end, to, StreetKind::Alley, look.laneWidth);
    if (last.bridge || last.grade > LaneGrade || byRoad(s, 40) || hits(s, taken, 15) || onWay(s, 60, target, -1)) return;
    w.line.push_back(to);
    w.ring = target, w.meets = t;
}

// A path from the end of a lane out between the fields, along the slope.
void VillageBuilder::path(int parent, int64_t start, Heading h, int64_t most) {
    Way w;
    w.line = {pointAt(ways[size_t(parent)].line, start)};
    w.width = PathWidth, w.parent = parent, w.start = start;
    const Heading goal = h;
    int bend = rng.chance(1, 2) ? 1 : -1;
    for (int64_t gone = 0; gone < most;) {
        const int64_t step = rng.range(140, 240);
        if (rng.chance(1, 3)) bend = -bend;
        const int64_t own = w.line.size() == 1 ? -1 : 20;
        const bool on = advance(w.line, h, goal, step, bend, 4, LaneGrade, [&](Point a, Point b) {
            const Plot s = strip(a, b, PathWidth);
            return within(s, 40) && !byRoad(s, 15) && !hits(s, taken, 15) && !hits(s, houses, 5) && !onWay(s, 40, parent, own);
        });
        if (!on) break;
        gone += step;
    }
    if (w.line.size() >= 3) ways.push_back(std::move(w));
}

// Open concrete where the harvest was dried: on the flattest ground beside a
// lane, rather at the edge of the village.
void VillageBuilder::threshing(Superblock& out) {
    const int64_t width = look.floorWidth.pick(rng), depth = look.floorDepth.pick(rng);
    int64_t best = INT64_MAX, at = 0;
    size_t way = 0;
    Plot floor;
    for (size_t n = 0; n < ways.size(); ++n) {
        const int64_t total = length(ways[n].line);
        for (int64_t t = n ? 80 : 20; t + width <= total; t += 100)
            for (const int side : {1, -1}) {
                const Plot p = beside(ways[n].line, side, t, width, ways[n].width / 2 + 5, depth);
                int64_t rise;
                if (!within(p, 40) || byRoad(p, 20) || hits(p, taken, 30) || onWay(p, 2) || !level(p, 45, rise)) continue;
                const int64_t score = rise * 20 - apart({p.gx, p.gz}, {v.gx, v.gz}) / 5;
                if (score < best) best = score, floor = p, way = n, at = t + width;
            }
    }
    if (best == INT64_MAX) return;
    Court c;
    c.kind = CourtKind::Threshing;
    corners(reaching(floor, ways[way].width / 2 + 5), 10, c.x, c.z);
    out.courts.push_back(c);
    taken.push_back(floor);
    ways[way].used.push_back(at);
}

// Houses along both sides of a lane, wall to the road. Their plots differ in
// width and depth, so their backs and, with the yards the building generator
// leaves, their fronts stand at no common line.
void VillageBuilder::settle(size_t way, uint64_t block, Superblock& out) {
    const Line line = ways[way].line;
    const int64_t total = length(line), offset = ways[way].width / 2 + 5;
    for (const int side : {1, -1})
        for (int64_t t = rng.range(10, 60); t + look.leastWidth <= total;) {
            const int64_t width = std::min<int64_t>(look.houseWidth.pick(rng), total - t);
            int64_t depth = (rng.chance(1, 4) ? look.shallowDepth : look.houseDepth).pick(rng);
            bool built = false;
            for (int k = 0; k < 2 && !built && depth >= look.leastDepth; ++k, depth -= look.giveUp) {
                Plot p = beside(line, side, t, width, offset, depth);
                if (!within(p, 20) || hits(p, houses, look.passage) || hits(p, taken, 30) || onWay(p, 3) || byRoad(p, 30) || !stands(p)) continue;
                p.seed = rng.next(), p.block = block;
                houses.push_back(p), out.plots.push_back(p);
                built = true;
            }
            if (!built) {
                t += 20;
                continue;
            }
            ways[way].used.push_back(t + width);
            // Some with a bed of vegetables between, most with a way through.
            t += width + (rng.chance(1, 8) ? rng.range(80, 180) : rng.range(look.passage + 1, 50));
        }
}

void VillageBuilder::build(const VillageCore& core, uint64_t block, Superblock& out) {
    ways.push_back({core.street, look.mainWidth});
    taken = core.taken;
    out.ponds = core.ponds, out.courts = core.courts;
    for (Plot hall : core.hall) {
        if (byRoad(hall, 30)) continue;
        hall.seed = rng.next(), hall.block = block;
        out.plots.push_back(hall);
        out.landmarks.push_back({hall.gx, hall.gz, LandmarkKind::Temple});
    }
    // Lanes off the main street, then lanes off those.
    const int64_t total = length(core.street);
    Heading way;
    for (const int side : {1, -1})
        for (int64_t t = rng.range(150, 400); t < total - 150; t += rng.range(380, 800)) {
            pointAt(core.street, t, &way);
            lane(0, t, turned(way, side * rng.range(13, 23)), rng.range(450, 1500));
        }
    const size_t mains = ways.size();
    for (size_t n = 1; n < ways.size() && ways.size() < 40; ++n) {
        const int64_t span = length(ways[n].line);
        if (span < 500 || !rng.chance(n < mains ? 2 : 1, 3)) continue;
        const int64_t t = rng.range(int32_t(span / 3), int32_t(span * 4 / 5));
        pointAt(ways[n].line, t, &way);
        lane(int(n), t, turned(way, (rng.chance(1, 2) ? 1 : -1) * rng.range(12, 20)), rng.range(300, 900));
    }
    threshing(out);
    if (v.radius > 1900) threshing(out);
    for (size_t n = 0; n < ways.size(); ++n) settle(n, block, out);
    // A lane goes as far as somebody lives, or on to where it leads.
    for (size_t n = ways.size(); n-- > 1;) {
        Way& w = ways[n];
        if (w.used.empty()) {
            w.gone = true;
            continue;
        }
        ways[size_t(w.parent)].used.push_back(w.start);
        if (w.ring >= 0) {
            ways[size_t(w.ring)].used.push_back(w.meets);
            continue;
        }
        const int64_t last = std::ranges::max(w.used);
        int64_t run = 0;
        for (size_t k = 1; k < w.line.size(); ++k)
            if ((run += apart(w.line[k - 1], w.line[k])) >= last) w.line.resize(k + 1);
    }
    // Paths go on from where lanes end, and fork.
    const size_t lanes = ways.size();
    for (size_t n = 1; n < lanes; ++n) {
        if (ways[n].gone || ways[n].ring >= 0 || !rng.chance(3, 4)) continue;
        const int64_t span = length(ways[n].line);
        pointAt(ways[n].line, span, &way);
        path(int(n), span, way, rng.range(600, 1300));
    }
    const size_t trunks = ways.size();
    for (size_t n = lanes; n < trunks; ++n) {
        if (!rng.chance(1, 2)) continue;
        const int64_t span = length(ways[n].line), t = rng.range(int32_t(span / 4), int32_t(span * 3 / 4));
        pointAt(ways[n].line, t, &way);
        path(int(n), t, turned(way, (rng.chance(1, 2) ? 1 : -1) * rng.range(11, 18)), rng.range(400, 900));
    }
    for (size_t n = 0; n < ways.size(); ++n)
        for (size_t k = 0; !ways[n].gone && k + 1 < ways[n].line.size(); ++k)
            out.streets.push_back(street(ways[n].line[k], ways[n].line[k + 1], n ? StreetKind::Alley : StreetKind::Local, ways[n].width));
}

const VillageCore& Generator::villageCore(const Settlement& v) {
    const uint64_t key = v.key();
    if (const auto it = villageCores_.find(key); it != villageCores_.end()) return it->second;
    int64_t dx = Unit, dz = 0, nearest = INT64_MAX;
    for (const Node& n : partners(v)) {
        const int64_t ex = n.gx - v.gx, ez = n.gz - v.gz, d = ex * ex + ez * ez;
        if (d < nearest) nearest = d, dx = ex, dz = ez;
    }
    Heading towards;
    direction(dx, dz, towards.x, towards.z);
    VillageBuilder b{*this, v, det::Rng(det::child(det::child(seed_, Core), key))};
    return villageCores_.emplace(key, b.core(towards)).first->second;
}

const Superblock& Generator::village(const Settlement& v) {
    const uint64_t key = v.key();
    if (const auto it = villages_.find(key); it != villages_.end()) return it->second;
    Superblock out;
    out.built = true;
    out.settlement = key;
    out.region = uint8_t(sample(v.gx, v.gz).region);
    VillageBuilder b{*this, v, det::Rng(det::child(det::child(seed_, Layout), key))};
    const int64_t m = v.radius + VillageReach;
    b.roads = linksNear(v.gx - m, v.gz - m, v.gx + m, v.gz + m);
    b.build(villageCore(v), det::child(det::child(seed_, OneBlock), key), out);
    return villages_.emplace(key, std::move(out)).first->second;
}

} // namespace be::world
