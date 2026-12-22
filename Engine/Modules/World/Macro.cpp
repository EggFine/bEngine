#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

namespace be::world {
namespace {

// Branches of the seed tree. Never renumber: every world depends on them.
enum Key : uint64_t { Continent = 1, Urban, Moisture, Age, Jitter, Hills, Ridges, Mountains, Towns, WarpX, WarpZ, Valleys, Gullies };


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
    case Region::Farmland: return fixed(3, 10); // Never a site; listed for completeness.
    }
    return One;
}

} // namespace

int32_t continent(uint64_t seed, int64_t gx, int64_t gz) {
    // Biased towards land: the coast is an edge of the world, not most of it.
    return fractal(det::child(seed, Continent), gx, gz, 48000 * Metre, 3) + fixed(3, 20);
}
int32_t valleyNoise(uint64_t seed, int64_t gx, int64_t gz) { return fractal(det::child(seed, Valleys), gx, gz, 6000 * Metre, 2); }
int32_t mountainMask(uint64_t seed, int64_t gx, int64_t gz) {
    return clampFixed(2 * int64_t(fractal(det::child(seed, Mountains), gx, gz, 20000 * Metre, 2)), 0, One);
}

int64_t baseHeight(uint64_t seed, int64_t gx, int64_t gz) { return int64_t(continent(seed, gx, gz)) * 15000 / One; }

// Valleys: troughs along the zero lines of two noises, broad valleys
// about 6 km apart and gullies about 2 km apart. Water gathers in the gullies,
// the gullies run into the valleys, and the streams form trees instead
// of running side by side down a smooth slope. Shallower in towns.
int64_t valleyHeight(uint64_t seed, int64_t gx, int64_t gz, int32_t rugged, int32_t& valley) {
    const int64_t broad = valleyNoise(seed, gx, gz);
    const int64_t narrow = valueNoise(det::child(seed, Gullies), gx, gz, 2000 * Metre);
    // Troughs are rounded (the square of the noise), so their floors are
    // smooth at the scale of the river lattice. Gullies fade out near the
    // floor of a valley, so the floor runs on without steps that would dam
    // its river.
    const int64_t wide = (broad * broad) >> 16, small = (narrow * narrow) >> 16;
    valley = int32_t(wide);
    const int64_t fade = wide * 6 < One ? wide * 6 : One;
    const int64_t valleys = (wide * 4000 + (small * fade >> 16) * 1500) / One;
    return valleys * (fixed(7, 20) + (int64_t(rugged) * 13 / 20)) >> 16;
}

// A range stands on a broad uplift, which the rivers follow too, so its
// valleys reach down to them.
static int64_t upliftOf(int64_t mask) { return mask * 25000 / One; }

int64_t hillHeight(uint64_t seed, int64_t gx, int64_t gz, int64_t mask) {
    // Mostly above the level the rivers run at.
    const int64_t hills = 2000 + int64_t(fractal(det::child(seed, Hills), gx, gz, 2000 * Metre, 4)) * 4000 / One;
    const int64_t crest = fractal(det::child(seed, Ridges), gx, gz, 6000 * Metre, 3);
    const int64_t ridge = One - (crest < 0 ? -crest : crest); // Sharp crests where the noise crosses zero.
    const int64_t peaks = ((ridge * ridge) >> 16) * mask >> 16;
    return hills + upliftOf(mask) + peaks * 45000 / One;
}

std::string_view name(Region r) {
    constexpr std::string_view names[RegionCount] = {"sea", "new_city", "old_city", "town", "suburb", "wasteland", "jungle", "farmland"};
    return names[size_t(r)];
}

Region Generator::countryside(int64_t gx, int64_t gz) {
    return fractal(det::child(seed_, Moisture), gx, gz, 9000 * Metre, 2) > -fixed(1, 10) ? Region::Jungle : Region::Wasteland;
}

