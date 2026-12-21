#include "Core/Deterministic.hpp"
#include "Modules/World/World.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <stdexcept>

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
    std::printf("Layout digest %016llx\n", (unsigned long long)d.value);
    check(d.value == 0xd43ff1495a7cfa87ull, "The layout digest changed: raise GeneratorVersion and update the expected value");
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
        timing();
        determinism();
        std::printf("World stitching, statistics and determinism passed.\n");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL %s\n", e.what());
        return 1;
    }
}
