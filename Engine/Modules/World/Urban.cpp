#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>

namespace be::world {
namespace urban {

const Style& style(Region r) {
    // Widths: arterial, local street, alley. New towns are planned on wide
    // straight streets; old quarters are dense with crooked lanes.
    static const Style newCity{400, 2600, 900, {360, 160, 60}, fixed(1, 20)};
    static const Style oldCity{900, 1100, 450, {240, 100, 40}, fixed(3, 20)};
    static const Style town{700, 1400, 500, {200, 100, 40}, fixed(1, 10)};
    static const Style suburb{600, 3000, 600, {260, 120, 50}, fixed(1, 10)};
    switch (r) {
    case Region::NewCity: return newCity;
    case Region::OldCity: return oldCity;
    case Region::Town: return town;
    default: return suburb;
    }
}

int64_t Quad::length(int side) const {
    const int64_t dx = x[(side + 1) % 4] - x[side], dz = z[(side + 1) % 4] - z[side];
    return int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
}

bool inset(const Quad& q, const int64_t (&by)[4], Quad& out) {
    // Each side moves inwards along its normal; new corners are where
    // neighbouring moved sides meet.
    int64_t px[4], pz[4], dx[4], dz[4];
    for (int i = 0; i < 4; ++i) {
        dx[i] = q.x[(i + 1) % 4] - q.x[i], dz[i] = q.z[(i + 1) % 4] - q.z[i];
        const int64_t len = std::max<int64_t>(1, q.length(i));
        px[i] = q.x[i] - dz[i] * by[i] / len, pz[i] = q.z[i] + dx[i] * by[i] / len;
    }
    for (int i = 0; i < 4; ++i) {
        const int a = (i + 3) % 4, b = i; // Corner i joins side a and side b.
        const int64_t den = dx[a] * dz[b] - dz[a] * dx[b];
        if (den <= 0) return false;
        const int64_t num = (px[b] - px[a]) * dz[b] - (pz[b] - pz[a]) * dx[b];
        out.x[i] = px[a] + dx[a] * num / den, out.z[i] = pz[a] + dz[a] * num / den;
        out.edge[i] = q.edge[i];
    }
    // Still convex and turning the same way, with every side shorter.
    for (int i = 0; i < 4; ++i) {
        const int64_t ax = out.x[(i + 1) % 4] - out.x[i], az = out.z[(i + 1) % 4] - out.z[i];
        const int64_t bx = out.x[(i + 2) % 4] - out.x[(i + 1) % 4], bz = out.z[(i + 2) % 4] - out.z[(i + 1) % 4];
        if (ax * bz - az * bx <= 0 || ax * dx[i] + az * dz[i] <= 0) return false;
    }
    return true;
}

} // namespace urban

namespace {
using urban::Quad;
using urban::Style;

enum Key : uint64_t { Lattice = 301, Split, Zone, Public, Plots, Industry, Blocks };

int64_t lerp64(int64_t a, int64_t b, int32_t t) { return a + (b - a) * t / One; }

constexpr int64_t Hectare = 10000 * 100; // Square decimetres.

// Cuts a quad across its longer direction, at `ta` on one side and `tb` on
// the opposite one, into `a` and `b`. Returns the line of the cut.
std::array<int64_t, 4> cutAcross(const Quad& q, StreetKind cut, int32_t ta, int32_t tb, Quad& a, Quad& b) {
    int64_t ax, az, bx, bz;
    if ((q.length(0) + q.length(2)) / 2 >= (q.length(1) + q.length(3)) / 2) { // Cut sides 0 and 2.
        ax = lerp64(q.x[0], q.x[1], ta), az = lerp64(q.z[0], q.z[1], ta);
        bx = lerp64(q.x[3], q.x[2], tb), bz = lerp64(q.z[3], q.z[2], tb);
        a = {{q.x[0], ax, bx, q.x[3]}, {q.z[0], az, bz, q.z[3]}, {q.edge[0], cut, q.edge[2], q.edge[3]}};
        b = {{ax, q.x[1], q.x[2], bx}, {az, q.z[1], q.z[2], bz}, {q.edge[0], q.edge[1], q.edge[2], cut}};
    } else { // Cut sides 1 and 3.
        ax = lerp64(q.x[1], q.x[2], ta), az = lerp64(q.z[1], q.z[2], ta);
        bx = lerp64(q.x[0], q.x[3], tb), bz = lerp64(q.z[0], q.z[3], tb);
        a = {{q.x[0], q.x[1], ax, bx}, {q.z[0], q.z[1], az, bz}, {q.edge[0], q.edge[1], cut, q.edge[3]}};
        b = {{bx, ax, q.x[2], q.x[3]}, {bz, az, q.z[2], q.z[3]}, {cut, q.edge[1], q.edge[2], q.edge[3]}};
    }
    return {ax, az, bx, bz};
}

// Alleys divide a quad until it is short enough. Every cut ends on a side, so
// each block touches streets all round and its streets are connected. Clear
// of the streets on either side, each piece keeps room for a row of houses.
constexpr int64_t ClearWidth = 150;

void subdivide(const Quad& q, const Style& look, det::Rng& rng, std::vector<Quad>& leaves, std::vector<std::array<int64_t, 4>>& cuts, int depth = 0) {
    const int64_t across = (q.length(0) + q.length(2)) / 2, along = (q.length(1) + q.length(3)) / 2;
    const bool wide = across >= along; // As `cutAcross` decides.
    const int64_t shorter = wide ? std::min(q.length(0), q.length(2)) : std::min(q.length(1), q.length(3));
    const auto needs = [&](StreetKind beside) { return ClearWidth + 20 + (look.width[int(beside)] + look.width[int(StreetKind::Alley)]) / 2; };
    const int64_t first = needs(q.edge[wide ? 3 : 0]), second = needs(q.edge[wide ? 1 : 2]);
    if (std::max(across, along) <= look.alley || shorter < first + second || depth > 10) {
        leaves.push_back(q);
        return;
    }
    const int32_t least = int32_t(first * One / shorter), most = One - int32_t(second * One / shorter);
    const int32_t ta = clampFixed(One / 2 + rng.range(-look.skew, look.skew), least, most);
    const int32_t tb = clampFixed(ta + rng.range(-look.skew / 2, look.skew / 2), least, most);
    Quad a, b;
    cuts.push_back(cutAcross(q, StreetKind::Alley, ta, tb, a, b));
    subdivide(a, look, rng, leaves, cuts, depth + 1);
    subdivide(b, look, rng, leaves, cuts, depth + 1);
}

// Local streets lie on two families of lines shared by the whole world, one
// running roughly north to south and one east to west. A line's place, and
// its wobble in crooked quarters, depend only on its number, so superblocks
// on either side of an arterial cut it at the same point and their streets
// meet across it.
enum Family : uint64_t { NorthSouth = 311, EastWest };

int64_t linePos(uint64_t seed, uint64_t family, int64_t k, int64_t along, int64_t spacing, int64_t wobble) {
    det::Rng rng(det::child(det::child(seed, family), uint64_t(k)));
    const int64_t base = k * spacing + rng.range(-int32_t(spacing / 8), int32_t(spacing / 8));
    if (!wobble) return base;
    return base + int64_t(valueNoise(det::child(det::child(seed, family + 10), uint64_t(k)), 0, along, 4000)) * wobble / One;
}

// Cuts a quad along every line of both families that crosses it far enough
// from its sides; leaves are blocks. `ox`, `oz` place the local quad.
void gridCut(uint64_t seed, const Quad& whole, int64_t ox, int64_t oz, int64_t spacing, int64_t wobble, std::vector<Quad>& leaves,
             std::vector<std::array<int64_t, 4>>& cuts) {
    const int64_t margin = spacing * 45 / 100;
    // North-south lines cut sides 0 (south, c0 to c1) and 2 (north, c3 to c2).
    std::vector<Quad> strips;
    Quad rest = whole;
    const int64_t lowX = std::min(whole.x[0], whole.x[3]) + ox, highX = std::max(whole.x[1], whole.x[2]) + ox;
    for (int64_t k = floorDiv(lowX, spacing) - 1; k <= floorDiv(highX, spacing) + 1; ++k) {
        const int64_t xs = linePos(seed, NorthSouth, k, (rest.z[0] + rest.z[1]) / 2 + oz, spacing, wobble) - ox;
        const int64_t xn = linePos(seed, NorthSouth, k, (rest.z[3] + rest.z[2]) / 2 + oz, spacing, wobble) - ox;
        if (xs - rest.x[0] < margin || rest.x[1] - xs < margin || xn - rest.x[3] < margin || rest.x[2] - xn < margin) continue;
        const int64_t ax = xs, az = rest.z[0] + (rest.z[1] - rest.z[0]) * (xs - rest.x[0]) / (rest.x[1] - rest.x[0]);
        const int64_t bx = xn, bz = rest.z[3] + (rest.z[2] - rest.z[3]) * (xn - rest.x[3]) / (rest.x[2] - rest.x[3]);
        strips.push_back({{rest.x[0], ax, bx, rest.x[3]}, {rest.z[0], az, bz, rest.z[3]}, {rest.edge[0], StreetKind::Local, rest.edge[2], rest.edge[3]}});
        rest = {{ax, rest.x[1], rest.x[2], bx}, {az, rest.z[1], rest.z[2], bz}, {rest.edge[0], rest.edge[1], rest.edge[2], StreetKind::Local}};
        cuts.push_back({ax, az, bx, bz});
    }
    strips.push_back(rest);
    // East-west lines cut sides 1 (c1 to c2) and 3 (c0 to c3) of each strip.
    for (Quad strip : strips) {
        const int64_t lowZ = std::min(strip.z[0], strip.z[1]) + oz, highZ = std::max(strip.z[2], strip.z[3]) + oz;
        for (int64_t k = floorDiv(lowZ, spacing) - 1; k <= floorDiv(highZ, spacing) + 1; ++k) {
            const int64_t ze = linePos(seed, EastWest, k, (strip.x[1] + strip.x[2]) / 2 + ox, spacing, wobble) - oz;
            const int64_t zw = linePos(seed, EastWest, k, (strip.x[0] + strip.x[3]) / 2 + ox, spacing, wobble) - oz;
            if (ze - strip.z[1] < margin || strip.z[2] - ze < margin || zw - strip.z[0] < margin || strip.z[3] - zw < margin) continue;
            const int64_t ax = strip.x[1] + (strip.x[2] - strip.x[1]) * (ze - strip.z[1]) / (strip.z[2] - strip.z[1]), az = ze;
            const int64_t bx = strip.x[0] + (strip.x[3] - strip.x[0]) * (zw - strip.z[0]) / (strip.z[3] - strip.z[0]), bz = zw;
            leaves.push_back({{strip.x[0], strip.x[1], ax, bx}, {strip.z[0], strip.z[1], az, bz}, {strip.edge[0], strip.edge[1], StreetKind::Local, strip.edge[3]}});
            strip = {{bx, ax, strip.x[2], strip.x[3]}, {bz, az, strip.z[2], strip.z[3]}, {StreetKind::Local, strip.edge[1], strip.edge[2], strip.edge[3]}};
            cuts.push_back({ax, az, bx, bz});
        }
        leaves.push_back(strip);
    }
}

int64_t area(const Quad& q) {
    int64_t twice = 0;
    for (int i = 0; i < 4; ++i) twice += q.x[i] * q.z[(i + 1) % 4] - q.x[(i + 1) % 4] * q.z[i];
    return twice / 2;
}

bool inside(const Quad& q, int64_t x, int64_t z) {
    for (int i = 0; i < 4; ++i) {
        const int64_t ex = q.x[(i + 1) % 4] - q.x[i], ez = q.z[(i + 1) % 4] - q.z[i];
        if (ex * (z - q.z[i]) - ez * (x - q.x[i]) < 0) return false;
    }
    return true;
}

struct Zoning { LandUse use; BuildingType building; };

// What a block holds, from how central it is, whether it faces an arterial
// and how industrial the area is.
Zoning zone(Region r, int32_t centrality, bool arterial, int32_t industry, det::Rng& rng) {
    const bool core = centrality > fixed(3, 4), inner = centrality > fixed(2, 5);
    switch (r) {
    case Region::NewCity:
        if (core) return rng.chance(1, 3) ? Zoning{LandUse::Commercial, BuildingType::Mall} : Zoning{LandUse::Commercial, BuildingType::Office};
        if (industry > fixed(1, 4) && !inner) return {LandUse::Industrial, rng.chance(1, 2) ? BuildingType::Factory : BuildingType::Warehouse};
        if (arterial && rng.chance(1, 3)) return {LandUse::Commercial, BuildingType::Office};
        return {LandUse::Residential, BuildingType::Tower};
    case Region::OldCity:
        // Arcaded shophouses line the streets of the core; their alleys and
        // the quieter blocks are walk-up flats.
        if (core || (arterial && inner)) return {LandUse::Mixed, BuildingType::Shophouse};
        if (industry > fixed(3, 10) && !inner) return {LandUse::Industrial, BuildingType::Warehouse};
        return rng.chance(1, 5) ? Zoning{LandUse::Mixed, BuildingType::Shophouse} : Zoning{LandUse::Residential, BuildingType::WalkUp};
    case Region::Town:
        if (core || (arterial && inner)) return {LandUse::Mixed, BuildingType::Shophouse};
        if (industry > fixed(3, 10)) return {LandUse::Industrial, BuildingType::Factory};
        return {LandUse::Residential, rng.chance(1, 5) ? BuildingType::WalkUp : BuildingType::SelfBuilt};
    default: // Suburb: workshops, warehouses and self-built houses along the roads out.
        if (industry > 0) return {LandUse::Industrial, rng.chance(1, 2) ? BuildingType::Factory : BuildingType::Warehouse};
        if (arterial && rng.chance(1, 8)) return {LandUse::Commercial, BuildingType::GasStation};
        return {LandUse::Residential, rng.chance(1, 3) ? BuildingType::WalkUp : BuildingType::SelfBuilt};
    }
}

} // namespace

std::string_view name(LandUse u) {
    constexpr std::string_view names[LandUseCount] = {"residential", "commercial", "mixed", "industrial", "public", "green"};
    return names[size_t(u)];
}
std::string_view name(BuildingType b) {
    constexpr std::string_view names[BuildingTypeCount] = {"none", "walk_up", "shophouse", "self_built", "tower", "office", "mall",
                                                           "factory", "warehouse", "school", "hospital", "police", "gas_station", "temple"};
    return names[size_t(b)];
}
std::string_view name(LandmarkKind k) {
    constexpr std::string_view names[LandmarkKindCount] = {"plaza", "tower", "hospital", "school", "temple", "chimney", "water_tower", "market"};
    return names[size_t(k)];
}

void Generator::latticeNode(int64_t i, int64_t j, int64_t& x, int64_t& z) {
    const Region r = relief(i * SuperblockSize, j * SuperblockSize).region;
    const int64_t jitter = urban::style(r).jitter;
    det::Rng rng(det::child(det::child(seed_, Lattice), i, j));
    x = i * SuperblockSize + rng.range(-int32_t(jitter), int32_t(jitter));
    z = j * SuperblockSize + rng.range(-int32_t(jitter), int32_t(jitter));
}

const Generator::UrbanCell& Generator::urbanCell(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = urbanCells_.find(key); it != urbanCells_.end()) return it->second;
    int64_t cx = 0, cz = 0, xs[4], zs[4];
    int32_t hs[4];
    for (int k = 0; k < 4; ++k) {
        latticeNode(i + (k == 1 || k == 2), j + (k >= 2), xs[k], zs[k]);
        hs[k] = sample(xs[k], zs[k]).height;
        cx += xs[k], cz += zs[k];
    }
    cx /= 4, cz /= 4;
    // The sides are arterials: a cell whose sides would be too steep stays
    // unbuilt, so towns stop at the foot of a hill.
    bool gentle = true;
    for (int k = 0; k < 4; ++k) {
        const int n = (k + 1) % 4;
        const int64_t run = int64_t(isqrt(uint64_t((xs[n] - xs[k]) * (xs[n] - xs[k]) + (zs[n] - zs[k]) * (zs[n] - zs[k]))));
        gentle = gentle && int64_t(std::abs(hs[n] - hs[k])) * 1000 <= int64_t(StreetGrade) * run * 10;
    }
    const Sample centre = sample(cx, cz);
    UrbanCell c{false, uint8_t(centre.region), 0, 0, 0, 0};
    // The nearest city or town owns the superblock.
    int64_t best = INT64_MAX;
    const int64_t rx = floorDiv(cx, RegionCell), rz = floorDiv(cz, RegionCell);
    for (int64_t z = rz - 1; z <= rz + 1; ++z)
        for (int64_t x = rx - 1; x <= rx + 1; ++x)
            for (const Settlement& s : settlements(x, z)) {
                if (s.kind == SettlementKind::Village) continue;
                const int64_t d = (s.gx - cx) * (s.gx - cx) + (s.gz - cz) * (s.gz - cz);
                if (d < best) best = d, c.settlement = s.key(), c.cx = s.gx, c.cz = s.gz, c.radius = s.radius;
            }
    const bool owned = best != INT64_MAX;
    const int64_t distance = owned ? int64_t(isqrt(uint64_t(best))) : INT64_MAX;
    if (centre.water || !gentle) return urbanCells_.emplace(key, c).first->second; // Nobody builds a district on a lake.
    switch (Region(c.region)) {
    case Region::NewCity:
    case Region::OldCity: c.built = owned; break;
    case Region::Suburb: c.built = owned && det::Rng(det::child(det::child(seed_, Lattice + 1), i, j)).chance(3, 5); break;
    case Region::Town: c.built = distance <= c.radius + SuperblockSize / 2; break;
    default: break;
    }
    return urbanCells_.emplace(key, c).first->second;
}

