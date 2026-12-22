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

const Generator::Ward& Generator::ward(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = wards_.find(key); it != wards_.end()) return it->second;
    Ward d;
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
    if (owner) d.owned = true, d.settlement = owner->at.key(), d.cx = owner->at.gx, d.cz = owner->at.gz, d.radius = owner->at.radius;
    return wards_.emplace(key, d).first->second;
}

// One cell of the arterial lattice, decided block by block: the blocks whose
// middle is built up and dry could stand. Blocks that touch form a group.
const Generator::Plan& Generator::plan(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = plans_.find(key); it != plans_.end()) return it->second;
    const Ward& own = ward(i, j);
    Plan d;
    d.region = own.region, d.settlement = own.settlement, d.cx = own.cx, d.cz = own.cz, d.radius = own.radius, d.x = own.x, d.z = own.z;
    if (!own.owned) return plans_.emplace(key, std::move(d)).first->second;

    const urban::Style& look = urban::style(d.region);
    const int64_t ox = i * SuperblockSize, oz = j * SuperblockSize; // Local origin.
    Quad whole;
    for (int k = 0; k < 4; ++k) whole.x[k] = d.x[size_t(k)] - ox, whole.z[k] = d.z[size_t(k)] - oz, whole.edge[k] = StreetKind::Arterial;
    std::vector<Quad> blocks;
    urban::gridCut(seed_, whole, ox, oz, look.block, urban::wobble(d.region), blocks, d.cuts);
    for (auto& c : d.cuts) c = {c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz};

    // A block stands clear of the promenade along the water. One that reaches
    // into it is halved, twice at most, and the parts that clear it stand.
    const auto clear = [&](const Quad& q) {
        // The strip along the narrowest river is 58 m wide.
        const int64_t n = std::max({q.length(0), q.length(1), q.length(2), q.length(3)}) / 300 + 1;
        for (int64_t w = 0; w <= n; ++w)
            for (int64_t u = 0; u <= n; ++u) {
                const auto at = [&](const int64_t (&v)[4]) { return (v[0] * (n - u) * (n - w) + v[1] * u * (n - w) + v[2] * u * w + v[3] * (n - u) * w) / (n * n); };
                if (shore(at(q.x) + ox, at(q.z) + oz) >= 0) return false;
            }
        return true;
    };
    const auto place = [&](const auto& self, const Quad& q, int depth) -> void {
        const int64_t mx = (q.x[0] + q.x[1] + q.x[2] + q.x[3]) / 4 + ox, mz = (q.z[0] + q.z[1] + q.z[2] + q.z[3]) / 4 + oz;
        if (!clear(q)) {
            if (depth == 2) return;
            Quad a, b;
            const auto c = urban::cutAcross(q, StreetKind::Local, One / 2, One / 2, a, b);
            d.cuts.push_back({c[0] + ox, c[1] + oz, c[2] + ox, c[3] + oz});
            self(self, a, depth + 1);
            self(self, b, depth + 1);
            return;
        }
        Region r = d.region;
        const Town* t = urbanAt(mx, mz, r);
        if (!urban::inside(q, d.cx - ox, d.cz - oz) && (!t || t->at.key() != d.settlement || sample(mx, mz).still)) return;
        Block b;
        for (int e = 0; e < 4; ++e) b.x[size_t(e)] = q.x[e] + ox, b.z[size_t(e)] = q.z[e] + oz, b.edge[size_t(e)] = q.edge[e];
        d.blocks.push_back(b);
        d.regions.push_back(r);
    };
    for (const Quad& q : blocks) place(place, q, 0);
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
        const int g = d.groups++;
        std::vector<size_t> open{k};
        d.group[k] = g;
        while (!open.empty()) {
            const size_t c = open.back();
            open.pop_back();
            for (size_t n = 0; n < d.blocks.size(); ++n)
                if (d.group[n] < 0 && adjoin(d.blocks[c], d.blocks[n])) d.group[n] = g, open.push_back(n);
        }
    }
    return plans_.emplace(key, std::move(d)).first->second;
}

// Where blocks border a line, as stretches of it.
void Generator::stretches(const std::array<int64_t, 4>& line, const std::vector<Block>& blocks, const std::function<int(size_t)>& owner,
                          std::vector<Stretch>& out) {
    for (size_t k = 0; k < blocks.size(); ++k)
        for (int e = 0; e < 4; ++e) {
            const auto s = sideOf(blocks[k], e);
            if (!on(line, s[0], s[1]) || !on(line, s[2], s[3])) continue;
            const int64_t p = apart(line[0], line[1], s[0], s[1]), q = apart(line[0], line[1], s[2], s[3]);
            if (p == q) continue;
            if (p < q) out.push_back({s, p, q, owner(k)});
            else out.push_back({{s[2], s[3], s[0], s[1]}, q, p, owner(k)});
        }
}

