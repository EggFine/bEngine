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

} // namespace urban

namespace {
using urban::Quad;
using urban::Style;

enum Key : uint64_t { Split = 302, Zone, Public, Plots, Industry, Blocks };

constexpr int64_t Hectare = 10000 * 100; // Square decimetres.

// `anchor` takes one plot at the best corner, `building` the rest.
struct Zoning { LandUse use; BuildingType building; BuildingType anchor = BuildingType::None; };

// What a block holds, from how central it is, whether it faces an arterial
// and how industrial the area is.
Zoning zone(Region r, int32_t centrality, bool arterial, int32_t industry, det::Rng& rng) {
    const bool core = centrality > fixed(3, 4), inner = centrality > fixed(2, 5);
    // Filling stations stand by the roads out of towns, with houses behind.
    const Zoning filling{LandUse::Residential, BuildingType::SelfBuilt, BuildingType::GasStation};
    switch (r) {
    case Region::NewCity:
        if (core) return {LandUse::Commercial, BuildingType::Office, rng.chance(1, 3) ? BuildingType::Mall : BuildingType::None};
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
        if (arterial && rng.chance(1, 24)) return filling;
        if (industry > fixed(3, 10)) return {LandUse::Industrial, BuildingType::Factory};
        return {LandUse::Residential, rng.chance(1, 5) ? BuildingType::WalkUp : BuildingType::SelfBuilt};
    default: // Suburb: workshops, warehouses and self-built houses along the roads out.
        if (arterial && rng.chance(1, 10)) return filling;
        if (industry > 0) return {LandUse::Industrial, rng.chance(1, 2) ? BuildingType::Factory : BuildingType::Warehouse};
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

const Superblock& Generator::superblock(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = superblocks_.find(key); it != superblocks_.end()) return it->second;
    Superblock sb;
    sb.i = i, sb.j = j;
    const District& cell = district(i, j);
    sb.x = cell.x, sb.z = cell.z;
    sb.built = cell.built;
    sb.region = uint8_t(cell.region);
    sb.settlement = cell.settlement;
    if (!sb.built) {
        addPromenade(sb);
        return superblocks_.emplace(key, std::move(sb)).first->second;
    }

    const Region region = cell.region;
    const Style& look = urban::style(region);
    const int64_t ox = i * SuperblockSize, oz = j * SuperblockSize; // Local origin.
    const auto centrality = [&](int64_t lx, int64_t lz) {
        const int64_t dx = lx + ox - cell.cx, dz = lz + oz - cell.cz;
        const int64_t d = int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
        return clampFixed(One - d * One / std::max<int64_t>(cell.radius, 1), 0, One);
    };
    sb.centrality = centrality((sb.x[0] + sb.x[2]) / 2 - ox, (sb.z[0] + sb.z[2]) / 2 - oz);

    det::Rng split(det::child(det::child(seed_, Split), i, j));
    // The streets along the four sides are shared with the cells beyond. With
    // blocks on both sides one is an arterial, as wide as the wider of the
    // two styles; with fields beyond it is an ordinary street, because the
    // arterial grid belongs inside the town.
    const struct { int64_t i, j; size_t opposite; bool own; } beside[4] = {{i, j - 1, 2, true}, {i + 1, j, 3, false}, {i, j + 1, 0, false}, {i - 1, j, 1, true}};
    StreetKind sideKind[4];
    int32_t sideWidth[4];
    for (size_t e = 0; e < 4; ++e) {
        const District& other = district(beside[e].i, beside[e].j);
        const Style& beyond = urban::style(other.region);
        const bool here = cell.side[e], there = other.built && other.side[beside[e].opposite];
        sideKind[e] = here && there ? StreetKind::Arterial : StreetKind::Local;
        const int32_t mine = look.width[int(sideKind[e])], theirs = beyond.width[int(sideKind[e])];
        sideWidth[e] = !there ? mine : !here ? theirs : std::max(mine, theirs);
    }
    std::vector<Quad> blocks;
    for (const Block& b : cell.blocks) {
        Quad q;
        for (int e = 0; e < 4; ++e) {
            q.x[e] = b.x[size_t(e)] - ox, q.z[e] = b.z[size_t(e)] - oz, q.edge[e] = b.edge[size_t(e)];
            // Side e of a block lies on side e of the cell where it is one.
            if (q.edge[e] == StreetKind::Arterial) q.edge[e] = sideKind[e];
        }
        blocks.push_back(q);
    }
    std::vector<std::array<int64_t, 4>> locals, alleys;
    for (const auto& c : cell.streets) locals.push_back({c[0] - ox, c[1] - oz, c[2] - ox, c[3] - oz});

    // Zones, then the public buildings each superblock may claim.
    det::Rng zoning(det::child(det::child(seed_, Zone), i, j));
    std::vector<Zoning> zones;
    for (size_t k = 0; k < blocks.size(); ++k) {
        const Quad& q = blocks[k];
        const int64_t mx = (q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 4, mz = (q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 4;
        const bool arterial = std::ranges::any_of(q.edge, [](StreetKind k) { return k == StreetKind::Arterial; });
        const int32_t industry = fractal(det::child(seed_, Industry), mx + ox, mz + oz, 3000 * Metre, 2);
        zones.push_back(zone(cell.regions[k], centrality(mx, mz), arterial, industry, zoning));
    }
    det::Rng civic(det::child(det::child(seed_, Public), i, j));
    // A block too big for what claims it is halved by a local street,
    // across its longer direction, until it fits; the rest keeps its zone.
    const auto fit = [&](size_t k, int64_t maxArea, int64_t keepX, int64_t keepZ) {
        for (int n = 0; n < 3 && urban::area(blocks[k]) > maxArea; ++n) {
            Quad a, b;
            locals.push_back(urban::cutAcross(blocks[k], StreetKind::Local, One / 2, One / 2, a, b));
            const bool second = urban::inside(b, keepX, keepZ);
            blocks[k] = second ? b : a;
            blocks.insert(blocks.begin() + std::ptrdiff_t(k) + 1, second ? a : b);
            zones.insert(zones.begin() + std::ptrdiff_t(k) + 1, zones[k]);
            zones[k + 1].anchor = BuildingType::None; // Still one to the block.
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
            if (urban::area(blocks[k]) < minArea || zones[k].use == LandUse::Public || zones[k].use == LandUse::Green || !dry(blocks[k])) continue;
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
        if (!urban::inside(blocks[k], cell.cx - ox, cell.cz - oz)) continue;
        fit(k, 2 * Hectare, cell.cx - ox, cell.cz - oz);
        const LandmarkKind mark = region == Region::NewCity ? LandmarkKind::Tower : region == Region::Town ? LandmarkKind::Market : LandmarkKind::Plaza;
        zones[k] = mark == LandmarkKind::Tower ? Zoning{LandUse::Commercial, BuildingType::Office}
                 : mark == LandmarkKind::Market ? Zoning{LandUse::Mixed, BuildingType::Shophouse, BuildingType::Mall}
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

    // A filling station needs little ground: the end of the block on the
    // arterial, where the longest of those sides starts.
    for (size_t k = 0; k < blocks.size(); ++k) {
        if (zones[k].anchor != BuildingType::GasStation) continue;
        const Quad& q = blocks[k];
        int side = -1;
        for (int e = 0; e < 4; ++e)
            if (q.edge[e] == StreetKind::Arterial && (side < 0 || q.length(e) > q.length(side))) side = e;
        if (side < 0) continue;
        fit(k, 9 * Hectare / 10, (4 * q.x[side] + q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 8, (4 * q.z[side] + q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 8);
    }

    // Alleys through dense blocks and lanes between the towers of an estate.
    std::vector<Quad> leaves;
    std::vector<Zoning> leafZones;
    std::vector<uint64_t> leafBlocks; // Leaves of one block share its number.
    for (size_t k = 0; k < blocks.size(); ++k) {
        const Zoning z = zones[k];
        // A mall or a filling station needs the block in one piece.
        const bool lanes = z.anchor == BuildingType::None && (z.building == BuildingType::Tower || z.building == BuildingType::WalkUp ||
                                                              z.building == BuildingType::Shophouse || z.building == BuildingType::SelfBuilt);
        const size_t before = leaves.size();
        if (lanes)
            urban::subdivide(blocks[k], look, split, leaves, alleys);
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
    for (size_t k = 0; k < leaves.size(); ++k) {
        const Quad& q = leaves[k];
        int64_t by[4];
        for (int e = 0; e < 4; ++e) by[e] = (q.edge[e] == StreetKind::Arterial ? sideWidth[e] : look.width[int(q.edge[e])]) / 2 + 10;
        Quad inner;
        Block b;
        for (int e = 0; e < 4; ++e) b.x[size_t(e)] = q.x[e] + ox, b.z[size_t(e)] = q.z[e] + oz, b.edge[size_t(e)] = q.edge[e];
        b.use = leafZones[k].use;
        std::vector<Plot> plots;
        const bool room = urban::inset(q, by, inner);
        // The sides of a plot that lie right on a street: slanted blocks
        // leave some of those in `frontage` further back. Shops need more
        // than an alley.
        const auto onStreet = [&](const Plot& p) {
            uint8_t sides = 0;
            const int64_t ax[4] = {p.dirZ, p.dirX, -p.dirZ, -p.dirX}, az[4] = {-p.dirX, p.dirZ, p.dirX, -p.dirZ}; // Outwards from front, right, back, left.
            for (int k = 0; k < 4; ++k) {
                if (!(p.frontage & (1 << k))) continue;
                const int64_t out = (k % 2 ? p.width : p.depth) / 2;
                const int64_t x = p.gx - ox + ax[k] * out / Unit, z = p.gz - oz + az[k] * out / Unit;
                for (int e = 0; e < 4; ++e) {
                    const int64_t dx = inner.x[(e + 1) % 4] - inner.x[e], dz = inner.z[(e + 1) % 4] - inner.z[e], length = std::max<int64_t>(1, inner.length(e));
                    const int64_t along = (dx * (x - inner.x[e]) + dz * (z - inner.z[e])) / length, off = std::abs(dx * (z - inner.z[e]) - dz * (x - inner.x[e])) / length;
                    if (along < 0 || along > length || off > 30 || (p.building == BuildingType::Shophouse && inner.edge[e] == StreetKind::Alley)) continue;
                    sides |= uint8_t(1 << k);
                }
            }
            return sides;
        };
        const auto stands = [&](Plot& p) {
            p.gx += ox, p.gz += oz;
            p.block = leafBlocks[k];
            return plotFits(p) && (p.use == LandUse::Green || (terraced(p, onStreet(p)) && plotFits(p)));
        };
        if (room) {
            const uint64_t seed = det::child(det::child(det::child(seed_, Plots), i, j), k);
            const Zoning& z = leafZones[k];
            // The anchor goes to the first corner where the ground bears it,
            // or the block does without.
            bool anchored = false;
            for (int corner = 0; z.anchor != BuildingType::None && corner < urban::Corners && !anchored; ++corner) {
                plots.clear();
                urban::placePlots(inner, z.use, z.building, z.anchor, corner, seed, plots);
                Plot first = plots.empty() ? Plot{} : plots.front();
                anchored = first.building == z.anchor && stands(first);
            }
            if (!anchored) plots.clear(), urban::placePlots(inner, z.use, z.building, BuildingType::None, 0, seed, plots);
            if (plots.empty()) urban::placePlots(inner, b.use = LandUse::Green, BuildingType::None, BuildingType::None, 0, seed, plots); // Too small to build on: a pocket garden.
        }
        sb.blocks.push_back(b);
        for (Plot& p : plots)
            if (stands(p)) sb.plots.push_back(p);
    }

    // The market is marked where its hall stands.
    for (Landmark& l : sb.landmarks) {
        if (l.kind != LandmarkKind::Market) continue;
        const auto hall = std::ranges::find(sb.plots, BuildingType::Mall, &Plot::building);
        if (hall != sb.plots.end()) l.gx = hall->gx, l.gz = hall->gz;
    }

    const auto street = [&](int64_t ax, int64_t az, int64_t bx, int64_t bz, StreetKind kind, int32_t width) {
        Street s{ax, az, bx, bz, kind, width, 0, false, false, false};
        measure(s);
        sb.streets.push_back(s);
    };
    // Sides on the south and west belong to this superblock, the others to
    // its neighbours unless they are not built.
    for (size_t e = 0; e < 4; ++e) {
        const District& other = district(beside[e].i, beside[e].j);
        const bool here = cell.side[e], there = other.built && other.side[beside[e].opposite];
        if ((!beside[e].own && other.built) || (!here && !there)) continue;
        const auto& runs = e == 0 ? along(i, j, 0) : e == 1 ? along(i + 1, j, 3) : e == 2 ? along(i, j + 1, 0) : along(i, j, 3);
        for (const Run& r : runs) street(r.line[0], r.line[1], r.line[2], r.line[3], sideKind[e], sideWidth[e]);
    }
    for (const auto& c : locals) street(c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz, StreetKind::Local, look.width[int(StreetKind::Local)]);
    // Streets that stop short of the water run on to the promenade.
    for (size_t n = 0, end = sb.streets.size(); n < end; ++n) {
        const Street s = sb.streets[n];
        const auto reach = [&](int64_t ax, int64_t az, int64_t bx, int64_t bz) {
            const int64_t length = std::max<int64_t>(1, int64_t(isqrt(uint64_t((bx - ax) * (bx - ax) + (bz - az) * (bz - az)))));
            if (built(bx + (bx - ax) * 60 / length, bz + (bz - az) * 60 / length)) return;
            int64_t x = bx, z = bz;
            if (toPromenade(ax, az, x, z) && spans(bx, bz, x, z, false)) street(bx, bz, x, z, StreetKind::Local, look.width[int(StreetKind::Local)]);
        };
        reach(s.ax, s.az, s.bx, s.bz);
        reach(s.bx, s.bz, s.ax, s.az);
    }
    const size_t streets = sb.streets.size();
    for (const auto& c : alleys) street(c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz, StreetKind::Alley, look.width[int(StreetKind::Alley)]);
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
    addPromenade(sb);
    return superblocks_.emplace(key, std::move(sb)).first->second;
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
