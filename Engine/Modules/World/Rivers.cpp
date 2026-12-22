#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>

namespace be::world {
namespace {

enum Key : uint64_t { Sources = 201, Meander };

// A source counts at a node only if it lies at most this many steps upstream.
// Any node's flow then depends on sources within that many nodes, so a block
// of nodes can be computed alone.
constexpr int MaxSteps = 48;
constexpr int64_t FlowBlock = 16;
constexpr int dxs[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dzs[8] = {0, 0, 1, -1, 1, -1, 1, -1};

// The water surface sits this far below the ground at a node.
constexpr int32_t Sink = 200;
// Hollows that fewer sources drain into soak the water up instead of filling.
constexpr int32_t LakeFlow = 3;
// How far from the water a river shapes its valley.
constexpr int64_t Reach = 500 * Metre;

// A creek fed by one spring is about 5 m wide; width grows with the square
// root of the flow, as real rivers do, to 60 m at most.
constexpr int32_t widthFor(int32_t flow) { return int32_t(std::min<int64_t>(20 + 30 * int64_t(isqrt(uint64_t(flow))), 600)); }
constexpr int32_t depthFor(int32_t flow) { return 100 + 25 * int32_t(isqrt(uint64_t(flow))); }

int64_t nodeX(int64_t ix) { return ix * RiverCell; }

} // namespace

int32_t Generator::nodeRelief(int64_t ix, int64_t iz) {
    const int64_t sx = floorDiv(ix, ReliefSide), sz = floorDiv(iz, ReliefSide);
    int32_t& h = reliefs_[cellKey(sx, sz)].at[size_t((iz - sz * ReliefSide) * ReliefSide + (ix - sx * ReliefSide))];
    if (h == Unknown) h = drain(nodeX(ix), nodeX(iz));
    return h;
}

// The neighbour that water at a node runs to, by the heights around it.
template <class Height> static int8_t descent(int64_t ix, int64_t iz, const Height& height) {
    const int64_t here = height(ix, iz);
    if (here < 0) return -2;
    int8_t best = -1;
    int64_t steepest = 0;
    for (int k = 0; k < 8; ++k) {
        // Drop over distance, compared without division: diagonals are longer.
        const int64_t drop = (here - height(ix + dxs[k], iz + dzs[k])) * (k < 4 ? 14142 : 10000);
        if (drop > steepest) steepest = drop, best = int8_t(k);
    }
    return best;
}

int8_t Generator::downhill(int64_t ix, int64_t iz) {
    return descent(ix, iz, [&](int64_t x, int64_t z) { return nodeRelief(x, z); });
}

const std::vector<int32_t>& Generator::flowBlock(int64_t bx, int64_t bz) {
    const uint64_t key = cellKey(bx, bz);
    if (const auto it = flows_.find(key); it != flows_.end()) return it->second;
    std::vector<int32_t> flow(size_t(FlowBlock * FlowBlock), 0);
    const int64_t x0 = bx * FlowBlock, z0 = bz * FlowBlock;
    // The land around as far as water comes from, close at hand.
    constexpr int64_t Wide = FlowBlock + 2 * MaxSteps;
    constexpr int8_t NotYet = -9;
    const auto place = [&](int64_t x, int64_t z) { return size_t((z - z0 + MaxSteps) * Wide + (x - x0 + MaxSteps)); };
    std::vector<int32_t> land(size_t(Wide * Wide));
    for (int64_t z = z0 - MaxSteps; z < z0 + FlowBlock + MaxSteps; ++z)
        for (int64_t x = x0 - MaxSteps; x < x0 + FlowBlock + MaxSteps; ++x) land[place(x, z)] = nodeRelief(x, z);
    std::vector<int8_t> ways(land.size(), NotYet);
    const auto within = [&](int64_t x, int64_t z) { return x >= x0 - MaxSteps && x < x0 + FlowBlock + MaxSteps && z >= z0 - MaxSteps && z < z0 + FlowBlock + MaxSteps; };
    const auto way = [&](int64_t x, int64_t z) {
        int8_t& d = ways[place(x, z)];
        if (d == NotYet) d = descent(x, z, [&](int64_t nx, int64_t nz) { return within(nx, nz) ? land[place(nx, nz)] : nodeRelief(nx, nz); });
        return d;
    };
    // Steps from a node to the block at least. Water that has fewer left
    // never gets there, so nothing leaves the land around.
    const auto off = [&](int64_t x, int64_t z) { return std::max({x0 - x, x - (x0 + FlowBlock - 1), z0 - z, z - (z0 + FlowBlock - 1), int64_t(0)}); };
    for (int64_t sz = z0 - MaxSteps; sz < z0 + FlowBlock + MaxSteps; ++sz)
        for (int64_t sx = x0 - MaxSteps; sx < x0 + FlowBlock + MaxSteps; ++sx) {
            // Springs rise in the hills, more of them where the ground is high.
            const int32_t h = land[place(sx, sz)];
            if (h < 4000 || !det::Rng(det::child(det::child(seed_, Sources), sx, sz)).chance(h > 20000 ? 2 : 1, 5)) continue;
            // A hollow passes the water on to its outlet; the jump counts as
            // many steps as it spans, so no source further than MaxSteps
            // nodes can reach the block.
            int64_t x = sx, z = sz;
            for (int step = 0; step + off(x, z) <= MaxSteps;) {
                if (off(x, z) == 0) ++flow[size_t((z - z0) * FlowBlock + (x - x0))];
                const int8_t d = way(x, z);
                if (d >= 0) {
                    x += dxs[d], z += dzs[d], ++step;
                    continue;
                }
                if (d == -2) break;
                const Basin& b = basin(x, z);
                if (!b.spills) break;
                x = b.ox, z = b.oz, step += b.hops;
            }
        }
    return flows_.emplace(key, std::move(flow)).first->second;
}

int32_t Generator::flowAt(int64_t ix, int64_t iz) {
    const int64_t bx = floorDiv(ix, FlowBlock), bz = floorDiv(iz, FlowBlock);
    return flowBlock(bx, bz)[size_t((iz - bz * FlowBlock) * FlowBlock + (ix - bx * FlowBlock))];
}

// The surface of the lake a node lies under, or INT32_MIN. A hollow that
// spills holds a lake whenever a stream feeds it; a closed one only when
// enough streams do, or the water soaks away.
int32_t Generator::lakeAt(int64_t ix, int64_t iz) {
    int64_t px = ix, pz = iz;
    int8_t d = downhill(px, pz);
    for (int step = 0; step < 6 && d >= 0; ++step) px += dxs[d], pz += dzs[d], d = downhill(px, pz);
    if (d != -1) return INT32_MIN;
    const Basin& b = basin(px, pz);
    const int32_t fed = flowAt(px, pz);
    const bool under = b.spills ? fed > 0 && std::ranges::binary_search(b.members, cellKey(ix, iz)) : px == ix && pz == iz && fed >= LakeFlow;
    return under ? b.level : INT32_MIN;
}

Generator::RiverNode Generator::riverNode(int64_t ix, int64_t iz) {
    int8_t down = downhill(ix, iz);
    if (down == -1 && basin(ix, iz).spills) down = -3;
    const int32_t flow = flowAt(ix, iz), h = nodeRelief(ix, iz);
    if (h < 0) return {0, flow, down};
    // Ground falls along every path, so the level does too. In a lake, and
    // where a river enters one, it is the lake's.
    int32_t level = std::max({h - Sink, 0, flow ? lakeAt(ix, iz) : INT32_MIN});
    if (flow && down >= 0)
        if (const int32_t lake = lakeAt(ix + dxs[down], iz + dzs[down]); lake <= h) level = std::max(level, lake);
    return {level, flow, down};
}

bool Generator::riverSegment(int64_t ix, int64_t iz, RiverSegment& out) {
    const RiverNode a = riverNode(ix, iz);
    if (a.flow == 0 || a.down < 0) return false;
    const int64_t jx = ix + dxs[a.down], jz = iz + dzs[a.down];
    const RiverNode b = riverNode(jx, jz);
    out = {nodeX(ix), nodeX(iz), nodeX(jx), nodeX(jz), a.level, std::min(a.level, b.level), widthFor(a.flow), a.flow, 0};
    if (b.down == -2) out.mouth = 1;
    else if (b.down == -1) out.mouth = b.flow >= LakeFlow ? 2 : 3;
    else if (b.down == -3) out.mouth = 2;
    return true;
}

std::vector<RiverSegment> Generator::rivers(int64_t x0, int64_t z0, int64_t x1, int64_t z1) {
    std::vector<RiverSegment> out;
    RiverSegment s;
    for (int64_t z = z0; z <= z1; ++z)
        for (int64_t x = x0; x <= x1; ++x)
            if (riverSegment(x, z, s)) out.push_back(s);
    return out;
}

// The polyline of a segment: its ends stay on the nodes so rivers join, and
// three inner points swing sideways so the river meanders.
static void meanders(uint64_t seed, const RiverSegment& s, int64_t (&px)[5], int64_t (&pz)[5]) {
    const int64_t dx = s.bx - s.ax, dz = s.bz - s.az;
    for (int i = 0; i <= 4; ++i) {
        px[i] = s.ax + dx * i / 4;
        pz[i] = s.az + dz * i / 4;
        if (i == 0 || i == 4) continue;
        // Sideways by up to a sixth of the length, smooth along the river.
        const int64_t swing = valueNoise(det::child(seed, Meander), px[i], pz[i], 700 * Metre) / 6;
        px[i] += -dz * swing / One;
        pz[i] += dx * swing / One;
    }
}

void Generator::riverLine(const RiverSegment& s, int64_t (&x)[5], int64_t (&z)[5]) const { meanders(seed_, s, x, z); }

const Generator::RiverInfo& Generator::riverInfo(int64_t ix, int64_t iz) {
    const uint64_t key = cellKey(ix, iz);
    if (const auto it = riverInfo_.find(key); it != riverInfo_.end()) return it->second;
    RiverInfo info;
    info.flows = riverSegment(ix, iz, info.segment);
    if (info.flows) {
        meanders(seed_, info.segment, info.x, info.z);
        info.minX = std::ranges::min(info.x), info.maxX = std::ranges::max(info.x);
        info.minZ = std::ranges::min(info.z), info.maxZ = std::ranges::max(info.z);
    }
    info.lake = lakeAt(ix, iz);
    return riverInfo_.emplace(key, info).first->second;
}

// A lake ends at most 0.9 of a lattice cell from its nearest flooded node.
static constexpr int64_t LakeReach2 = RiverCell * RiverCell * 81 / 100;

const std::array<const Generator::RiverInfo*, 16>& Generator::riversAround(int64_t ix, int64_t iz) {
    auto& slot = riversAround_[size_t(floorMod(ix, 4) * 4 + floorMod(iz, 4))];
    if (slot.x != ix || slot.z != iz) {
        std::array<const RiverInfo*, 16> all;
        for (int64_t k = 0; k < 16; ++k) all[size_t(k)] = &riverInfo(ix - 1 + k % 4, iz - 1 + k / 4);
        slot.set(ix, iz, all);
    }
    return slot.all;
}

// The square of the distance to the course of a river segment, and how far
// along it the nearest point lies, in quarters of it.
static int64_t offCourse(const int64_t (&x)[5], const int64_t (&z)[5], int64_t gx, int64_t gz, int64_t& along) {
    int64_t best = INT64_MAX;
    along = 0;
    for (int i = 0; i < 4; ++i) {
        const int64_t ex = x[i + 1] - x[i], ez = z[i + 1] - z[i];
        const int64_t len2 = ex * ex + ez * ez;
        const int64_t t = len2 ? std::clamp<int64_t>(((gx - x[i]) * ex + (gz - z[i]) * ez) * One / len2, 0, One) : 0;
        const int64_t cx = x[i] + ex * t / One, cz = z[i] + ez * t / One;
        const int64_t d2 = (gx - cx) * (gx - cx) + (gz - cz) * (gz - cz);
        if (d2 < best) best = d2, along = i * One + t;
    }
    return best;
}

int32_t Generator::riverBank(int64_t gx, int64_t gz, int32_t flow) {
    const int64_t ix = floorDiv(gx, RiverCell), iz = floorDiv(gz, RiverCell);
    int64_t best = INT32_MAX, along;
    for (const RiverInfo* info : riversAround(ix, iz)) {
        const int64_t half = info->segment.width / 2;
        if (!info->flows || info->segment.flow < flow || info->atLeast(gx, gz) - half >= best) continue;
        best = std::min(best, int64_t(isqrt(uint64_t(offCourse(info->x, info->z, gx, gz, along)))) - half);
    }
    return int32_t(best);
}

bool Generator::stillWater(int64_t gx, int64_t gz) {
    const int64_t ix = floorDiv(gx, RiverCell), iz = floorDiv(gz, RiverCell);
    const auto& around = riversAround(ix, iz);
    // The highest water that may stand here: a lake within reach, or the sea.
    int64_t level = 0;
    for (int64_t n = 0; n < 16; ++n) {
        const int32_t lake = around[size_t(n)]->lake;
        const int64_t ex = gx - nodeX(ix - 1 + n % 4), ez = gz - nodeX(iz - 1 + n / 4);
        if (lake > level && ex * ex + ez * ez < LakeReach2) level = lake;
    }
    // Lakes and rivers only raise the ground they stand in, so land that
    // starts above the water stays dry. Most of it shows before all of its
    // height is known.
    const int64_t base = baseHeight(seed_, gx, gz);
    if (base + LowestHill >= level) return false;
    const int32_t rugged = lie(gx, gz).rugged;
    int32_t valley;
    const int64_t broad = base + valleyHeight(seed_, gx, gz, rugged, valley);
    if (broad + (LowestHill * rugged >> 16) >= level) return false;
    const int64_t height = broad + (hillHeight(seed_, gx, gz, mountainMask(seed_, gx, gz)) * rugged >> 16);
    return height < 0 || (height < level && sample(gx, gz).still);
}

Sample Generator::sample(int64_t gx, int64_t gz) {
    Sample out = relief(gx, gz);
    const bool city = out.region == Region::NewCity || out.region == Region::OldCity;
    const int64_t ix = floorDiv(gx, RiverCell), iz = floorDiv(gz, RiverCell);
    // The water around: rivers by their distance and level, and for each lake
    // the distance to its nearest flooded node. Lakes differ in level.
    struct Near { int64_t d; int32_t level, half, flow; };
    std::array<Near, 16> rivers;
    struct Lake { int64_t d2; int32_t level; };
    std::array<Lake, 16> lakes;
    size_t count = 0, pools = 0;
    const auto& around = riversAround(ix, iz);
    for (int64_t n = 0; n < 16; ++n) {
        const RiverInfo& info = *around[size_t(n)];
        if (info.lake != INT32_MIN) {
            const int64_t ex = gx - nodeX(ix - 1 + n % 4), ez = gz - nodeX(iz - 1 + n / 4);
            const int64_t d2 = ex * ex + ez * ez;
            size_t k = 0;
            while (k < pools && lakes[k].level != info.lake) ++k;
            if (k == pools) lakes[pools++] = {d2, info.lake};
            else lakes[k].d2 = std::min(lakes[k].d2, d2);
        }
        const RiverSegment& s = info.segment;
        const int64_t far = s.width / 2 + Reach;
        if (!info.flows || info.atLeast(gx, gz) >= far) continue;
        int64_t along;
        const int64_t d2 = offCourse(info.x, info.z, gx, gz, along);
        if (d2 >= far * far) continue;
        rivers[count++] = {int64_t(isqrt(uint64_t(d2))), s.levelA + int32_t(int64_t(s.levelB - s.levelA) * along / (4 * One)), s.width / 2, s.flow};
    }

    // First the ground rises to hold the water: levels come from the broad
    // shape of the land, and hills can leave the real ground below them. A
    // lake lies in a bowl whose rim stands 0.9 of a lattice cell from its
    // nearest flooded node, half a metre above the water; a river has a bank
    // 30 cm above it. Both fall away outside no faster than an ordinary hill.
    int64_t ground = out.height;
    for (size_t k = 0; k < pools; ++k) {
        const int64_t off = int64_t(isqrt(uint64_t(lakes[k].d2))) - RiverCell * 9 / 10;
        ground = std::max(ground, lakes[k].level + 50 - (off < 0 ? -off : off)); // One in ten.
    }
    for (size_t k = 0; k < count; ++k) {
        const Near& r = rivers[k];
        if (r.d <= r.half) ground = std::max<int64_t>(ground, r.level);
        else ground = std::max<int64_t>(ground, r.level + 30 - std::max<int64_t>(0, r.d - r.half - 80) * 6 / 5);
    }
    out.height = int32_t(ground);
    for (size_t k = 0; k < pools; ++k)
        if (out.height < lakes[k].level && lakes[k].d2 < LakeReach2 && (!out.still || lakes[k].level > out.level))
            out.level = lakes[k].level, out.water = out.still = true;

    // Then rivers cut their beds and valleys.
    for (size_t k = 0; k < count; ++k) {
        const Near& r = rivers[k];
        if (r.d <= r.half && city && r.flow < CulvertFlow && !out.still) {
            // Filled in over the culvert, level with the banks.
            if (r.level < out.height) out.height = r.level;
        } else if (r.d <= r.half) {
            // A rounded bed under the water.
            const int64_t t = r.half ? r.d * One / r.half : 0;
            const int64_t bed = r.level - int64_t(depthFor(r.flow)) * (One - (t * t >> 16)) / One;
            if (bed < out.height) out.height = int32_t(bed);
            if (!out.still) {
                if (!out.water || r.level < out.level) out.level = r.level;
                out.water = true;
                out.stream = std::max(out.stream, r.flow);
            }
        } else {
            // Banks rise from the water at 4 % in flat towns, where people
            // build embankments, up to 15 % in the hills; the ruggedness
            // blends smoothly, so the slope does too. Higher ground is pulled
            // down towards them, fully at the water and not at all at
            // `Reach`, so the valley meets the land without a step.
            const int64_t b = r.d - r.half;
            const int64_t bank = r.level + 30 + b * (40 + 110 * int64_t(out.rugged) / One) / 100;
            if (bank < out.height) out.height -= int32_t((out.height - bank) * (Reach - b) / Reach);
        }
    }
    return out;
}

} // namespace be::world
