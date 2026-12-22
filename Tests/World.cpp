#include "Core/Deterministic.hpp"
#include "Modules/World/Names.hpp"
#include "Modules/World/Noise.hpp"
#include "Modules/World/Streetscape.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
using namespace be::world;
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
constexpr uint64_t Seed = 20261221;

// Folds a value into a running hash, so a single changed bit anywhere shows.
struct Digest {
    uint64_t value = 0;
    void add(uint64_t v) { value = be::det::hash(value ^ v); }
};
Digest cityPlots, suburbPlots; // Every plot `urban` and `suburbs` look at, hillsides included.

ChunkPos randomChunk(be::det::Rng& rng) {
    // Near the origin, and far out where 32-bit decimetre positions would overflow.
    const int32_t span = rng.chance(1, 2) ? 4000 : 30'000'000;
    return {rng.range(-span, span), rng.range(-span, span)};
}

void stitching() {
    be::det::Rng rng(be::det::child(Seed, 1));
    Generator shared(Seed);
    for (int i = 0; i < 80; ++i) {
        const ChunkPos c = randomChunk(rng);
        // Neighbours first, in a scrambled order, then the chunk itself.
        for (int k = 0; k < 9; ++k) {
            const int j = int((uint32_t(k) * 5 + uint32_t(i)) % 9);
            shared.terrain({c.x + j % 3 - 1, c.z + j / 3 - 1});
        }
        const ChunkTerrain together = shared.terrain(c);
        Generator fresh(Seed);
        const ChunkTerrain alone = fresh.terrain(c);
        check(together == alone, "A chunk generated alone differs from one generated with its neighbours");
        const ChunkTerrain east = shared.terrain({c.x + 1, c.z}), north = shared.terrain({c.x, c.z + 1});
        constexpr int last = ChunkSamples - 1;
        for (int k = 0; k < ChunkSamples; ++k) {
            check(together.at(last, k) == east.at(0, k), "Heights differ across an east edge");
            check(together.at(k, last) == north.at(k, 0), "Heights differ across a north edge");
            check(together.region[size_t(k * ChunkSamples + last)] == east.region[size_t(k * ChunkSamples)], "Regions differ across an east edge");
            check(together.region[size_t(last * ChunkSamples + k)] == north.region[size_t(k)], "Regions differ across a north edge");
        }
    }
}

void statistics() {
    Generator g(Seed);
    // A 96 km square sampled every 200 m.
    std::array<int64_t, RegionCount> count{};
    std::array<int64_t, CropCount> crops{};
    int64_t water = 0, total = 0, steepest = 0, urbanSteepest = 0;
    constexpr int64_t step = 2000, half = 240;
    for (int64_t z = -half; z < half; ++z)
        for (int64_t x = -half; x < half; ++x) {
            const Sample s = g.surface(x * step, z * step);
            ++count[size_t(s.region)];
            ++crops[size_t(s.crop)];
            check(s.region != Region::Farmland || (s.crop != Crop::None && s.water == (s.crop == Crop::FishPond)), "Farmland under water or without a crop");
            water += s.water;
            ++total;
            const Sample e = g.surface(x * step + 40, z * step);
            const int64_t rise = e.height > s.height ? e.height - s.height : s.height - e.height; // Over 4 m.
            if (rise > steepest) steepest = rise;
            if ((s.region == Region::NewCity || s.region == Region::OldCity) && rise > urbanSteepest) urbanSteepest = rise;
        }
    std::printf("Region shares over 96 km:");
    for (int r = 0; r < RegionCount; ++r)
        std::printf(" %.*s %.1f%%", int(name(Region(r)).size()), name(Region(r)).data(), 100.0 * double(count[size_t(r)]) / double(total));
    std::printf("\nWater %.1f%%, steepest 4 m rise %.2f m, in cities %.2f m\n", 100.0 * double(water) / double(total),
                double(steepest) / 100.0, double(urbanSteepest) / 100.0);
    for (int r = 1; r < RegionCount; ++r) check(count[size_t(r)] > 0, "A region type never appears");
    // Whole stretches grow one crop: a field 200 m on is mostly the same.
    int64_t alike = 0, pairsOf = 0, groups = 0, pondsFound = 0;
    for (int64_t z = -half; z < half; z += 3)
        for (int64_t x = -half; x < half; x += 3) {
            const Sample s = g.surface(x * step, z * step), e = g.surface(x * step + 600, z * step);
            if (s.region != Region::Farmland || e.region != Region::Farmland) continue;
            ++pairsOf, alike += s.crop == e.crop;
        }
    for (int64_t j = -40; j < 40; ++j)
        for (int64_t i = -40; i < 40; ++i) {
            const auto& ponds = g.ponds(i, j);
            groups += !ponds.empty(), pondsFound += int64_t(ponds.size());
            for (const Pond& p : ponds)
                for (size_t e = 0; e < 4; ++e) {
                    check(be::world::floorDiv(p.x[e], SuperblockSize) == i && be::world::floorDiv(p.z[e], SuperblockSize) == j, "A pond reaches out of its cell");
                    check(g.sample(p.x[e], p.z[e]).height > p.level && !g.sample(p.x[e], p.z[e]).water, "A pond stands above its banks");
                }
        }
    std::printf("Fields 60 m apart grow the same crop %.0f%% of the time; %lld ponds in %lld groups over 41 km square\n", 100.0 * double(alike) / double(std::max<int64_t>(pairsOf, 1)),
                (long long)pondsFound, (long long)groups);
    check(alike * 10 > pairsOf * 8, "Crops change from field to field");
    check(groups > 20 && pondsFound > groups * 2, "Too few groups of ponds");
    std::printf("Farmland by crop:");
    for (int c = 1; c < CropCount; ++c)
        std::printf(" %.*s %.0f%%", int(name(Crop(c)).size()), name(Crop(c)).data(), 100.0 * double(crops[size_t(c)]) / double(std::max<int64_t>(count[size_t(Region::Farmland)], 1)));
    std::printf("\n");
}

int64_t median(std::vector<int64_t> v) {
    if (v.empty()) return 0;
    std::ranges::sort(v);
    return v[v.size() / 2];
}

void settlements() {
    Generator g(Seed);
    std::vector<Settlement> all;
    constexpr int64_t cells = 15; // 31 cells, about 95 km on a side.
    for (int64_t z = -cells; z <= cells; ++z)
        for (int64_t x = -cells; x <= cells; ++x)
            for (const Settlement& s : g.settlements(x, z)) all.push_back(s);
    std::array<int, 3> kinds{};
    std::array<std::vector<int64_t>, 3> spacing; // To the nearest settlement of the same kind.
    std::vector<int64_t> anyNearest;
    for (const Settlement& s : all) {
        ++kinds[size_t(s.kind)];
        const Sample here = g.sample(s.gx, s.gz);
        check(!here.water && here.height > 0, "A settlement centre lies in water");
        if (s.kind == SettlementKind::City) check(here.region == Region::NewCity || here.region == Region::OldCity, "A city centre outside a city region");
        if (s.kind == SettlementKind::Town) check(here.region == Region::Town, "A town centre outside a town region");
        int64_t same = INT64_MAX, other = INT64_MAX;
        for (const Settlement& t : all) {
            if (&t == &s) continue;
            const int64_t dx = t.gx - s.gx, dz = t.gz - s.gz;
            const int64_t d = int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
            if (t.kind == s.kind && d < same) same = d;
            if (d < other) other = d;
        }
        check(other >= 800 * 10, "Two settlements closer than 800 m");
        if (same != INT64_MAX) spacing[size_t(s.kind)].push_back(same);
        anyNearest.push_back(other);
    }
    check(kinds[0] > 0 && kinds[1] > 0 && kinds[2] > 0, "Every kind of settlement appears");
    const double area = double(2 * cells + 1) * double(2 * cells + 1) * 3.072 * 3.072 / 1000.0; // Thousands of km².
    std::printf("Settlements per 1000 km2: cities %.1f, towns %.1f, villages %.1f\n", kinds[0] / area, kinds[1] / area, kinds[2] / area);
    std::printf("Median spacing to the same kind: cities %.1f km, towns %.1f km, villages %.1f km; to any %.2f km (closest %.2f km)\n",
                double(median(spacing[0])) / 1e4, double(median(spacing[1])) / 1e4, double(median(spacing[2])) / 1e4,
                double(median(anyNearest)) / 1e4, double(*std::ranges::min_element(anyNearest)) / 1e4);
}

struct Unions {
    std::unordered_map<uint64_t, uint64_t> parent;
    uint64_t find(uint64_t k) {
        auto it = parent.try_emplace(k, k).first;
        while (it->second != k) {
            k = it->second;
            it = parent.find(k);
        }
        return k;
    }
    void join(uint64_t a, uint64_t b) { parent[find(a)] = find(b); }
};

int64_t length(const LinkPoint& a, const LinkPoint& b) {
    const int64_t dx = b.gx - a.gx, dz = b.gz - a.gz;
    return int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
}

// Distance from a point to a street's centre line, decimetres.
int64_t offStreet(const Street& s, int64_t x, int64_t z) {
    const int64_t ex = s.bx - s.ax, ez = s.bz - s.az, len2 = ex * ex + ez * ez;
    const int64_t t = len2 ? std::clamp<int64_t>(((x - s.ax) * ex + (z - s.az) * ez) * 65536 / len2, 0, 65536) : 0;
    const int64_t cx = s.ax + ex * t / 65536 - x, cz = s.az + ez * t / 65536 - z;
    return int64_t(isqrt(uint64_t(cx * cx + cz * cz)));
}

