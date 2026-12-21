#include "Modules/World/Noise.hpp"
#include "Modules/World/Route.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>

namespace be::world {
namespace {

// Longest link of each network. Settlements further apart connect through
// others, so the decision for a pair only needs settlements within reach.
constexpr int64_t Longest[LinkKindCount] = {22000 * Metre, 8000 * Metre, 40000 * Metre};
constexpr int reach(LinkKind k) { return int(Longest[int(k)] / RegionCell) + 2; }

bool member(LinkKind k, SettlementKind s) {
    switch (k) {
    case LinkKind::Highway: return s != SettlementKind::Village;
    case LinkKind::Rural: return true;
    case LinkKind::Rail: return s == SettlementKind::City;
    }
    return false;
}

int64_t distance2(int64_t ax, int64_t az, int64_t bx, int64_t bz) { return (ax - bx) * (ax - bx) + (az - bz) * (az - bz); }

// A pair links unless a third settlement is closer to both: the relative
// neighbourhood graph, which contains a shortest spanning tree and so stays
// connected. Roads relax the test a little to close more loops.
template<class N> bool neighbours(LinkKind k, const N& a, const N& b, const std::vector<N>& around) {
    const int64_t ab = distance2(a.gx, a.gz, b.gx, b.gz);
    if (ab > Longest[int(k)] * Longest[int(k)]) return false;
    const int64_t scale = k == LinkKind::Rail ? 100 : 81;
    for (const N& c : around) {
        if (c.key == a.key || c.key == b.key) continue;
        const int64_t ac = distance2(a.gx, a.gz, c.gx, c.gz), bc = distance2(b.gx, b.gz, c.gx, c.gz);
        if (std::max(ac, bc) * 100 < ab * scale) return false;
    }
    return true;
}

// How far a routed line may stray from the straight line between its ends.
int64_t stray(int64_t ax, int64_t az, int64_t bx, int64_t bz) {
    return std::max<int64_t>(1500 * Metre, std::max(std::abs(bx - ax), std::abs(bz - az)) / 3) + 1000 * Metre;
}

} // namespace

std::vector<Generator::Node> Generator::nodes(LinkKind k, int64_t cx, int64_t cz, int r) {
    std::vector<Node> out;
    for (int64_t z = cz - r; z <= cz + r; ++z)
        for (int64_t x = cx - r; x <= cx + r; ++x)
            for (const Settlement& s : settlements(x, z))
                if (member(k, s.kind)) out.push_back({s.gx, s.gz, s.key(), s.kind});
    return out;
}

const std::vector<Generator::Pair>& Generator::pairs(int64_t cx, int64_t cz) {
    const uint64_t key = cellKey(cx, cz);
    if (const auto it = pairs_.find(key); it != pairs_.end()) return it->second;
    std::vector<Pair> out;
    const std::vector<Settlement> own = settlements(cx, cz);
    for (int k = 0; k < LinkKindCount; ++k) {
        const LinkKind kind = LinkKind(k);
        if (std::ranges::none_of(own, [&](const Settlement& s) { return member(kind, s.kind); })) continue;
        const std::vector<Node> around = nodes(kind, cx, cz, reach(kind));
        std::vector<Node> highways;
        if (kind == LinkKind::Rural && std::ranges::any_of(own, [](const Settlement& s) { return member(LinkKind::Highway, s.kind); }))
            highways = nodes(LinkKind::Highway, cx, cz, reach(LinkKind::Highway));
        for (const Settlement& s : own) {
            if (!member(kind, s.kind)) continue;
            const Node a{s.gx, s.gz, s.key(), s.kind};
            for (const Node& b : around) {
                if (b.key <= a.key || !neighbours(kind, a, b, around)) continue;
                // Two towns joined by a highway need no country road as well.
                if (kind == LinkKind::Rural && member(LinkKind::Highway, a.kind) && member(LinkKind::Highway, b.kind) &&
                    neighbours(LinkKind::Highway, a, b, highways))
                    continue;
                out.push_back({kind, a, b});
            }
        }
    }
    return pairs_.emplace(key, std::move(out)).first->second;
}

const Link& Generator::routed(const Pair& p) {
    const uint64_t key = det::child(det::child(p.a.key, p.b.key), uint64_t(p.kind));
    if (const auto it = routes_.find(key); it != routes_.end()) return it->second;
    Link l;
    l.kind = p.kind;
    l.from = p.a.key;
    l.to = p.b.key;
    l.points = route(*this, p.kind, p.a.gx, p.a.gz, p.b.gx, p.b.gz, p.a.key, p.b.key);
    // Inside a built district its arterials carry the traffic: each end of
    // the line stops where it leaves the district, on the nearest corner of
    // the arterial lattice.
    // Built districts of the settlement at either end.
    const auto own = [&](const LinkPoint& q, uint64_t settlement) {
        const UrbanCell& c = urbanCell(floorDiv(q.gx, SuperblockSize), floorDiv(q.gz, SuperblockSize));
        return c.built && c.settlement == settlement;
    };
    const auto corner = [&](const LinkPoint& inside, const LinkPoint& outside) {
        LinkPoint best = inside;
        int64_t nearest = INT64_MAX;
        const int64_t i = floorDiv(inside.gx, SuperblockSize), j = floorDiv(inside.gz, SuperblockSize);
        for (int k = 0; k < 4; ++k) {
            int64_t x, z;
            latticeNode(i + (k & 1), j + (k >> 1), x, z);
            const int64_t d = distance2(x, z, outside.gx, outside.gz);
            if (d < nearest) nearest = d, best = {x, z, 0, 0};
        }
        return best;
    };
    // Each end is cut after the last point in its own town's districts, so a
    // line through a patchy suburb does not run on over the built parts.
    const size_t n = l.points.size();
    size_t first = 0, last = n;
    for (size_t i = 0; i < n / 2; ++i)
        if (own(l.points[i], p.a.key)) first = i + 1;
    for (size_t i = n; i-- > n / 2;)
        if (own(l.points[i], p.b.key)) last = i;
    if (first < last && (first > 0 || last < l.points.size())) {
        std::vector<LinkPoint> kept;
        if (first > 0) kept.push_back(corner(l.points[first - 1], l.points[first]));
        kept.insert(kept.end(), l.points.begin() + std::ptrdiff_t(first), l.points.begin() + std::ptrdiff_t(last));
        if (last < l.points.size()) kept.push_back(corner(l.points[last], l.points[last - 1]));
        l.points = profile(*this, p.kind, std::move(kept));
    }
    l.minX = l.maxX = l.points.front().gx;
    l.minZ = l.maxZ = l.points.front().gz;
    for (const LinkPoint& q : l.points) {
        l.minX = std::min(l.minX, q.gx), l.maxX = std::max(l.maxX, q.gx);
        l.minZ = std::min(l.minZ, q.gz), l.maxZ = std::max(l.maxZ, q.gz);
    }
    return routes_.emplace(key, std::move(l)).first->second;
}

std::vector<const Link*> Generator::links(int64_t cx, int64_t cz) {
    std::vector<const Link*> out;
    for (const Pair& p : pairs(cx, cz)) out.push_back(&routed(p));
    return out;
}

std::vector<const Link*> Generator::links(ChunkPos c) {
    const int64_t x0 = int64_t(c.x) * ChunkSize, z0 = int64_t(c.z) * ChunkSize;
    const int64_t x1 = x0 + ChunkSize, z1 = z0 + ChunkSize;
    const int r = reach(LinkKind::Rail) - 1;
    const int64_t cx = floorDiv(x0, RegionCell), cz = floorDiv(z0, RegionCell);
    std::vector<const Link*> out;
    for (int64_t z = cz - r; z <= cz + r; ++z)
        for (int64_t x = cx - r; x <= cx + r; ++x)
            for (const Pair& p : pairs(x, z)) {
                // Route only the pairs whose line could reach the chunk.
                const int64_t m = stray(p.a.gx, p.a.gz, p.b.gx, p.b.gz);
                if (std::min(p.a.gx, p.b.gx) - m > x1 || std::max(p.a.gx, p.b.gx) + m < x0 ||
                    std::min(p.a.gz, p.b.gz) - m > z1 || std::max(p.a.gz, p.b.gz) + m < z0)
                    continue;
                const Link& l = routed(p);
                if (l.minX <= x1 && l.maxX >= x0 && l.minZ <= z1 && l.maxZ >= z0) out.push_back(&l);
            }
    return out;
}

} // namespace be::world
