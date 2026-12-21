#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

namespace be::world {
namespace {

enum Key : uint64_t { Villages = 101 };

constexpr bool city(Region r) { return r == Region::NewCity || r == Region::OldCity; }
constexpr bool rural(Region r) { return r == Region::Wasteland || r == Region::Jungle; }

// Ties go to the cell further south-west, so exactly one site of a cluster wins.
bool outranks(const Site& a, int64_t ax, int64_t az, const Site& b, int64_t bx, int64_t bz) {
    if (a.urban != b.urban) return a.urban > b.urban;
    return az != bz ? az < bz : ax < bx;
}

} // namespace

// The dry point nearest to a site, searched on rings 150 m apart: a river
// through the middle of a town moves its centre to one bank.
static bool dry(Generator& g, int64_t& x, int64_t& z) {
    constexpr int dxs[8] = {1, 1, 0, -1, -1, -1, 0, 1}, dzs[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    const Sample here = g.sample(x, z);
    if (!here.water) return true;
    // Only within the same region: a town that would have to move out of
    // its own area stands under water and is not built.
    for (int64_t ring = 1; ring <= 8; ++ring)
        for (int k = 0; k < 8; ++k) {
            const int64_t cx = x + dxs[k] * ring * 150 * Metre, cz = z + dzs[k] * ring * 150 * Metre;
            const Sample s = g.sample(cx, cz);
            if (!s.water && s.region == here.region) {
                x = cx, z = cz;
                return true;
            }
        }
    return false;
}

int32_t townRadius(uint64_t seed, int64_t cx, int64_t cz) {
    return int32_t(det::Rng(det::child(det::child(seed, Villages), cx, cz)).range(450, 800) * Metre);
}

const std::vector<Settlement>& Generator::settlements(int64_t cx, int64_t cz) {
    const uint64_t key = cellKey(cx, cz);
    if (const auto it = settlements_.find(key); it != settlements_.end()) return it->second;
    std::vector<Settlement> out;
    const Site own = site(cx, cz);
    if (city(own.region)) {
        // A run of city cells is one city: its centre is the most built-up
        // site, and its size grows with the city cells around that centre.
        bool centre = true;
        int around = 0;
        for (int64_t dz = -1; dz <= 1; ++dz)
            for (int64_t dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const Site& other = site(cx + dx, cz + dz);
                if (!city(other.region)) continue;
                ++around;
                if (outranks(other, cx + dx, cz + dz, own, cx, cz)) centre = false;
            }
        int64_t x = own.gx, z = own.gz;
        if (centre && dry(*this, x, z)) out.push_back({x, z, SettlementKind::City, int32_t((1500 + 350 * around) * Metre), 0, cx, cz});
    } else if (own.region == Region::Town) {
        int64_t x = own.gx, z = own.gz;
        if (dry(*this, x, z)) out.push_back({x, z, SettlementKind::Town, townRadius(seed_, cx, cz), 0, cx, cz});
    }
    if (rural(own.region)) {
        // Villages keep a seventh of a cell from its border, so two villages of
        // neighbouring cells stay apart too.
        det::Rng rng(det::child(det::child(seed_, Villages + 1), cx, cz));
        const int tries = own.region == Region::Jungle ? 2 : 3;
        constexpr int64_t margin = RegionCell / 7, spread = RegionCell - 2 * margin;
        for (int i = 0; i < tries; ++i) {
            const int64_t x = cx * RegionCell + margin + rng.below(uint32_t(spread));
            const int64_t z = cz * RegionCell + margin + rng.below(uint32_t(spread));
            const int32_t radius = int32_t(rng.range(120, 260) * Metre);
            const Sample s = sample(x, z);
            if (!rural(s.region) || s.water || s.height < 200 || s.height > 35000 || s.edge < radius) continue;
            // People settle on gentle ground: at most an 8 % rise over 50 m.
            const Sample e = sample(x + 50 * Metre, z), n = sample(x, z + 50 * Metre);
            const int32_t de = e.height - s.height, dn = n.height - s.height;
            if (de > 400 || de < -400 || dn > 400 || dn < -400) continue;
            bool clear = true;
            for (const Settlement& v : out) {
                const int64_t ex = v.gx - x, ez = v.gz - z;
                if (ex * ex + ez * ez < (1200 * Metre) * (1200 * Metre)) clear = false;
            }
            if (clear) out.push_back({x, z, SettlementKind::Village, radius, uint32_t(out.size()), cx, cz});
        }
    }
    return settlements_.emplace(key, std::move(out)).first->second;
}

} // namespace be::world
