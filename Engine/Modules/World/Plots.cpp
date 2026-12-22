#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>

namespace be::world {
namespace urban {
namespace {

// What a row of this length and depth can hold: the building asked for, a
// self-built house where that has no room, or nothing.
BuildingType fitting(BuildingType wanted, int64_t span, int64_t depth) {
    if (span >= narrowest(wanted, depth)) return wanted;
    const bool homes = wanted == BuildingType::WalkUp || wanted == BuildingType::Shophouse;
    return homes && span >= narrowest(BuildingType::SelfBuilt, depth) ? BuildingType::SelfBuilt : BuildingType::None;
}

struct Side { int64_t x, z, len, ux, uz; }; // Start, length, unit direction.

Side side(const Quad& q, int i) {
    const int64_t dx = q.x[(i + 1) % 4] - q.x[i], dz = q.z[(i + 1) % 4] - q.z[i];
    const int64_t len = std::max<int64_t>(1, q.length(i));
    Side s{q.x[i], q.z[i], len, 0, 0};
    direction(dx, dz, s.ux, s.uz);
    return s;
}
int64_t dot(const Side& a, const Side& b) { return (a.ux * b.ux + a.uz * b.uz) / Unit; }
int64_t cross(const Side& a, const Side& b) { return std::max<int64_t>(1, (a.ux * b.uz - a.uz * b.ux) / Unit); }

Plot rectangle(const Side& s, int64_t from, int64_t width, int64_t depth, uint8_t frontage) {
    Plot p;
    const int64_t along = from + width / 2, in = depth / 2;
    // Inwards is to the left of the side's direction.
    p.gx = s.x + s.ux * along / Unit - s.uz * in / Unit;
    p.gz = s.z + s.uz * along / Unit + s.ux * in / Unit;
    p.partX = int32_t((s.x - p.gx) * PlotParts + s.ux * (2 * from + width) - s.uz * depth);
    p.partZ = int32_t((s.z - p.gz) * PlotParts + s.uz * (2 * from + width) + s.ux * depth);
    p.dirX = int32_t(s.ux), p.dirZ = int32_t(s.uz);
    p.width = int32_t(width), p.depth = int32_t(depth);
    p.frontage = frontage;
    return p;
}

} // namespace

// They do when no axis of either parts them.
bool touches(const Plot& a, const Plot& b, int64_t gap) {
    for (const auto& [ux, uz] : {std::pair<int64_t, int64_t>{a.dirX, a.dirZ}, {-a.dirZ, a.dirX}, {b.dirX, b.dirZ}, {-b.dirZ, b.dirX}}) {
        const auto reach = [&](const Plot& p) {
            return (p.width * std::abs(p.dirX * ux + p.dirZ * uz) + p.depth * std::abs(-p.dirZ * ux + p.dirX * uz)) / Unit / 2;
        };
        if (std::abs((a.gx - b.gx) * ux + (a.gz - b.gz) * uz) >= reach(a) + reach(b) + gap * Unit) return false;
    }
    return true;
}

void placePlots(const Quad& q, LandUse use, BuildingType building, BuildingType anchor, int corner, uint64_t seed, std::vector<Plot>& out) {
    det::Rng rng(seed);
    const Size size = sizeOf(building);
    Side sides[4];
    for (int i = 0; i < 4; ++i) sides[i] = side(q, i);
    // Room across the block from each side: the shorter of the two sides
    // that run away from it.
    int64_t room[4];
    for (int i = 0; i < 4; ++i) room[i] = std::min(sides[(i + 1) % 4].len, sides[(i + 3) % 4].len);
    const size_t first = out.size();
    bool anchored = false;
    const auto finish = [&](Plot p, BuildingType b) {
        if (anchored && touches(p, out[first], 20)) return;
        p.use = use, p.building = b, p.seed = rng.next();
        p.south = southSide(p.dirX, p.dirZ);
        if (use == LandUse::Mixed && b != BuildingType::Shophouse) p.use = LandUse::Residential;
        out.push_back(p);
    };
    // Shophouses need passing trade: on an alley they give way to flats.
    const auto onSide = [&](int i) { return building == BuildingType::Shophouse && q.edge[i] == StreetKind::Alley ? BuildingType::WalkUp : building; };
    // The inside angle at the start of a side, as cosine and sine.
    const auto cosAt = [&](int i) { return std::max<int64_t>(-dot(sides[(i + 3) % 4], sides[i]), 0); };
    const auto sinAt = [&](int i) { return cross(sides[(i + 3) % 4], sides[i]); };

    // The anchor takes a corner on the busiest street, the longest of them,
    // and the rows start clear of it. Only a mall may face a lesser street.
    int64_t lead[4] = {}, tail[4] = {};
    if (anchor != BuildingType::None) {
        const Size own = sizeOf(anchor);
        int order[4] = {0, 1, 2, 3};
        std::ranges::stable_sort(order, [&](int a, int b) { return q.edge[a] != q.edge[b] ? q.edge[a] < q.edge[b] : sides[a].len > sides[b].len; });
        const int i = order[corner / 2];
        const int next = (i + 1) % 4, before = (i + 3) % 4;
        const int64_t d = std::min<int64_t>(rng.range(own.minDepth, own.maxDepth), room[i] - 20);
        const int64_t start = d * cosAt(i) / sinAt(i) + 10, end = sides[i].len - d * cosAt(next) / sinAt(next) - 10;
        const int64_t width = std::min<int64_t>(rng.range(own.minWidth, own.maxWidth), end - start);
        if (d >= own.least && width >= own.minWidth && (anchor == BuildingType::Mall || q.edge[i] == q.edge[order[0]])) {
            const bool left = (q.edge[before] <= q.edge[next]) == (corner % 2 == 0);
            Plot p = rectangle(sides[i], left ? start : end - width, width, d, uint8_t(Front | (left ? Left : Right)));
            p.use = LandUse::Commercial, p.building = anchor, p.seed = rng.next();
            p.south = southSide(p.dirX, p.dirZ);
            out.push_back(p);
            anchored = true;
            if (left) lead[i] = start + width + 40, tail[before] = d + 40;
            else tail[i] = sides[i].len - end + width + 40, lead[next] = d + 40;
        }
    }

    if (size.whole) {
        // One rectangle on the longest side, as deep as the block allows,
        // clear of the neighbouring sides where their corners are sharp.
        const int i = int(std::max_element(sides, sides + 4, [](const Side& a, const Side& b) { return a.len < b.len; }) - sides);
        const int next = (i + 1) % 4;
        const int64_t depth = room[i] - 20;
        const int64_t start = depth * cosAt(i) / sinAt(i) + 10, end = sides[i].len - depth * cosAt(next) / sinAt(next) - 10;
        if (depth >= 60 && end - start >= 60) finish(rectangle(sides[i], start, end - start, depth, Front | Back | Left | Right), building);
        return;
    }

    // Depth of the row along each side, zero for none, and which side of
    // each corner runs on to it: `takes[i]` gives the corner at the start of
    // side i to side i, otherwise the side before it has it.
    int64_t depth[4] = {};
    uint8_t across = 0; // Sides whose plots reach through to the street behind.
    const bool narrow = std::min(room[0], room[1]) < 2 * size.minDepth + size.between;
    int only = -1; // The one row of a narrow block.
    if (narrow) {
        // Too shallow for two rows: one row the full depth of the block, on
        // the better street of its two long sides.
        int front = sides[0].len + sides[2].len >= sides[1].len + sides[3].len ? 0 : 1;
        const int behind = front + 2;
        if (q.edge[behind] < q.edge[front] || (q.edge[behind] == q.edge[front] && sides[behind].len > sides[front].len)) front = behind;
        depth[front] = room[front] - 20;
        only = front;
        // Flats and offices keep to their depth, with a green behind; houses
        // and shops reach through to a door on the street there.
        const bool slab = building == BuildingType::WalkUp || building == BuildingType::Tower || building == BuildingType::Office;
        if (slab && depth[front] > size.maxDepth) depth[front] = rng.range(size.minDepth, size.maxDepth);
        else across = uint8_t(1 << front);
        // Where the ends face a street and the long sides only alleys, the
        // shophouses stand at the ends.
        if (building == BuildingType::Shophouse && q.edge[front] == StreetKind::Alley)
            for (const int end : {(front + 1) % 4, (front + 3) % 4})
                if (q.edge[end] != StreetKind::Alley && fitting(building, room[front] - 20, size.minDepth) == building)
                    depth[end] = std::min<int64_t>(rng.range(size.minDepth, size.maxDepth), room[end] / 2 - 20);
    } else {
        for (int i = 0; i < 4; ++i) {
            const Size fit = sizeOf(onSide(i)), other = sizeOf(onSide((i + 2) % 4));
            depth[i] = std::min<int64_t>(rng.range(fit.minDepth, fit.maxDepth), (room[i] - std::max(fit.between, other.between)) / 2);
        }
    }
    for (int i = 0; i < 4; ++i)
        if (depth[i] < sizeOf(BuildingType::SelfBuilt).least) depth[i] = 0; // Too shallow for any house.
    // The busier street keeps the corner.
    bool takes[4];
    for (int i = 0; i < 4; ++i) {
        const int before = (i + 3) % 4;
        takes[i] = !depth[before] || (depth[i] && q.edge[i] <= q.edge[before]);
    }
    for (int i = 0; i < 4; ++i) {
        const int64_t d = depth[i];
        if (!d) continue;
        const int next = (i + 1) % 4, before = (i + 3) % 4;
        // The row starts and ends clear of the neighbouring sides, and by the
        // depth of their rows where those have the corner. A lane runs behind
        // the shops at the ends of a single row.
        const int64_t clear = i == only ? 20 : 10;
        const int64_t start = std::max(lead[i], ((takes[i] ? 0 : depth[before] * Unit) + d * cosAt(i)) / sinAt(i) + (takes[i] ? 0 : clear));
        const int64_t end = sides[i].len - std::max(tail[i], ((takes[next] ? depth[next] * Unit : 0) + d * cosAt(next)) / sinAt(next) + (takes[next] ? clear : 10));
        const BuildingType kind = fitting(onSide(i), end - start, d);
        if (kind == BuildingType::None) continue;
        Size fit = sizeOf(kind);
        fit.minWidth = narrowest(kind, d), fit.maxWidth = std::max(fit.maxWidth, fit.minWidth * 5 / 4);
        // Shophouses stand wall to wall: a passage leads through two of the
        // rows round a yard to the back doors.
        const int64_t passage = !narrow && kind == BuildingType::Shophouse && i % 2 == 0 && end - start >= 4 * fit.minWidth + 20 ? 20 : 0;
        const int64_t span = end - start - passage;
        // As many plots as bring their width closest to the usual one, and
        // neither under nor over the limits while that can be helped.
        const int64_t usual = (fit.minWidth + fit.maxWidth) / 2 + fit.gap;
        const auto widthFor = [&](int64_t n) { return (span - fit.gap * (n - 1)) / n; };
        int64_t n = std::max<int64_t>(1, (span + fit.gap + usual / 2) / usual);
        while (n > 1 && widthFor(n) < fit.minWidth) --n;
        while (widthFor(n) > fit.maxWidth && widthFor(n + 1) >= fit.minWidth) ++n;
        const int64_t base = widthFor(n);
        const bool through = (across >> i) & 1, back = kind == BuildingType::Shophouse || kind == BuildingType::SelfBuilt;
        int64_t at = start, carry = 0;
        for (int64_t k = 0; k < n; ++k) {
            // Neighbours differ a little in width; each pair keeps its sum.
            const int64_t give = std::min(base / 8, base - fit.minWidth);
            const int64_t swing = (k + 1 < n && k % 2 == 0 && give > 0) ? rng.range(0, int32_t(give)) : 0;
            const int64_t width = k + 1 == n ? end - at : base + swing - (k % 2 == 1 ? carry : 0);
            carry = swing;
            if (k == n / 2) at += passage;
            // A back door needs open ground: the yard inside the block, not
            // the side of a row that starts at this corner.
            const bool open = back && (narrow ? i != only : at + 10 >= depth[before] && at + width <= sides[i].len - depth[next] + 10);
            const uint8_t frontage = uint8_t(Front | (through || open ? Back : 0) | (k == 0 && takes[i] && !lead[i] ? Left : 0) | (k == n - 1 && !takes[next] && !tail[i] ? Right : 0));
            finish(rectangle(sides[i], at, width, d, frontage), kind);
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

// The tallest step around a plot that lies level with the street at its
// door, centimetres.
int32_t Generator::stepAround(const Plot& p) {
    const auto ground = [&](int64_t across, int64_t in) { // From the centre, in decimetres.
        return sample(p.gx + (p.dirX * across - p.dirZ * in) / Unit, p.gz + (p.dirZ * across + p.dirX * in) / Unit).height;
    };
    const int64_t w = p.width / 2 + 6, d = p.depth / 2 + 6;
    const int32_t level = ground(0, -(p.depth / 2 + 15));
    int32_t worst = 0;
    for (const auto& [x, y] : {std::pair<int64_t, int64_t>{-w, -d}, {w, -d}, {w, d}, {-w, d}, {0, d}, {-w, 0}, {w, 0}}) worst = std::max(worst, std::abs(ground(x, y) - level));
    return worst;
}

bool Generator::terraced(Plot& p, uint8_t sides) {
    // Most plots lie well enough as they are. One that would need a tall wall
    // turns to another street, or gives up its back until the wall is low.
    int32_t step = stepAround(p);
    if (step <= WallLimit) return true;
    const BuildingType b = p.building;
    const Plot first = p;
    for (const uint8_t side : {Back, Left, Right}) {
        if (!(sides & side)) continue;
        Plot q = first;
        // The frame turns with the front; so do the sides on a street.
        const int turns = side == Right ? 1 : side == Back ? 2 : 3;
        for (int k = 0; k < turns; ++k) {
            const int32_t x = q.dirX;
            q.dirX = -q.dirZ, q.dirZ = x;
            std::swap(q.width, q.depth);
            q.frontage = uint8_t((q.frontage >> 1) | ((q.frontage & 1) << 3));
        }
        q.south = southSide(q.dirX, q.dirZ);
        // A row of shophouses only turns round to its back.
        if (q.width < urban::narrowest(b, q.depth) || (b == BuildingType::Shophouse && turns != 2)) continue;
        if (const int32_t other = stepAround(q); other < step) step = other, p = q;
        if (step <= WallLimit) return true;
    }
    while (p.depth * 4 / 5 >= urban::shallowest(b, p.width)) {
        const int32_t less = p.depth - p.depth * 4 / 5;
        p.depth -= less;
        // Towards the front, which stays where it is.
        const int64_t dx = int64_t(p.dirZ) * less / 2 / Unit, dz = -(int64_t(p.dirX) * less / 2 / Unit);
        p.gx += dx, p.gz += dz;
        p.partX += int32_t(int64_t(p.dirZ) * less - dx * PlotParts), p.partZ -= int32_t(int64_t(p.dirX) * less + dz * PlotParts);
        p.frontage &= uint8_t(~Back);
        if (stepAround(p) <= WallLimit) return true;
    }
    return false;
}

} // namespace be::world