void links() {
    Generator g(Seed);
    // Every link owned by a 21 by 21 cell window, about 65 km on a side.
    constexpr int64_t cells = 10;
    std::array<int64_t, LinkKindCount> count{}, metres{};
    int64_t passages = 0, townMetres = 0, samples = 0, over = 0, townEnds = 0, looseEnds = 0, bridges = 0, culverts = 0, tunnels = 0, steepest = 0, inDistricts = 0, inForeign = 0, totalPoints = 0, latticeMetres = 0;
    Unions roads;
    std::vector<uint64_t> inner;
    for (int64_t z = -cells; z <= cells; ++z)
        for (int64_t x = -cells; x <= cells; ++x) {
            for (const Settlement& s : g.settlements(x, z))
                if (std::abs(x) <= cells - 3 && std::abs(z) <= cells - 3) inner.push_back(s.key());
            for (const Link* l : g.links(x, z)) {
                ++count[size_t(l->kind)];
                if (l->kind != LinkKind::Rail) roads.join(l->from, l->to);
                check(l->points.size() >= 2 && l->from < l->to, "A link has fewer than two points");
                // An end trimmed at a town lies on one of its streets.
                for (const LinkPoint* end : {&l->points.front(), &l->points.back()}) {
                    int64_t ex = end->gx, ez = end->gz;
                    if (!g.nearestStreet(ex, ez, end == &l->points.front() ? l->from : l->to)) continue;
                    ++townEnds;
                    looseEnds += std::abs(ex - end->gx) > 3 || std::abs(ez - end->gz) > 3;
                }
                for (size_t i = 0; i < l->points.size(); ++i)
                    // Where it takes the streets it lays no road; it joins them at both ends.
                    if (i > 0 && i + 1 < l->points.size() && !((l->points[i].flags | l->points[i - 1].flags) & Streets)) {
                        inDistricts += g.built(l->points[i].gx, l->points[i].gz);
                        inForeign += g.foreign(l->points[i].gx, l->points[i].gz, l->from, l->to);
                    }
                totalPoints += l->points.size();
                for (size_t i = 0; i + 1 < l->points.size(); ++i) {
                    const LinkPoint &a = l->points[i], &b = l->points[i + 1];
                    const int64_t run = length(a, b);
                    if (a.flags & Streets) {
                        ++passages, townMetres += run;
                        // Both ends lie on a street of the town in between.
                        for (const LinkPoint* end : {&a, &b}) {
                            bool on = false;
                            for (const Street* st : g.streets(WorldPos::at(end->gx, end->gz).chunk)) on = on || offStreet(*st, end->gx, end->gz) <= 5;
                            check(on, "A road enters a town away from its streets");
                        }
                        continue;
                    }
                    metres[size_t(l->kind)] += run;
                    // Runs along the search lattice: east, north or diagonal.
                    const int64_t ex = b.gx - a.gx, ez = b.gz - a.gz;
                    if (ex == 0 || ez == 0 || ex == ez || ex == -ez) latticeMetres += run;
                    bridges += (a.flags & Bridge) && !(i && (l->points[i - 1].flags & Bridge));
                    tunnels += (a.flags & Tunnel) && !(i && (l->points[i - 1].flags & Tunnel));
                    // Grade in parts per thousand, centimetres over centimetres.
                    const int64_t rise = std::abs(int64_t(b.height) - a.height);
                    check(rise * 1000 <= int64_t(MaxGrade[int(l->kind)]) * run * 10 + 1000, "A link is steeper than its grade limit");
                    if (run > 0 && rise * 1000 / (run * 10) > steepest) steepest = rise * 1000 / (run * 10);
                    // Water anywhere along a stretch makes it a bridge, or a
                    // culvert when it is only a small stream.
                    culverts += (a.flags & Culvert) && !(i && (l->points[i - 1].flags & Culvert));
                    if (!(a.flags & Bridge))
                        for (int64_t t = 0; t <= run; t += 100) {
                            const Sample w = g.sample(a.gx + (b.gx - a.gx) * t / std::max<int64_t>(run, 1), a.gz + (b.gz - a.gz) * t / std::max<int64_t>(run, 1));
                            check(!w.water || ((a.flags & Culvert) && w.culvertable()), "A link crosses water without a bridge");
                            if (i > 0 && i + 2 < l->points.size() && !(l->points[i - 1].flags & Streets) && !(b.flags & Streets))
                                ++samples, over += g.built(a.gx + (b.gx - a.gx) * t / std::max<int64_t>(run, 1), a.gz + (b.gz - a.gz) * t / std::max<int64_t>(run, 1));
                        }
                }
            }
        }
    const uint64_t root = roads.find(inner.front());
    int64_t apart = 0;
    for (uint64_t k : inner) apart += roads.find(k) != root;
    std::printf("Links over 65 km: %lld highways, %lld rural roads, %lld railways; %lld bridges, %lld culverts, %lld tunnels, steepest %lld per mille\n",
                (long long)count[0], (long long)count[1], (long long)count[2], (long long)bridges, (long long)culverts, (long long)tunnels, (long long)steepest);
    const double area = double(2 * cells + 1) * double(2 * cells + 1) * 3.072 * 3.072;
    std::printf("Road density %.3f km/km2 (highways %.3f), rail %.3f km/km2; %lld of %zu inner settlements off the main road network\n",
                double(metres[0] + metres[1]) / 1e4 / area, double(metres[0]) / 1e4 / area, double(metres[2]) / 1e4 / area,
                (long long)apart, inner.size());
    check(apart == 0, "Settlements are not all connected by road");
    std::printf("Link vertices inside built districts after trimming the ends: %lld of %lld, %lld of them in towns the link does not serve\n",
                (long long)inDistricts, (long long)totalPoints, (long long)inForeign);
    std::printf("Roads that pass through a town by its streets: %lld times, %.1f km in all\n", (long long)passages, double(townMetres) / 1e4);
    std::printf("Link ends at towns: %lld, %lld of them not on a street\n", (long long)townEnds, (long long)looseEnds);
    check(looseEnds * 50 < townEnds, "Links stop short of the streets of a town");
    std::printf("Every 10 m along them, %.2f%% lies on a block\n", 100.0 * double(over) / double(std::max<int64_t>(samples, 1)));
    check(over * 100 < samples, "Links run over built districts");
    check(inDistricts * 100 < totalPoints, "Links run over built districts");
    const int64_t allMetres = metres[0] + metres[1] + metres[2];
    std::printf("Link length running exactly along lattice directions: %.1f%%\n", 100.0 * double(latticeMetres) / double(allMetres));
    check(latticeMetres * 4 < allMetres, "Most links still follow the search lattice");

    // Links of a chunk are the same alone and after its neighbours, and a
    // link leaving through an edge enters the chunk beyond it.
    be::det::Rng rng(be::det::child(Seed, 3));
    for (int i = 0; i < 6; ++i) {
        const ChunkPos c{rng.range(-1500, 1500), rng.range(-1500, 1500)};
        Generator fresh(Seed);
        const auto alone = fresh.links(c);
        const auto together = g.links(c);
        check(alone.size() == together.size(), "A chunk has different links alone");
        for (size_t k = 0; k < alone.size(); ++k) check(*alone[k] == *together[k], "A link differs when generated alone");
        const int64_t east = int64_t(c.x + 1) * ChunkSize;
        const auto beyond = g.links({c.x + 1, c.z});
        for (const Link* l : together)
            for (size_t k = 0; k + 1 < l->points.size(); ++k) {
                const LinkPoint &a = l->points[k], &b = l->points[k + 1];
                if ((a.gx < east) == (b.gx < east)) continue;
                const int64_t z = a.gz + (b.gz - a.gz) * (east - a.gx) / (b.gx - a.gx);
                if (z < int64_t(c.z) * ChunkSize || z > int64_t(c.z + 1) * ChunkSize) continue;
                check(std::ranges::find(beyond, l) != beyond.end(), "A link leaves a chunk but is missing beyond the edge");
            }
    }
}

// Roads as they are built. Where two meet or run together they agree on their
// place and height, and a junction takes little more than a road's own grade.
void junctions() {
    Generator g(Seed);
    // Points every quarter of a stretch, on open ground, against every other
    // road whose carriageway overlaps there.
    struct Tally { int64_t points = 0, off = 0; int32_t worst = 0; int64_t gx = 0, gz = 0; };
    std::array<Tally, 2> tally; // As routed, as laid.
    int64_t vertices = 0, moved = 0, lifted = 0, shared = 0, steeper = 0, stretches = 0;
    std::array<int64_t, LinkKindCount> steepest{};
    const auto point = [&](const Link& l, size_t i, bool laid) { return laid ? g.laid(l, i) : l.points[i]; };
    for (int64_t z = -5; z <= 5; ++z)
        for (int64_t x = -5; x <= 5; ++x)
            for (const Link* l : g.links(x, z))
                for (size_t i = 0; i + 1 < l->points.size(); ++i) {
                    const LinkPoint &raw = l->points[i], p = g.laid(*l, i), q = g.laid(*l, i + 1);
                    ++vertices, moved += p.gx != raw.gx || p.gz != raw.gz, lifted += p.height != raw.height, shared += (p.flags & Shared) != 0;
                    check(length(raw, p) <= 320, "A road moves far to join another");
                    if (!(p.flags & (Shared | Streets)) && length(p, q) >= 100) {
                        const int64_t grade = std::abs(int64_t(q.height) - p.height) * 100 / length(p, q);
                        ++stretches, steeper += grade > MaxGrade[int(l->kind)] + 5;
                        steepest[size_t(l->kind)] = std::max(steepest[size_t(l->kind)], grade);
                    }
                    const auto others = g.linksNear(raw.gx - 1200, raw.gz - 1200, raw.gx + 1200, raw.gz + 1200);
                    for (const bool laid : {false, true}) {
                        const LinkPoint a = point(*l, i, laid), b = point(*l, i + 1, laid);
                        if (a.flags & (Shared | Streets | Tunnel)) continue;
                        for (int64_t t = 0; t < 4; ++t) {
                            const int64_t px = a.gx + (b.gx - a.gx) * t / 4, pz = a.gz + (b.gz - a.gz) * t / 4, h = a.height + int64_t(b.height - a.height) * t / 4;
                            ++tally[laid].points;
                            for (const Link* o : others) {
                                if (o == l) continue;
                                const int64_t reach = (LinkWidth[int(l->kind)] + LinkWidth[int(o->kind)]) / 2;
                                for (size_t k = 0; k + 1 < o->points.size(); ++k) {
                                    if (std::abs(o->points[k].gx - px) > 1000 || std::abs(o->points[k].gz - pz) > 1000) continue;
                                    const LinkPoint c = point(*o, k, laid), d = point(*o, k + 1, laid);
                                    if (c.flags & (Shared | Streets | Tunnel)) continue;
                                    const int64_t dx = d.gx - c.gx, dz = d.gz - c.gz, len2 = std::max<int64_t>(1, dx * dx + dz * dz);
                                    const int64_t s = std::clamp<int64_t>(((px - c.gx) * dx + (pz - c.gz) * dz) * 65536 / len2, 0, 65536);
                                    const int64_t ex = c.gx + dx * s / 65536 - px, ez = c.gz + dz * s / 65536 - pz;
                                    if (ex * ex + ez * ez > reach * reach) continue;
                                    const int32_t off = int32_t(std::abs(c.height + int64_t(d.height - c.height) * s / 65536 - h));
                                    Tally& n = tally[laid];
                                    n.off += off > 150;
                                    if (off > n.worst) n.worst = off, n.gx = px, n.gz = pz;
                                }
                            }
                        }
                    }
                }
    std::printf("Junctions: of %lld vertices %lld move onto another road and %lld change height; %lld stretches are shared\n", (long long)vertices, (long long)moved,
                (long long)lifted, (long long)shared);
    std::printf("Overlapping roads more than 1.5 m apart in height: %lld of %lld points as routed (at most %.2f m), %lld of %lld as laid (at most %.2f m, at %lld %lld)\n",
                (long long)tally[0].off, (long long)tally[0].points, tally[0].worst / 100.0, (long long)tally[1].off, (long long)tally[1].points, tally[1].worst / 100.0,
                (long long)tally[1].gx, (long long)tally[1].gz);
    std::printf("Steepest as laid: highways %lld, rural roads %lld, railways %lld per mille; %lld of %lld stretches over their own limit\n", (long long)steepest[0],
                (long long)steepest[1], (long long)steepest[2], (long long)steeper, (long long)stretches);
    // A stretch is laid the same by a generator that knows nothing else.
    be::det::Rng rng(be::det::child(Seed, 9));
    int64_t alone = 0;
    for (int n = 0; n < 40 && alone < 200; ++n) {
        const ChunkPos c{rng.range(-250, 250), rng.range(-250, 250)};
        const auto near = g.links(c);
        if (near.empty()) continue;
        Generator fresh(Seed);
        const auto again = fresh.links(c);
        check(near.size() == again.size(), "A chunk has different links alone");
        const WorldPos at{c, {}};
        for (size_t k = 0; k < near.size(); ++k)
            for (size_t i = near[k]->points.size(); i-- > 0;) {
                const LinkPoint& p = near[k]->points[i];
                if (std::abs(p.gx - at.gx()) > 2000 || std::abs(p.gz - at.gz()) > 2000) continue;
                ++alone;
                check(g.laid(*near[k], i) == fresh.laid(*again[k], i), "A road is laid differently alone");
            }
    }
    check(alone > 50, "Too few roads to compare");
}

void rivers() {
    Generator g(Seed);
    // Every segment leaving a node of a 64 km square.
    constexpr int64_t half = 32;
    const auto all = g.rivers(-half, -half, half, half);
    std::array<int64_t, 4> mouths{};
    int64_t metres = 0, biggest = 0;
    for (const RiverSegment& r : all) {
        check(r.levelB <= r.levelA, "A river runs uphill between two nodes");
        ++mouths[r.mouth];
        biggest = std::max<int64_t>(biggest, r.flow);
        int64_t x[5], z[5];
        g.riverLine(r, x, z);
        // Along the centre line the water is there, its surface never rises
        // and the bed lies under it.
        int32_t last = INT32_MAX;
        for (int i = 0; i < 4; ++i) {
            const int64_t dx = x[i + 1] - x[i], dz = z[i + 1] - z[i];
            const int64_t run = int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
            metres += run;
            for (int64_t t = 0; t < run; t += 200) {
                const Sample s = g.sample(x[i] + dx * t / run, z[i] + dz * t / run);
                const bool culvert = r.flow < CulvertFlow && (s.region == Region::NewCity || s.region == Region::OldCity);
                check(s.water || culvert, "The centre of a river is dry");
                check(!s.water || s.height <= s.level, "A river bed lies above its water");
                const int32_t own = r.levelA + int32_t(int64_t(r.levelB - r.levelA) * (i * run + t) / (4 * std::max<int64_t>(run, 1)));
                check(own <= last, "A river surface rises downstream");
                last = own;
            }
        }
    }
    // How tree-like the network is: confluences, and how many separate
    // systems the segments form.
    std::unordered_map<uint64_t, int> inflow;
    std::unordered_map<uint64_t, bool> leaves;
    for (const RiverSegment& r : all) {
        ++inflow[be::det::child(uint64_t(r.bx), uint64_t(r.bz))];
        leaves[be::det::child(uint64_t(r.ax), uint64_t(r.az))] = true;
    }
    int64_t confluences = 0, ends = 0, bigMetres = 0;
    for (const auto& [node, n] : inflow) {
        confluences += n >= 2;
        ends += !leaves.contains(node);
    }
    for (const RiverSegment& r : all)
        if (r.flow >= 8) bigMetres += int64_t(isqrt(uint64_t((r.bx - r.ax) * (r.bx - r.ax) + (r.bz - r.az) * (r.bz - r.az))));
    std::printf("River network: %lld confluences, %lld separate ends, %.1f segments per system, %.0f%% of length with flow 8 or more\n",
                (long long)confluences, (long long)ends, double(all.size()) / double(std::max<int64_t>(ends, 1)),
                100.0 * double(bigMetres) / double(std::max<int64_t>(metres, 1)));
    const double area = double(2 * half + 1) * double(2 * half + 1) * 1.024 * 1.024;
    std::printf("Rivers over 66 km: %zu segments, %.3f km/km2, largest flow %lld; ends: %lld into the sea, %lld into lakes, %lld soak away\n",
                all.size(), double(metres) / 1e4 / area, (long long)biggest, (long long)mouths[1], (long long)mouths[2], (long long)mouths[3]);
    check(mouths[1] + mouths[2] > 0, "No river reaches the sea or a lake");
}

