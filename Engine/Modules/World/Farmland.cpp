#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>

namespace be::world {
namespace {

enum Key : uint64_t { Reach = 401, Parcels, ParcelWarpX, ParcelWarpZ };

// How far fields reach beyond the built-up edge of each kind of settlement.
constexpr int64_t Fields[3] = {4000 * Metre, 2500 * Metre, 1000 * Metre};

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
    // Town and city land that is not built up is country.
    if (s.region == Region::NewCity || s.region == Region::OldCity || s.region == Region::Town || s.region == Region::Suburb) s.region = countryside(gx, gz);
    if (s.water || (s.region != Region::Wasteland && s.region != Region::Jungle) || s.height < 100 || s.height > 15000) return s;
    // Within reach of a settlement, by a distance that wanders by up to 40 %
    // so the fields do not end on circles.
    const int64_t wander = One + fractal(det::child(seed_, Reach), gx, gz, 1500 * Metre, 2) * 2 / 5;
    const int64_t cx = floorDiv(gx, RegionCell), cz = floorDiv(gz, RegionCell);
    bool near = false;
    for (int64_t z = cz - 1; z <= cz + 1 && !near; ++z)
        for (int64_t x = cx - 1; x <= cx + 1 && !near; ++x)
            for (const Settlement& t : settlements(x, z)) {
                const int64_t reach = (t.radius + Fields[int(t.kind)]) * wander / One;
                const int64_t dx = t.gx - gx, dz = t.gz - gz;
                if (dx * dx + dz * dz <= reach * reach) {
                    near = true;
                    break;
                }
            }
    if (!near) return s;
    // Fields need gentle ground: the rise over 20 m, without rivers.
    const int32_t here = relief(gx, gz).height;
    const int32_t rise = std::max(std::abs(relief(gx + 20 * Metre, gz).height - here), std::abs(relief(gx, gz + 20 * Metre).height - here));
    if (rise > 240) return s; // Steeper than 12 %.
    // Parcels of about 60 by 40 m on a slightly warped grid; each grows one crop.
    const int64_t wx = gx + fractal(det::child(seed_, ParcelWarpX), gx, gz, 800 * Metre, 2) * (30 * Metre) / One;
    const int64_t wz = gz + fractal(det::child(seed_, ParcelWarpZ), gx, gz, 800 * Metre, 2) * (30 * Metre) / One;
    det::Rng rng(det::child(det::child(seed_, Parcels), floorDiv(wx, 60 * Metre), floorDiv(wz, 40 * Metre)));
    const uint32_t roll = rng.below(100);
    if (rise > 120) s.crop = Crop::Orchard; // Terraced slopes: lychee and longan.
    else if (s.height < 1500) s.crop = roll < 35 ? Crop::FishPond : roll < 85 ? Crop::Paddy : Crop::Field; // Delta lowland.
    else if (s.height < 6000) s.crop = roll < 65 ? Crop::Paddy : roll < 85 ? Crop::Field : roll < 92 ? Crop::FishPond : Crop::Orchard;
    else s.crop = roll < 55 ? Crop::Field : roll < 85 ? Crop::Orchard : Crop::Paddy;
    s.region = Region::Farmland;
    return s;
}

} // namespace be::world