// The centre of the city a city cell belongs to: climb to the neighbour that
// outranks this cell until none does, as `settlements` decides centres.
const Generator::CityCentre& Generator::cityCentre(int64_t cx, int64_t cz) {
    const uint64_t key = cellKey(cx, cz);
    if (const auto it = centres_.find(key); it != centres_.end()) return it->second;
    const auto city = [](Region r) { return r == Region::NewCity || r == Region::OldCity; };
    const auto ranks = [](const Site& a, int64_t ax, int64_t az, const Site& b, int64_t bx, int64_t bz) {
        if (a.urban != b.urban) return a.urban > b.urban;
        return az != bz ? az < bz : ax < bx;
    };
    for (int step = 0; step < 8; ++step) {
        int64_t nx = cx, nz = cz;
        for (int64_t dz = -1; dz <= 1; ++dz)
            for (int64_t dx = -1; dx <= 1; ++dx) {
                if ((!dx && !dz) || !city(site(cx + dx, cz + dz).region)) continue;
                if (ranks(site(cx + dx, cz + dz), cx + dx, cz + dz, site(nx, nz), nx, nz)) nx = cx + dx, nz = cz + dz;
            }
        if (nx == cx && nz == cz) break;
        cx = nx, cz = nz;
    }
    int around = 0;
    for (int64_t dz = -1; dz <= 1; ++dz)
        for (int64_t dx = -1; dx <= 1; ++dx) around += (dx || dz) && city(site(cx + dx, cz + dz).region);
    return centres_.emplace(key, CityCentre{cx, cz, int32_t((1500 + 350 * around) * Metre)}).first->second;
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
    else s.region = countryside(s.gx, s.gz);
    return sites_.emplace(key, s).first->second;
}

// Row by row from the south-west, two cells to every side.
const std::array<const Site*, 25>& Generator::sitesAround(int64_t cx, int64_t cz) {
    auto& slot = sitesAround_[size_t(floorMod(cx, 4) * 4 + floorMod(cz, 4))];
    if (slot.x != cx || slot.z != cz) {
        std::array<const Site*, 25> all;
        for (int64_t k = 0; k < 25; ++k) all[size_t(k)] = &site(cx + k % 5 - 2, cz + k / 5 - 2);
        slot.set(cx, cz, all);
    }
    return slot.all;
}

Generator::Lie Generator::lie(int64_t gx, int64_t gz) {
    // Regions are looked up at a displaced point, so their borders wander like
    // real ones instead of running straight between sites.
    constexpr int64_t warp = 1100 * Metre;
    const int64_t wx = gx + int64_t(fractal(det::child(seed_, WarpX), gx, gz, 4000 * Metre, 3)) * warp / One;
    const int64_t wz = gz + int64_t(fractal(det::child(seed_, WarpZ), gx, gz, 4000 * Metre, 3)) * warp / One;
    const int64_t cx = floorDiv(wx, RegionCell), cz = floorDiv(wz, RegionCell);
    // Sites keep a fifth of a cell from its border, so the nearest site and
    // every boundary that matters lie within two cells.
    const auto& near = sitesAround(cx, cz);
    constexpr int count = 25;
    int64_t dist[count];
    int best = 0;
    for (int k = 0; k < count; ++k) {
        const int64_t ex = near[size_t(k)]->gx - wx, ez = near[size_t(k)]->gz - wz;
        dist[k] = ex * ex + ez * ez;
        if (dist[k] < dist[best]) best = k;
    }
    // Half the difference of the distances to the own and another site, close
    // to the distance to their boundary and, unlike that distance, the same
    // seen from either side of a third boundary. Ruggedness is a weighted mean over
    // every boundary closer than `blend`, with the own region weighted as a
    // boundary at zero distance. Each weight falls to zero at `blend` and the
    // two sides of a boundary weigh the same on it, so the ground has no step
    // anywhere, even where three regions meet.
    constexpr int64_t blend = 400 * Metre;
    const Site& own = *near[size_t(best)];
    const int64_t ownDistance = int64_t(isqrt(uint64_t(dist[best])));
    // Sites from here on lie behind boundaries that are too far off to count.
    const int64_t far = (ownDistance + 2 * blend) * (ownDistance + 2 * blend);
    int64_t next = INT64_MAX;
    int64_t weights = blend, sum = blend * ruggedness(own.region);
    for (int i = 0; i < count; ++i) {
        if (i == best) continue;
        next = std::min(next, dist[i]);
        if (dist[i] >= far) continue;
        const int64_t e = (int64_t(isqrt(uint64_t(dist[i]))) - ownDistance) / 2;
        weights += blend - e;
        sum += (blend - e) * ruggedness(near[size_t(i)]->region);
    }
    return {&own, cx + best % 5 - 2, cz + best / 5 - 2, int32_t(sum / weights), (int64_t(isqrt(uint64_t(next))) - ownDistance) / 2};
}