// Corners of a plot, for overlap tests.
void corners(const Plot& p, int64_t (&x)[4], int64_t (&z)[4]) {
    const int64_t wx = int64_t(p.dirX) * p.width / 2 / Unit, wz = int64_t(p.dirZ) * p.width / 2 / Unit;
    const int64_t dx = -int64_t(p.dirZ) * p.depth / 2 / Unit, dz = int64_t(p.dirX) * p.depth / 2 / Unit;
    const int sa[4] = {-1, 1, 1, -1}, sb[4] = {-1, -1, 1, 1};
    for (int k = 0; k < 4; ++k) x[k] = p.gx + sa[k] * wx + sb[k] * dx, z[k] = p.gz + sa[k] * wz + sb[k] * dz;
}

// Separating axis test for two rectangles, allowing 2 dm of rounding.
bool overlap(const Plot& a, const Plot& b) {
    int64_t ax[4], az[4], bx[4], bz[4];
    corners(a, ax, az), corners(b, bx, bz);
    const Plot* both[2] = {&a, &b};
    for (const Plot* p : both)
        for (int axis = 0; axis < 2; ++axis) {
            const int64_t ux = axis ? -p->dirZ : p->dirX, uz = axis ? p->dirX : p->dirZ;
            int64_t lo[2] = {INT64_MAX, INT64_MAX}, hi[2] = {INT64_MIN, INT64_MIN};
            for (int k = 0; k < 4; ++k) {
                const int64_t va = (ax[k] * ux + az[k] * uz) / Unit, vb = (bx[k] * ux + bz[k] * uz) / Unit;
                lo[0] = std::min(lo[0], va), hi[0] = std::max(hi[0], va), lo[1] = std::min(lo[1], vb), hi[1] = std::max(hi[1], vb);
            }
            if (hi[0] <= lo[1] + 2 || hi[1] <= lo[0] + 2) return false;
        }
    return true;
}

// How far two plots reach into each other, in metres, or below zero how far
// apart they are at least: by their exact centres, or by the whole decimetres.
double depthOf(const Plot& a, const Plot& b, bool exact = true) {
    const double x = exact ? a.east(b.gx) - b.east(b.gx) : double(a.gx - b.gx) / 10, z = exact ? a.north(b.gz) - b.north(b.gz) : double(a.gz - b.gz) / 10;
    double least = 1e9;
    for (const Plot* p : {&a, &b})
        for (int axis = 0; axis < 2; ++axis) {
            const double ux = double(axis ? -p->dirZ : p->dirX) / Unit, uz = double(axis ? p->dirX : p->dirZ) / Unit;
            const auto half = [&](const Plot& q) {
                return (q.width * std::abs(q.dirX * ux + q.dirZ * uz) + q.depth * std::abs(q.dirX * uz - q.dirZ * ux)) / (20.0 * Unit);
            };
            least = std::min(least, half(a) + half(b) - std::abs(x * ux + z * uz));
        }
    return least;
}
constexpr double PlotSlack = 0.01; // Metres.
std::vector<const Settlement*> placesOf(Generator& g, Region region, SettlementKind kind, size_t count);

// Every plot against all others near it, whichever block, superblock, town or
// village it belongs to. Shophouses of a row stand wall to wall.
void rows() {
    struct Window { const char* name; uint64_t seed; int64_t gx, gz, reach; };
    std::vector<Window> windows;
    {
        Generator g(Seed);
        for (const auto& [name, region, kind] : {std::tuple{"new city", Region::NewCity, SettlementKind::City}, {"old city", Region::OldCity, SettlementKind::City}, {"town", Region::Town, SettlementKind::Town}})
            for (const Settlement* s : placesOf(g, region, kind, 1)) windows.push_back({name, Seed, s->gx, s->gz, 15000});
    }
    // Where houses were seen to flicker.
    windows.push_back({"old city of seed 1", 1, -8180, 43390, 25000}), windows.push_back({"start of seed 1", 1, 0, 0, 30000});
    int64_t deep = 0, apart = 0;
    for (const Window& w : windows) {
        Generator g(w.seed);
        std::vector<const Plot*> all;
        const auto take = [&](const Superblock& s) {
            for (const Plot& p : s.plots) all.push_back(&p);
        };
        for (int64_t j = be::world::floorDiv(w.gz - w.reach, SuperblockSize); j <= be::world::floorDiv(w.gz + w.reach, SuperblockSize); ++j)
            for (int64_t i = be::world::floorDiv(w.gx - w.reach, SuperblockSize); i <= be::world::floorDiv(w.gx + w.reach, SuperblockSize); ++i) take(g.superblock(i, j));
        for (const Superblock* v : g.villagesNear(w.gx - w.reach, w.gz - w.reach, w.gx + w.reach, w.gz + w.reach)) take(*v);
        std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
        for (uint32_t k = 0; k < all.size(); ++k) {
            const Plot& p = *all[k];
            const int64_t m = (p.width + p.depth) / 2 + 5;
            for (int64_t z = be::world::floorDiv(p.gz - m, 1000); z <= be::world::floorDiv(p.gz + m, 1000); ++z)
                for (int64_t x = be::world::floorDiv(p.gx - m, 1000); x <= be::world::floorDiv(p.gx + m, 1000); ++x) grid[cellKey(x, z)].push_back(k);
        }
        std::unordered_set<uint64_t> seen;
        int64_t before = 0, after = 0, walls = 0, beyond = 0;
        double worstBefore = 0, worstAfter = 0, gap = 0;
        const Plot* where = nullptr;
        for (const auto& [cell, held] : grid)
            for (size_t a = 0; a < held.size(); ++a)
                for (size_t b = a + 1; b < held.size(); ++b) {
                    if (!seen.insert(uint64_t(held[a]) << 32 | held[b]).second) continue;
                    const Plot &p = *all[held[a]], &q = *all[held[b]];
                    const double rough = depthOf(p, q, false), exact = depthOf(p, q);
                    before += rough > 0.005, after += exact > PlotSlack;
                    worstBefore = std::max(worstBefore, rough);
                    if (exact > worstAfter) worstAfter = exact, where = &p;
                    // Side by side in one row.
                    if (p.building != BuildingType::Shophouse || q.building != p.building || p.dirX * int64_t(q.dirZ) != p.dirZ * int64_t(q.dirX)) continue;
                    const double x = p.east(q.gx) - q.east(q.gx), z = p.north(q.gz) - q.north(q.gz);
                    // `dir` as it is, a hair shorter than one: so are the houses.
                    const double square = (double(p.dirX) * p.dirX + double(p.dirZ) * p.dirZ) / Unit / Unit;
                    const double along = std::abs(x * p.dirX + z * p.dirZ) / Unit - square * (p.width + q.width) / 20, across = std::abs(z * p.dirX - x * p.dirZ) / Unit - square * (p.depth + q.depth) / 20;
                    if (std::abs(along) > 0.3 || across > -1) continue;
                    ++walls, beyond += std::abs(along) > 0.001, gap = std::max(gap, std::abs(along));
                }
        std::printf("Plots of the %s, %lld m square: %zu; by whole decimetres %lld pairs reach into each other, by %.1f cm at most; by their exact centres %lld, by %.3f cm at most", w.name, (long long)w.reach / 5, all.size(),
                    (long long)before, worstBefore * 100, (long long)after, worstAfter * 100);
        if (after) std::printf(" at %lld %lld", (long long)where->gx, (long long)where->gz);
        std::printf("; %lld shophouses side by side, at most %.3f mm from wall to wall\n", (long long)walls, gap * 1000);
        check(walls > 20 || w.name == windows[0].name, "Too few shophouses side by side to tell");
        deep += after, apart += beyond;
    }
    check(deep == 0, "Plots reach into each other");
    check(apart == 0, "Shophouses of a row do not stand wall to wall");
}

std::vector<const Settlement*> placesOf(Generator& g, Region region, SettlementKind kind, size_t count) {
    std::vector<const Settlement*> out;
    for (int64_t r = 0; r < 40 && out.size() < count; ++r)
        for (int64_t z = -r; z <= r; ++z)
            for (int64_t x = -r; x <= r; ++x)
                if (std::max(std::abs(x), std::abs(z)) == r)
                    for (const Settlement& s : g.settlements(x, z))
                        if (s.kind == kind && g.sample(s.gx, s.gz).region == region && out.size() < count) out.push_back(&s);
    return out;
}

// Joins every street of a town that touches another, and returns the share of
// its plots that can reach the middle of town along the streets.
double reachable(Generator& g, const Settlement& place, int64_t reach, int64_t& cut) {
    const int64_t ci = be::world::floorDiv(place.gx, SuperblockSize), cj = be::world::floorDiv(place.gz, SuperblockSize);
    std::vector<const Street*> all;
    std::vector<const Superblock*> parts;
    for (int64_t j = cj - reach; j <= cj + reach; ++j)
        for (int64_t i = ci - reach; i <= ci + reach; ++i) {
            const Superblock& sb = g.superblock(i, j);
            if (!sb.built || sb.settlement != place.key()) continue;
            parts.push_back(&sb);
            for (const Street& s : sb.streets) all.push_back(&s);
        }
    // Streets by the 64 m squares within 26 m of their boxes: half of the
    // widest street and a little more.
    std::unordered_map<uint64_t, std::vector<size_t>> grid;
    for (size_t k = 0; k < all.size(); ++k) {
        const Street& s = *all[k];
        for (int64_t z = be::world::floorDiv(std::min(s.az, s.bz) - 260, 640); z <= be::world::floorDiv(std::max(s.az, s.bz) + 260, 640); ++z)
            for (int64_t x = be::world::floorDiv(std::min(s.ax, s.bx) - 260, 640); x <= be::world::floorDiv(std::max(s.ax, s.bx) + 260, 640); ++x)
                grid[cellKey(x, z)].push_back(k);
    }
    Unions net;
    const auto touching = [&](int64_t x, int64_t z, int64_t within, auto&& found) {
        const auto it = grid.find(cellKey(be::world::floorDiv(x, 640), be::world::floorDiv(z, 640)));
        if (it != grid.end())
            for (size_t k : it->second)
                if (offStreet(*all[k], x, z) <= within) found(k);
    };
    for (size_t k = 0; k < all.size(); ++k) {
        touching(all[k]->ax, all[k]->az, 3, [&](size_t o) { net.join(k, o); });
        touching(all[k]->bx, all[k]->bz, 3, [&](size_t o) { net.join(k, o); });
    }
    std::unordered_map<uint64_t, int64_t> size;
    for (size_t k = 0; k < all.size(); ++k) ++size[net.find(k)];
    uint64_t main = 0;
    for (const auto& [root, n] : size)
        if (n > size[main]) main = root;
    // A big city runs on past the window: streets at its rim may join the
    // rest outside, so they count as connected.
    for (size_t k = 0; k < all.size(); ++k)
        if (std::max(std::abs(be::world::floorDiv(all[k]->ax, SuperblockSize) - ci), std::abs(be::world::floorDiv(all[k]->az, SuperblockSize) - cj)) >= reach) net.join(k, main);
    main = net.find(main);
    int64_t reached = 0, total = 0;
    for (const Superblock* sb : parts)
        for (const Plot& p : sb->plots) {
            const int64_t out = p.depth / 2 + 15, x = p.gx + int64_t(p.dirZ) * out / Unit, z = p.gz - int64_t(p.dirX) * out / Unit;
            bool in = false;
            touching(x, z, 260, [&](size_t k) { in = in || (net.find(k) == main && offStreet(*all[k], x, z) <= all[k]->width / 2 + 40); });
            ++total, reached += in;
        }
    cut += total - reached;
    return total ? double(reached) / double(total) : 1.0;
}

