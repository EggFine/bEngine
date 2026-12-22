#include "Modules/World/Noise.hpp"
#include "Modules/World/Route.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>

namespace be::world {
namespace {

// Every link is routed and graded on its own, so where two run together or
// cross they are a few metres apart, across and in height. Here the lesser of
// the two gives way: its vertices by the bigger road move onto that one, and
// its height eases back to its own on the way from there. What a vertex does
// depends only on the roads around it, so any part of a road can be laid
// without the rest.

constexpr int64_t Cell = 256 * Metre;
constexpr int64_t Nearby = 100 * Metre; // Covers a merge, a crossing and a road that has moved itself.
// How near a road comes before it joins the bigger one. Railways cannot turn
// off as sharply.
constexpr int64_t Merge[LinkKindCount] = {300, 300, 120};
// The furthest along a road that a junction changes its height, and the grade
// that takes on top of its own, in parts per thousand.
constexpr int64_t Reach = 800 * Metre;
constexpr int64_t Ease[LinkKindCount] = {20, 30, 6};
// A road this far above another in a tunnel leaves it alone, centimetres.
constexpr int32_t Headroom = 900;
constexpr size_t Alongside = 16; // Vertices to look ahead for the mouth of that tunnel.

int64_t apart(int64_t ax, int64_t az, int64_t bx, int64_t bz) {
    return int64_t(isqrt(uint64_t((bx - ax) * (bx - ax) + (bz - az) * (bz - az))));
}

} // namespace

bool Generator::leads(const Link& a, const Link& b) {
    constexpr int Rank[LinkKindCount] = {1, 0, 2}; // A railway cannot climb to meet a road.
    if (a.kind != b.kind) return Rank[int(a.kind)] > Rank[int(b.kind)];
    // In no order a map would show: a long chain of roads that each wait for
    // the next one would have to be laid at once.
    const uint64_t ha = det::child(a.from, a.to), hb = det::child(b.from, b.to);
    return ha != hb ? ha > hb : std::pair(a.from, a.to) > std::pair(b.from, b.to);
}

Generator::Laying& Generator::laying(const Link& l) {
    Laying& y = laid_[&l];
    if (!y.along.empty()) return y;
    const size_t n = l.points.size();
    y.along.resize(n), y.joins.resize(n), y.points = l.points, y.known.resize(n);
    for (size_t i = 1; i < n; ++i) y.along[i] = y.along[i - 1] + apart(l.points[i - 1].gx, l.points[i - 1].gz, l.points[i].gx, l.points[i].gz);
    return y;
}

const std::vector<Generator::Leg>& Generator::legsNear(int64_t gx, int64_t gz) {
    const int64_t cx = floorDiv(gx, Cell), cz = floorDiv(gz, Cell);
    const uint64_t key = cellKey(cx, cz);
    if (const auto it = legs_.find(key); it != legs_.end()) return it->second;
    const int64_t x0 = cx * Cell - Nearby, z0 = cz * Cell - Nearby, x1 = (cx + 1) * Cell + Nearby, z1 = (cz + 1) * Cell + Nearby;
    std::vector<Leg> out;
    for (const Link* l : linksNear(x0, z0, x1, z1))
        for (size_t i = 0; i + 1 < l->points.size(); ++i) {
            const LinkPoint &a = l->points[i], &b = l->points[i + 1];
            if ((a.flags & Streets) || std::min(a.gx, b.gx) > x1 || std::max(a.gx, b.gx) < x0 || std::min(a.gz, b.gz) > z1 || std::max(a.gz, b.gz) < z0) continue;
            out.push_back({l, i});
        }
    return legs_.emplace(key, std::move(out)).first->second;
}

// Where vertex k of a link meets another link: the nearest point of that one
// if it is near enough, or where the two cross if this is the vertex next to
// the crossing.
bool Generator::meets(const Link& l, size_t k, const Leg& leg, Touch& out) {
    const LinkPoint& p = l.points[k];
    const LinkPoint &ra = leg.link->points[leg.i], &rb = leg.link->points[leg.i + 1];
    if (std::min(ra.gx, rb.gx) > p.gx + Nearby || std::max(ra.gx, rb.gx) < p.gx - Nearby || std::min(ra.gz, rb.gz) > p.gz + Nearby || std::max(ra.gz, rb.gz) < p.gz - Nearby) return false;
    const Join ja = join(*leg.link, leg.i), jb = join(*leg.link, leg.i + 1);
    if (ja.by && ja.by == jb.by) return false; // A third road carries it here.
    const int64_t ax = ja.by ? ja.gx : ra.gx, az = ja.by ? ja.gz : ra.gz, bx = jb.by ? jb.gx : rb.gx, bz = jb.by ? jb.gz : rb.gz;
    const int64_t dx = bx - ax, dz = bz - az;
    const int64_t t = clampFixed(((p.gx - ax) * dx + (p.gz - az) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
    out = {leg, t, ax + dx * t / One, az + dz * t / One, 0};
    out.off = apart(p.gx, p.gz, out.gx, out.gz);
    if (out.off <= Merge[int(l.kind)]) return true;
    for (const size_t o : {k - 1, k + 1}) {
        if (o >= l.points.size() || (l.points[std::min(k, o)].flags & Streets)) continue;
        const int64_t ex = l.points[o].gx - p.gx, ez = l.points[o].gz - p.gz, turn = ex * dz - ez * dx;
        if (turn == 0) continue;
        const int64_t u = ((ax - p.gx) * dz - (az - p.gz) * dx) * One / turn, v = ((ax - p.gx) * ez - (az - p.gz) * ex) * One / turn;
        if (u < 0 || v < 0 || v > One || (o > k ? u > One / 2 : u >= One / 2)) continue;
        out.t = v, out.gx = ax + dx * v / One, out.gz = az + dz * v / One, out.off = apart(p.gx, p.gz, out.gx, out.gz);
        return true;
    }
    return false;
}

bool Generator::meets(const Link& l, size_t k, const Link& other, Touch& out) {
    bool found = false;
    for (const Leg& leg : legsNear(l.points[k].gx, l.points[k].gz)) {
        Touch t;
        if (leg.link == &other && meets(l, k, leg, t) && (!found || t.off < out.off)) out = t, found = true;
    }
    return found;
}

int32_t Generator::heightAt(const Touch& t) {
    const int64_t a = laidHeight(*t.leg.link, t.leg.i), b = laidHeight(*t.leg.link, t.leg.i + 1);
    return int32_t(a + (b - a) * t.t / One);
}

// Whether one of the two is in a tunnel there and the other passes well over it.
bool Generator::passes(const Link& l, size_t k, const Touch& t) {
    const int64_t rise = int64_t(l.points[k].height) - heightAt(t);
    if (rise >= Headroom) return laidFlags(*t.leg.link, t.leg.i) & Tunnel;
    return -rise >= Headroom && (l.points[k].flags & Tunnel) && k > 0 && (l.points[k - 1].flags & Tunnel);
}

const Generator::Join& Generator::join(const Link& l, size_t k) {
    Laying& y = laying(l);
    Join& out = y.joins[k];
    if (y.known[k] & 1) return out;
    y.known[k] |= 1;
    // The nearest stretch of every bigger road here, the biggest road first.
    std::vector<Touch> touches;
    for (const Leg& leg : legsNear(l.points[k].gx, l.points[k].gz)) {
        Touch t;
        if (leg.link == &l || !leads(*leg.link, l) || !meets(l, k, leg, t)) continue;
        const auto same = std::ranges::find_if(touches, [&](const Touch& o) { return o.leg.link == leg.link; });
        if (same == touches.end()) touches.push_back(t);
        else if (t.off < same->off) *same = t;
    }
    std::ranges::sort(touches, [](const Touch& a, const Touch& b) { return leads(*a.leg.link, *b.leg.link); });
    for (const Touch& t : touches) {
        // One may pass over the other in its tunnel, unless the two run
        // together from outside its mouth.
        const auto clear = [&] {
            if (!passes(l, k, t)) return false;
            for (const bool ahead : {false, true})
                for (size_t n = 1; n <= Alongside; ++n) {
                    const size_t m = ahead ? k + n : k - n;
                    Touch o;
                    if (m >= l.points.size() || !meets(l, m, *t.leg.link, o)) break;
                    if (!passes(l, m, o)) return false;
                }
            return true;
        };
        if (clear()) continue;
        out = {t.leg.link, t.gx, t.gz, heightAt(t), (laidFlags(*t.leg.link, t.leg.i) & Tunnel) != 0};
        break;
    }
    return out;
}

int32_t Generator::laidHeight(const Link& l, size_t i) {
    Laying& y = laying(l);
    int32_t& height = y.points[i].height;
    if (y.known[i] & 2) return height;
    y.known[i] |= 2;
    if (const Join& j = join(l, i); j.by) return height = j.height;
    // The junctions before and after, as far as they matter.
    const auto junction = [&](bool ahead) {
        for (size_t m = i;;) {
            if (ahead ? m + 1 == l.points.size() || (l.points[m].flags & Streets) : m == 0 || (l.points[m - 1].flags & Streets)) return l.points.size();
            m += ahead ? 1 : size_t(-1);
            if (std::abs(y.along[m] - y.along[i]) > Reach) return l.points.size();
            if (join(l, m).by) return m;
        }
    };
    const size_t before = junction(false), after = junction(true), none = l.points.size();
    const int32_t own = height;
    int64_t change = 0;
    for (const size_t m : {before, after}) {
        if (m == none) continue;
        const int64_t off = join(l, m).height - l.points[m].height, d = std::abs(y.along[m] - y.along[i]);
        int64_t over = std::clamp<int64_t>(std::abs(off) * 100 / Ease[int(l.kind)], 20 * Metre, Reach);
        if (before != none && after != none) over = std::min(over, y.along[after] - y.along[before]);
        if (d < over) change += off * (over - d) / over;
    }
    height = own + int32_t(change);
    // A bridge stays clear of the water.
    if (change < 0)
        for (const size_t m : {i - 1, i}) {
            if (m + 1 >= l.points.size() || !(l.points[m].flags & Bridge)) continue;
            const LinkPoint &a = l.points[m], &b = l.points[m + 1];
            const int64_t run = std::max<int64_t>(1, y.along[m + 1] - y.along[m]);
            for (int64_t t = 0; t <= run; t += 10 * Metre)
                if (const Sample s = sample(a.gx + (b.gx - a.gx) * t / run, a.gz + (b.gz - a.gz) * t / run); s.water)
                    height = std::max(height, std::min(own, s.level + BridgeClearance / 2));
        }
    return height;
}

uint8_t Generator::laidFlags(const Link& l, size_t i) {
    Laying& y = laying(l);
    uint8_t& flags = y.points[i].flags;
    if (y.known[i] & 4) return flags;
    y.known[i] |= 4;
    if (i + 1 == l.points.size() || (flags & Streets)) return flags;
    const Join ja = join(l, i), jb = join(l, i + 1);
    if (ja.by && ja.by == jb.by) {
        // What matters is whether the other road is in a tunnel where this
        // one leaves it.
        const bool leaves = i + 2 < l.points.size() && join(l, i + 2).by != jb.by;
        return flags = uint8_t(Shared | ((leaves ? jb.under : ja.under) ? Tunnel : 0));
    }
    const int32_t ha = laidHeight(l, i), hb = laidHeight(l, i + 1);
    const LinkPoint a{ja.by ? ja.gx : l.points[i].gx, ja.by ? ja.gz : l.points[i].gz, ha, 0}, b{jb.by ? jb.gx : l.points[i + 1].gx, jb.by ? jb.gz : l.points[i + 1].gz, hb, 0};
    if (ja.by || jb.by) flags = overWater(*this, a, b);
    else if (ha == l.points[i].height && hb == l.points[i + 1].height) return flags;
    flags &= Bridge | Culvert;
    // It cannot leave an open road by a tunnel.
    const bool open = (ja.by && !ja.under) || (jb.by && !jb.under);
    if (!flags && !open && sample(a.gx, a.gz).height - ha > TunnelDepth && sample(b.gx, b.gz).height - hb > TunnelDepth) flags = Tunnel;
    return flags;
}

LinkPoint Generator::laid(const Link& l, size_t i) {
    const Join j = join(l, i);
    LinkPoint p = l.points[i];
    if (j.by) p.gx = j.gx, p.gz = j.gz;
    p.height = laidHeight(l, i), p.flags = laidFlags(l, i);
    return p;
}

} // namespace be::world
