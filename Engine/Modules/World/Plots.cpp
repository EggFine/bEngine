#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>

namespace be::world {
namespace urban {
namespace {

// Plot sizes per building type, decimetres. `whole` takes the whole block.
struct Size { int32_t minWidth, maxWidth, minDepth, maxDepth, gap; bool whole; };
Size sizeOf(BuildingType b) {
    switch (b) {
    case BuildingType::WalkUp: return {180, 300, 140, 200, 60, false};
    case BuildingType::Shophouse: return {45, 80, 160, 240, 0, false}; // Includes the arcade over the pavement.
    case BuildingType::SelfBuilt: return {80, 140, 100, 160, 20, false};
    case BuildingType::Tower: return {260, 340, 220, 280, 220, false};
    case BuildingType::Office: return {300, 500, 250, 400, 120, false};
    case BuildingType::Warehouse: return {400, 800, 300, 500, 80, false};
    default: return {0, 0, 0, 0, 0, true}; // Malls, factories, schools, hospitals, temples, parks.
    }
}

struct Side { int64_t x, z, len, ux, uz; }; // Start, length, unit direction.

Side side(const Quad& q, int i) {
    const int64_t dx = q.x[(i + 1) % 4] - q.x[i], dz = q.z[(i + 1) % 4] - q.z[i];
    const int64_t len = std::max<int64_t>(1, q.length(i));
    return {q.x[i], q.z[i], len, dx * Unit / len, dz * Unit / len};
}
int64_t dot(const Side& a, const Side& b) { return (a.ux * b.ux + a.uz * b.uz) / Unit; }
int64_t cross(const Side& a, const Side& b) { return std::max<int64_t>(1, (a.ux * b.uz - a.uz * b.ux) / Unit); }

Plot rectangle(const Side& s, int64_t from, int64_t width, int64_t depth, uint8_t frontage) {
    Plot p;
    const int64_t along = from + width / 2, in = depth / 2;
    // Inwards is to the left of the side's direction.
    p.gx = s.x + s.ux * along / Unit - s.uz * in / Unit;
    p.gz = s.z + s.uz * along / Unit + s.ux * in / Unit;
    p.dirX = int32_t(s.ux), p.dirZ = int32_t(s.uz);
    p.width = int32_t(width), p.depth = int32_t(depth);
    p.frontage = frontage;
    return p;
}

} // namespace

void placePlots(const Quad& q, LandUse use, BuildingType building, uint64_t seed, std::vector<Plot>& out) {
    det::Rng rng(seed);
    const Size size = sizeOf(building);
    Side sides[4];
    for (int i = 0; i < 4; ++i) sides[i] = side(q, i);
    // Room across the block from each side: the shorter of the two sides
    // that run away from it.
    int64_t room[4];
    for (int i = 0; i < 4; ++i) room[i] = std::min(sides[(i + 1) % 4].len, sides[(i + 3) % 4].len);
    const auto finish = [&](Plot p, BuildingType b) {
        p.use = use, p.building = b, p.seed = rng.next();
        p.south = southSide(p.dirX, p.dirZ);
        if (b == BuildingType::WalkUp && use == LandUse::Mixed) p.use = LandUse::Residential;
        out.push_back(p);
    };
    // Shophouses need passing trade: on an alley they give way to flats.
    const auto onSide = [&](int i) { return building == BuildingType::Shophouse && q.edge[i] == StreetKind::Alley ? BuildingType::WalkUp : building; };

    const int longest = int(std::max_element(sides, sides + 4, [](const Side& a, const Side& b) { return a.len < b.len; }) - sides);
    const bool narrow = std::min(room[0], room[1]) < 2 * size.minDepth + 40;
    if (size.whole || narrow) {
        // One rectangle on the longest side, as deep as the block allows,
        // clear of the neighbouring sides where their corners are sharp.
        const int i = longest;
        const Side &s = sides[i], &prev = sides[(i + 3) % 4], &next = sides[(i + 1) % 4];
        const int64_t depth = room[i] - 20;
        if (depth < 60) return;
        const int64_t start = depth * std::max<int64_t>(-dot(prev, s), 0) / cross(prev, s) + 10;
        const int64_t end = s.len - depth * std::max<int64_t>(-dot(s, next), 0) / cross(s, next) - 10;
        if (end - start < 60) return;
        if (!size.whole) {
            // A narrow block in a dense area: one row of plots facing both streets.
            int64_t at = start;
            const int64_t n = std::max<int64_t>(1, (end - start) / ((size.minWidth + size.maxWidth) / 2 + size.gap));
            const int64_t width = ((end - start) - size.gap * (n - 1)) / n;
            for (int64_t k = 0; k < n; ++k, at += width + size.gap)
                finish(rectangle(s, at, width, depth, uint8_t(Front | Back | (k == 0 ? Left : 0) | (k == n - 1 ? Right : 0))), onSide(i));
            return;
        }
        finish(rectangle(s, start, end - start, depth, Front | Back | Left | Right), building);
        return;
    }

    // A row along each side. Each side takes the corner at its start; it
    // stops short of its end by as much as the next side's row needs there.
    int64_t depth[4];
    Size sizes[4];
    for (int i = 0; i < 4; ++i) {
        sizes[i] = sizeOf(onSide(i));
        depth[i] = std::min<int64_t>(rng.range(sizes[i].minDepth, sizes[i].maxDepth), room[i] / 2 - 20);
    }
    for (int i = 0; i < 4; ++i) {
        const Side &s = sides[i], &prev = sides[(i + 3) % 4], &next = sides[(i + 1) % 4];
        const Size& fit = sizes[i];
        const int64_t d = depth[i];
        if (d < fit.minDepth * 2 / 3) continue;
        const int64_t start = d * std::max<int64_t>(-dot(prev, s), 0) / cross(prev, s);
        const int64_t cosEnd = -dot(s, next); // Cosine of the inside angle at the end.
        const int64_t end = s.len - (depth[(i + 1) % 4] + d * std::max<int64_t>(cosEnd, 0) / Unit) * Unit / cross(s, next) - 10;
        const int64_t span = end - start;
        if (span < fit.minWidth) continue;
        const int64_t n = std::max<int64_t>(1, (span + fit.gap) / ((fit.minWidth + fit.maxWidth) / 2 + fit.gap));
        const int64_t base = (span - fit.gap * (n - 1)) / n;
        int64_t at = start, carry = 0;
        for (int64_t k = 0; k < n; ++k) {
            // Neighbours differ a little in width; each pair keeps its sum.
            const int64_t swing = (k + 1 < n && k % 2 == 0) ? rng.range(0, int32_t(base / 8)) : 0;
            const int64_t width = k + 1 == n ? end - at : base + swing - (k % 2 == 1 ? carry : 0);
            carry = swing;
            finish(rectangle(s, at, width, d, uint8_t(Front | (k == 0 ? Left : 0))), onSide(i));
            at += width + fit.gap;
        }
    }
}

} // namespace urban

bool Generator::plotFits(Plot& p) {
    // Corners of the rectangle and its centre: none under water, and the
    // ground across it no steeper than 1 in 12.
    const int64_t wx = int64_t(p.dirX) * p.width / 2 / Unit, wz = int64_t(p.dirZ) * p.width / 2 / Unit;
    const int64_t dx = -int64_t(p.dirZ) * p.depth / 2 / Unit, dz = int64_t(p.dirX) * p.depth / 2 / Unit;
    const int64_t xs[5] = {p.gx, p.gx + wx + dx, p.gx + wx - dx, p.gx - wx + dx, p.gx - wx - dx};
    const int64_t zs[5] = {p.gz, p.gz + wz + dz, p.gz + wz - dz, p.gz - wz + dz, p.gz - wz - dz};
    int32_t low = INT32_MAX, high = INT32_MIN;
    for (int k = 0; k < 5; ++k) {
        const Sample s = sample(xs[k], zs[k]);
        if (s.water) return false;
        if (k == 0) p.height = s.height;
        low = std::min(low, s.height), high = std::max(high, s.height);
    }
    const int64_t diagonal = int64_t(isqrt(uint64_t(int64_t(p.width) * p.width + int64_t(p.depth) * p.depth)));
    return int64_t(high - low) * 12 <= diagonal * 10;
}

} // namespace be::world