void urban() {
    Generator g(Seed);
    std::array<int64_t, BuildingTypeCount> buildings{};
    std::array<int64_t, LandUseCount> uses{};
    std::array<int64_t, StreetKindCount> streetMetres{};
    std::array<int64_t, LandmarkKindCount> marks{};
    std::vector<int64_t> blockAreas, frontWidths, depths;
    std::map<std::pair<int64_t, int64_t>, int> ends;
    int64_t sharedEnds = 0;
    std::unordered_map<uint64_t, int64_t> perBlock;
    std::vector<int64_t> flatsWide, towersWide;
    int64_t lakeMetres = 0, riverMetres = 0, longest = 0, shopWide = 0, emptyBlocks = 0, unexplained = 0, cutOff = 0;
    double worst = 1;
    std::array<int64_t, StreetKindCount> steepKinds{};
    int64_t steepestStreet = 0;
    int64_t shops = 0, doors = 0, shut = 0;
    int64_t plots = 0, overlaps = 0, steepStreets = 0, streets = 0, bridges = 0, superblocks = 0, steepestPlot = 0;
    const struct { Region region; SettlementKind kind; } kinds[] = {
        {Region::NewCity, SettlementKind::City}, {Region::OldCity, SettlementKind::City}, {Region::Town, SettlementKind::Town}};
    for (const auto& k : kinds)
        for (const Settlement* place : placesOf(g, k.region, k.kind, 2)) {
            const int64_t ci = be::world::floorDiv(place->gx, SuperblockSize), cj = be::world::floorDiv(place->gz, SuperblockSize);
            worst = std::min(worst, reachable(g, *place, k.kind == SettlementKind::City ? 7 : 5, cutOff));
            for (int64_t j = cj - 3; j <= cj + 3; ++j)
                for (int64_t i = ci - 3; i <= ci + 3; ++i) {
                    const Superblock& sb = g.superblock(i, j);
                    if (!sb.built) continue;
                    ++superblocks;
                    // The four sides count as arterials, whichever superblock records them.
                    std::vector<Street> all = sb.streets;
                    for (int e = 0; e < 4; ++e)
                        all.push_back({sb.x[size_t(e)], sb.z[size_t(e)], sb.x[size_t((e + 1) % 4)], sb.z[size_t((e + 1) % 4)], StreetKind::Arterial, 400, 0, false, false, false});
                    // Local streets ending on a side shared with a built
                    // neighbour: they should meet a street from across it.
                    const int64_t ni[4] = {i, i + 1, i, i - 1}, nj[4] = {j - 1, j, j + 1, j};
                    for (const Street& s : sb.streets) {
                        if (s.kind != StreetKind::Local) continue;
                        for (int e = 0; e < 4; ++e) {
                            if (!g.superblock(ni[e], nj[e]).built) continue;
                            const Street side{sb.x[size_t(e)], sb.z[size_t(e)], sb.x[size_t((e + 1) % 4)], sb.z[size_t((e + 1) % 4)], StreetKind::Arterial, 0, 0, false, false, false};
                            if (offStreet(side, s.ax, s.az) <= 2) ++ends[{s.ax, s.az}], ++sharedEnds;
                            if (offStreet(side, s.bx, s.bz) <= 2) ++ends[{s.bx, s.bz}], ++sharedEnds;
                        }
                    }
                    for (const Street& s : sb.streets) {
                        const int64_t len = offStreet({s.ax, s.az, s.ax, s.az}, s.bx, s.bz);
                        streetMetres[size_t(s.kind)] += len;
                        ++streets;
                        // Only arterials cross rivers, and lakes where they are narrow.
                        int64_t lake = 0;
                        for (int64_t t = 0; s.bridge && t <= len; t += 40) {
                            const Sample w = g.sample(s.ax + (s.bx - s.ax) * t / std::max<int64_t>(len, 1), s.az + (s.bz - s.az) * t / std::max<int64_t>(len, 1));
                            const bool deep = w.water && !w.culvertable();
                            if (s.kind != StreetKind::Arterial) lakeMetres += deep && w.still ? 40 : 0, riverMetres += deep && !w.still ? 40 : 0;
                            lake = w.still ? lake + 40 : 0;
                            longest = std::max(longest, lake);
                        }
                        steepStreets += s.grade > 80;
                        if (s.grade > 80) ++steepKinds[size_t(s.kind)];
                        check(s.grade <= StreetGrade || (s.stairs && s.kind != StreetKind::Arterial), "A street is too steep and is not stairs");
                        steepestStreet = std::max<int64_t>(steepestStreet, s.grade);
                        bridges += s.bridge;
                    }
                    for (const Block& b : sb.blocks) {
                        int64_t twice = 0;
                        for (int e = 0; e < 4; ++e) twice += b.x[size_t(e)] * b.z[size_t((e + 1) % 4)] - b.x[size_t((e + 1) % 4)] * b.z[size_t(e)];
                        blockAreas.push_back(twice / 200); // Square metres.
                    }
                    for (const Landmark& l : sb.landmarks) ++marks[size_t(l.kind)];
                    for (const Block& b : sb.blocks) {
                        const auto within = [&](const Plot& p) {
                            for (int e = 0; e < 4; ++e) {
                                const int64_t ex = b.x[size_t((e + 1) % 4)] - b.x[size_t(e)], ez = b.z[size_t((e + 1) % 4)] - b.z[size_t(e)];
                                if (ex * (p.gz - b.z[size_t(e)]) - ez * (p.gx - b.x[size_t(e)]) < 0) return false;
                            }
                            return true;
                        };
                        if (std::ranges::any_of(sb.plots, within)) continue;
                        // Only water or steep ground may leave a block empty.
                        ++emptyBlocks;
                        bool excused = false;
                        for (int cell = 0; cell < 81; ++cell) {
                            const int64_t u = cell % 9, w = cell / 9;
                            const int64_t x = (b.x[0] * (8 - u) * (8 - w) + b.x[1] * u * (8 - w) + b.x[2] * u * w + b.x[3] * (8 - u) * w) / 64;
                            const int64_t z = (b.z[0] * (8 - u) * (8 - w) + b.z[1] * u * (8 - w) + b.z[2] * u * w + b.z[3] * (8 - u) * w) / 64;
                            const Sample s = g.sample(x, z), e = g.sample(x + 80, z), n = g.sample(x, z + 80);
                            excused = excused || s.water || std::abs(e.height - s.height) * 12 > 700 || std::abs(n.height - s.height) * 12 > 700;
                        }
                        unexplained += !excused;
                    }
                    for (size_t a = 0; a < sb.plots.size(); ++a) {
                        const Plot& p = sb.plots[a];
                        ++plots, ++buildings[size_t(p.building)];
                        cityPlots.add(uint64_t(p.gx) ^ uint64_t(p.gz) << 24 ^ uint64_t(p.width) << 50);
                        cityPlots.add(uint64_t(uint32_t(p.dirX)) << 32 | uint32_t(p.depth));
                        uses[size_t(p.use)] += int64_t(p.width) * p.depth;
                        check((p.frontage & Front) != 0, "A plot has no front on a street");
                        // What the building generator needs to build on it.
                        if (p.building == BuildingType::WalkUp) check(p.width >= 185 && p.depth >= 118, "A plot is too small for walk-up flats");
                        if (p.building == BuildingType::Shophouse) check(p.width >= 45 && p.depth >= (p.width >= 80 ? 127 : p.width >= 64 ? 131 : 166), "A plot is too shallow for a shophouse");
                        if (p.building == BuildingType::SelfBuilt) check(p.width >= 80 && p.depth >= 100, "A plot is too small for a self-built house");
                        if (p.building == BuildingType::Tower) check(p.width >= 242 && p.depth >= 151, "A plot is too small for a tower");
                        if (p.building == BuildingType::Office) check(p.width >= 267 && p.depth >= 166, "A plot is too small for offices");
                        if (p.building == BuildingType::Shophouse) ++shops, doors += (p.frontage & ~Front) != 0;
                        if (p.building == BuildingType::Shophouse && (p.frontage & Back)) {
                            // Nobody has built before the back door.
                            Plot step = p;
                            step.gx -= int64_t(p.dirZ) * (p.depth / 2 + 8) / Unit, step.gz += int64_t(p.dirX) * (p.depth / 2 + 8) / Unit;
                            step.width = 10, step.depth = 10;
                            for (const Plot& q : sb.plots) shut += &q != &p && overlap(step, q);
                        }
                        if (p.building == BuildingType::Mall) check(p.width <= 1100 && p.depth <= 800, "A mall takes too much ground");
                        check(p.block != 0, "A plot has no block number");
                        ++perBlock[p.block];
                        shopWide = std::max<int64_t>(shopWide, p.building == BuildingType::Shophouse ? p.width : 0);
                        flatsWide.push_back(p.building == BuildingType::WalkUp ? p.width : 0);
                        if (p.building == BuildingType::Tower) towersWide.push_back(p.width);
                        // Just outside the front lies a street.
                        const int64_t fx = p.gx + int64_t(p.dirZ) * (p.depth / 2 + 15) / Unit, fz = p.gz - int64_t(p.dirX) * (p.depth / 2 + 15) / Unit;
                        bool reached = false;
                        for (const Street& s : all) reached = reached || offStreet(s, fx, fz) <= s.width / 2 + 40;
                        check(reached, "A plot front does not face a street");
                        int64_t x[4], z[4];
                        corners(p, x, z);
                        int32_t low = INT32_MAX, high = INT32_MIN;
                        for (int c = 0; c < 4; ++c) {
                            const Sample s = g.sample(x[c], z[c]);
                            check(!s.water, "A plot stands in water");
                            low = std::min(low, s.height), high = std::max(high, s.height);
                        }
                        const int64_t diagonal = int64_t(isqrt(uint64_t(int64_t(p.width) * p.width + int64_t(p.depth) * p.depth)));
                        steepestPlot = std::max<int64_t>(steepestPlot, int64_t(high - low) * 1000 / (diagonal * 10));
                        if (p.building != BuildingType::None) frontWidths.push_back(p.width), depths.push_back(p.depth);
                        for (size_t b = a + 1; b < sb.plots.size(); ++b) {
                            const Plot& q = sb.plots[b];
                            const int64_t reach = (p.width + p.depth + q.width + q.depth) / 2;
                            if (std::abs(p.gx - q.gx) < reach && std::abs(p.gz - q.gz) < reach) overlaps += depthOf(p, q) > PlotSlack;
                        }
                    }
                }
        }
    std::ranges::sort(blockAreas), std::ranges::sort(frontWidths), std::ranges::sort(depths);
    const auto pct = [](const std::vector<int64_t>& v, int p) { return v.empty() ? 0 : v[v.size() * size_t(p) / 100]; };
    std::printf("Urban over %lld superblocks: %lld plots, %lld overlapping pairs, steepest plot %lld per mille\n", (long long)superblocks,
                (long long)plots, (long long)overlaps, (long long)steepestPlot);
    std::printf("Streets: arterial %.1f km, local %.1f km, alley %.1f km per km2; %lld of %lld steeper than 8 %%, %lld cross water\n",
                double(streetMetres[0]) / 1e4 / (superblocks * 0.262), double(streetMetres[1]) / 1e4 / (superblocks * 0.262),
                double(streetMetres[2]) / 1e4 / (superblocks * 0.262), (long long)steepStreets, (long long)streets, (long long)bridges);
    std::printf("Streets steeper than 8 %% (stairs): arterial %lld, local %lld, alley %lld; steepest %lld per mille\n", (long long)steepKinds[0],
                (long long)steepKinds[1], (long long)steepKinds[2], (long long)steepestStreet);
    std::printf("Blocks %zu, area m2 p10 %lld median %lld p90 %lld; plot width m p10 %.1f median %.1f p90 %.1f, depth median %.1f\n",
                blockAreas.size(), (long long)pct(blockAreas, 10), (long long)pct(blockAreas, 50), (long long)pct(blockAreas, 90),
                pct(frontWidths, 10) / 10.0, pct(frontWidths, 50) / 10.0, pct(frontWidths, 90) / 10.0, pct(depths, 50) / 10.0);
    std::printf("Land use by plot area:");
    int64_t plotArea = 0;
    for (int64_t a : uses) plotArea += a;
    for (int u = 0; u < LandUseCount; ++u) std::printf(" %.*s %.1f%%", int(name(LandUse(u)).size()), name(LandUse(u)).data(), 100.0 * double(uses[size_t(u)]) / double(plotArea));
    std::printf("\nBuildings:");
    for (int b = 0; b < BuildingTypeCount; ++b)
        if (buildings[size_t(b)]) std::printf(" %.*s %lld", int(name(BuildingType(b)).size()), name(BuildingType(b)).data(), (long long)buildings[size_t(b)]);
    std::printf("\nLandmarks:");
    for (int m = 0; m < LandmarkKindCount; ++m) std::printf(" %.*s %lld", int(name(LandmarkKind(m)).size()), name(LandmarkKind(m)).data(), (long long)marks[size_t(m)]);
    std::printf("\n");
    int64_t met = 0;
    for (const auto& [point, n] : ends) met += n >= 2 ? n : 0;
    std::printf("Local streets ending on a shared arterial that meet one from across it: %lld of %lld (%.0f%%)\n", (long long)met,
                (long long)sharedEnds, 100.0 * double(met) / double(std::max<int64_t>(sharedEnds, 1)));
    std::erase(flatsWide, 0);
    std::vector<int64_t> together;
    for (const auto& [block, n] : perBlock) together.push_back(n);
    std::printf("Walk-up plots median %.1f m wide, widest shophouse %.1f m; %zu blocks share a number between %lld plots (median); %lld empty blocks, %lld of them dry and flat\n",
                double(median(flatsWide)) / 10, double(shopWide) / 10, perBlock.size(), (long long)median(together), (long long)emptyBlocks, (long long)unexplained);
    std::ranges::sort(towersWide);
    std::printf("Tower plots median %.1f m wide, p90 %.1f m\n", pct(towersWide, 50) / 10.0, pct(towersWide, 90) / 10.0);
    std::printf("Shophouses with a second way out: %lld of %lld (%lld%%), %lld of them built up\n", (long long)doors, (long long)shops, (long long)(doors * 100 / std::max<int64_t>(shops, 1)), (long long)shut);
    check(shut == 0, "A back door opens on to another plot");
    std::printf("Plots that reach their town's street network: %.2f%% in the worst town, %lld cut off in all\n", 100 * worst, (long long)cutOff);
    // Of a big city only the middle is looked at, so some streets that join
    // the rest further out seem cut off. With a window over the whole city
    // it is 99.7 %.
    check(worst > 0.98, "Part of a town has no way to the rest");
    std::printf("Local streets and alleys over lakes %lld m, over rivers %lld m; the longest bridge of an arterial over a lake %lld m\n",
                (long long)lakeMetres / 10, (long long)riverMetres / 10, (long long)longest / 10);
    check(lakeMetres == 0 && riverMetres == 0, "A side street runs over water");
    check(longest <= 1300, "A bridge over the wide part of a lake");
    check(unexplained * 200 < int64_t(blockAreas.size()), "Blocks stand empty without water or slopes");
    check(met * 2 > sharedEnds, "Most local streets do not line up across arterials");
    check(overlaps == 0, "Plots overlap");
    check(steepestPlot <= 84, "A plot is steeper than 1 in 12");

    // Plots and streets of a chunk are the same when generated alone.
    be::det::Rng rng(be::det::child(Seed, 4));
    const Settlement* town = placesOf(g, Region::OldCity, SettlementKind::City, 1).front();
    for (int i = 0; i < 6; ++i) {
        const ChunkPos c{int32_t(be::world::floorDiv(town->gx, ChunkSize)) + rng.range(-20, 20), int32_t(be::world::floorDiv(town->gz, ChunkSize)) + rng.range(-20, 20)};
        Generator fresh(Seed);
        const auto a = fresh.plots(c), b = g.plots(c);
        check(a.size() == b.size(), "A chunk has different plots alone");
        for (size_t k = 0; k < a.size(); ++k) check(*a[k] == *b[k], "A plot differs when generated alone");
        const auto sa = fresh.streets(c), sb = g.streets(c);
        check(sa.size() == sb.size(), "A chunk has different streets alone");
        for (size_t k = 0; k < sa.size(); ++k) check(*sa[k] == *sb[k], "A street differs when generated alone");
    }
}

