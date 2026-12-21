#include "Core/Deterministic.hpp"
#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <unordered_map>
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
    int64_t water = 0, total = 0, steepest = 0, urbanSteepest = 0;
    constexpr int64_t step = 2000, half = 240;
    for (int64_t z = -half; z < half; ++z)
        for (int64_t x = -half; x < half; ++x) {
            const Sample s = g.sample(x * step, z * step);
            ++count[size_t(s.region)];
            water += s.water;
            ++total;
            const Sample e = g.sample(x * step + 40, z * step);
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

void links() {
    Generator g(Seed);
    // Every link owned by a 21 by 21 cell window, about 65 km on a side.
    constexpr int64_t cells = 10;
    std::array<int64_t, LinkKindCount> count{}, metres{};
    int64_t bridges = 0, tunnels = 0, steepest = 0;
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
                for (size_t i = 0; i + 1 < l->points.size(); ++i) {
                    const LinkPoint &a = l->points[i], &b = l->points[i + 1];
                    const int64_t run = length(a, b);
                    metres[size_t(l->kind)] += run;
                    bridges += (a.flags & Bridge) && !(i && (l->points[i - 1].flags & Bridge));
                    tunnels += (a.flags & Tunnel) && !(i && (l->points[i - 1].flags & Tunnel));
                    // Grade in parts per thousand, centimetres over centimetres.
                    const int64_t rise = std::abs(int64_t(b.height) - a.height);
                    check(rise * 1000 <= int64_t(MaxGrade[int(l->kind)]) * run * 10 + 1000, "A link is steeper than its grade limit");
                    if (run > 0 && rise * 1000 / (run * 10) > steepest) steepest = rise * 1000 / (run * 10);
                    // Water anywhere along a stretch makes it a bridge.
                    if (!(a.flags & Bridge))
                        for (int64_t t = 0; t <= run; t += 100)
                            check(g.sample(a.gx + (b.gx - a.gx) * t / std::max<int64_t>(run, 1), a.gz + (b.gz - a.gz) * t / std::max<int64_t>(run, 1)).water == false,
                                  "A link crosses water without a bridge");
                }
            }
        }
    const uint64_t root = roads.find(inner.front());
    int64_t apart = 0;
    for (uint64_t k : inner) apart += roads.find(k) != root;
    std::printf("Links over 65 km: %lld highways, %lld rural roads, %lld railways; %lld bridges, %lld tunnels, steepest %lld per mille\n",
                (long long)count[0], (long long)count[1], (long long)count[2], (long long)bridges, (long long)tunnels, (long long)steepest);
    const double area = double(2 * cells + 1) * double(2 * cells + 1) * 3.072 * 3.072;
    std::printf("Road density %.3f km/km2 (highways %.3f), rail %.3f km/km2; %lld of %zu inner settlements off the main road network\n",
                double(metres[0] + metres[1]) / 1e4 / area, double(metres[0]) / 1e4 / area, double(metres[2]) / 1e4 / area,
                (long long)apart, inner.size());
    check(apart == 0, "Settlements are not all connected by road");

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
                check(s.water, "The centre of a river is dry");
                check(s.height <= s.level, "A river bed lies above its water");
                const int32_t own = r.levelA + int32_t(int64_t(r.levelB - r.levelA) * (i * run + t) / (4 * std::max<int64_t>(run, 1)));
                check(own <= last, "A river surface rises downstream");
                last = own;
            }
        }
    }
    const double area = double(2 * half + 1) * double(2 * half + 1) * 1.024 * 1.024;
    std::printf("Rivers over 66 km: %zu segments, %.3f km/km2, largest flow %lld; ends: %lld into the sea, %lld into lakes, %lld soak away\n",
                all.size(), double(metres) / 1e4 / area, (long long)biggest, (long long)mouths[1], (long long)mouths[2], (long long)mouths[3]);
    check(mouths[1] + mouths[2] > 0, "No river reaches the sea or a lake");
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
    for (int64_t z = -1; z <= 1; ++z)
        for (int64_t x = -1; x <= 1; ++x)
            for (const Link* l : g.links(x * 311, z * 173))
                for (const LinkPoint& p : l->points) {
                    d.add(uint64_t(p.gx) ^ uint64_t(l->kind) << 60);
                    d.add(uint64_t(p.gz) ^ uint64_t(p.flags) << 56);
                    d.add(uint64_t(uint32_t(p.height)));
                }
    for (const RiverSegment& r : g.rivers(-40, 25, -20, 45)) {
        d.add(uint64_t(r.ax) ^ uint64_t(r.levelA) << 40);
        d.add(uint64_t(r.bz) ^ uint64_t(r.flow) << 40 ^ uint64_t(r.mouth) << 60);
    }
    std::printf("Layout digest %016llx\n", (unsigned long long)d.value);
    check(d.value == 0x5a35c245f6b1972cull, "The layout digest changed: raise GeneratorVersion and update the expected value");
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
    std::printf("Links of a chunk (%zu): %.1f ms cold, %.2f ms for its neighbour\n", found,
                std::chrono::duration<double, std::milli>(second - first).count(), std::chrono::duration<double, std::milli>(third - second).count());
}

} // namespace

int main() {
    try {
        check(be::world::generatorVersion() == GeneratorVersion, "Version");
        const auto timed = [](const char* what, void (*run)()) {
            const auto start = std::chrono::steady_clock::now();
            run();
            std::printf("  [%s %.1f s]\n", what, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        };
        timed("stitching", stitching);
        timed("statistics", statistics);
        timed("settlements", settlements);
        timed("rivers", rivers);
        timed("links", links);
        timed("timing", timing);
        timed("determinism", determinism);
        std::printf("World stitching, statistics and determinism passed.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
