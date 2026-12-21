#include "Core/Deterministic.hpp"
#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <stdexcept>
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
    for (int i = 0; i < 300; ++i) {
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
            water += s.height < 0;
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
        check(here.height > 0, "A settlement centre lies in water");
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

void determinism() {
    Digest d;
    Generator g(Seed);
    be::det::Rng rng(be::det::child(Seed, 2));
    for (int i = 0; i < 40; ++i) {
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
    std::printf("Layout digest %016llx\n", (unsigned long long)d.value);
    check(d.value == 0x1f9df450c05426ccull, "The layout digest changed: raise GeneratorVersion and update the expected value");
}

void timing() {
    Generator g(Seed);
    const auto start = std::chrono::steady_clock::now();
    constexpr int n = 64;
    for (int i = 0; i < n; ++i) g.terrain({i % 8 + 1000, i / 8 - 300});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("Terrain of one chunk: %.3f ms\n", ms / n);
}

} // namespace

int main() {
    try {
        check(be::world::generatorVersion() == GeneratorVersion, "Version");
        stitching();
        statistics();
        settlements();
        timing();
        determinism();
        std::printf("World stitching, statistics and determinism passed.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