// Around cities: filling stations and works are plots of their own size, not
// whole blocks.
void suburbs() {
    Generator g(Seed);
    std::vector<int64_t> wide[2], deep[2];
    int64_t cells = 0;
    for (const Settlement* place : placesOf(g, Region::NewCity, SettlementKind::City, 2)) {
        const int64_t ci = be::world::floorDiv(place->gx, SuperblockSize), cj = be::world::floorDiv(place->gz, SuperblockSize);
        for (int64_t j = cj - 14; j <= cj + 14; j += 2)
            for (int64_t i = ci - 14; i <= ci + 14; i += 2) {
                const Superblock& sb = g.superblock(i, j);
                if (!sb.built || Region(sb.region) != Region::Suburb) continue;
                ++cells;
                for (const Plot& p : sb.plots) {
                    suburbPlots.add(uint64_t(p.gx) ^ uint64_t(p.gz) << 24 ^ uint64_t(p.width) << 50);
                    suburbPlots.add(uint64_t(uint32_t(p.dirX)) << 32 | uint32_t(p.depth) << 8 | uint32_t(p.building));
                    if (p.building != BuildingType::GasStation && p.building != BuildingType::Factory) continue;
                    const size_t k = p.building == BuildingType::Factory;
                    wide[k].push_back(p.width), deep[k].push_back(p.depth);
                }
            }
    }
    std::printf("Suburbs over %lld superblocks: %zu filling stations of %.1f by %.1f m, %zu works of %.1f by %.1f m (medians)\n", (long long)cells, wide[0].size(),
                double(median(wide[0])) / 10, double(median(deep[0])) / 10, wide[1].size(), double(median(wide[1])) / 10, double(median(deep[1])) / 10);
    check(!wide[0].empty() && !wide[1].empty(), "Suburbs without filling stations or works");
    check(std::ranges::max(wide[0]) <= 500 && std::ranges::max(deep[0]) <= 500, "A filling station takes too much ground");
    check(std::ranges::max(wide[1]) <= 1400 && std::ranges::max(deep[1]) <= 1100, "A factory takes too much ground");
}

void villages() {
    Generator g(Seed);
    int64_t count = 0, plots = 0, halls = 0, yards = 0, floors = 0, pools = 0, facing = 0, overlaps = 0, few = 0, loose = 0, gapped = 0, roadEnds = 0, misses = 0;
    int64_t main = 0, lanes = 0, paths = 0, straight = 0, turned = 0, rows = 0, even = 0;
    std::vector<int64_t> sizes, spread;
    const Settlement* sampleVillage = nullptr;
    const auto front = [](const Plot& p, int64_t out) { // From the middle of its front.
        return std::array{p.gx + int64_t(p.dirZ) * (p.depth / 2 + out) / Unit, p.gz - int64_t(p.dirX) * (p.depth / 2 + out) / Unit};
    };
    // Open ground and ponds as rectangles; a pond is a little smaller.
    const auto box = [](const auto& piece) {
        Plot p;
        const int64_t ex = piece.x[1] - piece.x[0], ez = piece.z[1] - piece.z[0], length = std::max<int64_t>(1, int64_t(isqrt(uint64_t(ex * ex + ez * ez))));
        const int64_t mx = (piece.x[2] + piece.x[3] - piece.x[0] - piece.x[1]) / 2, mz = (piece.z[2] + piece.z[3] - piece.z[0] - piece.z[1]) / 2;
        for (int e = 0; e < 4; ++e) p.gx += piece.x[size_t(e)], p.gz += piece.z[size_t(e)];
        p.gx /= 4, p.gz /= 4, p.dirX = int32_t(ex * Unit / length), p.dirZ = int32_t(ez * Unit / length);
        p.width = int32_t(length), p.depth = int32_t(isqrt(uint64_t(mx * mx + mz * mz)));
        return p;
    };
    for (int64_t z = -4; z <= 4; ++z)
        for (int64_t x = -4; x <= 4; ++x)
            for (const Settlement& s : g.settlements(x, z)) {
                if (s.kind != SettlementKind::Village) continue;
                if (!sampleVillage) sampleVillage = &s;
                const Superblock& v = g.village(s);
                const VillageCore& core = g.villageCore(s);
                ++count;
                sizes.push_back(int64_t(v.plots.size()));
                few += v.plots.size() < 12;
                pools += !v.ponds.empty();
                yards += std::ranges::any_of(v.courts, [](const Court& c) { return c.kind == CourtKind::Yard; });
                floors += std::ranges::any_of(v.courts, [](const Court& c) { return c.kind == CourtKind::Threshing; });
                // The pond lies across the street from the hall.
                if (!v.ponds.empty() && !v.landmarks.empty()) {
                    const Plot pond = box(v.ponds[0]), &hall = v.plots.front();
                    facing += (pond.gx - hall.gx) * hall.dirZ - (pond.gz - hall.gz) * hall.dirX > int64_t(hall.depth) * Unit;
                }
                int64_t centre = INT64_MAX;
                Unions net;
                for (size_t k = 0; k < v.streets.size(); ++k) {
                    const Street& st = v.streets[k];
                    check(!st.bridge, "A village street runs over water");
                    if (st.kind == StreetKind::Local) centre = std::min(centre, offStreet(st, s.gx, s.gz));
                    const int64_t run = int64_t(isqrt(uint64_t((st.bx - st.ax) * (st.bx - st.ax) + (st.bz - st.az) * (st.bz - st.az))));
                    (st.kind == StreetKind::Local ? main : st.width > PathWidth ? lanes : paths) += run;
                    for (size_t o = 0; o < v.streets.size(); ++o)
                        if (o != k && (offStreet(v.streets[o], st.ax, st.az) <= 3 || offStreet(v.streets[o], st.bx, st.bz) <= 3)) net.join(k, o);
                    // How often a lane runs on without a bend of five degrees.
                    if (k + 1 < v.streets.size() && v.streets[k + 1].ax == st.bx && v.streets[k + 1].az == st.bz) {
                        const Street& n = v.streets[k + 1];
                        const double turn = std::atan2(double(st.bx - st.ax) * double(n.bz - n.az) - double(st.bz - st.az) * double(n.bx - n.ax),
                                                       double(st.bx - st.ax) * double(n.bx - n.ax) + double(st.bz - st.az) * double(n.bz - n.az));
                        ++turned, straight += std::abs(turn) < 0.08;
                    }
                }
                check(centre <= 5, "The main street misses the village centre");
                for (const auto& end : {core.street.front(), core.street.back()})
                    check(std::max(std::abs(end[0] - s.gx), std::abs(end[1] - s.gz)) <= s.radius + 280, "The main street runs out of its village");
                for (size_t k = 1; k < v.streets.size(); ++k) loose += net.find(k) != net.find(0);
                // Country roads end at an end of the street.
                for (int64_t dz = -5; dz <= 5; ++dz)
                    for (int64_t dx = -5; dx <= 5; ++dx)
                        for (const Link* l : g.links(s.cellX + dx, s.cellZ + dz)) {
                            if (l->from != s.key() && l->to != s.key()) continue;
                            const LinkPoint& end = l->from == s.key() ? l->points.front() : l->points.back();
                            const auto off = [&](const std::array<int64_t, 2>& a) { return std::max(std::abs(end.gx - a[0]), std::abs(end.gz - a[1])); };
                            ++roadEnds, misses += std::min(off(core.street.front()), off(core.street.back())) > 5;
                        }
                std::array<int64_t, 18> directions{};
                for (size_t a = 0; a < v.plots.size(); ++a) {
                    const Plot& p = v.plots[a];
                    ++plots;
                    const bool hall = p.building == BuildingType::Temple;
                    halls += hall;
                    // The wall in front stands at the edge of the lane, or of
                    // the open ground before the hall.
                    const auto [fx, fz] = front(p, hall ? 15 : 0);
                    int64_t gap = INT64_MAX;
                    for (const Street& st : v.streets) gap = std::min(gap, offStreet(st, fx, fz) - st.width / 2);
                    if (hall) {
                        Plot door;
                        door.gx = fx, door.gz = fz, door.width = door.depth = 6;
                        check(std::ranges::any_of(v.courts, [&](const Court& c) { return overlap(door, box(c)); }), "The hall does not face its yard");
                    } else gapped += gap > 12;
                    check(hall || (p.width >= 80 && p.depth >= 100), "A village plot is too small for a self-built house");
                    int64_t cx[4], cz[4];
                    corners(p, cx, cz);
                    for (int c = 0; c < 4; ++c) check(!g.sample(cx[c], cz[c]).water, "A village house stands in water");
                    for (size_t b = a + 1; b < v.plots.size(); ++b) overlaps += depthOf(p, v.plots[b]) > PlotSlack;
                    for (const Court& c : v.courts) overlaps += overlap(p, box(c));
                    for (const Pond& c : v.ponds) overlaps += overlap(p, box(c));
                    // Which way it faces, up to a quarter turn, in steps of five degrees.
                    if (!hall) ++directions[size_t(int(std::floor((std::atan2(double(p.dirZ), double(p.dirX)) * 57.29578 + 360) / 5)) % 18)];
                    // The next house in a row: does its back stand in the same line?
                    if (a + 1 < v.plots.size() && !hall) {
                        const Plot& n = v.plots[a + 1];
                        const int64_t dx = n.gx - p.gx, dz = n.gz - p.gz;
                        if (dx * dx + dz * dz > 250 * 250) continue;
                        const auto pb = front(p, -p.depth), nb = front(n, -n.depth);
                        ++rows, even += std::abs((int64_t(nb[0]) - pb[0]) * -p.dirZ + (int64_t(nb[1]) - pb[1]) * p.dirX) / Unit < 10;
                    }
                }
                // The most houses that face within the same ten degrees.
                int64_t most = 0;
                for (size_t k = 0; k < 18; ++k) most = std::max(most, directions[k] + directions[(k + 1) % 18]);
                if (v.plots.size() > 1) spread.push_back(most * 100 / int64_t(v.plots.size()));
            }
    std::ranges::sort(sizes);
    std::ranges::sort(spread);
    std::printf("Villages: %lld with %lld houses (median %lld, most %lld), %lld with less than a dozen, %lld overlapping pairs\n", (long long)count, (long long)plots,
                (long long)sizes[sizes.size() / 2], (long long)sizes.back(), (long long)few, (long long)overlaps);
    std::printf("Village grounds: %lld halls, %lld yards, %lld ponds (%lld across from the hall), %lld threshing grounds\n", (long long)halls, (long long)yards, (long long)pools,
                (long long)facing, (long long)floors);
    std::printf("Village streets: main %lld m, lanes %lld m, field paths %lld m on average; %lld%% of the bends under 5 degrees, %lld stretches cut off\n",
                (long long)(main / count / 10), (long long)(lanes / count / 10), (long long)(paths / count / 10), (long long)(straight * 100 / std::max<int64_t>(turned, 1)), (long long)loose);
    std::printf("Village rows: in the median village %lld%% of the houses face within the same ten degrees; %lld%% of neighbours end in one line at the back; %lld fronts away from the lane\n",
                (long long)spread[spread.size() / 2], (long long)(even * 100 / std::max<int64_t>(rows, 1)), (long long)gapped);
    std::printf("Country roads: %lld of %lld miss the ends of the main street\n", (long long)misses, (long long)roadEnds);
    check(misses * 20 < roadEnds, "Country roads do not join the main street");
    check(overlaps == 0, "Village houses overlap");
    check(loose == 0, "A village lane leads nowhere");
    // On the inside of a bend a few stand back, clear of the road.
    check(gapped * 100 < plots, "The walls of village houses do not reach the lane");
    check(count > 0 && plots > count * 20, "Villages have too few houses");
    // No chessboard: rows bend with their lanes, and plots differ in depth.
    check(spread[spread.size() / 2] < 50 && even * 3 < rows, "Villages are laid out on a grid");
    check(yards * 10 > count * 8 && floors * 10 > count * 8 && pools * 10 > count * 6, "Villages lack their open ground");
    // A chunk at a village gives the same plots alone.
    const ChunkPos c{int32_t(be::world::floorDiv(sampleVillage->gx, ChunkSize)), int32_t(be::world::floorDiv(sampleVillage->gz, ChunkSize))};
    Generator fresh(Seed);
    const auto a = fresh.plots(c), b = g.plots(c);
    check(a.size() == b.size() && !a.empty(), "A village chunk has different plots alone");
    for (size_t k = 0; k < a.size(); ++k) check(*a[k] == *b[k], "A village plot differs when generated alone");
}

