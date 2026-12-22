#include "Modules/World/Noise.hpp"
#include "Modules/World/Route.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <atomic>
#include <future>
#include <iterator>
#include <memory>
#include <thread>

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

uint64_t Generator::routeKey(const Pair& p) { return det::child(det::child(p.a.key, p.b.key), uint64_t(p.kind)); }

const Link& Generator::routed(const Pair& p) {
    const uint64_t key = routeKey(p);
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

// Region cells whose links could reach a rectangle. A line starts at most its
// length and what it may stray away, plus the rectangle itself.
template<class F> void Generator::cellsNear(const Rect& at, F&& each) {
    const auto cells = [&](LinkKind k) {
        const int64_t length = Longest[int(k)];
        return int((length + stray(0, 0, length, 0) + std::max(at.x1 - at.x0, at.z1 - at.z0)) / RegionCell) + 2;
    };
    const int near = cells(LinkKind::Rural), far = cells(LinkKind::Highway), r = cells(LinkKind::Rail);
    const int64_t cx = floorDiv(at.x0, RegionCell), cz = floorDiv(at.z0, RegionCell);
    for (int64_t z = cz - r; z <= cz + r; ++z)
        for (int64_t x = cx - r; x <= cx + r; ++x) {
            // Beyond the reach of the shorter networks only the ones that
            // span so far can matter.
            const int off = int(std::max(std::abs(x - cx), std::abs(z - cz)));
            const Region here = site(x, z).region;
            if (off <= near || (off <= far ? mayHold(LinkKind::Highway, here) : mayHold(LinkKind::Rail, here))) each(x, z);
        }
}

// Whether the line of a pair could reach a rectangle.
bool Generator::reaches(const Pair& p, const Rect& at) {
    const int64_t m = stray(p.a.gx, p.a.gz, p.b.gx, p.b.gz);
    return std::min(p.a.gx, p.b.gx) - m <= at.x1 && std::max(p.a.gx, p.b.gx) + m >= at.x0 && std::min(p.a.gz, p.b.gz) - m <= at.z1 &&
           std::max(p.a.gz, p.b.gz) + m >= at.z0;
}

std::vector<const Link*> Generator::linksNear(int64_t x0, int64_t z0, int64_t x1, int64_t z1) {
    const Rect at{x0, z0, x1, z1};
    std::vector<const Link*> out;
    bool ready = false;
    const auto prepare = [&] {
        constexpr int64_t Beyond = 300 * Metre; // Those the next chunks need come along.
        const Rect wider{x0 - Beyond, z0 - Beyond, x1 + Beyond, z1 + Beyond};
        std::vector<CellPos> cells;
        cellsNear(at, [&](int64_t x, int64_t z) { cells.push_back({x, z}); });
        ahead(cells, [&](const Pair& p) { return reaches(p, wider); });
        ready = true;
    };
    cellsNear(at, [&](int64_t x, int64_t z) {
        if (!ready && !pairs_.contains(cellKey(x, z))) prepare();
        for (const Pair& p : pairs(x, z)) {
            if (!reaches(p, at)) continue;
            if (!ready && !routes_.contains(routeKey(p))) prepare();
            const Link& l = routed(p);
            if (l.minX <= x1 && l.maxX >= x0 && l.minZ <= z1 && l.maxZ >= z0) out.push_back(&l);
        }
    });
    return out;
}

std::vector<const Link*> Generator::roadsOf(const Settlement& s) {
    const uint64_t key = s.key();
    const int near = reach(LinkKind::Rural), far = member(LinkKind::Highway, s.kind) ? reach(LinkKind::Highway) : near;
    std::vector<CellPos> cells;
    for (int64_t z = s.cellZ - far; z <= s.cellZ + far; ++z)
        for (int64_t x = s.cellX - far; x <= s.cellX + far; ++x)
            if (std::max(std::abs(x - s.cellX), std::abs(z - s.cellZ)) <= near || mayHold(LinkKind::Highway, site(x, z).region)) cells.push_back({x, z});
    const auto own = [&](const Pair& p) { return p.kind != LinkKind::Rail && (p.a.key == key || p.b.key == key); };
    ahead(cells, own);
    std::vector<const Link*> out;
    for (const auto& [x, z] : cells)
        for (const Pair& p : pairs(x, z))
            if (own(p)) out.push_back(&routed(p));
    return out;
}

// Works out the links of some cells that are about to be asked for on several
// threads, where there is much of it: on the first look at a part of the
// world. Each thread has a generator of its own, and as a link follows from
// the seed and its two ends alone, it does not matter which of them finds it.
void Generator::ahead(const std::vector<CellPos>& all, const std::function<bool(const Pair&)>& wanted) {
    constexpr size_t ManyCells = 24;
    constexpr int64_t FarToGo = 10000 * Metre; // Of all lines together.
    const size_t most = std::min<size_t>(6, std::thread::hardware_concurrency() / 2);
    if (most < 2) return;
    std::vector<std::unique_ptr<Generator>> hands;
    // Calls work(generator, number of the thread, how many there are).
    const auto together = [&](size_t jobs, const auto& work) {
        const size_t n = std::min(most, jobs);
        while (hands.size() < n) hands.push_back(std::make_unique<Generator>(seed_));
        std::vector<std::future<void>> running;
        for (size_t t = 0; t < n; ++t)
            running.push_back(std::async(std::launch::async, [&, t] {
                Generator& own = *hands[t];
                if (own.sites_.empty()) own.sites_ = sites_, own.settlements_ = settlements_, own.reliefs_ = reliefs_, own.flows_ = flows_, own.basins_ = basins_, own.towns_ = towns_;
                work(own, t, n);
            }));
        for (std::future<void>& r : running) r.get();
    };
    std::vector<CellPos> cells;
    std::ranges::copy_if(all, std::back_inserter(cells), [&](const CellPos& c) { return !pairs_.contains(cellKey(c[0], c[1])); });
    // On the way through known country the few new lines are quicker found
    // here, where the towns around are known.
    if (cells.size() < ManyCells || cells.size() * 2 < all.size()) return;
    {
        // Neighbours stay together: they look at the same settlements.
        together(cells.size(), [&](Generator& own, size_t t, size_t n) {
            for (size_t k = cells.size() * t / n; k < cells.size() * (t + 1) / n; ++k) own.pairs(cells[k][0], cells[k][1]);
        });
        for (const auto& own : hands) pairs_.merge(own->pairs_);
    }
    std::vector<std::pair<int64_t, Pair>> lines; // Longest first, so none is left for the end.
    int64_t total = 0;
    for (const auto& [x, z] : all)
        for (const Pair& p : pairs(x, z))
            if (wanted(p) && !routes_.contains(routeKey(p))) lines.emplace_back(int64_t(isqrt(uint64_t(distance2(p.a.gx, p.a.gz, p.b.gx, p.b.gz)))), p), total += lines.back().first;
    if (lines.size() >= 2 && total >= FarToGo) {
        std::ranges::stable_sort(lines, std::ranges::greater{}, &std::pair<int64_t, Pair>::first);
        std::atomic<size_t> next = 0;
        together(lines.size(), [&](Generator& own, size_t, size_t) {
            for (size_t k; (k = next++) < lines.size();) own.routed(lines[k].second);
        });
        for (const auto& own : hands) routes_.merge(own->routes_);
    }
    // What they learnt about the land on the way is needed here as well.
    for (const auto& own : hands) {
        for (const auto& [key, square] : own->reliefs_)
            if (const auto [it, fresh] = reliefs_.try_emplace(key, square); !fresh) it->second.learn(square);
        sites_.merge(own->sites_), settlements_.merge(own->settlements_), centres_.merge(own->centres_);
        flows_.merge(own->flows_), basins_.merge(own->basins_), towns_.merge(own->towns_), wards_.merge(own->wards_), plans_.merge(own->plans_);
        planned_.merge(own->planned_), along_.merge(own->along_), joined_.merge(own->joined_), roots_.merge(own->roots_), districts_.merge(own->districts_);
        shores_.merge(own->shores_);
    }
}

} // namespace be::world
