#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

namespace be::world {
namespace {

// Branches of the seed tree. Never renumber: every world depends on them.
enum Key : uint64_t { Continent = 1, Urban, Moisture, Age, Jitter, Hills, Ridges, Mountains, Towns, WarpX, WarpZ };

constexpr int64_t Metre = Decimetres;
constexpr int32_t fixed(int numerator, int denominator) { return int32_t(int64_t(One) * numerator / denominator); }

// How much of the hills and mountains each region keeps. Built-up land is
// close to flat because people level it before they build.
constexpr int32_t ruggedness(Region r) {
    switch (r) {
    case Region::Sea: return fixed(1, 2);
    case Region::NewCity: return fixed(1, 50);
    case Region::OldCity: return fixed(1, 25);
    case Region::Town: return fixed(1, 4);
    case Region::Suburb: return fixed(3, 20);
    case Region::Wasteland: return fixed(7, 10);
    case Region::Jungle: return One;
    }
    return One;
}

constexpr uint64_t cellKey(int64_t x, int64_t z) { return (uint64_t(uint32_t(x)) << 32) | uint32_t(z); }

uint64_t isqrt(uint64_t v) {
    uint64_t r = 0, bit = uint64_t(1) << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}

int32_t continent(uint64_t seed, int64_t gx, int64_t gz) {
    // Biased towards land: the coast is an edge of the world, not most of it.
    return fractal(det::child(seed, Continent), gx, gz, 48000 * Metre, 3) + fixed(3, 20);
}
int32_t mountainMask(uint64_t seed, int64_t gx, int64_t gz) {
    return clampFixed(2 * int64_t(fractal(det::child(seed, Mountains), gx, gz, 20000 * Metre, 2)), 0, One);
}

} // namespace

std::string_view name(Region r) {
    constexpr std::string_view names[RegionCount] = {"sea", "new_city", "old_city", "town", "suburb", "wasteland", "jungle"};
    return names[size_t(r)];
}

const Site& Generator::site(int64_t cx, int64_t cz) {
    const uint64_t key = cellKey(cx, cz);
    if (const auto it = sites_.find(key); it != sites_.end()) return it->second;
    det::Rng rng(det::child(det::child(seed_, Jitter), cx, cz));
    // Sites stay in the middle of their cells so regions keep a similar size.
    constexpr int64_t margin = RegionCell / 5, spread = RegionCell * 3 / 5;
    Site s;
    s.gx = cx * RegionCell + margin + rng.below(uint32_t(spread));
    s.gz = cz * RegionCell + margin + rng.below(uint32_t(spread));
    const int32_t mask = mountainMask(seed_, s.gx, s.gz);
    s.urban = fractal(det::child(seed_, Urban), s.gx, s.gz, 14000 * Metre, 2) - mask / 2;
    if (continent(seed_, s.gx, s.gz) < 0) s.region = Region::Sea;
    else if (s.urban > fixed(11, 50))
        s.region = fractal(det::child(seed_, Age), s.gx, s.gz, 15000 * Metre, 1) > 0 ? Region::OldCity : Region::NewCity;
    else if (s.urban > fixed(2, 25)) s.region = Region::Suburb;
    else if (mask < One / 2 && rng.chance(1, 6)) s.region = Region::Town;
    else s.region = fractal(det::child(seed_, Moisture), s.gx, s.gz, 9000 * Metre, 2) > -fixed(1, 10) ? Region::Jungle : Region::Wasteland;
    return sites_.emplace(key, s).first->second;
}

Sample Generator::sample(int64_t gx, int64_t gz) {
    // Regions are looked up at a displaced point, so their borders wander like
    // real ones instead of running straight between sites.
    constexpr int64_t warp = 700 * Metre;
    const int64_t wx = gx + int64_t(fractal(det::child(seed_, WarpX), gx, gz, 4000 * Metre, 3)) * warp / One;
    const int64_t wz = gz + int64_t(fractal(det::child(seed_, WarpZ), gx, gz, 4000 * Metre, 3)) * warp / One;
    const int64_t cx = floorDiv(wx, RegionCell), cz = floorDiv(wz, RegionCell);
    // Sites keep a fifth of a cell from its border, so the nearest site and
    // every boundary that matters lie within two cells.
    const Site* near[25];
    int64_t dist[25];
    int count = 0, best = 0;
    for (int64_t dz = -2; dz <= 2; ++dz)
        for (int64_t dx = -2; dx <= 2; ++dx) {
            const Site& s = site(cx + dx, cz + dz);
            const int64_t ex = s.gx - wx, ez = s.gz - wz;
            near[count] = &s;
            dist[count] = ex * ex + ez * ez;
            if (dist[count] < dist[best]) best = count;
            ++count;
        }
    // Half the difference of the distances to the own and another site, close
    // to the distance to their boundary and, unlike that distance, the same
    // seen from either side of a third boundary. Ruggedness is a weighted mean over
    // every boundary closer than `blend`, with the own region weighted as a
    // boundary at zero distance. Each weight falls to zero at `blend` and the
    // two sides of a boundary weigh the same on it, so the ground has no step
    // anywhere, even where three regions meet.
    constexpr int64_t blend = 400 * Metre;
    const Site& own = *near[best];
    const int64_t ownDistance = int64_t(isqrt(uint64_t(dist[best])));
    int64_t edge = INT64_MAX;
    int64_t weights = blend, sum = blend * ruggedness(own.region);
    for (int i = 0; i < count; ++i) {
        if (i == best) continue;
        const int64_t e = (int64_t(isqrt(uint64_t(dist[i]))) - ownDistance) / 2;
        if (e < edge) edge = e;
        if (e < blend) {
            weights += blend - e;
            sum += (blend - e) * ruggedness(near[i]->region);
        }
    }
    const int32_t rugged = int32_t(sum / weights);

    const int64_t base = int64_t(continent(seed_, gx, gz)) * 15000 / One;
    const int64_t hills = int64_t(fractal(det::child(seed_, Hills), gx, gz, 2000 * Metre, 4)) * 4000 / One;
    const int64_t crest = fractal(det::child(seed_, Ridges), gx, gz, 6000 * Metre, 3);
    const int64_t ridge = One - (crest < 0 ? -crest : crest); // Sharp crests where the noise crosses zero.
    const int64_t peaks = ((ridge * ridge) >> 16) * mountainMask(seed_, gx, gz) >> 16;
    const int64_t mountains = peaks * 60000 / One;

    Sample out;
    out.region = own.region;
    out.rugged = rugged;
    out.edge = edge;
    out.height = int32_t(base + ((hills + mountains) * rugged >> 16));
    // Ground above the sea in a sea cell is a beach or an island, not a town.
    if (out.region == Region::Sea && out.height >= 0) out.region = Region::Wasteland;
    return out;
}

ChunkTerrain Generator::terrain(ChunkPos c) {
    ChunkTerrain t;
    t.pos = c;
    const int64_t ox = int64_t(c.x) * ChunkSize, oz = int64_t(c.z) * ChunkSize;
    for (int z = 0; z < ChunkSamples; ++z)
        for (int x = 0; x < ChunkSamples; ++x) {
            const Sample s = sample(ox + x * SampleSpacing, oz + z * SampleSpacing);
            t.height[size_t(z * ChunkSamples + x)] = s.height;
            t.region[size_t(z * ChunkSamples + x)] = s.region;
        }
    return t;
}

} // namespace be::world
