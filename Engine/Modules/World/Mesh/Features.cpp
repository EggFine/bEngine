#include "Modules/World/Mesh/Features.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace be::world::mesh {
namespace {

constexpr Surface LinkSurface[LinkKindCount] = {Surface::Asphalt, Surface::Lane, Surface::Ballast};
constexpr double Kerb = 0.12;

// The rectangle asked about. Roads count up to `reach` around it, which takes
// in the ring of grid points outside a tile.
struct Box {
    int64_t x0, z0, x1, z1, reach;
    glm::dvec2 at(int64_t x, int64_t z) const { return {double(x - x0) / 10, double(z - z0) / 10}; }
    bool near(int64_t ax, int64_t az, int64_t bx, int64_t bz, int64_t half) const {
        const int64_t margin = reach + half;
        return std::min(ax, bx) - margin <= x1 && std::max(ax, bx) + margin >= x0 && std::min(az, bz) - margin <= z1 && std::max(az, bz) + margin >= z0;
    }
};

glm::dvec2 left(glm::dvec2 d) { return {-d.y, d.x}; }

void addLink(Generator& world, const Box& box, const Link& l, Features& out, std::vector<Area>& roads) {
    const size_t n = l.points.size();
    constexpr int64_t Moved = 400; // More than a vertex moves to join another road.
    const int32_t half = LinkWidth[int(l.kind)] / 2;
    const Surface surface = LinkSurface[int(l.kind)];
    const double wide = double(half) / 10;
    const auto direction = [&](size_t from, size_t to, glm::dvec2 otherwise) {
        const LinkPoint a = world.laid(l, from), b = world.laid(l, to);
        const glm::dvec2 d = box.at(b.gx, b.gz) - box.at(a.gx, a.gz);
        return glm::length(d) > 0.05 ? glm::normalize(d) : otherwise;
    };
    std::vector<Corridor> stretches;
    double run = 0;
    for (size_t i = 0; i + 1 < n; ++i) {
        const LinkPoint &ra = l.points[i], &rb = l.points[i + 1];
        const double start = run;
        run += glm::length(box.at(rb.gx, rb.gz) - box.at(ra.gx, ra.gz));
        if (!box.near(ra.gx, ra.gz, rb.gx, rb.gz, half + Moved)) continue;
        const LinkPoint a = world.laid(l, i), b = world.laid(l, i + 1);
        const glm::dvec2 pa = box.at(a.gx, a.gz), pb = box.at(b.gx, b.gz);
        const double length = glm::length(pb - pa);
        if (length < 0.05 || (a.flags & (Tunnel | Streets | Shared)) || !box.near(a.gx, a.gz, b.gx, b.gz, half)) continue;
        const bool bridge = a.flags & Bridge;
        const uint8_t last = i > 0 ? world.laid(l, i - 1).flags : 0;
        const bool before = last & Tunnel, after = i + 2 < n && (b.flags & Tunnel);
        stretches.push_back({a.gx, a.gz, b.gx, b.gz, a.height, b.height, half, !bridge, before, after});
        const double climb = double(b.height - a.height) / 100 / length;
        if (before) out.portals.push_back({pa, (pa - pb) / length, wide, double(a.height) / 100, -climb, surface});
        if (after) out.portals.push_back({pb, (pb - pa) / length, wide, double(b.height) / 100, climb, surface});
        if (bridge) {
            out.decks.push_back({pa, pb, wide + 0.3, double(a.height) / 100, double(b.height) / 100, surface});
            continue;
        }
        // Mitred at both ends, so stretches share an edge round a bend. Where
        // it leaves another road or meets a tunnel it is cut off square.
        const glm::dvec2 d = (pb - pa) / length;
        const auto corner = [&](size_t k) {
            const glm::dvec2 m = (k > 0 && !(k == i && (last & (Shared | Tunnel))) ? direction(k - 1, k, d) : d) + (k + 1 < n && !(k > i && (b.flags & (Shared | Tunnel))) ? direction(k, k + 1, d) : d);
            const glm::dvec2 across = glm::length(m) > 0.5 ? left(glm::normalize(m)) : left(d);
            return across * (wide / std::max(0.5, glm::dot(across, left(d))));
        };
        const glm::dvec2 sa = corner(i), sb = corner(i + 1);
        Area r;
        r.ring = {pa - sa, pb - sb, pb + sb, pa + sa};
        r.surface = surface;
        r.road = true, r.origin = pa, r.along = d, r.start = start;
        roads.push_back(std::move(r));
    }
    if (!stretches.empty()) out.corridors.push_back(std::move(stretches));
}

// Where a street crosses water: spans in metres along it. A small stream is
// filled over and leaves no span; anything more takes a bridge.
std::vector<std::pair<double, double>> crossings(Generator& world, const Box& box, const Street& s, glm::dvec2 d, double length, Surface surface, Features& out) {
    std::vector<std::pair<double, double>> spans;
    if (!s.bridge && !s.culvert) return spans;
    constexpr double Bank = 8, Pace = 4;
    const auto point = [&](double t) { return std::pair(s.ax + int64_t(d.x * t * 10), s.az + int64_t(d.y * t * 10)); };
    double from = -1, to = 0;
    bool small = true;
    int32_t level = INT32_MIN;
    const auto close = [&] {
        const double t0 = std::max(0.0, from - Bank), t1 = std::min(length, to + Bank);
        const auto [px, pz] = point(t0);
        const auto [qx, qz] = point(t1);
        // The ends rest on the ground, clear of the water; a street that ends
        // in the river itself stops at the same height.
        const auto rest = [&](int64_t x, int64_t z) {
            const Sample g = world.sample(x, z);
            return g.water ? g.level + 150 : small ? g.height : std::max(g.height, level + 60);
        };
        const int32_t h0 = rest(px, pz), h1 = rest(qx, qz);
        out.corridors.push_back({{px, pz, qx, qz, h0, h1, s.width / 2, small}});
        if (!small) {
            out.decks.push_back({box.at(px, pz), box.at(qx, qz), double(s.width) / 20, double(h0) / 100, double(h1) / 100, surface});
            spans.push_back({t0, t1});
        }
        from = -1, small = true, level = INT32_MIN;
    };
    for (double t = 0;; t += Pace) {
        const double u = std::min(t, length);
        const auto [x, z] = point(u);
        const Sample g = world.sample(x, z);
        if (g.water) {
            if (from < 0) from = u;
            to = u, small = small && g.culvertable(), level = std::max(level, g.level);
        } else if (from >= 0 && u - to > 2 * Bank) close();
        if (u >= length) break;
    }
    if (from >= 0) close();
    return spans;
}

// Rivers near the rectangle. Close by they are surfaces of their own that
// tuck into the banks; further off the grid is too coarse to show a bed, so
// they are painted on the ground.
void addRivers(Generator& world, const Box& box, int level, Features& out, std::vector<Area>& painted) {
    const auto node = [](int64_t v) { return floorDiv(v, RiverCell); };
    for (const RiverSegment& r : world.rivers(node(box.x0) - 2, node(box.z0) - 2, node(box.x1) + 2, node(box.z1) + 2)) {
        if (level == 2 && r.flow < RoadCulvertFlow) continue; // Creeks.
        int64_t x[5], z[5];
        world.riverLine(r, x, z);
        const double half = double(r.width) / 20 + (level == 0 ? 0.3 : 0);
        double run = 0;
        for (int i = 0; i < 4; ++i) {
            const glm::dvec2 a = box.at(x[i], z[i]), b = box.at(x[i + 1], z[i + 1]);
            const double length = glm::length(b - a), start = run;
            run += length;
            if (length < 0.05 || !box.near(x[i], z[i], x[i + 1], z[i + 1], r.width)) continue;
            // Streams under a city run in pipes.
            if (!world.sample((x[i] + x[i + 1]) / 2, (z[i] + z[i + 1]) / 2).water) continue;
            const glm::dvec2 d = (b - a) / length;
            // Rounded at its ends, which closes the bends and the confluences.
            Polygon ring;
            for (int k = 0; k < 10; ++k) {
                const double turn = 3.14159265358979 * (k < 5 ? double(k) / 4 - 0.5 : double(k - 5) / 4 + 0.5);
                ring.push_back((k < 5 ? b : a) + (d * std::cos(turn) + left(d) * std::sin(turn)) * half);
            }
            if (level > 0) {
                Area w;
                w.ring = std::move(ring), w.surface = Surface::Water;
                w.road = true, w.origin = a, w.along = d, w.start = start;
                painted.push_back(std::move(w));
                continue;
            }
            const auto height = [&](int k) { return double(r.levelA + int64_t(r.levelB - r.levelA) * k / 4) / 100; };
            out.streams.push_back({std::move(ring), a, b, height(i), height(i + 1), start});
        }
    }
}

} // namespace