namespace {
constexpr uint64_t sideKey(int64_t i, int64_t j, int side) { return det::child(det::child(uint64_t(side), i, j), 11); }
}

const std::vector<Generator::Run>& Generator::planned(int64_t i, int64_t j, int side) {
    const uint64_t key = sideKey(i, j, side);
    if (const auto it = planned_.find(key); it != planned_.end()) return it->second;
    const Plan &here = plan(i, j), &beyond = side == 0 ? plan(i, j - 1) : plan(i - 1, j);
    const size_t a = size_t(side), b = (a + 1) % 4;
    const std::array<int64_t, 4> line = {here.x[a], here.z[a], here.x[b], here.z[b]};
    std::vector<Stretch> parts;
    stretches(line, here.blocks, [&](size_t k) { return here.group[k] * 2; }, parts);
    const size_t own = parts.size();
    if (beyond.settlement == here.settlement || own == 0) stretches(line, beyond.blocks, [&](size_t k) { return beyond.group[k] * 2 + 1; }, parts);
    const bool arterial = own > 0 && parts.size() > own;
    return planned_.emplace(key, runs(std::move(parts), arterial)).first->second;
}

const std::vector<Generator::Run>& Generator::along(int64_t i, int64_t j, int side) {
    const uint64_t key = sideKey(i, j, side);
    if (const auto it = along_.find(key); it != along_.end()) return it->second;
    const District &here = district(i, j), &beyond = side == 0 ? district(i, j - 1) : district(i - 1, j);
    const size_t a = size_t(side), b = (a + 1) % 4;
    const std::array<int64_t, 4> line = {here.x[a], here.z[a], here.x[b], here.z[b]};
    std::vector<Stretch> parts;
    stretches(line, here.blocks, [](size_t) { return 0; }, parts);
    stretches(line, beyond.blocks, [](size_t) { return 1; }, parts);
    return along_.emplace(key, runs(std::move(parts), here.side[a] && beyond.side[a ^ 2])).first->second;
}

// Where a town's streets start from: the group of blocks nearest its centre,
// in the first ring of cells around it that has any.
const Generator::Group& Generator::rootOf(uint64_t settlement, int64_t cx, int64_t cz) {
    if (const auto it = roots_.find(settlement); it != roots_.end()) return it->second;
    const int64_t ni = floorDiv(cx, SuperblockSize), nj = floorDiv(cz, SuperblockSize);
    Group root{ni, nj, -1};
    int64_t best = INT64_MAX;
    for (int64_t ring = 0; ring < 8 && best == INT64_MAX; ++ring)
        for (int64_t j = nj - ring; j <= nj + ring; ++j)
            for (int64_t i = ni - ring; i <= ni + ring; ++i) {
                if (std::max(std::abs(i - ni), std::abs(j - nj)) != ring) continue;
                const Plan& p = plan(i, j);
                for (size_t k = 0; p.settlement == settlement && k < p.blocks.size(); ++k) {
                    const Block& b = p.blocks[k];
                    const int64_t d = apart((b.x[0] + b.x[2]) / 2, (b.z[0] + b.z[2]) / 2, cx, cz);
                    if (d < best) best = d, root = {i, j, p.group[k]};
                }
            }
    return roots_.emplace(settlement, root).first->second;
}

// Whether a group of blocks joins the middle of its town through other
// blocks and streets. Searches towards the centre first, so land inside the
// town is settled quickly and an island is given up once it is all searched.
// The answer belongs to the town, not to the order of the questions.
bool Generator::joined(int64_t i, int64_t j, int group) {
    struct Step { int64_t distance; Group at; };
    const auto id = [](const Group& g) { return det::child(det::child(uint64_t(g.group), g.i, g.j), 7); };
    if (const auto it = joined_.find(id({i, j, group})); it != joined_.end()) return it->second;
    const uint64_t settlement = plan(i, j).settlement;
    const uint64_t root = id(rootOf(settlement, plan(i, j).cx, plan(i, j).cz));
    const auto further = [](const Step& a, const Step& b) { return a.distance > b.distance; };
    std::vector<Step> open;
    std::vector<uint64_t> seen;
    const auto visit = [&](const Group& g) {
        const Plan& p = plan(g.i, g.j);
        const uint64_t key = id(g);
        if (p.settlement != settlement || std::ranges::find(seen, key) != seen.end()) return;
        seen.push_back(key);
        open.push_back({apart((p.x[0] + p.x[2]) / 2, (p.z[0] + p.z[2]) / 2, p.cx, p.cz), g});
        std::ranges::push_heap(open, further);
    };
    visit({i, j, group});
    bool found = false;
    while (!open.empty() && !found) {
        std::ranges::pop_heap(open, further);
        const Group g = open.back().at;
        open.pop_back();
        if (id(g) == root) {
            found = true;
            break;
        }
        if (const auto it = joined_.find(id(g)); it != joined_.end()) {
            found = it->second;
            break; // Whatever is known of one group holds for all it joins.
        }
        // A street along a side joins every group that borders it.
        const struct { int64_t i, j; int side, mine; } sides[4] = {{g.i, g.j, 0, 0}, {g.i, g.j, 3, 0}, {g.i, g.j + 1, 0, 1}, {g.i + 1, g.j, 3, 1}};
        for (const auto& s : sides)
            for (const Run& r : planned(s.i, s.j, s.side)) {
                if (std::ranges::find(r.owners, g.group * 2 + s.mine) == r.owners.end()) continue;
                for (const int o : r.owners) {
                    if (o % 2 == 0) visit({s.i, s.j, o / 2});
                    else visit(s.side == 0 ? Group{s.i, s.j - 1, o / 2} : Group{s.i - 1, s.j, o / 2});
                }
            }
    }
    for (const uint64_t key : seen) joined_[key] = found;
    return found;
}

