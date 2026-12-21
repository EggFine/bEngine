#include "Modules/World/Route.hpp"
#include "Modules/World/Noise.hpp"

#include <algorithm>
#include <queue>

namespace be::world {
namespace {

struct Rule {
    int64_t step;      // Lattice spacing in decimetres.
    int64_t water;     // Extra cost per unit of length over water: bridges are dear.
    int64_t steep;     // Extra cost per unit of length for each grade limit exceeded.
};
constexpr Rule rules[LinkKindCount] = {
    {1000, 12, 6},  // Highway
    {1000, 20, 4},  // Rural
    {1000, 10, 14}, // Rail: flat is worth a long way round.
};

// Extra cost per unit of length inside another town's district: dearer than
// water, so lines go round towns they do not serve.
constexpr int64_t BypassCost = 40;

// How deep below the ground the line may run before it is a tunnel, and how
// high a bridge deck stands over the water.
constexpr int32_t TunnelDepth = 1500, BridgeClearance = 300;

} // namespace

std::vector<LinkPoint> route(Generator& g, LinkKind kind, int64_t ax, int64_t az, int64_t bx, int64_t bz, uint64_t keyA, uint64_t keyB) {
    const Rule rule = rules[int(kind)];
    const int32_t grade = MaxGrade[int(kind)];
    // A lattice fixed to the world, so links that meet near a settlement share
    // their last nodes.
    const int64_t length = std::max(std::abs(bx - ax), std::abs(bz - az));
    const int64_t margin = std::max<int64_t>(1500 * Metre, length / 3);
    const int64_t x0 = floorDiv(std::min(ax, bx) - margin, rule.step), z0 = floorDiv(std::min(az, bz) - margin, rule.step);
    const int64_t x1 = floorDiv(std::max(ax, bx) + margin, rule.step) + 1, z1 = floorDiv(std::max(az, bz) + margin, rule.step) + 1;
    const int64_t w = x1 - x0 + 1, h = z1 - z0 + 1;
    const auto nearest = [&](int64_t x, int64_t z) {
        return (floorDiv(z + rule.step / 2, rule.step) - z0) * w + (floorDiv(x + rule.step / 2, rule.step) - x0);
    };
    const int64_t start = nearest(ax, az), goal = nearest(bx, bz);
    // Heights with the lowest bit marking water.
    std::vector<int32_t> heights(size_t(w * h), INT32_MIN);
    // Districts of other towns: the line goes round them.
    std::vector<int8_t> foreign(size_t(w * h), -1);
    const auto through = [&](int64_t i) {
        int8_t& f = foreign[size_t(i)];
        if (f < 0) f = int8_t(g.foreign((x0 + i % w) * rule.step, (z0 + i / w) * rule.step, keyA, keyB));
        return f != 0;
    };
    const auto height = [&](int64_t i) {
        int32_t& v = heights[size_t(i)];
        if (v == INT32_MIN) {
            const Sample s = g.sample((x0 + i % w) * rule.step, (z0 + i / w) * rule.step);
            v = (s.height & ~1) | int32_t(s.water);
        }
        return v;
    };
    const auto estimate = [&](int64_t i) { // Octile distance, never more than the true cost.
        const int64_t dx = std::abs(i % w - goal % w), dz = std::abs(i / w - goal / w);
        return (std::max(dx, dz) * 10 + std::min(dx, dz) * 4) * rule.step / 10;
    };
    std::vector<int64_t> cost(size_t(w * h), INT64_MAX);
    std::vector<int64_t> parent(size_t(w * h), -1);
    using Entry = std::pair<int64_t, int64_t>; // Estimated total, node. Ties go to the lower node.
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    cost[size_t(start)] = 0;
    open.push({estimate(start), start});
    constexpr int dxs[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dzs[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    while (!open.empty()) {
        const auto [f, i] = open.top();
        open.pop();
        if (i == goal) break;
        if (f - estimate(i) > cost[size_t(i)]) continue; // A stale entry.
        const int64_t ix = i % w, iz = i / w;
        const int32_t hi = height(i);
        for (int k = 0; k < 8; ++k) {
            const int64_t nx = ix + dxs[k], nz = iz + dzs[k];
            if (nx < 0 || nz < 0 || nx >= w || nz >= h) continue;
            const int64_t n = nz * w + nx;
            const int64_t run = k < 4 ? rule.step : rule.step * 14142 / 10000;
            const int32_t hn = height(n);
            const int64_t climb = std::abs(int64_t(hn) - hi);
            const int64_t permille = climb * 1000 / (run * 10); // Centimetres over centimetres.
            int64_t step = run + climb / 2;
            if (permille > grade) step += run * rule.steep * (permille - grade) / grade;
            if ((hn & 1) || (hi & 1)) step += run * rule.water;
            if (through(n)) step += run * BypassCost;
            if (cost[size_t(i)] + step < cost[size_t(n)]) {
                cost[size_t(n)] = cost[size_t(i)] + step;
                parent[size_t(n)] = i;
                open.push({cost[size_t(n)] + estimate(n), n});
            }
        }
    }
    std::vector<LinkPoint> points;
    points.push_back({bx, bz, 0, 0});
    for (int64_t i = goal; i >= 0; i = parent[size_t(i)]) {
        const int64_t x = (x0 + i % w) * rule.step, z = (z0 + i / w) * rule.step;
        if ((x != bx || z != bz) && (x != ax || z != az)) points.push_back({x, z, 0, 0});
    }
    points.push_back({ax, az, 0, 0});
    std::ranges::reverse(points);
    return smooth(g, kind, std::move(points), keyA, keyB);
}

namespace {

struct Ground { int32_t height; bool water; };
Ground ground(Generator& g, int64_t x, int64_t z) {
    const Sample s = g.sample(x, z);
    return {s.height, s.water};
}

// How far the ground may stray from a straight run before the run needs a
// bend: a road takes a cutting or bank of this depth rather than a kink.
constexpr int32_t Straying[LinkKindCount] = {500, 300, 300};

// A straight run from a to b can replace the lattice path between them when
// it climbs within the grade limit, the ground under it stays near a straight
// slope, and it meets water only where the path did.
bool straight(Generator& g, LinkKind kind, const LinkPoint& a, const LinkPoint& b, bool wetPath, uint64_t keyA, uint64_t keyB) {
    const int64_t dx = b.gx - a.gx, dz = b.gz - a.gz;
    const int64_t run = std::max<int64_t>(1, int64_t(isqrt(uint64_t(dx * dx + dz * dz))));
    const Ground ga = ground(g, a.gx, a.gz), gb = ground(g, b.gx, b.gz);
    if (int64_t(std::abs(gb.height - ga.height)) * 1000 > int64_t(MaxGrade[int(kind)]) * run * 10) return false;
    for (int64_t t = 250; t < run; t += 250) {
        const int64_t x = a.gx + dx * t / run, z = a.gz + dz * t / run;
        const Ground s = ground(g, x, z);
        if ((s.water && !wetPath) || g.foreign(x, z, keyA, keyB)) return false;
        const int64_t line = ga.height + (int64_t(gb.height) - ga.height) * t / run;
        if (std::abs(s.height - line) > Straying[int(kind)]) return false;
    }
    return true;
}

} // namespace

std::vector<LinkPoint> smooth(Generator& g, LinkKind kind, std::vector<LinkPoint> path, uint64_t keyA, uint64_t keyB) {
    if (path.size() < 3) return path;
    // Pull the string: from each kept point, the furthest lattice point that a
    // straight run can reach.
    std::vector<bool> wet(path.size());
    for (size_t i = 0; i < path.size(); ++i) wet[i] = ground(g, path[i].gx, path[i].gz).water;
    std::vector<LinkPoint> kept{path.front()};
    for (size_t i = 0; i + 1 < path.size();) {
        size_t best = i + 1;
        bool wetPath = wet[i] || wet[i + 1];
        // Look a little past the first failure: a run blocked by one bump can
        // succeed further on.
        for (size_t j = i + 2, misses = 0; j < path.size() && misses < 4; ++j) {
            wetPath = wetPath || wet[j];
            if (straight(g, kind, path[i], path[j], wetPath, keyA, keyB)) best = j, misses = 0;
            else ++misses;
        }
        kept.push_back(path[best]);
        i = best;
    }
    // Cut each corner three times (Chaikin), which rounds the bends into
    // curves. A cut that would put the road in water or in another town
    // keeps the corner.
    for (int round = 0; round < 3; ++round) {
        std::vector<LinkPoint> next{kept.front()};
        for (size_t i = 1; i + 1 < kept.size(); ++i) {
            const LinkPoint &p = kept[i - 1], &c = kept[i], &n = kept[i + 1];
            const LinkPoint in{c.gx + (p.gx - c.gx) / 4, c.gz + (p.gz - c.gz) / 4, 0, 0};
            const LinkPoint out{c.gx + (n.gx - c.gx) / 4, c.gz + (n.gz - c.gz) / 4, 0, 0};
            const bool drowns = !ground(g, c.gx, c.gz).water && (ground(g, in.gx, in.gz).water || ground(g, out.gx, out.gz).water);
            const bool town = !g.foreign(c.gx, c.gz, keyA, keyB) && (g.foreign(in.gx, in.gz, keyA, keyB) || g.foreign(out.gx, out.gz, keyA, keyB));
            if (drowns || town) next.push_back(c);
            else next.push_back(in), next.push_back(out);
        }
        next.push_back(kept.back());
        kept = std::move(next);
    }
    // Points every 50 m at most, so the surface follows the ground closely.
    std::vector<LinkPoint> dense{kept.front()};
    for (size_t i = 1; i < kept.size(); ++i) {
        const LinkPoint &a = kept[i - 1], &b = kept[i];
        const int64_t dx = b.gx - a.gx, dz = b.gz - a.gz;
        const int64_t run = int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
        const int64_t pieces = std::max<int64_t>(1, (run + 499) / 500);
        for (int64_t k = 1; k <= pieces; ++k) dense.push_back({a.gx + dx * k / pieces, a.gz + dz * k / pieces, 0, 0});
    }
    return dense;
}

std::vector<LinkPoint> profile(Generator& g, LinkKind kind, std::vector<LinkPoint> points) {
    const int32_t grade = MaxGrade[int(kind)];
    // Every 10 m along each stretch: water there makes it a bridge.
    std::vector<int32_t> ground(points.size()), level(points.size(), INT32_MIN);
    for (size_t i = 0; i < points.size(); ++i) {
        const Sample at = g.sample(points[i].gx, points[i].gz);
        ground[i] = at.height;
        if (at.water) level[i] = at.level;
        points[i].flags &= Streets;
        if (i + 1 == points.size()) break;
        if (points[i].flags) continue;
        const int64_t dx = points[i + 1].gx - points[i].gx, dz = points[i + 1].gz - points[i].gz;
        const int64_t span = int64_t(isqrt(uint64_t(dx * dx + dz * dz)));
        // A stretch over a small stream only is a culvert; any bigger water makes it a bridge.
        bool wet = false, small = true;
        for (int64_t t = 0; t <= span; t += 10 * Metre) {
            const Sample s = g.sample(points[i].gx + dx * t / std::max<int64_t>(span, 1), points[i].gz + dz * t / std::max<int64_t>(span, 1));
            wet = wet || s.water;
            small = small && (!s.water || s.culvertable());
        }
        if (wet) points[i].flags |= small ? Culvert : Bridge;
    }
    // The surface follows the ground as closely as the grade allows: a pass
    // each way clamps every point to its neighbour, which cuts hills and fills
    // hollows. Bridge decks stand clear of the water.
    std::vector<int32_t> surface = ground;
    for (size_t i = 0; i < points.size(); ++i)
        if (level[i] != INT32_MIN) surface[i] = std::max(surface[i], level[i] + BridgeClearance);
    std::vector<int64_t> span(points.size(), 0);
    for (size_t i = 1; i < points.size(); ++i) {
        const int64_t dx = points[i].gx - points[i - 1].gx, dz = points[i].gz - points[i - 1].gz;
        span[i] = int64_t(isqrt(uint64_t(dx * dx + dz * dz))) * 10 * grade / 1000; // Allowed rise in centimetres.
    }
    for (size_t i = 1; i < points.size(); ++i)
        surface[i] = int32_t(std::clamp<int64_t>(surface[i], surface[i - 1] - span[i], surface[i - 1] + span[i]));
    for (size_t i = points.size() - 1; i-- > 0;)
        surface[i] = int32_t(std::clamp<int64_t>(surface[i], surface[i + 1] - span[i + 1], surface[i + 1] + span[i + 1]));
    for (size_t i = 0; i < points.size(); ++i) {
        points[i].height = surface[i];
        if (i + 1 < points.size() && !points[i].flags && ground[i] - surface[i] > TunnelDepth && ground[i + 1] - surface[i + 1] > TunnelDepth)
            points[i].flags |= Tunnel;
    }
    return points;
}

} // namespace be::world