Polygon outline(const Plot& p, int64_t ox, int64_t oz) {
    const glm::dvec2 centre(double(p.gx - ox) / 10, double(p.gz - oz) / 10), along = glm::normalize(glm::dvec2(p.dirX, p.dirZ));
    const glm::dvec2 w = along * (double(p.width) / 20), d = left(along) * (double(p.depth) / 20);
    return {centre - w - d, centre + w - d, centre + w + d, centre - w + d};
}

// A metre and a half out from the middle of the front: plots stand a metre
// back from the street, so this is on its edge.
WorldPos doorstep(const Plot& p) {
    const int64_t out = p.depth / 2 + 15;
    return WorldPos::at(p.gx + int64_t(p.dirZ) * out / Unit, p.gz - int64_t(p.dirX) * out / Unit);
}

double Stream::height(glm::dvec2 p) const {
    const glm::dvec2 d = b - a;
    return ha + (hb - ha) * std::clamp(glm::dot(p - a, d) / glm::dot(d, d), 0.0, 1.0);
}

Polygon Deck::ring() const {
    const glm::dvec2 side = left(glm::normalize(b - a)) * half;
    return {a - side, b - side, b + side, a + side};
}

double Deck::height(glm::dvec2 p) const {
    const glm::dvec2 d = b - a;
    return ha + (hb - ha) * std::clamp(glm::dot(p - a, d) / glm::dot(d, d), 0.0, 1.0);
}