// The roads of a place alone are those `linksNear` finds around it.
void roadsOf() {
    Generator all(Seed);
    int64_t places = 0, roads = 0;
    double slowest = 0;
    for (int64_t cell = 0; cell < 49; ++cell)
        for (const Settlement& s : all.settlements(cell % 7 * 2 - 6, cell / 7 * 2 - 6)) {
            Generator fresh(Seed);
            const auto start = std::chrono::steady_clock::now();
            const std::vector<const Link*> found = fresh.roadsOf(s);
            slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            int64_t expected = 0;
            for (const Link* l : all.linksNear(s.gx - 150000, s.gz - 150000, s.gx + 150000, s.gz + 150000)) {
                if (l->kind == LinkKind::Rail || (l->from != s.key() && l->to != s.key())) continue;
                ++expected;
                const auto same = std::ranges::find_if(found, [&](const Link* o) { return o->kind == l->kind && o->from == l->from && o->to == l->to; });
                check(same != found.end() && (*same)->points == l->points, "A road of a place is missing or differs when asked for alone");
            }
            check(expected == int64_t(found.size()), "A place has a road it should not have");
            ++places, roads += expected;
        }
    std::printf("Roads of %lld places asked for alone: %lld, the slowest %.0f ms from nothing\n", (long long)places, (long long)roads, slowest);
    check(places > 10 && roads > places, "Too few places to tell");
}

void determinism() {
    Digest d;
    Generator g(Seed);
    be::det::Rng rng(be::det::child(Seed, 2));
    for (int i = 0; i < 16; ++i) {
        const ChunkTerrain t = g.terrain(randomChunk(rng));
        for (size_t k = 0; k < t.height.size(); ++k) {
            d.add(uint64_t(uint32_t(t.height[k])));
            d.add(uint64_t(t.region[k]));
        }
    }
    for (int64_t z = -6; z <= 6; ++z)
        for (int64_t x = -6; x <= 6; ++x)
            for (const Settlement& s : g.settlements(x * 977, z * 613)) {
                d.add(uint64_t(s.gx));
                d.add(uint64_t(s.gz));
                d.add(uint64_t(s.kind) << 32 | uint32_t(s.radius));
            }
    // Superblocks around the centre of an old city.
    int64_t hashedPlots = 0;
    for (int64_t j = -61; j <= -57; ++j)
        for (int64_t i = -59; i <= -55; ++i)
            for (const Landmark& l : g.superblock(i, j).landmarks) d.add(uint64_t(l.gx) ^ uint64_t(l.gz) << 20 ^ uint64_t(l.kind) << 60);
    for (int64_t j = -61; j <= -57; ++j)
        for (int64_t i = -59; i <= -55; ++i)
            for (const Plot& p : g.superblock(i, j).plots) {
                ++hashedPlots;
                d.add(uint64_t(p.gx) ^ uint64_t(p.building) << 58);
                d.add(uint64_t(p.gz) ^ uint64_t(p.width) << 40 ^ uint64_t(p.frontage) << 60);
                d.add(uint64_t(uint32_t(p.dirX)) << 32 | uint32_t(p.depth));
                d.add(uint64_t(uint32_t(p.partX)) << 32 | uint32_t(p.partZ));
                d.add(p.block);
            }
    for (int64_t z = -1; z <= 1; ++z)
        for (int64_t x = -1; x <= 1; ++x)
            for (const Link* l : g.links(x * 311, z * 173)) {
                const auto add = [&](const LinkPoint& p) {
                    d.add(uint64_t(p.gx) ^ uint64_t(l->kind) << 60);
                    d.add(uint64_t(p.gz) ^ uint64_t(p.flags) << 56);
                    d.add(uint64_t(uint32_t(p.height)));
                };
                for (const LinkPoint& p : l->points) add(p);
                // As laid near its first end, where roads meet.
                for (size_t k = 0; k < std::min<size_t>(l->points.size(), 40); ++k) add(g.laid(*l, k));
            }
    for (const RiverSegment& r : g.rivers(-40, 25, -20, 45)) {
        d.add(uint64_t(r.ax) ^ uint64_t(r.levelA) << 40);
        d.add(uint64_t(r.bz) ^ uint64_t(r.flow) << 40 ^ uint64_t(r.mouth) << 60);
    }
    check(hashedPlots > 1000, "The digest covers too few plots");
    for (int64_t z = -2; z <= 2; ++z)
        for (int64_t x = -2; x <= 2; ++x)
            for (const Settlement& s : g.settlements(x, z))
                if (s.kind == SettlementKind::Village) {
                    const Superblock& v = g.village(s);
                    for (const Plot& p : v.plots) d.add(uint64_t(p.gx) ^ uint64_t(p.gz) << 24 ^ uint64_t(p.width) << 50 ^ uint64_t(p.depth) << 57);
                    for (const Street& t : v.streets) d.add(uint64_t(t.bx) ^ uint64_t(t.bz) << 24 ^ uint64_t(t.width) << 50);
                    for (const Court& c : v.courts) d.add(uint64_t(c.x[2]) ^ uint64_t(c.z[2]) << 24 ^ uint64_t(c.kind) << 50);
                    for (const Pond& c : v.ponds) d.add(uint64_t(c.x[2]) ^ uint64_t(c.z[2]) << 24 ^ uint64_t(uint32_t(c.level)) << 40);
                }
    // Fields, the banks between them and fish ponds.
    for (int64_t z = -60; z < 60; ++z)
        for (int64_t x = -60; x < 60; ++x) {
            const Sample s = g.surface(x * 610, z * 610);
            d.add(uint64_t(s.region) | uint64_t(s.crop) << 8 | uint64_t(g.fieldBank(x * 610, z * 610)) << 16 | uint64_t(uint32_t(s.level)) << 32);
        }
    for (int64_t j = -20; j < 20; ++j)
        for (int64_t i = -20; i < 20; ++i)
            for (const Pond& p : g.ponds(i, j)) d.add(uint64_t(p.x[0]) ^ uint64_t(p.z[2]) << 24 ^ uint64_t(uint32_t(p.level)) << 40);
    check(cityPlots.value != 0 && suburbPlots.value != 0, "The plots of cities and suburbs were not looked at");
    d.add(cityPlots.value), d.add(suburbPlots.value);
    std::printf("Layout digest %016llx\n", (unsigned long long)d.value);
    check(d.value == 0xc2b53e6a986766d3ull, "The layout digest changed: raise GeneratorVersion and update the expected value");
}

void timing() {
    Generator g(Seed);
    const auto start = std::chrono::steady_clock::now();
    constexpr int n = 64;
    for (int i = 0; i < n; ++i) g.terrain({i % 8 + 1000, i / 8 - 300});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("Terrain of one chunk: %.3f ms\n", ms / n);
    // Links need the settlements and routes of a wide area the first time.
    Generator cold(Seed);
    const auto first = std::chrono::steady_clock::now();
    const size_t found = cold.links(ChunkPos{1000, -300}).size();
    const auto second = std::chrono::steady_clock::now();
    cold.links(ChunkPos{1001, -300});
    const auto third = std::chrono::steady_clock::now();
    // Plots in the middle of an old city: the superblocks around it the first time.
    Generator city(Seed);
    const ChunkPos centre{int32_t(be::world::floorDiv(-290500, ChunkSize)), int32_t(be::world::floorDiv(-300400, ChunkSize))};
    const auto p0 = std::chrono::steady_clock::now();
    const size_t plotsFound = city.plots(centre).size();
    const auto p1 = std::chrono::steady_clock::now();
    city.plots({centre.x + 1, centre.z});
    const auto p2 = std::chrono::steady_clock::now();
    std::printf("Plots of a city chunk (%zu): %.1f ms cold, %.2f ms for its neighbour\n", plotsFound,
                std::chrono::duration<double, std::milli>(p1 - p0).count(), std::chrono::duration<double, std::milli>(p2 - p1).count());
    std::printf("Links of a chunk (%zu): %.1f ms cold, %.2f ms for its neighbour\n", found,
                std::chrono::duration<double, std::milli>(second - first).count(), std::chrono::duration<double, std::milli>(third - second).count());
}

} // namespace

