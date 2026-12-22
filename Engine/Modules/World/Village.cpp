#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>

namespace be::world {
namespace {

enum Key : uint64_t { Layout = 501 };

constexpr int32_t SpineWidth = 60, LaneWidth = 40; // Decimetres.
constexpr int64_t RoadClearance = 60;              // From a road's centre line to a house.

struct Frame { int64_t x, z, ux, uz; }; // Origin and unit direction (Unit long).

// Whether a link as it is laid passes within `clear` of a plot rectangle.
bool crosses(Generator& g, const Plot& p, const Link& l, int64_t clear) {
    const int64_t reach = (p.width + p.depth) / 2 + clear + 400; // It may move that far to join another road.
    for (size_t i = 0; i + 1 < l.points.size(); ++i) {
        const LinkPoint &ra = l.points[i], &rb = l.points[i + 1];
        if (ra.flags & Streets) continue;
        if (std::max(ra.gx, rb.gx) < p.gx - reach || std::min(ra.gx, rb.gx) > p.gx + reach ||
            std::max(ra.gz, rb.gz) < p.gz - reach || std::min(ra.gz, rb.gz) > p.gz + reach)
            continue;
        const LinkPoint a = g.laid(l, i), b = g.laid(l, i + 1);
        const int64_t dx = b.gx - a.gx, dz = b.gz - a.gz;
        const int64_t run = std::max<int64_t>(1, int64_t(isqrt(uint64_t(dx * dx + dz * dz))));
        for (int64_t t = 0; t <= run; t += 20) {
            const int64_t x = a.gx + dx * t / run - p.gx, z = a.gz + dz * t / run - p.gz;
            const int64_t along = (x * p.dirX + z * p.dirZ) / Unit, across = (-x * p.dirZ + z * p.dirX) / Unit;
            if (std::abs(along) <= p.width / 2 + clear && std::abs(across) <= p.depth / 2 + clear) return true;
        }
    }
    return false;
}

// A plot facing a street that runs along `f`, `offset` from its centre line
// on the side `side` (+1 to the left of the direction), `at` along it.
Plot facing(const Frame& f, int side, int64_t at, int64_t width, int64_t offset, int64_t depth) {
    const int64_t nx = -f.uz * side, nz = f.ux * side; // Outwards from the street.
    const int64_t mid = at + width / 2, out = offset + depth / 2;
    Plot p;
    p.gx = f.x + f.ux * mid / Unit + nx * out / Unit;
    p.gz = f.z + f.uz * mid / Unit + nz * out / Unit;
    // The front faces the street: along -normal, where normal = (-dirZ, dirX).
    p.dirX = int32_t(f.ux * side), p.dirZ = int32_t(f.uz * side);
    p.width = int32_t(width), p.depth = int32_t(depth);
    p.frontage = Front;
    p.use = LandUse::Residential;
    p.building = BuildingType::SelfBuilt;
    p.south = southSide(p.dirX, p.dirZ);
    return p;
}

} // namespace

// A village strings out along the road that reaches it: a main street through
// the centre where the country roads end, lanes off it every 50 to 70 m, and
// self-built houses facing both. Its hall stands at the centre.
const Superblock& Generator::village(const Settlement& v) {
    const uint64_t key = v.key();
    if (const auto it = villages_.find(key); it != villages_.end()) return it->second;
    Superblock out;
    out.built = true;
    out.settlement = key;
    out.region = uint8_t(sample(v.gx, v.gz).region);
    det::Rng rng(det::child(det::child(seed_, Layout), key));

    // The country roads that end here; the main street follows the first.
    std::vector<const Link*> roads;
    for (int64_t z = v.cellZ - 5; z <= v.cellZ + 5; ++z)
        for (int64_t x = v.cellX - 5; x <= v.cellX + 5; ++x)
            for (const Pair& p : pairs(x, z))
                if (p.kind == LinkKind::Rural && (p.a.key == key || p.b.key == key)) roads.push_back(&routed(p));
    int64_t dx = Unit, dz = 0;
    if (!roads.empty()) {
        const Link& l = *roads.front();
        for (size_t k = 0; k < l.points.size(); ++k) {
            const LinkPoint& q = l.points[l.from == key ? k : l.points.size() - 1 - k];
            const int64_t ex = q.gx - v.gx, ez = q.gz - v.gz;
            if (ex * ex + ez * ez >= 1500 * 1500) {
                dx = ex, dz = ez;
                break;
            }
        }
    }
    int64_t ux, uz;
    direction(dx, dz, ux, uz);
    const int64_t half = v.radius;
    const Frame spine{v.gx - ux * half / Unit, v.gz - uz * half / Unit, ux, uz};
    const int64_t depth = rng.range(100, 160);

    const auto street = [&](int64_t ax, int64_t az, int64_t bx, int64_t bz, StreetKind kind, int32_t width) {
        Street s{ax, az, bx, bz, kind, width, 0, false, false, false};
        measure(s);
        out.streets.push_back(s);
    };
    const auto along = [&](const Frame& f, int64_t t, int64_t& x, int64_t& z) { x = f.x + f.ux * t / Unit, z = f.z + f.uz * t / Unit; };
    // The main street runs both ways from the centre as far as the village
    // goes, or to the water.
    const auto dryTo = [&](int64_t towards) {
        for (int64_t t = half;; t += towards * 40) {
            int64_t x, z;
            along(spine, t, x, z);
            const Sample s = sample(x, z);
            if (s.water && !s.culvertable()) return std::clamp<int64_t>(t - towards * 120, 0, 2 * half);
            if (t <= 0 || t >= 2 * half) return std::clamp<int64_t>(t, 0, 2 * half);
        }
    };
    const int64_t begin = std::min(dryTo(-1), half), finish = std::max(dryTo(1), half);
    int64_t bx, bz, ex, ez;
    along(spine, begin, bx, bz);
    along(spine, finish, ex, ez);
    street(bx, bz, ex, ez, StreetKind::Local, SpineWidth);

    std::vector<Plot> plots;
    const auto row = [&](const Frame& f, int side, int64_t from, int64_t to, int64_t offset) {
        for (int64_t at = from; at < to;) {
            const int64_t width = rng.range(80, 140);
            if (at + width > to) break;
            plots.push_back(facing(f, side, at, width, offset, depth));
            at += width + rng.range(30, 60);
        }
    };
    // Lanes, each side on its own; the houses of the main street stop short
    // of them, and the houses of a lane start beyond the main street's row.
    for (int side = -1; side <= 1; side += 2) {
        std::vector<int64_t> lanes;
        for (int64_t t = begin + 300 + rng.range(0, 200); t < finish - 300; t += rng.range(500, 700))
            if (rng.chance(2, 3)) lanes.push_back(t);
        int64_t from = begin + 20;
        for (const int64_t t : lanes) {
            row(spine, side, from, t - LaneWidth / 2 - 10, SpineWidth / 2 + 10);
            from = t + LaneWidth / 2 + 10;
            const int64_t length = rng.range(400, 1000);
            int64_t sx, sz;
            along(spine, t, sx, sz);
            const Frame lane{sx, sz, -spine.uz * side, spine.ux * side};
            int64_t lx, lz;
            along(lane, length, lx, lz);
            Street way{sx, sz, lx, lz, StreetKind::Alley, LaneWidth, 0, false, false, false};
            measure(way);
            if (way.bridge) continue; // Not over a river.
            out.streets.push_back(way);
            const int64_t start = SpineWidth / 2 + 10 + depth + 30;
            row(lane, 1, start, length - 10, LaneWidth / 2 + 10);
            row(lane, -1, start, length - 10, LaneWidth / 2 + 10);
        }
        row(spine, side, from, finish - 20, SpineWidth / 2 + 10);
    }
    const uint64_t block = det::child(det::child(seed_, Layout + 1), key);
    // Houses stand clear of the country roads and of water and steep ground.
    for (Plot& p : plots) {
        if (std::ranges::any_of(roads, [&](const Link* l) { return crosses(*this, p, *l, RoadClearance); }) || !plotFits(p) || !terraced(p) || !plotFits(p)) continue;
        p.seed = rng.next();
        p.block = block;
        out.plots.push_back(p);
    }
    // The ancestral hall: the house nearest the centre.
    if (!out.plots.empty()) {
        Plot* hall = &out.plots.front();
        for (Plot& p : out.plots)
            if ((p.gx - v.gx) * (p.gx - v.gx) + (p.gz - v.gz) * (p.gz - v.gz) < (hall->gx - v.gx) * (hall->gx - v.gx) + (hall->gz - v.gz) * (hall->gz - v.gz))
                hall = &p;
        hall->building = BuildingType::Temple;
        hall->use = LandUse::Public;
        out.landmarks.push_back({hall->gx, hall->gz, LandmarkKind::Temple});
    }
    return villages_.emplace(key, std::move(out)).first->second;
}

} // namespace be::world
