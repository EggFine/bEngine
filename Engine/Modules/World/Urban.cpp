#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>

namespace be::world {
namespace urban {

const Style& style(Region r) {
    // Widths: arterial, local street, alley. New towns are planned on wide
    // straight streets; old quarters are dense with crooked lanes.
    static const Style newCity{400, 2600, 900, {360, 160, 60}, fixed(1, 20)};
    static const Style oldCity{900, 1100, 600, {240, 100, 40}, fixed(3, 20)};
    static const Style town{700, 1400, 0, {200, 100, 40}, fixed(1, 10)};
    static const Style suburb{600, 3000, 0, {260, 120, 50}, fixed(1, 10)};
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

enum Key : uint64_t { Lattice = 301, Split, Zone, Public, Plots, Industry };

int64_t lerp64(int64_t a, int64_t b, int32_t t) { return a + (b - a) * t / One; }

// Local streets or alleys divide a quad, always across its longer direction,
// until it is short enough. Every cut ends on a side, so each block touches
// streets all round and the streets of a superblock are connected.
void subdivide(const Quad& q, int64_t target, StreetKind cut, int32_t skew, det::Rng& rng, std::vector<Quad>& leaves,
               std::vector<std::array<int64_t, 4>>& cuts, int depth = 0) {
    const int64_t across = (q.length(0) + q.length(2)) / 2, along = (q.length(1) + q.length(3)) / 2;
    if (std::max(across, along) <= target || depth > 10) {
        leaves.push_back(q);
        return;
    }
    const int32_t ta = One / 2 + rng.range(-skew, skew);
    const int32_t tb = ta + rng.range(-skew / 2, skew / 2);
    Quad a, b;
    int64_t ax, az, bx, bz;
    if (across >= along) { // Cut sides 0 and 2.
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
    cuts.push_back({ax, az, bx, bz});
    subdivide(a, target, cut, skew, rng, leaves, cuts, depth + 1);
    subdivide(b, target, cut, skew, rng, leaves, cuts, depth + 1);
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
    subdivide(whole, look.block, StreetKind::Local, look.skew, split, blocks, locals);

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
    const auto claim = [&](uint32_t numerator, uint32_t denominator, int64_t minArea, Zoning z, LandmarkKind mark, bool landmark) {
        if (!civic.chance(numerator, denominator)) return;
        const size_t pick = civic.below(uint32_t(blocks.size()));
        for (size_t n = 0; n < blocks.size(); ++n) {
            const size_t k = (pick + n) % blocks.size();
            if (area(blocks[k]) < minArea || zones[k].use == LandUse::Public || zones[k].use == LandUse::Green) continue;
            zones[k] = z;
            const Quad& q = blocks[k];
            if (landmark) sb.landmarks.push_back({(q.x[0] + q.x[2]) / 2 + ox, (q.z[0] + q.z[2]) / 2 + oz, mark});
            return;
        }
    };
    // The block holding the centre becomes its square, tower or market.
    for (size_t k = 0; k < blocks.size(); ++k) {
        if (!inside(blocks[k], cell.cx - ox, cell.cz - oz)) continue;
        const LandmarkKind mark = region == Region::NewCity ? LandmarkKind::Tower : region == Region::Town ? LandmarkKind::Market : LandmarkKind::Plaza;
        zones[k] = mark == LandmarkKind::Tower ? Zoning{LandUse::Commercial, BuildingType::Office}
                 : mark == LandmarkKind::Market ? Zoning{LandUse::Commercial, BuildingType::Mall}
                                                : Zoning{LandUse::Green, BuildingType::None};
        sb.landmarks.push_back({cell.cx, cell.cz, mark});
    }
    const bool urbanRegion = region == Region::NewCity || region == Region::OldCity;
    claim(urbanRegion ? 2 : 1, 5, 40000 * 100, {LandUse::Public, BuildingType::School}, LandmarkKind::School, true);
    if (sb.centrality > fixed(1, 4)) claim(1, urbanRegion ? 5 : 2, 50000 * 100, {LandUse::Public, BuildingType::Hospital}, LandmarkKind::Hospital, true);
    claim(1, 8, 10000 * 100, {LandUse::Public, BuildingType::Police}, LandmarkKind::Plaza, false);
    claim(1, urbanRegion ? 4 : 8, 0, {LandUse::Green, BuildingType::None}, LandmarkKind::Plaza, false);
    if (region == Region::OldCity || region == Region::Town) claim(1, 5, 0, {LandUse::Public, BuildingType::Temple}, LandmarkKind::Temple, true);
    if (region == Region::Town && sb.centrality > fixed(1, 2)) claim(1, 2, 0, {LandUse::Public, BuildingType::None}, LandmarkKind::WaterTower, true);

    // Alleys through dense blocks and lanes between the towers of an estate.
    std::vector<Quad> leaves;
    std::vector<Zoning> leafZones;
    for (size_t k = 0; k < blocks.size(); ++k) {
        const Zoning z = zones[k];
        const bool lanes = look.alley > 0 && (z.building == BuildingType::Tower || z.building == BuildingType::WalkUp ||
                                              (z.building == BuildingType::Shophouse && region == Region::OldCity));
        const size_t before = leaves.size();
        if (lanes && (region != Region::OldCity || split.chance(2, 3)))
            subdivide(blocks[k], look.alley, StreetKind::Alley, look.skew, split, leaves, alleys);
        else leaves.push_back(blocks[k]);
        leafZones.insert(leafZones.end(), leaves.size() - before, z);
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
        sb.blocks.push_back(b);
        if (!urban::inset(q, by, inner)) continue;
        std::vector<Plot> plots;
        urban::placePlots(inner, leafZones[k].use, leafZones[k].building, det::child(det::child(det::child(seed_, Plots), i, j), k), plots);
        for (Plot& p : plots) {
            p.gx += ox, p.gz += oz;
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
    for (const auto& c : alleys) street(c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz, StreetKind::Alley);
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
