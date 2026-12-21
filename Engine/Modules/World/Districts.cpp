#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <algorithm>

namespace be::world {
namespace {
using urban::Quad;

enum Key : uint64_t { Lattice = 301, Outline = 321, Fringe };

constexpr bool city(Region r) { return r == Region::NewCity || r == Region::OldCity; }

// The point of a segment nearest to (x, z).
void nearestOn(const std::array<int64_t, 4>& s, int64_t x, int64_t z, int64_t& px, int64_t& pz) {
    const int64_t dx = s[2] - s[0], dz = s[3] - s[1];
    const int64_t t = clampFixed(((x - s[0]) * dx + (z - s[1]) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
    px = s[0] + dx * t / One, pz = s[1] + dz * t / One;
}
int64_t apart(int64_t ax, int64_t az, int64_t bx, int64_t bz) {
    return int64_t(isqrt(uint64_t((ax - bx) * (ax - bx) + (az - bz) * (az - bz))));
}
bool on(const std::array<int64_t, 4>& s, int64_t x, int64_t z) {
    int64_t px, pz;
    nearestOn(s, x, z, px, pz);
    return apart(px, pz, x, z) <= 3; // Rounding of the cuts.
}
std::array<int64_t, 4> sideOf(const Block& b, int e) {
    const size_t a = size_t(e), n = size_t((e + 1) % 4);
    return {b.x[a], b.z[a], b.x[n], b.z[n]};
}

} // namespace

const Generator::Town& Generator::town(const Settlement& s) {
    if (const auto it = towns_.find(s.key()); it != towns_.end()) return it->second;
    Town t;
    t.at = s;
    t.region = sample(s.gx, s.gz).cell;
    t.height = relief(s.gx, s.gz).height;
    for (const Node& n : partners(s)) {
        const int64_t dx = n.gx - s.gx, dz = n.gz - s.gz, len = std::max<int64_t>(1, apart(n.gx, n.gz, s.gx, s.gz));
        t.roads.push_back({dx * Unit / len, dz * Unit / len});
    }
    return towns_.emplace(s.key(), std::move(t)).first->second;
}

// The built-up area of a city or town: a distance from its centre that
// stretches along the roads out of it, shrinks up the slopes around it and
// wanders with a noise. Null where the land is not built up.
const Generator::Town* Generator::urbanAt(int64_t gx, int64_t gz, Region& region) {
    const Sample s = relief(gx, gz);
    if (s.water) return nullptr;
    // A town keeps to its own region cell; a city spreads over the city cells
    // it consists of and the suburb cells around them.
    const Settlement* at = nullptr;
    if (s.cell == Region::Town) {
        const auto& here = settlements(s.cellX, s.cellZ);
        if (!here.empty() && here.front().kind == SettlementKind::Town) at = &here.front();
    } else if (city(s.cell) || s.cell == Region::Suburb) {
        int64_t cx = s.cellX, cz = s.cellZ, nearest = INT64_MAX;
        if (!city(s.cell))
            for (int64_t dz = -2; dz <= 2; ++dz)
                for (int64_t dx = -2; dx <= 2; ++dx) {
                    const Site& o = site(s.cellX + dx, s.cellZ + dz);
                    const int64_t d = city(o.region) ? apart(o.gx, o.gz, gx, gz) : INT64_MAX;
                    if (d < nearest) nearest = d, cx = s.cellX + dx, cz = s.cellZ + dz;
                }
        if (city(s.cell) || nearest != INT64_MAX) {
            const CityCentre c = cityCentre(cx, cz);
            const auto& here = settlements(c.cellX, c.cellZ);
            if (!here.empty() && here.front().kind == SettlementKind::City) at = &here.front();
        }
    }
    if (!at) return nullptr;
    const Town& t = town(*at);
    const int64_t dx = gx - at->gx, dz = gz - at->gz;
    // Ten metres up count like 200 m further out.
    int64_t reach = apart(gx, gz, at->gx, at->gz) + 2 * std::max<int64_t>(0, s.height - t.height - 300);
    const int64_t outline = One + int64_t(fractal(det::child(seed_, Outline), gx, gz, 1200 * Metre, 2)) * 3 / 10;
    // Houses string out along the roads: within 350 m of the way to a
    // neighbour the town reaches up to 70 % further.
    int64_t ribbon = 0;
    for (const auto& [ux, uz] : t.roads) {
        const int64_t along = (dx * ux + dz * uz) / Unit, off = std::abs(dx * uz - dz * ux) / Unit;
        if (along > 0) ribbon = std::max(ribbon, One - off * One / (350 * Metre));
    }
    reach = reach * One / outline * One / (One + ribbon * 7 / 10);
    if (at->kind == SettlementKind::Town) {
        region = Region::Town;
        return reach <= at->radius + 150 * Metre ? &t : nullptr;
    }
    if (reach * 5 <= 7 * int64_t(at->radius)) {
        region = city(s.cell) ? s.cell : t.region;
        return &t;
    }
    // The suburb around a city frays out: its edge follows a finer noise too.
    region = Region::Suburb;
    const int64_t fray = One + int64_t(fractal(det::child(seed_, Fringe), gx, gz, 700 * Metre, 2)) * 2 / 5;
    return reach * One / fray <= 2 * int64_t(at->radius) ? &t : nullptr;
}

void Generator::latticeNode(int64_t i, int64_t j, int64_t& x, int64_t& z) {
    const int64_t jitter = urban::style(relief(i * SuperblockSize, j * SuperblockSize).region).jitter;
    det::Rng rng(det::child(det::child(seed_, Lattice), i, j));
    x = i * SuperblockSize + rng.range(-int32_t(jitter), int32_t(jitter));
    z = j * SuperblockSize + rng.range(-int32_t(jitter), int32_t(jitter));
}

// One cell of the arterial lattice, decided block by block: the blocks whose
// middle is built up and dry could stand. Blocks that touch form a group.
const Generator::Plan& Generator::plan(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = plans_.find(key); it != plans_.end()) return it->second;
    Plan d;
    for (int k = 0; k < 4; ++k) latticeNode(i + (k == 1 || k == 2), j + (k >= 2), d.x[size_t(k)], d.z[size_t(k)]);
    // Look for built-up land at the middle first, then around it.
    const Town* owner = nullptr;
    for (const int k : {4, 1, 3, 5, 7, 0, 2, 6, 8}) {
        const int64_t u = 1 + 3 * (k % 3), w = 1 + 3 * (k / 3); // Eighths of the cell.
        const auto at = [&](const std::array<int64_t, 4>& v) { return (v[0] * (8 - u) * (8 - w) + v[1] * u * (8 - w) + v[2] * u * w + v[3] * (8 - u) * w) / 64; };
        if ((owner = urbanAt(at(d.x), at(d.z), d.region))) break;
    }
    // The sides are arterials: a cell whose sides would be too steep stays
    // unbuilt, so towns stop at the foot of a hill.
    for (int k = 0; owner && k < 4; ++k) {
        const size_t a = size_t(k), n = size_t((k + 1) % 4);
        const int64_t rise = std::abs(int64_t(sample(d.x[n], d.z[n]).height) - sample(d.x[a], d.z[a]).height);
        if (rise * 1000 > int64_t(StreetGrade) * apart(d.x[a], d.z[a], d.x[n], d.z[n]) * 10) owner = nullptr;
    }
    if (!owner) return plans_.emplace(key, std::move(d)).first->second;
    d.settlement = owner->at.key(), d.cx = owner->at.gx, d.cz = owner->at.gz, d.radius = owner->at.radius;

    const urban::Style& look = urban::style(d.region);
    const int64_t ox = i * SuperblockSize, oz = j * SuperblockSize; // Local origin.
    Quad whole;
    for (int k = 0; k < 4; ++k) whole.x[k] = d.x[size_t(k)] - ox, whole.z[k] = d.z[size_t(k)] - oz, whole.edge[k] = StreetKind::Arterial;
    std::vector<Quad> blocks;
    // Crooked quarters bend their streets by up to a sixth of the spacing.
    const int64_t wobble = d.region == Region::OldCity ? look.block / 6 : d.region == Region::Town ? look.block / 10 : 0;
    urban::gridCut(seed_, whole, ox, oz, look.block, wobble, blocks, d.cuts);
    for (auto& c : d.cuts) c = {c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz};

    for (const Quad& q : blocks) {
        const int64_t mx = (q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 4 + ox, mz = (q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 4 + oz;
        Region r = d.region;
        const bool centre = urban::inside(q, d.cx - ox, d.cz - oz);
        const Town* t = urbanAt(mx, mz, r);
        if (!centre && (!t || t->at.key() != d.settlement || sample(mx, mz).water)) continue;
        if (centre) d.root = int(d.blocks.size());
        Block b;
        for (int e = 0; e < 4; ++e) b.x[size_t(e)] = q.x[e] + ox, b.z[size_t(e)] = q.z[e] + oz, b.edge[size_t(e)] = q.edge[e];
        d.blocks.push_back(b);
        d.regions.push_back(r);
    }
    const auto borders = [&](const Block& b, const std::array<int64_t, 4>& line) {
        for (int e = 0; e < 4; ++e) {
            const auto s = sideOf(b, e);
            if (on(line, (s[0] + s[2]) / 2, (s[1] + s[3]) / 2)) return true;
        }
        return false;
    };
    const auto adjoin = [&](const Block& a, const Block& b) {
        for (int e = 0; e < 4; ++e)
            if (borders(a, sideOf(b, e)) || borders(b, sideOf(a, e))) return true;
        return false;
    };
    d.group.assign(d.blocks.size(), -1);
    for (size_t k = 0; k < d.blocks.size(); ++k) {
        if (d.group[k] >= 0) continue;
        const int g = int(d.touches.size());
        d.touches.push_back({});
        std::vector<size_t> open{k};
        d.group[k] = g;
        while (!open.empty()) {
            const size_t c = open.back();
            open.pop_back();
            for (size_t e = 0; e < 4; ++e)
                if (borders(d.blocks[c], {d.x[e], d.z[e], d.x[(e + 1) % 4], d.z[(e + 1) % 4]})) d.touches[size_t(g)][e] = true;
            for (size_t n = 0; n < d.blocks.size(); ++n)
                if (d.group[n] < 0 && adjoin(d.blocks[c], d.blocks[n])) d.group[n] = g, open.push_back(n);
        }
    }
    if (d.root >= 0) d.root = d.group[size_t(d.root)];
    return plans_.emplace(key, std::move(d)).first->second;
}

// Whether a group of blocks joins the middle of its town through other
// blocks. Searches towards the centre first, so land inside the town is
// settled quickly and an island is given up once it is all searched. The
// answer belongs to the town, not to the order of the questions.
bool Generator::joined(int64_t i, int64_t j, int group) {
    struct Step { int64_t distance, i, j; int group; };
    const auto id = [](int64_t i, int64_t j, int group) { return det::child(det::child(uint64_t(group), i, j), 7); };
    if (const auto it = joined_.find(id(i, j, group)); it != joined_.end()) return it->second;
    const uint64_t settlement = plan(i, j).settlement;
    const auto further = [](const Step& a, const Step& b) { return a.distance > b.distance; };
    std::vector<Step> open;
    std::vector<uint64_t> seen;
    const auto visit = [&](int64_t i, int64_t j, int group) {
        const uint64_t key = id(i, j, group);
        if (std::ranges::find(seen, key) != seen.end()) return;
        seen.push_back(key);
        const Plan& p = plan(i, j);
        open.push_back({apart((p.x[0] + p.x[2]) / 2, (p.z[0] + p.z[2]) / 2, p.cx, p.cz), i, j, group});
        std::ranges::push_heap(open, further);
    };
    visit(i, j, group);
    bool found = false;
    constexpr int64_t di[4] = {0, 1, 0, -1}, dj[4] = {-1, 0, 1, 0};
    while (!open.empty() && !found) {
        std::ranges::pop_heap(open, further);
        const Step s = open.back();
        open.pop_back();
        const Plan& p = plan(s.i, s.j);
        if (p.root == s.group) {
            found = true;
            break;
        }
        if (const auto it = joined_.find(id(s.i, s.j, s.group)); it != joined_.end()) {
            found = it->second;
            break; // Whatever is known of one group holds for all it joins.
        }
        for (size_t e = 0; e < 4; ++e) {
            if (!p.touches[size_t(s.group)][e]) continue;
            // The street along a shared side joins every group on it.
            for (size_t g = 0; g < p.touches.size(); ++g)
                if (p.touches[g][e]) visit(s.i, s.j, int(g));
            const Plan& o = plan(s.i + di[e], s.j + dj[e]);
            if (o.settlement != settlement) continue;
            for (size_t g = 0; g < o.touches.size(); ++g)
                if (o.touches[g][(e + 2) % 4]) visit(s.i + di[e], s.j + dj[e], int(g));
        }
    }
    for (const uint64_t key : seen) joined_[key] = found;
    return found;
}

// What stands in a cell: the blocks joined to the town, with every street
// running from the first of them along it to the last.
const Generator::District& Generator::district(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = districts_.find(key); it != districts_.end()) return it->second;
    const Plan& p = plan(i, j);
    District d;
    d.region = p.region, d.settlement = p.settlement, d.cx = p.cx, d.cz = p.cz, d.radius = p.radius, d.x = p.x, d.z = p.z;
    for (size_t k = 0; k < p.blocks.size(); ++k)
        if (joined(i, j, p.group[k])) d.blocks.push_back(p.blocks[k]), d.regions.push_back(p.regions[k]);
    d.built = !d.blocks.empty();
    const auto run = [&](const std::array<int64_t, 4>& line, std::array<int64_t, 4>& out) {
        int64_t low = INT64_MAX, high = INT64_MIN;
        for (const Block& b : d.blocks)
            for (int e = 0; e < 4; ++e) {
                const auto s = sideOf(b, e);
                if (!on(line, s[0], s[1]) || !on(line, s[2], s[3])) continue;
                for (size_t k = 0; k < 4; k += 2) {
                    const int64_t t = apart(line[0], line[1], s[k], s[k + 1]);
                    if (t < low) low = t, out[0] = s[k], out[1] = s[k + 1];
                    if (t > high) high = t, out[2] = s[k], out[3] = s[k + 1];
                }
            }
        return low < high;
    };
    std::array<int64_t, 4> out{};
    for (const auto& c : p.cuts)
        if (run(c, out)) d.streets.push_back(out);
    for (size_t e = 0; e < 4; ++e)
        if ((d.side[e] = run({d.x[e], d.z[e], d.x[(e + 1) % 4], d.z[(e + 1) % 4]}, out))) d.along[e] = out;
    return districts_.emplace(key, std::move(d)).first->second;
}

// The standing block a point lies in, if any. Blocks reach to the middle of
// the streets around them.
const Generator::District* Generator::blockAt(int64_t gx, int64_t gz, size_t& block) {
    const int64_t ni = floorDiv(gx, SuperblockSize), nj = floorDiv(gz, SuperblockSize);
    const auto within = [&](const std::array<int64_t, 4>& x, const std::array<int64_t, 4>& z) {
        for (size_t e = 0; e < 4; ++e) {
            const size_t n = (e + 1) % 4;
            if ((x[n] - x[e]) * (gz - z[e]) - (z[n] - z[e]) * (gx - x[e]) < 0) return false;
        }
        return true;
    };
    // The jittered cell that holds the point is the nominal one or beside it.
    for (const int k : {4, 1, 3, 5, 7, 0, 2, 6, 8}) {
        const District& d = district(ni + k % 3 - 1, nj + k / 3 - 1);
        if (!within(d.x, d.z)) continue;
        for (block = 0; block < d.blocks.size(); ++block)
            if (within(d.blocks[block].x, d.blocks[block].z)) return &d;
        return nullptr;
    }
    return nullptr;
}

bool Generator::built(int64_t gx, int64_t gz) {
    size_t block;
    return blockAt(gx, gz, block) != nullptr;
}

bool Generator::foreign(int64_t gx, int64_t gz, uint64_t a, uint64_t b) {
    size_t block;
    const District* d = blockAt(gx, gz, block);
    return d && d->settlement != a && d->settlement != b;
}

bool Generator::nearestStreet(int64_t& gx, int64_t& gz, uint64_t settlement) {
    const int64_t ni = floorDiv(gx, SuperblockSize), nj = floorDiv(gz, SuperblockSize);
    int64_t best = INT64_MAX, bx = gx, bz = gz;
    const auto consider = [&](const std::array<int64_t, 4>& s) {
        int64_t px, pz;
        nearestOn(s, gx, gz, px, pz);
        const int64_t d = apart(px, pz, gx, gz);
        if (d < best) best = d, bx = px, bz = pz;
    };
    for (int64_t j = nj - 1; j <= nj + 1; ++j)
        for (int64_t i = ni - 1; i <= ni + 1; ++i) {
            const District& d = district(i, j);
            if (!d.built || d.settlement != settlement) continue;
            for (const auto& s : d.streets) consider(s);
            for (size_t e = 0; e < 4; ++e)
                if (d.side[e]) consider(d.along[e]);
        }
    gx = bx, gz = bz;
    return best != INT64_MAX;
}

} // namespace be::world