// What stands along the streets of a new city, an old one, a town and a village.
void streetscape() {
    Generator g(Seed);
    Streetscape scape(g);
    struct Place { const char* name; std::vector<const Settlement*> at; };
    const Place places[] = {{"new city", placesOf(g, Region::NewCity, SettlementKind::City, 1)}, {"old city", placesOf(g, Region::OldCity, SettlementKind::City, 1)},
                            {"town", placesOf(g, Region::Town, SettlementKind::Town, 1)}, {"village", placesOf(g, Region::Wasteland, SettlementKind::Village, 1)}};
    std::unordered_set<uint64_t> keys;
    int64_t onPlot = 0, onRoad = 0, crowded = 0, blocked = 0, unlinked = 0;
    Digest d;
    for (const Place& place : places) {
        check(!place.at.empty(), "No place to look at");
        const ChunkPos c = WorldPos::at(place.at[0]->gx, place.at[0]->gz).chunk;
        constexpr int32_t Reach = 6; // Chunks either way.
        for (int32_t z = -3; z <= 3; ++z)
            for (int32_t x = -3; x <= 3; ++x) g.plots({c.x + x * 8, c.z + z * 8});
        for (const Link* l : g.linksNear(place.at[0]->gx - 2000, place.at[0]->gz - 2000, place.at[0]->gx + 2000, place.at[0]->gz + 2000)) g.laid(*l, 0);
        const auto start = std::chrono::steady_clock::now();
        scape.fixtures(c);
        const double cold = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::array<int64_t, FixtureKindCount> kinds{};
        std::array<int64_t, BayKindCount> bays{};
        int64_t spans = 0, feeds = 0, houses = 0, fed = 0, taken = 0, wide = 0;
        std::unordered_set<uint64_t> feet, supplied;
        std::vector<Wire> lines;
        std::vector<const Plot*> plots;
        for (int32_t z = -Reach; z <= Reach; ++z)
            for (int32_t x = -Reach; x <= Reach; ++x) {
                const ChunkPos at{c.x + x, c.z + z};
                std::vector<const Plot*> near;
                std::vector<const Street*> streets = g.streets(at);
                for (int32_t k = 0; k < 9; ++k)
                    for (const Plot* p : g.plots({at.x + k % 3 - 1, at.z + k / 3 - 1})) near.push_back(p);
                for (const Plot* p : g.plots(at)) plots.push_back(p);
                for (const Fixture& f : scape.fixtures(at)) {
                    ++kinds[size_t(f.kind)];
                    d.add(uint64_t(f.gx) ^ uint64_t(f.gz) << 24 ^ uint64_t(f.kind) << 58), d.add(f.key);
                    check(f.key != 0 && keys.insert(f.key).second, "Two things along the streets share a key");
                    if (f.kind == FixtureKind::PowerPole) feet.insert(f.key), wide += f.wide;
                    if (f.wide) {
                        Plot stand;
                        stand.gx = f.gx, stand.gz = f.gz, stand.dirX = f.dirX, stand.dirZ = f.dirZ, stand.width = 30, stand.depth = 10;
                        for (const Plot* p : near) onPlot += overlap(*p, stand);
                    }
                    if (f.kind == FixtureKind::GuardRail) continue;
                    // A post of 3 dm, with a metre before the front of a plot.
                    Plot post;
                    post.gx = f.gx, post.gz = f.gz, post.width = post.depth = 3;
                    for (const Plot* p : near) {
                        Plot kept = *p;
                        const int64_t before = f.kind == FixtureKind::BusStop && place.at[0]->kind == SettlementKind::Village ? 2 : 8;
                        kept.gx += p->dirZ * (before / 2) / Unit, kept.gz -= p->dirX * (before / 2) / Unit, kept.depth += int32_t(before);
                        onPlot += overlap(kept, post);
                    }
                    int64_t in = 0;
                    for (const Street* s : streets) in += s->width > PathWidth && offStreet(*s, f.gx, f.gz) < s->width / 2 - (s->kind == StreetKind::Arterial ? 40 : s->width >= 120 ? 25 : s->width >= 80 ? 20 : 8);
                    if (in > 0 && onRoad++ == 0) std::printf("On a carriageway: a %.*s at %lld %lld\n", int(name(f.kind).size()), name(f.kind).data(), (long long)f.gx, (long long)f.gz);
                }
                for (const Wire& w : scape.wires(at)) {
                    lines.push_back(w);
                    d.add(w.pole ^ w.next << 1 ^ w.plot << 2);
                    ++(w.next ? spans : feeds);
                    if (w.plot) supplied.insert(w.plot);
                }
                for (const Bay& b : scape.bays(at)) {
                    ++bays[size_t(b.kind)], taken += b.taken;
                    check(b.key != 0 && keys.insert(b.key).second, "Two parking bays share a key");
                    Plot car;
                    car.gx = b.gx, car.gz = b.gz, car.dirX = b.dirX, car.dirZ = b.dirZ, car.width = b.length, car.depth = b.width;
                    for (const Plot* p : near) crowded += overlap(*p, car);
                    d.add(uint64_t(b.gx) ^ uint64_t(b.gz) << 24 ^ uint64_t(b.taken) << 58);
                    // Only at the kerb does a car stand on a street.
                    if (b.kind == BayKind::Kerb) continue;
                    for (const Street* s : streets) blocked += s->width > PathWidth && offStreet(*s, b.gx, b.gz) < s->width / 2 + 10;
                }
            }
        for (const Wire& w : lines) unlinked += Reach * 640 > std::max(std::abs(w.from.gx - place.at[0]->gx), std::abs(w.from.gz - place.at[0]->gz)) && !feet.contains(w.pole);
        for (const Plot* p : plots)
            if (p->building != BuildingType::None && p->use != LandUse::Green && std::max(std::abs(p->gx - place.at[0]->gx), std::abs(p->gz - place.at[0]->gz)) < (Reach - 1) * 640) ++houses, fed += supplied.contains(p->seed);
        std::printf("Along the streets of a %s, 832 m square:", place.name);
        for (int k = 0; k < FixtureKindCount; ++k) std::printf(" %.*s %lld", int(name(FixtureKind(k)).size()), name(FixtureKind(k)).data(), (long long)kinds[size_t(k)]);
        std::printf(" (%lld poles with room for a transformer)", (long long)wide);
        std::printf("; %lld wires between poles, %lld to houses, %lld of %lld houses on a wire; bays:", (long long)spans, (long long)feeds, (long long)fed, (long long)houses);
        for (int k = 0; k < BayKindCount; ++k) std::printf(" %.*s %lld", int(name(BayKind(k)).size()), name(BayKind(k)).data(), (long long)bays[size_t(k)]);
        std::printf(", %lld taken; first chunk %.1f ms once its streets and roads are there\n", (long long)taken, cold);
        // A chunk asked for alone.
        Generator alone(Seed);
        Streetscape fresh(alone);
        for (const ChunkPos at : {c, ChunkPos{c.x + 3, c.z - 2}})
            check(fresh.fixtures(at) == scape.fixtures(at) && fresh.wires(at) == scape.wires(at) && fresh.bays(at) == scape.bays(at), "The things along a street depend on what was asked before");
        if (place.name != places[0].name) check(fed * 100 >= houses * 90, "Houses in a wired place have no wire");
        check(kinds[0] + kinds[1] > 0 && kinds[size_t(FixtureKind::BusStop)] > 0, "Streets without poles or bus stops");
    }
    std::printf("Of them %lld stand on or right before a plot, %lld on a carriageway; %lld bays on a plot, %lld off the kerb on a street, %lld wires without a pole; digest %016llx\n", (long long)onPlot, (long long)onRoad, (long long)crowded, (long long)blocked, (long long)unlinked, (unsigned long long)d.value);
    check(onPlot == 0 && onRoad == 0 && crowded == 0 && blocked == 0 && unlinked == 0, "Something along the streets stands where it must not");
    check(d.value == 0x3ccceabdb9f80ff6ull, "The digest of what stands along the streets changed: raise StreetscapeVersion and update the expected value");
}

// Places, roads and streets have names of their own, and signs tell the truth.
void names() {
    Generator g(Seed);
    Names words(g);
    Digest d;
    const auto text = [&](const std::string& s) { for (const char c : s) d.add(uint8_t(c)); };
    std::map<std::string, std::vector<const Settlement*>> places;
    std::unordered_map<uint64_t, const Settlement*> byKey;
    std::array<int64_t, 3> kinds{};
    std::array<std::string, 3> some;
    int64_t closest = INT64_MAX;
    for (int64_t z = -20; z <= 20; ++z)
        for (int64_t x = -20; x <= 20; ++x)
            for (const Settlement& s : g.settlements(x, z)) {
                const std::string n = words.settlement(s);
                check(!n.empty() && n == words.settlement(s.key()), "A place is not found by its key");
                for (const Settlement* o : places[n]) closest = std::min(closest, std::max(std::abs(o->gx - s.gx), std::abs(o->gz - s.gz)));
                places[n].push_back(&s), byKey[s.key()] = &s, text(n);
                if (kinds[size_t(s.kind)]++ < 12) some[size_t(s.kind)] += " " + n;
            }
    std::printf("Names of %lld cities, %lld towns and %lld villages over 126 km; the same name comes twice %lld km apart at the closest\n", (long long)kinds[0], (long long)kinds[1],
                (long long)kinds[2], (long long)(closest == INT64_MAX ? 0 : closest / 10000));
    for (const std::string& s : some) std::printf("  %s\n", s.c_str());
    check(closest > 40 * 10000, "Two places near each other share a name");
    // Far out, where the numbers of cells are negative and large.
    for (const int64_t far : {-3'000'000, 3'000'000})
        for (int64_t x = 0; x < 40; ++x)
            for (const Settlement& s : g.settlements(far + x, -far + x)) check(words.settlement(s) == words.settlement(s.key()), "A place far out is not found by its key");

    std::map<std::string, int> numbers;
    std::vector<const Link*> roads;
    for (int64_t z = -5; z <= 5; ++z)
        for (int64_t x = -5; x <= 5; ++x)
            for (const Link* l : g.links(x, z)) {
                const std::string n = words.road(*l);
                check(!n.empty(), "A road without a number");
                if (l->kind != LinkKind::Rail) ++numbers[n], roads.push_back(l);
                text(n);
            }
    int64_t twice = 0;
    for (const auto& [n, count] : numbers) twice += count - 1;
    std::printf("Road numbers: %zu roads over 34 km, %lld share theirs with another\n", roads.size(), (long long)twice);

    // Every sign along them, chunk by chunk.
    std::array<int64_t, SignKindCount> signs{};
    std::unordered_map<uint64_t, std::vector<LinkPoint>> ends;
    int64_t lines = 0, wrong = 0, onRoad = 0, shown = 0;
    std::unordered_set<uint64_t> keys;
    std::unordered_set<uint64_t> chunks;
    const auto start = std::chrono::steady_clock::now();
    for (const Link* l : roads)
        for (size_t i = 0; i < l->points.size(); ++i) {
            const ChunkPos c = WorldPos::at(l->points[i].gx, l->points[i].gz).chunk;
            if (!chunks.insert(cellKey(c.x, c.z)).second) continue;
            for (const RoadSign& s : words.signs(c)) {
                ++signs[size_t(s.kind)];
                check(s.key != 0 && keys.insert(s.key).second, "Two signs share a key");
                check(!s.lines.empty() && !s.lines[0].text.empty(), "An empty sign");
                d.add(uint64_t(s.gx) ^ uint64_t(s.gz) << 24 ^ uint64_t(s.kind) << 58);
                if (s.kind == SignKind::Street) continue;
                if (s.kind == SignKind::Directions && shown < 6) {
                    ++shown;
                    std::printf("  At %lld %lld on %s:", (long long)(s.gx / 10), (long long)(s.gz / 10), s.road.c_str());
                    for (const SignLine& n : s.lines) std::printf(" %s%s %.1f km %s;", n.arrow == Arrow::Left ? "<- " : n.arrow == Arrow::Right ? "-> " : "^ ", n.text.c_str(), n.metres / 1000.0, n.road.c_str());
                    std::printf("\n");
                }
                for (const SignLine& n : s.lines) {
                    ++lines, text(n.text), d.add(uint64_t(n.metres) << 8 | uint64_t(n.arrow));
                    const auto to = byKey.find(n.settlement);
                    if (to == byKey.end() || !n.metres) continue;
                    // Roads end where the streets of a place begin. None is shorter
                    // than the straight line to the nearest of those ends, and few
                    // wind more than three times as far as to the furthest.
                    auto& at = ends[n.settlement];
                    if (at.empty())
                        for (const Link* o : g.linksNear(to->second->gx - 20000, to->second->gz - 20000, to->second->gx + 20000, to->second->gz + 20000)) {
                            if (o->kind == LinkKind::Rail) continue;
                            if (o->from == n.settlement) at.push_back(g.laid(*o, 0));
                            if (o->to == n.settlement) at.push_back(g.laid(*o, o->points.size() - 1));
                        }
                    double nearest = 1e18, furthest = 0;
                    for (const LinkPoint& e : at) {
                        const double off = std::hypot(double(e.gx - s.gx), double(e.gz - s.gz));
                        nearest = std::min(nearest, off), furthest = std::max(furthest, off);
                    }
                    const bool off = at.empty() || n.metres * 10.0 < nearest - 150 || n.metres * 10.0 > 3 * furthest + 5000;
                    if (off && wrong++ < 14)
                        std::printf("  Doubtful: %.*s at %lld %lld on %s, %s by %s %d m, straight %.0f to %.0f m\n", int(name(s.kind).size()), name(s.kind).data(), (long long)(s.gx / 10),
                                    (long long)(s.gz / 10), s.road.c_str(), n.text.c_str(), n.road.c_str(), n.metres, nearest / 10, furthest / 10);
                }
                for (const Link* o : g.linksNear(s.gx - 200, s.gz - 200, s.gx + 200, s.gz + 200))
                    for (size_t k = 0; o->kind != LinkKind::Rail && k + 1 < o->points.size(); ++k) {
                        if (std::abs(o->points[k].gx - s.gx) > 3000 || std::abs(o->points[k].gz - s.gz) > 3000) continue;
                        const LinkPoint a = g.laid(*o, k), b = g.laid(*o, k + 1);
                        Street t;
                        t.ax = a.gx, t.az = a.gz, t.bx = b.gx, t.bz = b.gz;
                        if (!(a.flags & (Streets | Shared | Tunnel)) && offStreet(t, s.gx, s.gz) < LinkWidth[size_t(o->kind)] / 2) {
                            ++onRoad;
                            break;
                        }
                    }
            }
        }
    const double spent = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("Signs in %zu chunks along the roads:", chunks.size());
    for (int k = 0; k < SignKindCount; ++k) std::printf(" %.*s %lld", int(name(SignKind(k)).size()), name(SignKind(k)).data(), (long long)signs[size_t(k)]);
    std::printf("; %lld lines, %lld with a distance that cannot be, %lld posts on a road; %.2f ms a chunk\n", (long long)lines, (long long)wrong, (long long)onRoad, spent / double(chunks.size()));
    check(signs[0] > 0 && signs[1] > 0 && signs[2] > 0, "Roads without signs");
    check(wrong == 0, "A sign gives a distance that cannot be true");
    check(onRoad == 0, "A sign stands on a road");

    // The streets of a town: every stretch has a name, and stretches of one
    // name lie in one line.
    for (const Region region : {Region::NewCity, Region::OldCity, Region::Town}) {
        const auto at = placesOf(g, region, region == Region::Town ? SettlementKind::Town : SettlementKind::City, 1);
        const int64_t ci = be::world::floorDiv(at[0]->gx, SuperblockSize), cj = be::world::floorDiv(at[0]->gz, SuperblockSize);
        std::map<std::string, std::array<int64_t, 4>> extent;
        std::string few;
        int64_t nameless = 0, alleys = 0, count = 0, crooked = 0;
        for (int64_t j = cj - 2; j <= cj + 2; ++j)
            for (int64_t i = ci - 2; i <= ci + 2; ++i) {
                const Superblock& sb = g.superblock(i, j);
                if (sb.settlement != at[0]->key()) continue;
                for (const Street& s : sb.streets) {
                    const std::string n = words.street(s);
                    ++count, text(n);
                    if (n.empty()) ++(s.kind == StreetKind::Alley ? alleys : nameless);
                    if (n.empty() || s.kind == StreetKind::Alley) {
                        if (!n.empty() && few.size() < 260 && count % 37 == 0) few += " " + n;
                        continue;
                    }
                    const auto [it, first] = extent.try_emplace(n, std::array<int64_t, 4>{INT64_MAX, INT64_MIN, INT64_MAX, INT64_MIN});
                    auto& e = it->second;
                    if (first && few.size() < 200) few += " " + n;
                    const int64_t x = (s.ax + s.bx) / 2, z = (s.az + s.bz) / 2;
                    e = {std::min(e[0], x), std::max(e[1], x), std::min(e[2], z), std::max(e[3], z)};
                }
            }
        for (const auto& [n, e] : extent) crooked += std::min(e[1] - e[0], e[3] - e[2]) > 2600 && n.find("江") == std::string::npos && n.find("河") == std::string::npos && n.find("水") == std::string::npos && n.find("堤") == std::string::npos;
        std::printf("Streets of %s: %lld stretches under %zu names, %lld streets and %lld alleys without one, %lld names off a line:%s\n", words.settlement(*at[0]).c_str(), (long long)count, extent.size(),
                    (long long)nameless, (long long)alleys, (long long)crooked, few.c_str());
        check(nameless == 0 && crooked == 0, "Streets of a town are misnamed");
    }
    Generator alone(Seed);
    Names fresh(alone);
    int64_t compared = 0;
    for (size_t n = 0; n < roads.size() && compared < 12; n += roads.size() / 12 + 1) {
        const LinkPoint& p = roads[n]->points[std::min<size_t>(roads[n]->points.size() - 1, 6)];
        const ChunkPos c = WorldPos::at(p.gx, p.gz).chunk;
        check(fresh.signs(c) == words.signs(c), "Signs depend on what was asked before");
        ++compared;
    }
    std::printf("Digest of the names %016llx\n", (unsigned long long)d.value);
    check(d.value == 0xf020f60d1f934236ull, "The digest of the names changed: raise StreetscapeVersion and update the expected value");
}