const Superblock& Generator::superblock(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = superblocks_.find(key); it != superblocks_.end()) return it->second;
    Superblock sb;
    sb.i = i, sb.j = j;
    const UrbanCell cell = urbanCell(i, j);
    for (int k = 0; k < 4; ++k) latticeNode(i + (k == 1 || k == 2), j + (k >= 2), sb.x[size_t(k)], sb.z[size_t(k)]);
    sb.built = cell.built;
    sb.region = cell.region;
    sb.settlement = cell.settlement;
    if (!sb.built) return superblocks_.emplace(key, std::move(sb)).first->second;

    const Region region = Region(cell.region);
    const Style& look = urban::style(region);
    const int64_t ox = i * SuperblockSize, oz = j * SuperblockSize; // Local origin.
    Quad whole;
    for (int k = 0; k < 4; ++k) whole.x[k] = sb.x[size_t(k)] - ox, whole.z[k] = sb.z[size_t(k)] - oz, whole.edge[k] = StreetKind::Arterial;
    const auto centrality = [&](int64_t lx, int64_t lz) {
        const int64_t dx = lx + ox - cell.cx, dz = lz + oz - cell.cz;
        const int64_t d = int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
        return clampFixed(One - d * One / std::max<int64_t>(cell.radius, 1), 0, One);
    };
    sb.centrality = centrality((whole.x[0] + whole.x[2]) / 2, (whole.z[0] + whole.z[2]) / 2);

    det::Rng split(det::child(det::child(seed_, Split), i, j));
    std::vector<Quad> blocks;
    std::vector<std::array<int64_t, 4>> locals, alleys;
    // Crooked quarters bend their streets by up to a sixth of the spacing.
    const int64_t wobble = region == Region::OldCity ? look.block / 6 : region == Region::Town ? look.block / 10 : 0;
    gridCut(seed_, whole, ox, oz, look.block, wobble, blocks, locals);

    // Zones, then the public buildings each superblock may claim.
    det::Rng zoning(det::child(det::child(seed_, Zone), i, j));
    std::vector<Zoning> zones;
    for (const Quad& q : blocks) {
        const int64_t mx = (q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 4, mz = (q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 4;
        const bool arterial = std::ranges::any_of(q.edge, [](StreetKind k) { return k == StreetKind::Arterial; });
        const int32_t industry = fractal(det::child(seed_, Industry), mx + ox, mz + oz, 3000 * Metre, 2);
        zones.push_back(zone(region, centrality(mx, mz), arterial, industry, zoning));
    }
    det::Rng civic(det::child(det::child(seed_, Public), i, j));
    // A block too big for what claims it is halved by a local street,
    // across its longer direction, until it fits; the rest keeps its zone.
    const auto fit = [&](size_t k, int64_t maxArea, int64_t keepX, int64_t keepZ) {
        for (int n = 0; n < 3 && area(blocks[k]) > maxArea; ++n) {
            Quad a, b;
            locals.push_back(cutAcross(blocks[k], StreetKind::Local, One / 2, One / 2, a, b));
            const bool second = inside(b, keepX, keepZ);
            blocks[k] = second ? b : a;
            blocks.insert(blocks.begin() + std::ptrdiff_t(k) + 1, second ? a : b);
            zones.insert(zones.begin() + std::ptrdiff_t(k) + 1, zones[k]);
        }
    };
    // Dry at the middle and halfway to every corner.
    const auto dry = [&](const Quad& q) {
        const int64_t mx = (q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 4, mz = (q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 4;
        bool wet = sample(mx + ox, mz + oz).water;
        for (int e = 0; e < 4 && !wet; ++e) wet = sample((mx + q.x[e]) / 2 + ox, (mz + q.z[e]) / 2 + oz).water;
        return !wet;
    };
    const auto claim = [&](uint32_t numerator, uint32_t denominator, int64_t minArea, int64_t maxArea, Zoning z, LandmarkKind mark, bool landmark) {
        if (!civic.chance(numerator, denominator)) return;
        const size_t pick = civic.below(uint32_t(blocks.size()));
        for (size_t n = 0; n < blocks.size(); ++n) {
            const size_t k = (pick + n) % blocks.size();
            if (area(blocks[k]) < minArea || zones[k].use == LandUse::Public || zones[k].use == LandUse::Green || !dry(blocks[k])) continue;
            const Quad before = blocks[k];
            fit(k, maxArea, (before.x[0] + before.x[2]) / 2, (before.z[0] + before.z[2]) / 2);
            zones[k] = z;
            const Quad& q = blocks[k];
            if (landmark) sb.landmarks.push_back({(q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 4 + ox, (q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 4 + oz, mark});
            return;
        }
    };
    // The block holding the centre becomes its square, tower or market.
    for (size_t k = 0; k < blocks.size(); ++k) {
        if (!inside(blocks[k], cell.cx - ox, cell.cz - oz)) continue;
        fit(k, 2 * Hectare, cell.cx - ox, cell.cz - oz);
        const LandmarkKind mark = region == Region::NewCity ? LandmarkKind::Tower : region == Region::Town ? LandmarkKind::Market : LandmarkKind::Plaza;
        zones[k] = mark == LandmarkKind::Tower ? Zoning{LandUse::Commercial, BuildingType::Office}
                 : mark == LandmarkKind::Market ? Zoning{LandUse::Commercial, BuildingType::Mall}
                                                : Zoning{LandUse::Green, BuildingType::None};
        sb.landmarks.push_back({cell.cx, cell.cz, mark});
        break;
    }
    const bool urbanRegion = region == Region::NewCity || region == Region::OldCity;
    claim(urbanRegion ? 2 : 1, 5, Hectare, 7 * Hectare / 2, {LandUse::Public, BuildingType::School}, LandmarkKind::School, true);
    if (sb.centrality > fixed(1, 4)) claim(1, urbanRegion ? 5 : 2, 2 * Hectare, 6 * Hectare, {LandUse::Public, BuildingType::Hospital}, LandmarkKind::Hospital, true);
    claim(1, 8, Hectare / 5, 3 * Hectare / 5, {LandUse::Public, BuildingType::Police}, LandmarkKind::Plaza, false);
    claim(1, urbanRegion ? 4 : 8, 0, 5 * Hectare / 2, {LandUse::Green, BuildingType::None}, LandmarkKind::Plaza, false);
    if (region == Region::OldCity || region == Region::Town) claim(1, 5, 0, Hectare / 2, {LandUse::Public, BuildingType::Temple}, LandmarkKind::Temple, true);
    if (region == Region::Town && sb.centrality > fixed(1, 2)) claim(1, 2, 0, 3 * Hectare / 10, {LandUse::Public, BuildingType::None}, LandmarkKind::WaterTower, true);

    // Alleys through dense blocks and lanes between the towers of an estate.
    std::vector<Quad> leaves;
    std::vector<Zoning> leafZones;
    std::vector<uint64_t> leafBlocks; // Leaves of one block share its number.
    for (size_t k = 0; k < blocks.size(); ++k) {
        const Zoning z = zones[k];
        const bool lanes = z.building == BuildingType::Tower || z.building == BuildingType::WalkUp || z.building == BuildingType::Shophouse ||
                           z.building == BuildingType::SelfBuilt;
        const size_t before = leaves.size();
        if (lanes)
            subdivide(blocks[k], look, split, leaves, alleys);
        else leaves.push_back(blocks[k]);
        leafZones.insert(leafZones.end(), leaves.size() - before, z);
        leafBlocks.insert(leafBlocks.end(), leaves.size() - before, det::child(det::child(det::child(seed_, Blocks), i, j), k));
        // At most one chimney per superblock, or they stop being landmarks.
        const bool chimney = std::ranges::any_of(sb.landmarks, [](const Landmark& l) { return l.kind == LandmarkKind::Chimney; });
        if (z.use == LandUse::Industrial && !chimney && split.chance(1, 3))
            sb.landmarks.push_back({(blocks[k].x[0] + blocks[k].x[2]) / 2 + ox, (blocks[k].z[0] + blocks[k].z[2]) / 2 + oz, LandmarkKind::Chimney});
    }

    // Plots inside each block, clear of the streets; then drop the ones on
    // water or on ground too steep to build on.
    const auto urbanRegionAt = [&](const Quad& q) {
        const Region r = relief((q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 4 + ox, (q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 4 + oz).region;
        return r == Region::NewCity || r == Region::OldCity || r == Region::Town || r == Region::Suburb;
    };
    for (size_t k = 0; k < leaves.size(); ++k) {
        const Quad& q = leaves[k];
        // Blocks past the edge of the town stay fields, so the town ends
        // block by block instead of on the lattice.
        if (!urbanRegionAt(q)) continue;
        int64_t by[4];
        for (int e = 0; e < 4; ++e) by[e] = look.width[int(q.edge[e])] / 2 + 10;
        Quad inner;
        Block b;
        for (int e = 0; e < 4; ++e) b.x[size_t(e)] = q.x[e] + ox, b.z[size_t(e)] = q.z[e] + oz, b.edge[size_t(e)] = q.edge[e];
        b.use = leafZones[k].use;
        std::vector<Plot> plots;
        if (urban::inset(q, by, inner)) {
            const uint64_t seed = det::child(det::child(det::child(seed_, Plots), i, j), k);
            urban::placePlots(inner, leafZones[k].use, leafZones[k].building, seed, plots);
            if (plots.empty()) urban::placePlots(inner, b.use = LandUse::Green, BuildingType::None, seed, plots); // Too small to build on: a pocket garden.
        }
        sb.blocks.push_back(b);
        for (Plot& p : plots) {
            p.gx += ox, p.gz += oz;
            p.block = leafBlocks[k];
            if (plotFits(p)) sb.plots.push_back(p);
        }
    }

    // Sides on the south and west belong to this superblock, the others to
    // its neighbours unless they are not built.
    const auto street = [&](int64_t ax, int64_t az, int64_t bx, int64_t bz, StreetKind kind) {
        Street s{ax, az, bx, bz, kind, look.width[int(kind)], 0, false, false, false};
        measure(s);
        sb.streets.push_back(s);
    };
    // A side on the edge of the town, with fields beyond, is an ordinary
    // street: the arterial grid belongs inside the town.
    const auto side = [&](bool beyond) { return beyond ? StreetKind::Arterial : StreetKind::Local; };
    street(sb.x[0], sb.z[0], sb.x[1], sb.z[1], side(urbanCell(i, j - 1).built));
    street(sb.x[3], sb.z[3], sb.x[0], sb.z[0], side(urbanCell(i - 1, j).built));
    if (!urbanCell(i + 1, j).built) street(sb.x[1], sb.z[1], sb.x[2], sb.z[2], StreetKind::Local);
    if (!urbanCell(i, j + 1).built) street(sb.x[2], sb.z[2], sb.x[3], sb.z[3], StreetKind::Local);
    for (const auto& c : locals) street(c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz, StreetKind::Local);
    const size_t streets = sb.streets.size();
    for (const auto& c : alleys) street(c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz, StreetKind::Alley);
    // Nobody bridges a river for an alley that no house faces and nothing
    // leads to. An alley only ends on earlier ones, so backwards finds them all.
    const auto offLine = [](const Street& s, int64_t x, int64_t z) {
        const int64_t dx = s.bx - s.ax, dz = s.bz - s.az;
        const int64_t t = clampFixed(((x - s.ax) * dx + (z - s.az) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
        const int64_t ex = s.ax + dx * t / One - x, ez = s.az + dz * t / One - z;
        return int64_t(isqrt(uint64_t(ex * ex + ez * ez)));
    };
    for (size_t n = sb.streets.size(); n-- > streets;) {
        const Street& s = sb.streets[n];
        if (!s.bridge) continue;
        const bool faced = std::ranges::any_of(sb.plots, [&](const Plot& p) {
            const int64_t out = p.depth / 2 + 15;
            return offLine(s, p.gx + p.dirZ * out / Unit, p.gz - p.dirX * out / Unit) <= s.width / 2 + 40;
        });
        const bool joined = std::any_of(sb.streets.begin() + std::ptrdiff_t(n) + 1, sb.streets.end(),
                                        [&](const Street& o) { return offLine(s, o.ax, o.az) <= 3 || offLine(s, o.bx, o.bz) <= 3; });
        if (!faced && !joined) sb.streets.erase(sb.streets.begin() + std::ptrdiff_t(n));
    }
    return superblocks_.emplace(key, std::move(sb)).first->second;
}

bool Generator::foreign(int64_t gx, int64_t gz, uint64_t a, uint64_t b) {
    const UrbanCell& c = urbanCell(floorDiv(gx, SuperblockSize), floorDiv(gz, SuperblockSize));
    return c.built && c.settlement != a && c.settlement != b;
}

void Generator::measure(Street& s) {
    const int64_t dx = s.bx - s.ax, dz = s.bz - s.az;
    const int64_t run = std::max<int64_t>(1, int64_t(isqrt(uint64_t(dx * dx + dz * dz))));
    const Sample a = sample(s.ax, s.az), b = sample(s.bx, s.bz);
    s.grade = int32_t(std::abs(int64_t(b.height) - a.height) * 1000 / (run * 10));
    s.stairs = s.grade > StreetGrade;
    bool wet = false, small = true;
    for (int64_t t = 0; t <= run; t += 10 * Metre) {
        const Sample w = sample(s.ax + dx * t / run, s.az + dz * t / run);
        wet = wet || w.water;
        small = small && (!w.water || w.culvertable());
    }
    s.bridge = wet && !small;
    s.culvert = wet && small;
}

std::vector<const Superblock*> Generator::villagesNear(int64_t x0, int64_t z0, int64_t x1, int64_t z1) {
    std::vector<const Superblock*> out;
    for (int64_t z = floorDiv(z0, RegionCell) - 1; z <= floorDiv(z1, RegionCell) + 1; ++z)
        for (int64_t x = floorDiv(x0, RegionCell) - 1; x <= floorDiv(x1, RegionCell) + 1; ++x)
            for (const Settlement& s : settlements(x, z)) {
                const int64_t m = s.radius + VillageReach;
                if (s.kind == SettlementKind::Village && s.gx - m <= x1 && s.gx + m >= x0 && s.gz - m <= z1 && s.gz + m >= z0) out.push_back(&village(s));
            }
    return out;
}

std::vector<const Plot*> Generator::plots(ChunkPos c) {
    const int64_t x0 = int64_t(c.x) * ChunkSize, z0 = int64_t(c.z) * ChunkSize;
    std::vector<const Plot*> out;
    for (int64_t j = floorDiv(z0, SuperblockSize) - 1; j <= floorDiv(z0 + ChunkSize, SuperblockSize) + 1; ++j)
        for (int64_t i = floorDiv(x0, SuperblockSize) - 1; i <= floorDiv(x0 + ChunkSize, SuperblockSize) + 1; ++i)
            for (const Plot& p : superblock(i, j).plots)
                if (p.gx >= x0 && p.gx < x0 + ChunkSize && p.gz >= z0 && p.gz < z0 + ChunkSize) out.push_back(&p);
    for (const Superblock* v : villagesNear(x0, z0, x0 + ChunkSize, z0 + ChunkSize))
        for (const Plot& p : v->plots)
            if (p.gx >= x0 && p.gx < x0 + ChunkSize && p.gz >= z0 && p.gz < z0 + ChunkSize) out.push_back(&p);
    return out;
}

std::vector<const Street*> Generator::streets(ChunkPos c) {
    const int64_t x0 = int64_t(c.x) * ChunkSize, z0 = int64_t(c.z) * ChunkSize, x1 = x0 + ChunkSize, z1 = z0 + ChunkSize;
    std::vector<const Street*> out;
    for (int64_t j = floorDiv(z0, SuperblockSize) - 1; j <= floorDiv(z1, SuperblockSize) + 1; ++j)
        for (int64_t i = floorDiv(x0, SuperblockSize) - 1; i <= floorDiv(x1, SuperblockSize) + 1; ++i)
            for (const Street& s : superblock(i, j).streets) {
                const int64_t m = s.width / 2;
                if (std::min(s.ax, s.bx) - m <= x1 && std::max(s.ax, s.bx) + m >= x0 && std::min(s.az, s.bz) - m <= z1 && std::max(s.az, s.bz) + m >= z0)
                    out.push_back(&s);
            }
    for (const Superblock* v : villagesNear(x0, z0, x1, z1))
        for (const Street& s : v->streets) {
            const int64_t m = s.width / 2;
            if (std::min(s.ax, s.bx) - m <= x1 && std::max(s.ax, s.bx) + m >= x0 && std::min(s.az, s.bz) - m <= z1 && std::max(s.az, s.bz) + m >= z0)
                out.push_back(&s);
        }
    return out;
}

} // namespace be::world