// Water follows the broad uplift of a range, not its ridges: the hollows
// between ridges would each hold a lake. Rivers cut gorges through.
int32_t Generator::drain(int64_t gx, int64_t gz) {
    const int32_t rugged = lie(gx, gz).rugged;
    int32_t valley;
    const int64_t broad = baseHeight(seed_, gx, gz) + valleyHeight(seed_, gx, gz, rugged, valley);
    return int32_t(broad + (upliftOf(mountainMask(seed_, gx, gz)) * rugged >> 16));
}

Sample Generator::relief(int64_t gx, int64_t gz) {
    const Lie at = lie(gx, gz);
    const Site& own = *at.site;
    Sample out;
    out.region = out.cell = own.region;
    out.cellX = at.cellX, out.cellZ = at.cellZ;
    // A city or town cell only says a settlement is there. This is the land
    // the town may claim; `urbanAt` decides what is built up.
    if (own.region == Region::Town || own.region == Region::NewCity || own.region == Region::OldCity) {
        const auto from = [&](const Site& c) { return int64_t(isqrt(uint64_t((gx - c.gx) * (gx - c.gx) + (gz - c.gz) * (gz - c.gz)))); };
        if (own.region == Region::Town) {
            if (from(own) > townRadius(seed_, out.cellX, out.cellZ) * 2) out.region = countryside(gx, gz);
        } else {
            const CityCentre& c = cityCentre(out.cellX, out.cellZ);
            const int64_t d = from(site(c.cellX, c.cellZ));
            if (d > 2 * c.radius) out.region = countryside(gx, gz);
            else if (d * 5 > 7 * c.radius) out.region = Region::Suburb;
        }
    }
    out.rugged = at.rugged;
    out.edge = at.edge;
    const int64_t mask = mountainMask(seed_, gx, gz);
    const int64_t broad = baseHeight(seed_, gx, gz) + valleyHeight(seed_, gx, gz, at.rugged, out.valley);
    out.height = int32_t(broad + (hillHeight(seed_, gx, gz, mask) * at.rugged >> 16));
    out.drain = int32_t(broad + (upliftOf(mask) * at.rugged >> 16)); // As `drain` has it.
    // Ground above the sea in a sea cell is a beach or an island, not a town.
    if (out.region == Region::Sea && out.height >= 0) out.region = Region::Wasteland;
    out.water = out.still = out.height < 0;
    return out;
}

ChunkTerrain Generator::terrain(ChunkPos c) {
    ChunkTerrain t;
    t.pos = c;
    const int64_t ox = int64_t(c.x) * ChunkSize, oz = int64_t(c.z) * ChunkSize;
    for (int z = 0; z < ChunkSamples; ++z)
        for (int x = 0; x < ChunkSamples; ++x) {
            const Sample s = surface(ox + x * SampleSpacing, oz + z * SampleSpacing);
            t.height[size_t(z * ChunkSamples + x)] = s.height;
            t.region[size_t(z * ChunkSamples + x)] = s.region;
        }
    return t;
}

} // namespace be::world