// What stands in a cell: the blocks joined to the town and the streets
// between them.
const Generator::District& Generator::district(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = districts_.find(key); it != districts_.end()) return it->second;
    const Plan& p = plan(i, j);
    District d;
    d.region = p.region, d.settlement = p.settlement, d.cx = p.cx, d.cz = p.cz, d.radius = p.radius, d.x = p.x, d.z = p.z;
    for (size_t k = 0; k < p.blocks.size(); ++k)
        if (joined(i, j, p.group[k])) d.blocks.push_back(p.blocks[k]), d.regions.push_back(p.regions[k]);
    d.built = !d.blocks.empty();
    for (const auto& c : p.cuts) {
        std::vector<Stretch> parts;
        stretches(c, d.blocks, [](size_t) { return 0; }, parts);
        for (const Run& r : runs(std::move(parts), false)) d.streets.push_back(r.line);
    }
    for (size_t e = 0; e < 4; ++e) {
        std::vector<Stretch> parts;
        stretches({d.x[e], d.z[e], d.x[(e + 1) % 4], d.z[(e + 1) % 4]}, d.blocks, [](size_t) { return 0; }, parts);
        d.side[e] = !parts.empty();
    }
    return districts_.emplace(key, std::move(d)).first->second;
}

namespace {

bool within(const std::array<int64_t, 4>& x, const std::array<int64_t, 4>& z, int64_t gx, int64_t gz) {
    for (size_t e = 0; e < 4; ++e) {
        const size_t n = (e + 1) % 4;
        if ((x[n] - x[e]) * (gz - z[e]) - (z[n] - z[e]) * (gx - x[e]) < 0) return false;
    }
    return true;
}

} // namespace

bool Generator::Ward::holds(int64_t gx, int64_t gz) const { return within(x, z, gx, gz); }

bool Generator::wardAt(int64_t gx, int64_t gz, int64_t& i, int64_t& j) {
    const int64_t ni = floorDiv(gx, SuperblockSize), nj = floorDiv(gz, SuperblockSize);
    // The jittered cell that holds the point is the nominal one or beside it.
    for (const int k : {4, 1, 3, 5, 7, 0, 2, 6, 8})
        if (i = ni + k % 3 - 1, j = nj + k / 3 - 1; ward(i, j).holds(gx, gz)) return true;
    return false;
}

// The standing block a point lies in, if any. Blocks reach to the middle of
// the streets around them.
const Generator::District* Generator::blockAt(int64_t gx, int64_t gz, size_t& block) {
    int64_t i, j;
    if (!wardAt(gx, gz, i, j) || !ward(i, j).owned) return nullptr;
    const District& d = district(i, j);
    for (block = 0; block < d.blocks.size(); ++block)
        if (within(d.blocks[block].x, d.blocks[block].z, gx, gz)) return &d;
    return nullptr;
}

bool Generator::built(int64_t gx, int64_t gz) {
    size_t block;
    return blockAt(gx, gz, block) != nullptr;
}

bool Generator::foreign(int64_t gx, int64_t gz, uint64_t a, uint64_t b) {
    // Most points a road tries lie in open country or in the towns it joins.
    // Neither needs the blocks there.
    int64_t i, j;
    if (!wardAt(gx, gz, i, j)) return false;
    const Ward& w = ward(i, j);
    size_t block;
    return w.owned && w.settlement != a && w.settlement != b && blockAt(gx, gz, block);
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
            for (const Run& r : along(i, j, 0)) consider(r.line);
            for (const Run& r : along(i, j, 3)) consider(r.line);
            for (const Run& r : along(i, j + 1, 0)) consider(r.line);
            for (const Run& r : along(i + 1, j, 3)) consider(r.line);
        }
    gx = bx, gz = bz;
    return best != INT64_MAX;
}

} // namespace be::world
