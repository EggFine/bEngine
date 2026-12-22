#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>

namespace be::world {
namespace {

enum Key : uint64_t { Reach = 401, Patches, CrossBanks, Shift, Ponds };

// How far fields reach from the centre of a town and of a village over flat
// valley floor, where nothing else adds to them.
constexpr int64_t TownFields = 2900 * Metre, VillageFields = 2300 * Metre;

} // namespace

std::string_view name(Crop c) {
    constexpr std::string_view names[CropCount] = {"none", "paddy", "field", "fish_pond", "orchard"};
    return names[size_t(c)];
}

Sample Generator::surface(int64_t gx, int64_t gz) {
    Sample s = sample(gx, gz);
    size_t block;
    if (const District* d = blockAt(gx, gz, block)) {
        s.region = d->regions[block];
        return s;
    }
    // Between a town and its water lies a green, not fields.
    const int64_t i = floorDiv(gx, SuperblockSize), j = floorDiv(gz, SuperblockSize);
    if (const District& d = district(i, j); !s.water && d.built && !shoreSquare(i, j).empty()) {
        const bool beside = std::ranges::any_of(d.blocks, [&](const Block& b) {
            constexpr int64_t near = 120 * Metre;
            return std::ranges::min(b.x) - near < gx && std::ranges::max(b.x) + near > gx && std::ranges::min(b.z) - near < gz && std::ranges::max(b.z) + near > gz;
        });
        if (beside) {
            s.region = Region::Wasteland;
            return s;
        }
    }
    if (const Pond* p = s.water ? nullptr : pondAt(gx, gz)) {
        s.region = Region::Farmland, s.crop = Crop::FishPond, s.water = s.still = true, s.level = p->level;
        return s;
    }
    // Town and city land that is not built up is country.
    if (s.region == Region::NewCity || s.region == Region::OldCity || s.region == Region::Town || s.region == Region::Suburb) s.region = countryside(gx, gz);
    int32_t here;
    if (!farmed(s, gx, gz, here)) return s;
    s.region = Region::Farmland;
    // One crop over whole stretches of land: rice on the valley floors, dry
    // fields at the foot of the slopes, fruit trees above. A slow noise moves
    // the lines between them.
    const int32_t rise = slope(gx, gz, here, 80 * Metre) / 4; // Over a stretch long enough that whole centimetres leave no speckles.
    const int64_t high = clampFixed((int64_t(s.height) - 4000) * One / 14000, 0, One / 2);
    const int64_t lie = int64_t(s.valley) * 2 + high + int64_t(rise) * One / 400 + int64_t(fractal(det::child(seed_, Patches), gx, gz, 900 * Metre, 2)) * 2 / 5;
    s.crop = lie < One * 9 / 20 ? Crop::Paddy : lie < One * 19 / 20 ? Crop::Field : Crop::Orchard;
    return s;
}

// The pond over a point: one between the fields or that of a village.
const Pond* Generator::pondAt(int64_t gx, int64_t gz) {
    const auto among = [&](const std::vector<Pond>& ponds) -> const Pond* {
        for (const Pond& p : ponds) {
            bool in = true;
            for (size_t e = 0; e < 4 && in; ++e) {
                const size_t n = (e + 1) % 4;
                in = (p.x[n] - p.x[e]) * (gz - p.z[e]) - (p.z[n] - p.z[e]) * (gx - p.x[e]) >= 0;
            }
            if (in) return &p;
        }
        return nullptr;
    };
    if (const Pond* p = among(ponds(floorDiv(gx, SuperblockSize), floorDiv(gz, SuperblockSize)))) return p;
    const int64_t cx = floorDiv(gx, RegionCell), cz = floorDiv(gz, RegionCell);
    for (int64_t z = cz - 1; z <= cz + 1; ++z)
        for (int64_t x = cx - 1; x <= cx + 1; ++x)
            for (const Settlement& v : settlements(x, z)) {
                const int64_t reach = v.radius + VillageReach;
                if (v.kind != SettlementKind::Village || std::abs(v.gx - gx) > reach || std::abs(v.gz - gz) > reach) continue;
                if (const Pond* p = among(villageCore(v).ponds)) return p;
            }
    return nullptr;
}

// Centimetres the ground rises over a distance, rivers left out. `here` is
// the height of the point itself.
int32_t Generator::slope(int64_t gx, int64_t gz, int32_t here, int64_t over) {
    return std::max(std::abs(relief(gx + over, gz).height - here), std::abs(relief(gx, gz + over).height - here));
}

bool Generator::farmed(const Sample& s, int64_t gx, int64_t gz, int32_t& here) {
    if (s.water || (s.region != Region::Wasteland && s.region != Region::Jungle) || s.height < 100 || s.height > 35000) return false;
    // Every settlement adds its share, which falls with distance: slowly
    // along a valley floor, faster up the land between. Where the shares of
    // neighbours meet they add up, so their fields grow together. The plains
    // around a city are farmed as they are, less towards the edge of its cell
    // so that no field ends on that line.
    const bool plain = s.cell == Region::NewCity || s.cell == Region::OldCity || s.cell == Region::Suburb;
    int64_t share = plain ? std::min<int64_t>(s.edge, 800 * Metre) * One / (800 * Metre) / 2 : 0;
    share += int64_t(fractal(det::child(seed_, Reach), gx, gz, 1500 * Metre, 2)) / 5;
    const int64_t effort = One + int64_t(s.valley) * 3 / 2;
    const int64_t cx = floorDiv(gx, RegionCell), cz = floorDiv(gz, RegionCell);
    for (int64_t z = cz - 1; z <= cz + 1; ++z)
        for (int64_t x = cx - 1; x <= cx + 1; ++x)
            for (const Settlement& t : settlements(x, z)) {
                if (t.kind == SettlementKind::City) continue;
                const int64_t dx = t.gx - gx, dz = t.gz - gz;
                const int64_t reach = t.kind == SettlementKind::Town ? TownFields : VillageFields;
                if (std::abs(dx) >= reach || std::abs(dz) >= reach) continue;
                const int64_t d = int64_t(isqrt(uint64_t(dx * dx + dz * dz))) * effort / One;
                if (d < reach) share += One - d * One / reach;
            }
    // Up in the hills only the land right round a village is worth it. Fields
    // need less than 12 %.
    if (share <= (s.height > 15000 ? One * 7 / 10 : One * 2 / 5)) return false;
    here = relief(gx, gz).height;
    return slope(gx, gz, here, 20 * Metre) <= 240;
}

bool Generator::fieldBank(int64_t gx, int64_t gz) {
    // Strips between level lines of the valley noise, which run along the
    // valleys as contours do.
    constexpr int64_t Strip = One / 50, Probe = 8 * Metre;
    const int64_t here = valleyNoise(seed_, gx, gz);
    const int64_t east = valleyNoise(seed_, gx + Probe, gz) - here, north = valleyNoise(seed_, gx, gz + Probe) - here;
    const int64_t steep = int64_t(isqrt(uint64_t(east * east + north * north)));
    const int64_t strip = floorDiv(here, Strip), in = here - strip * Strip;
    if (steep < 40) return false; // On the flat of the noise lines would fray.
    if (std::min(in, Strip - in) * Probe < steep * Metre) return true; // Within a metre of a line.
    // Cross banks run straight over the strip, each strip with its own: they
    // are counted along it, in one of some twenty directions.
    int64_t ux, uz;
    direction(-north, east, ux, uz);
    const int64_t qx = floorDiv(ux * 4 + Unit / 2, Unit), qz = floorDiv(uz * 4 + Unit / 2, Unit);
    const int64_t shift = det::Rng(det::child(det::child(seed_, Shift), uint64_t(strip))).below(750);
    const int64_t bend = int64_t(valueNoise(det::child(seed_, CrossBanks), gx, gz, 300 * Metre)) * 200 / One;
    const int64_t along = floorDiv(gx * qx + gz * qz, 4) + shift + bend;
    return floorMod(along, 750) < 2 * Metre;
}

const std::vector<Pond>& Generator::ponds(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = ponds_.find(key); it != ponds_.end()) return it->second;
    std::vector<Pond> out;
    det::Rng rng(det::child(det::child(seed_, Ponds), i, j));
    const int64_t cx = i * SuperblockSize + rng.range(1500, 3600), cz = j * SuperblockSize + rng.range(1500, 3600);
    const auto field = [&](int64_t x, int64_t z) {
        Sample s = sample(x, z);
        size_t block;
        if (s.region == Region::NewCity || s.region == Region::OldCity || s.region == Region::Town || s.region == Region::Suburb) s.region = countryside(x, z);
        int32_t here;
        return farmed(s, x, z, here) && !blockAt(x, z, block);
    };
    const Sample middle = sample(cx, cz);
    // Villages have their own.
    const auto byVillage = [&] {
        const int64_t x = floorDiv(cx, RegionCell), z = floorDiv(cz, RegionCell);
        for (int64_t n = 0; n < 9; ++n)
            for (const Settlement& v : settlements(x + n % 3 - 1, z + n / 3 - 1)) {
                const int64_t clear = v.radius + 220 * Metre, dx = v.gx - cx, dz = v.gz - cz;
                if (v.kind == SettlementKind::Village && dx * dx + dz * dz < clear * clear) return true;
            }
        return false;
    };
    // On low, flat valley land, half the time.
    if (rng.chance(1, 2) && middle.valley < One / 6 && middle.height < 6000 && slope(cx, cz, relief(cx, cz).height, 20 * Metre) < 50 && field(cx, cz) && !byVillage()) {
        // Rows of ponds along the level of the land.
        const int64_t east = relief(cx + 40 * Metre, cz).height - relief(cx - 40 * Metre, cz).height;
        const int64_t north = relief(cx, cz + 40 * Metre).height - relief(cx, cz - 40 * Metre).height;
        int64_t ux, uz;
        direction(-north, east, ux, uz);
        const int rows = rng.range(1, 3), columns = rng.range(2, 4);
        const int64_t length = rng.range(380, 520), depth = rng.range(300, 420);
        constexpr int64_t Bank = 60;
        // Country roads go round them: none within 45 m of the middle.
        const auto byRoad = [&](int64_t x, int64_t z) {
            constexpr int64_t Clear = 45 * Metre;
            return std::ranges::any_of(linksNear(x - Clear, z - Clear, x + Clear, z + Clear), [&](const Link* l) {
                for (size_t k = 0; k + 1 < l->points.size(); ++k) {
                    const LinkPoint &a = l->points[k], &b = l->points[k + 1];
                    if (std::min(a.gx, b.gx) > x + Clear || std::max(a.gx, b.gx) < x - Clear || std::min(a.gz, b.gz) > z + Clear || std::max(a.gz, b.gz) < z - Clear) continue;
                    const int64_t dx = b.gx - a.gx, dz = b.gz - a.gz, length2 = std::max<int64_t>(1, dx * dx + dz * dz);
                    const int64_t t = clampFixed(((x - a.gx) * dx + (z - a.gz) * dz) * One / length2, 0, One);
                    const int64_t ex = a.gx + dx * t / One - x, ez = a.gz + dz * t / One - z;
                    if (ex * ex + ez * ez < Clear * Clear) return true;
                }
                return false;
            });
        };
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < columns; ++c) {
                Pond p;
                const int64_t a0 = (2 * c - columns) * (length + Bank) / 2 + Bank / 2, b0 = (2 * r - rows) * (depth + Bank) / 2 + Bank / 2;
                const int64_t as[4] = {a0, a0 + length, a0 + length, a0}, bs[4] = {b0, b0, b0 + depth, b0 + depth};
                int32_t low = INT32_MAX, high = INT32_MIN;
                bool fits = true;
                for (size_t e = 0; e < 4 && fits; ++e) {
                    // No two ponds quite alike: every corner gives a little.
                    const int64_t a = as[e] + (e == 0 || e == 3 ? 1 : -1) * rng.range(0, 60), b = bs[e] + (e < 2 ? 1 : -1) * rng.range(0, 60);
                    p.x[e] = cx + (ux * a - uz * b) / Unit, p.z[e] = cz + (uz * a + ux * b) / Unit;
                    const int32_t h = sample(p.x[e], p.z[e]).height;
                    low = std::min(low, h), high = std::max(high, h);
                    fits = field(p.x[e], p.z[e]);
                }
                p.level = low - 30;
                if (fits && high - low <= 130 && !byRoad((p.x[0] + p.x[2]) / 2, (p.z[0] + p.z[2]) / 2)) out.push_back(p);
            }
    }
    return ponds_.emplace(key, std::move(out)).first->second;
}

} // namespace be::world
