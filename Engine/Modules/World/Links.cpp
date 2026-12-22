#include "Modules/World/Noise.hpp"
#include "Modules/World/Route.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <iterator>

namespace be::world {
namespace {

// Longest link of each network. Settlements further apart connect through
// others, so the decision for a pair only needs settlements within reach.
constexpr int64_t Longest[LinkKindCount] = {22000 * Metre, 10000 * Metre, 40000 * Metre};
constexpr int reach(LinkKind k) { return int(Longest[int(k)] / RegionCell) + 2; }

bool member(LinkKind k, SettlementKind s) {
    switch (k) {
    case LinkKind::Highway: return s != SettlementKind::Village;
    case LinkKind::Rural: return true;
    case LinkKind::Rail: return s == SettlementKind::City;
    }
    return false;
}

// Whether a region cell can have a settlement of the network. Its site tells,
// which costs far less than working out its settlements.
bool mayHold(LinkKind k, Region site) {
    const bool city = site == Region::NewCity || site == Region::OldCity;
    return k == LinkKind::Rural || city || (k == LinkKind::Highway && site == Region::Town);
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
        for (int64_t x = cx - r; x <= cx + r; ++x) {
            if (!mayHold(k, site(x, z).region)) continue;
            for (const Settlement& s : settlements(x, z))
                if (member(k, s.kind)) out.push_back({s.gx, s.gz, s.key(), s.kind, s.cellX, s.cellZ, s.id});
        }
    return out;
}

std::vector<Generator::Node> Generator::partners(const Settlement& s) {
    const Node a{s.gx, s.gz, s.key(), s.kind, s.cellX, s.cellZ, s.id};
    const std::vector<Node> around = nodes(LinkKind::Rural, s.cellX, s.cellZ, reach(LinkKind::Rural));
    std::vector<Node> towns, out;
    std::ranges::copy_if(around, std::back_inserter(towns), [](const Node& n) { return member(LinkKind::Highway, n.kind); });
    for (const Node& b : around) {
        if (b.key == a.key || distance2(a.gx, a.gz, b.gx, b.gz) > Longest[int(LinkKind::Rural)] * Longest[int(LinkKind::Rural)]) continue;
        const bool highway = member(LinkKind::Highway, a.kind) && member(LinkKind::Highway, b.kind) && neighbours(LinkKind::Highway, a, b, towns);
        if (highway || neighbours(LinkKind::Rural, a, b, around)) out.push_back(b);
    }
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
            const Node a{s.gx, s.gz, s.key(), s.kind, s.cellX, s.cellZ, s.id};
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

// Inside a town its streets carry the traffic. Each end of a line stops where
// it last leaves its own town, on the nearest street; where it has to pass
// through a town on the way, it takes the streets from one side to the other.
std::vector<LinkPoint> Generator::throughTowns(const std::vector<LinkPoint>& line, uint64_t from, uint64_t to) {
    const size_t n = line.size();
    std::vector<const District*> in(n);
    for (size_t i = 0; i < n; ++i) {
        size_t block;
        in[i] = blockAt(line[i].gx, line[i].gz, block);
    }
    size_t first = 0, last = n;
    for (size_t i = 0; i < n; ++i)
        if (in[i] && in[i]->settlement == from) first = i + 1;
    for (size_t i = n; i-- > 0;)
        if (in[i] && in[i]->settlement == to) last = i;
    const auto onStreet = [&](LinkPoint q, uint64_t town) {
        nearestStreet(q.gx, q.gz, town);
        q.flags = 0;
        return q;
    };
    if (first >= last && (first > 0 || last < n)) {
        // The two towns have grown together: only a street's width is left.
        const LinkPoint& q = line[std::min(first, n - 1)];
        return {onStreet(q, from), onStreet(q, to)};
    }
    // A town whose middle is a green by the water still has streets near by.
    const auto reaches = [&](LinkPoint q, uint64_t town) { return nearestStreet(q.gx, q.gz, town); };
    std::vector<LinkPoint> out;
    if (first > 0 || reaches(line.front(), from)) out.push_back(onStreet(line[first], from));
    for (size_t i = first; i < last;) {
        if (!in[i]) {
            out.push_back(line[i++]);
            continue;
        }
        const uint64_t town = in[i]->settlement;
        size_t end = i;
        while (end < last && in[end] && in[end]->settlement == town) ++end;
        LinkPoint enter = onStreet(line[i > 0 ? i - 1 : i], town);
        enter.flags = Streets;
        out.push_back(enter);
        out.push_back(onStreet(line[std::min(end, n - 1)], town));
        i = end;
    }
    if (last < n || reaches(line.back(), to)) out.push_back(onStreet(line[last - 1], to));
    return out;
}

const Link& Generator::routed(const Pair& p) {
    const uint64_t key = det::child(det::child(p.a.key, p.b.key), uint64_t(p.kind));
    if (const auto it = routes_.find(key); it != routes_.end()) return it->second;
    Link l;
    l.kind = p.kind;
    l.from = p.a.key;
    l.to = p.b.key;
    // In a village a road joins the main street at the end that faces where
    // it comes from, instead of cutting across to the middle.
    const auto gate = [&](const Node& at, const Node& from) {
        std::array<int64_t, 2> end = {at.gx, at.gz};
        if (at.kind != SettlementKind::Village) return end;
        for (const Settlement& v : settlements(at.cellX, at.cellZ)) {
            if (v.key() != at.key) continue;
            const auto &a = villageCore(v).street.front(), &b = villageCore(v).street.back();
            end = distance2(a[0], a[1], from.gx, from.gz) <= distance2(b[0], b[1], from.gx, from.gz) ? a : b;
        }
        return end;
    };
    const auto start = gate(p.a, p.b), goal = gate(p.b, p.a);
    l.points = route(*this, p.kind, start[0], start[1], goal[0], goal[1], p.a.key, p.b.key);
    l.points = throughTowns(l.points, p.a.key, p.b.key);
    l.points = profile(*this, p.kind, std::move(l.points));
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
    return linksNear(x0, z0, x0 + ChunkSize, z0 + ChunkSize);
}

std::vector<const Link*> Generator::linksNear(int64_t x0, int64_t z0, int64_t x1, int64_t z1) {
    // A line starts at most its length and what it may stray away, plus the
    // rectangle itself.
    const auto cells = [&](LinkKind k) {
        const int64_t length = Longest[int(k)];
        return int((length + stray(0, 0, length, 0) + std::max(x1 - x0, z1 - z0)) / RegionCell) + 2;
    };
    const int near = cells(LinkKind::Rural), far = cells(LinkKind::Highway), r = cells(LinkKind::Rail);
    const int64_t cx = floorDiv(x0, RegionCell), cz = floorDiv(z0, RegionCell);
    std::vector<const Link*> out;
    for (int64_t z = cz - r; z <= cz + r; ++z)
        for (int64_t x = cx - r; x <= cx + r; ++x) {
            // Beyond the reach of the shorter networks only the ones that
            // span so far can matter.
            const int off = int(std::max(std::abs(x - cx), std::abs(z - cz)));
            const Region here = site(x, z).region;
            if (off > near && !(off <= far ? mayHold(LinkKind::Highway, here) : mayHold(LinkKind::Rail, here))) continue;
            for (const Pair& p : pairs(x, z)) {
                // Route only the pairs whose line could reach the chunk.
                const int64_t m = stray(p.a.gx, p.a.gz, p.b.gx, p.b.gz);
                if (std::min(p.a.gx, p.b.gx) - m > x1 || std::max(p.a.gx, p.b.gx) + m < x0 ||
                    std::min(p.a.gz, p.b.gz) - m > z1 || std::max(p.a.gz, p.b.gz) + m < z0)
                    continue;
                const Link& l = routed(p);
                if (l.minX <= x1 && l.maxX >= x0 && l.minZ <= z1 && l.maxZ >= z0) out.push_back(&l);
            }
        }
    return out;
}

} // namespace be::world