// Whoever follows one name on the signs of a town, from sign to sign, comes to
// the road that leads there, and the way is as long as they say.
void wayout() {
    Generator g(Seed);
    Names words(g);
    Streetscape scape(g);
    int64_t signs = 0, lines = 0, followed = 0, arrived = 0, left = 0, lost = 0, off = 0, onStreet = 0, onPlot = 0, crowded = 0;
    for (const Region region : {Region::NewCity, Region::OldCity, Region::Town}) {
        const Settlement& town = *placesOf(g, region, region == Region::Town ? SettlementKind::Town : SettlementKind::City, 1).front();
        // With the roads and the streets about at hand, as when a chunk is drawn.
        scape.fixtures(WorldPos::at(town.gx, town.gz).chunk);
        const auto start = std::chrono::steady_clock::now();
        words.signs(WorldPos::at(town.gx, town.gz).chunk);
        const double first = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        const ChunkPos c = WorldPos::at(town.gx, town.gz).chunk;
        constexpr int32_t Around = 22;
        std::vector<RoadSign> all;
        std::vector<Street> streets;
        for (int32_t z = c.z - Around; z <= c.z + Around; ++z)
            for (int32_t x = c.x - Around; x <= c.x + Around; ++x) {
                const ChunkPos at{x, z};
                const std::vector<Fixture> fixtures = scape.fixtures(at);
                for (RoadSign& s : words.signs(at)) {
                    if (s.kind != SignKind::Directions || !s.road.empty()) continue;
                    for (const Street* t : g.streets(at)) onStreet += offStreet(*t, s.gx, s.gz) < t->width / 2 - (t->kind == StreetKind::Arterial ? 40 : t->kind == StreetKind::Local ? 25 : 0);
                    for (const Plot* p : g.plots(at)) {
                        const int64_t dx = s.gx - p->gx, dz = s.gz - p->gz;
                        onPlot += std::abs(dx * p->dirX + dz * p->dirZ) / Unit < p->width / 2 && std::abs(dz * p->dirX - dx * p->dirZ) / Unit < p->depth / 2;
                    }
                    for (const Fixture& f : fixtures) crowded += std::hypot(double(f.gx - s.gx), double(f.gz - s.gz)) < (f.kind == FixtureKind::BusStop ? 25 : 8);
                    all.push_back(std::move(s));
                }
            }
        signs += int64_t(all.size());
        const std::vector<const Link*> roads = g.roadsOf(town);
        int shown = 0;
        for (const RoadSign& s : all) {
            const int64_t hx = -s.dirZ, hz = s.dirX;
            if (shown < 2) {
                ++shown;
                std::printf("  In %s at %lld %lld, heading %lld %lld:", words.settlement(town).c_str(), (long long)(s.gx / 10), (long long)(s.gz / 10), (long long)(hx * 100 / Unit), (long long)(hz * 100 / Unit));
                for (const SignLine& n : s.lines) std::printf(" %s%s %.1f km %s;", n.arrow == Arrow::Left ? "<- " : n.arrow == Arrow::Right ? "-> " : "^ ", n.text.c_str(), n.metres / 1000.0, n.road.c_str());
                std::printf("\n");
            }
            for (const SignLine& n : s.lines) {
                ++lines;
                const int64_t gx = n.arrow == Arrow::Ahead ? hx : n.arrow == Arrow::Left ? -hz : hz, gz = n.arrow == Arrow::Ahead ? hz : n.arrow == Arrow::Left ? hx : -hx;
                // The next sign that names the place, straight on that way.
                const RoadSign* next = nullptr;
                double least = 1e18;
                int64_t further = 0;
                for (const RoadSign& o : all) {
                    const auto line = std::ranges::find(o.lines, n.settlement, &SignLine::settlement);
                    if (&o == &s || line == o.lines.end() || line->metres >= n.metres || (-o.dirZ * gx + o.dirX * gz) / Unit < Unit * 7 / 10) continue;
                    // From the junction ahead, which is some 45 m off. Streets
                    // bend a little at every junction.
                    const int64_t ahead = n.arrow == Arrow::Ahead ? 0 : 450, dx = o.gx - s.gx - hx * ahead / Unit, dz = o.gz - s.gz - hz * ahead / Unit;
                    const int64_t along = (dx * gx + dz * gz) / Unit, across = std::abs(dx * gz - dz * gx) / Unit;
                    if (along < 100 || along > 16000 || across > 400 + along / 2) continue;
                    // Of those the one as far off as the signs say.
                    const double way = double(ahead) + std::hypot(double(dx), double(dz)), wrong = way - double(n.metres - line->metres) * 10;
                    if (std::abs(wrong) - way / 5 < least) least = std::abs(wrong) - way / 5, next = &o, further = int64_t(wrong);
                }
                if (next) {
                    ++followed;
                    if (least > 400 && off++ < 8)
                        std::printf("  Odd at %lld %lld on the way to %s, arrow %d, %d m: the next at %lld %lld is %lld m off\n", (long long)(s.gx / 10), (long long)(s.gz / 10), n.text.c_str(), int(n.arrow),
                                    n.metres, (long long)(next->gx / 10), (long long)(next->gz / 10), (long long)(further / 10));
                    continue;
                }
                // Or the road itself starts there, or the way leads out of what was looked at.
                bool road = false;
                for (const Link* l : roads)
                    for (const bool end : {false, true})
                        if ((end ? l->to : l->from) == town.key() && (end ? l->from : l->to) == n.settlement) {
                            const LinkPoint p = g.laid(*l, end ? l->points.size() - 1 : 0);
                            road = road || std::hypot(double(p.gx - s.gx), double(p.gz - s.gz)) < 9000;
                        }
                const ChunkPos beyond = WorldPos::at(s.gx + gx * 9000 / Unit, s.gz + gz * 9000 / Unit).chunk;
                if (road) ++arrived;
                else if (std::max(std::abs(beyond.x - c.x), std::abs(beyond.z - c.z)) > Around) ++left;
                else if (lost++ < 12) {
                    std::printf("  Lost at %lld %lld on the way to %s, heading %lld %lld, arrow %d, %d m; about there", (long long)(s.gx / 10), (long long)(s.gz / 10), n.text.c_str(), (long long)(hx * 100 / Unit),
                                (long long)(hz * 100 / Unit), int(n.arrow), n.metres);
                    for (const RoadSign& o : all) {
                        const auto line = std::ranges::find(o.lines, n.settlement, &SignLine::settlement);
                        const double d = std::hypot(double(o.gx - s.gx), double(o.gz - s.gz));
                        if (&o != &s && line != o.lines.end() && line->metres < n.metres && d < 8000 && n.metres - line->metres < 900)
                            std::printf(" [%+lld %+lld heading %lld %lld, %d m]", (long long)(o.gx - s.gx) / 10, (long long)(o.gz - s.gz) / 10, (long long)(-o.dirZ * 100 / Unit), (long long)(o.dirX * 100 / Unit), line->metres);
                    }
                    std::printf("\n");
                }
            }
        }
        std::printf("Ways out of %s: %zu signs so far as looked at; the first chunk took %.0f ms once its streets and roads were there\n", words.settlement(town).c_str(), all.size(), first);
        check(!all.empty(), "A town without signs that lead out");
    }
    std::printf("Signs in towns: %lld with %lld lines; %lld lead on to the next, %lld to the road, %lld out of view, %lld nowhere; %lld with a wrong distance; %lld on a carriageway, %lld on a plot, %lld in a pole or a stop\n",
                (long long)signs, (long long)lines, (long long)followed, (long long)arrived, (long long)left, (long long)lost, (long long)off, (long long)onStreet, (long long)onPlot, (long long)crowded);
    check(onStreet == 0 && onPlot == 0, "A sign in a town stands in the way");
    check(lost * 100 <= lines && off * 100 <= lines, "Signs in a town lead nowhere");
}

int main(int argc, char** argv) {
    try {
        check(be::world::generatorVersion() == GeneratorVersion && be::world::streetscapeVersion() == StreetscapeVersion, "Version");
        // One part that fails does not hide what the others find.
        int failed = 0;
        // Names on the command line run only those parts. `determinism` needs
        // the plots `urban` and `suburbs` look at.
        const auto timed = [&](const char* what, void (*run)()) {
            if (argc > 1 && std::none_of(argv + 1, argv + argc, [&](const char* a) { return std::string_view(a) == what; })) return;
            const auto start = std::chrono::steady_clock::now();
            try {
                run();
            } catch (const std::exception& e) {
                std::printf("FAIL %s: %s\n", what, e.what());
                ++failed;
            }
            std::printf("  [%s %.1f s]\n", what, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        };
        timed("stitching", stitching);
        timed("statistics", statistics);
        timed("settlements", settlements);
        timed("rivers", rivers);
        timed("links", links);
        timed("junctions", junctions);
        timed("roads_of", roadsOf);
        timed("rows", rows);
        timed("urban", urban);
        timed("suburbs", suburbs);
        timed("villages", villages);
        timed("streetscape", streetscape);
        timed("names", names);
        timed("wayout", wayout);
        timed("timing", timing);
        timed("determinism", determinism);
        if (failed) return 1;
        std::printf("World stitching, statistics and determinism passed.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