Features gather(Generator& world, int64_t x0, int64_t z0, int64_t x1, int64_t z1, int level) {
    Features out;
    const int64_t reach = Shoulder + 40 + int64_t(Spacing[level]) * Decimetres;
    const Box box{x0, z0, x1, z1, reach};
    // Roads between settlements, ordered by what they are and not by where
    // the tile lies: where two shape the same ground the later one wins, and
    // every tile must agree. The biggest roads come last.
    std::vector<const Link*> links = world.linksNear(x0 - reach - 400, z0 - reach - 400, x1 + reach + 400, z1 + reach + 400);
    std::ranges::sort(links, [](const Link* a, const Link* b) { return Generator::leads(*b, *a); });
    std::vector<Area> roads, carriageways, lanes, open, pavements, water;
    addRivers(world, box, level, out, water);
    std::vector<std::vector<Area>> drawn(links.size());
    for (size_t k = 0; k < links.size(); ++k) addLink(world, box, *links[k], out, drawn[k]);
    // The bigger road runs on over the end of the smaller, and both over rails.
    for (const LinkKind kind : {LinkKind::Highway, LinkKind::Rural, LinkKind::Rail})
        for (size_t k = links.size(); k-- > 0;)
            if (links[k]->kind == kind) std::ranges::move(drawn[k], std::back_inserter(roads));

    // Streets of towns and villages.
    std::vector<const Superblock*> places;
    for (int64_t j = floorDiv(z0 - reach, SuperblockSize) - 1; j <= floorDiv(z1 + reach, SuperblockSize) + 1; ++j)
        for (int64_t i = floorDiv(x0 - reach, SuperblockSize) - 1; i <= floorDiv(x1 + reach, SuperblockSize) + 1; ++i)
            if (const Superblock& s = world.superblock(i, j); s.built) places.push_back(&s);
    const size_t towns = places.size();
    const auto villages = world.villagesNear(x0 - reach, z0 - reach, x1 + reach, z1 + reach);
    places.insert(places.end(), villages.begin(), villages.end());
    for (size_t n = 0; n < places.size(); ++n)
        for (const Street& s : places[n]->streets) {
            if ((level == 2 && s.kind != StreetKind::Arterial) || !box.near(s.ax, s.az, s.bx, s.bz, s.width / 2)) continue;
            const glm::dvec2 a = box.at(s.ax, s.az), b = box.at(s.bx, s.bz);
            const double length = glm::length(b - a);
            if (length < 0.5) continue;
            const glm::dvec2 d = (b - a) / length, side = left(d);
            const bool plain = s.kind == StreetKind::Alley || n >= towns; // Concrete from wall to wall.
            const double half = double(s.width) / 20, walk = plain ? 0 : s.kind == StreetKind::Arterial ? 4.0 : s.width >= 120 ? 2.5 : 2.0;
            const double road = half - walk;
            const bool path = s.kind == StreetKind::Alley && s.width <= PathWidth;
            const Surface surface = path ? Surface::Dirt : plain ? Surface::Lane : Surface::Asphalt;
            const auto strip = [&](double t0, double t1, double from, double to, Surface what, double lift, std::vector<Area>& into) {
                Area r;
                r.ring = {a + d * t0 + side * from, a + d * t1 + side * from, a + d * t1 + side * to, a + d * t0 + side * to};
                r.surface = what, r.lift = lift;
                r.road = &into != &pavements, r.origin = a, r.along = d;
                into.push_back(std::move(r));
            };
            // On the ground between its bridges. It runs on a little past its
            // ends, which fills the corner where two streets end on each other.
            auto spans = crossings(world, box, s, d, length, surface, out);
            spans.push_back({length + road, length + road});
            double t = -road;
            for (const auto& [t0, t1] : spans) {
                if (t0 - t > 0.05) {
                    strip(t, t0, -road, road, surface, 0, path ? open : plain ? lanes : carriageways);
                    if (walk > 0) {
                        const double lift = level == 0 ? Kerb : 0;
                        // On to the plots, a metre behind the edge of the street.
                        strip(t, t0, -half - 1.05, -road, Surface::Pavement, lift, pavements);
                        strip(t, t0, road, half + 1.05, Surface::Pavement, lift, pavements);
                    }
                }
                t = t1;
            }
        }
    const auto ground = [&](const auto& piece, Surface surface) {
        Area a;
        for (size_t e = 0; e < 4; ++e) a.ring.push_back(box.at(piece.x[e], piece.z[e]));
        a.surface = surface;
        return a;
    };
    const auto addPonds = [&](const std::vector<Pond>& ponds) {
        for (const Pond& p : ponds) {
            if (level > 0) water.push_back(ground(p, Surface::Water));
            else if (std::ranges::max(p.x) >= x0 && std::ranges::min(p.x) <= x1 && std::ranges::max(p.z) >= z0 && std::ranges::min(p.z) <= z1) out.ponds.push_back(p);
        }
    };
    for (int64_t j = floorDiv(z0, SuperblockSize); j <= floorDiv(z1, SuperblockSize); ++j)
        for (int64_t i = floorDiv(x0, SuperblockSize); i <= floorDiv(x1, SuperblockSize); ++i) addPonds(world.ponds(i, j));
    // Those of villages, and the open ground there.
    for (const Superblock* s : villages) {
        addPonds(s->ponds);
        if (level < 2)
            for (const Court& c : s->courts) open.push_back(ground(c, Surface::Lane));
    }
    // Plots. A park keeps the lie of the land.
    std::vector<Area> parks;
    for (const Superblock* s : places)
        for (const Plot& p : s->plots) {
            const int64_t half = (p.width + p.depth) / 2;
            if (level > 0 || p.gx + half < x0 || p.gx - half > x1 || p.gz + half < z0 || p.gz - half > z1) continue;
            if (p.use != LandUse::Green) out.plots.push_back(p);
            else parks.push_back({outline(p, x0, z0), {}, {}, Surface::Grass});
        }
    // Carriageways cross everything, and alleys cross pavements.
    const glm::dvec2 size = box.at(x1, z1);
    for (auto* group : {&roads, &carriageways, &lanes, &open, &pavements, &parks, &water})
        for (Area& r : *group) {
            r.low = r.high = r.ring.front();
            for (const glm::dvec2& p : r.ring) r.low = glm::min(r.low, p), r.high = glm::max(r.high, p);
            if (r.high.x > -1 && r.high.y > -1 && r.low.x < size.x + 1 && r.low.y < size.y + 1) out.areas.push_back(std::move(r));
        }
    return out;
}

} // namespace be::world::mesh
