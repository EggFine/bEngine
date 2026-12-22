#include "Modules/World/Names.hpp"

#include "Modules/World/Noise.hpp"
#include "Modules/World/Spot.hpp"

#include <queue>
#include <tuple>
#include <unordered_set>

// The signs inside a town that lead out of it. A town signs the same few
// places everywhere, so whoever follows one name from junction to junction
// comes to the road that leads there.
namespace be::world {
namespace {

enum Tag : uint64_t { Outward = 0x4a3e20 };

constexpr int64_t Touch = 10;      // Streets that come this close meet.
constexpr int64_t SamePlace = 30;  // Corners this close are one.
constexpr int64_t Bucket = 2560;   // Squares to look streets up by.
constexpr int64_t RoadReach = 600; // A road starts at most this far from its street.
constexpr int64_t Alongside = 150; // Closer than this a road runs along a street.
constexpr int64_t SideStreet = 3;  // Way along a side street counts this many times.
constexpr size_t MostPlaces = 4;

// The streets of a town, and where they meet.
struct Net {
    struct Cut { int64_t at; int node; };
    struct Line { Spot a, b; bool arterial; int64_t length; std::vector<Cut> cuts; };
    // From one corner to the next: its direction, and its own number there.
    struct Arm { int to, twin; bool arterial; int64_t length, ux, uz, line; }; // `line`: how far its street runs straight on.

    std::vector<Line> lines;
    std::vector<Spot> nodes;
    std::vector<std::vector<Arm>> arms;
    std::unordered_map<uint64_t, std::vector<int>> linesAt, nodesAt;

    void add(const std::array<int64_t, 4>& l, bool arterial) {
        const Line n{{l[0], l[1]}, {l[2], l[3]}, arterial, apart({l[0], l[1]}, {l[2], l[3]}), {}};
        if (n.length < 2 * Touch) return;
        for (int64_t z = floorDiv(std::min(l[1], l[3]) - Touch, Bucket); z <= floorDiv(std::max(l[1], l[3]) + Touch, Bucket); ++z)
            for (int64_t x = floorDiv(std::min(l[0], l[2]) - Touch, Bucket); x <= floorDiv(std::max(l[0], l[2]) + Touch, Bucket); ++x) linesAt[cellKey(x, z)].push_back(int(lines.size()));
        lines.push_back(n);
    }

    int node(Spot p) {
        constexpr int64_t Square = 2 * SamePlace;
        const int64_t cx = floorDiv(p.x, Square), cz = floorDiv(p.z, Square);
        for (int64_t z = cz - 1; z <= cz + 1; ++z)
            for (int64_t x = cx - 1; x <= cx + 1; ++x)
                if (const auto it = nodesAt.find(cellKey(x, z)); it != nodesAt.end())
                    for (const int n : it->second)
                        if (apart(nodes[size_t(n)], p) <= SamePlace) return n;
        nodesAt[cellKey(cx, cz)].push_back(int(nodes.size()));
        nodes.push_back(p);
        return int(nodes.size()) - 1;
    }

    // Lines in the squares a rectangle touches, in order.
    std::vector<int> near(int64_t x0, int64_t z0, int64_t x1, int64_t z1) const {
        std::vector<int> out;
        for (int64_t z = floorDiv(z0, Bucket); z <= floorDiv(z1, Bucket); ++z)
            for (int64_t x = floorDiv(x0, Bucket); x <= floorDiv(x1, Bucket); ++x)
                if (const auto it = linesAt.find(cellKey(x, z)); it != linesAt.end()) out.insert(out.end(), it->second.begin(), it->second.end());
        std::ranges::sort(out);
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    void meet(Line& p, Line& q) {
        bool touch = false;
        const auto end = [&](Line& self, Line& other, Spot e, int64_t at) {
            const int64_t t = share(other.a, other.b, e);
            if (apart(between(other.a, other.b, t), e) > Touch) return;
            const int n = node(e);
            self.cuts.push_back({at, n}), other.cuts.push_back({other.length * t / One, n});
            touch = true;
        };
        end(p, q, p.a, 0), end(p, q, p.b, p.length), end(q, p, q.a, 0), end(q, p, q.b, q.length);
        if (touch) return;
        const int64_t ax = p.b.x - p.a.x, az = p.b.z - p.a.z, bx = q.b.x - q.a.x, bz = q.b.z - q.a.z, cx = q.a.x - p.a.x, cz = q.a.z - p.a.z;
        int64_t d = ax * bz - az * bx, s = cx * bz - cz * bx, t = cx * az - cz * ax;
        if (d < 0) d = -d, s = -s, t = -t;
        if (d == 0 || s < 0 || s > d || t < 0 || t > d) return;
        const int n = node(between(p.a, p.b, s * One / d));
        p.cuts.push_back({p.length * s / d, n}), q.cuts.push_back({q.length * t / d, n});
    }
    void meet() {
        for (size_t n = 0; n < lines.size(); ++n) {
            const Line& l = lines[n];
            for (const int o : near(std::min(l.a.x, l.b.x) - Touch, std::min(l.a.z, l.b.z) - Touch, std::max(l.a.x, l.b.x) + Touch, std::max(l.a.z, l.b.z) + Touch))
                if (size_t(o) < n) meet(lines[n], lines[size_t(o)]);
        }
    }

    // The place on a street nearest to a point, if any is near.
    struct Hit { int line = -1; int64_t t = 0, off = RoadReach + 1; };
    Hit nearest(Spot p) const {
        Hit best;
        for (const int n : near(p.x - RoadReach, p.z - RoadReach, p.x + RoadReach, p.z + RoadReach)) {
            const Line& l = lines[size_t(n)];
            const int64_t s = share(l.a, l.b, p), d = apart(between(l.a, l.b, s), p);
            if (d < best.off) best = {n, s, d};
        }
        return best;
    }
    int enter(const Hit& h) {
        Line& l = lines[size_t(h.line)];
        const int n = node(between(l.a, l.b, h.t));
        l.cuts.push_back({l.length * h.t / One, n});
        return n;
    }

    void link() {
        arms.resize(nodes.size());
        for (Line& l : lines) {
            std::ranges::stable_sort(l.cuts, {}, &Cut::at);
            int64_t ux, uz;
            direction(l.b.x - l.a.x, l.b.z - l.a.z, ux, uz);
            for (size_t k = 1; k < l.cuts.size(); ++k) {
                const Cut a = l.cuts[k - 1], b = l.cuts[k];
                if (a.node == b.node) continue;
                auto &from = arms[size_t(a.node)], &to = arms[size_t(b.node)];
                const int64_t length = std::max<int64_t>(1, b.at - a.at);
                from.push_back({b.node, int(to.size()), l.arterial, length, ux, uz, l.length - a.at});
                to.push_back({a.node, int(from.size()) - 1, l.arterial, length, -ux, -uz, b.at});
            }
        }
    }
};

// Where a road out of the town starts, and which way it goes from there.
struct Exit { const Link* link; int node; int64_t length, ux, uz; };
struct Place { uint64_t key; bool highway; int64_t far; Spot way; std::vector<Exit> exits; };

// The way from every corner to one place.
struct Tree {
    uint64_t place;
    std::vector<int64_t> cost, length; // What it counts, and what one walks.
    std::vector<int> next;             // The arm to take; -1 where the road starts.
    std::vector<const Exit*> exit;     // The one it leads to.
};

Tree waysTo(const Net& net, const Place& place) {
    const size_t n = net.nodes.size();
    Tree t{place.key, std::vector<int64_t>(n, INT64_MAX), std::vector<int64_t>(n), std::vector<int>(n, -1), std::vector<const Exit*>(n)};
    std::priority_queue<std::pair<int64_t, int>, std::vector<std::pair<int64_t, int>>, std::greater<>> open;
    for (const Exit& e : place.exits)
        if (const size_t k = size_t(e.node); e.length < t.cost[k]) t.cost[k] = t.length[k] = e.length, t.exit[k] = &e, open.push({e.length, e.node});
    while (!open.empty()) {
        const auto [cost, at] = open.top();
        open.pop();
        if (cost != t.cost[size_t(at)]) continue;
        for (const Net::Arm& a : net.arms[size_t(at)]) {
            const size_t k = size_t(a.to);
            const int64_t c = cost + a.length * (a.arterial ? 1 : SideStreet);
            if (c >= t.cost[k]) continue;
            t.cost[k] = c, t.length[k] = t.length[size_t(at)] + a.length, t.next[k] = a.twin, t.exit[k] = t.exit[size_t(at)];
            open.push({c, a.to});
        }
    }
    return t;
}

} // namespace

Arrow Names::turn(int64_t hx, int64_t hz, int64_t gx, int64_t gz) {
    const int64_t ahead = (hx * gx + hz * gz) / Unit, left = (hx * gz - hz * gx) / Unit;
    return ahead > std::abs(left) ? Arrow::Ahead : left > 0 ? Arrow::Left : Arrow::Right;
}

// What stands before the junctions of a town, by the square of each junction.
const Names::Guide& Names::guide(const Settlement& s) {
    const uint64_t key = s.key();
    if (const auto it = guides_.find(key); it != guides_.end()) return it->second;
    Guide& out = guides_[key];

    // All of its streets but the alleys and what the plots bring, which would
    // take far longer to work out.
    Net net;
    const auto mine = [&](int64_t i, int64_t j) { return world_->district(i, j).built && world_->district(i, j).settlement == key; };
    const auto root = world_->rootOf(key, s.gx, s.gz);
    std::vector<std::array<int64_t, 2>> cells;
    std::unordered_set<uint64_t> seen;
    const auto visit = [&](int64_t i, int64_t j) {
        if (seen.insert(cellKey(i, j)).second && mine(i, j)) cells.push_back({i, j});
    };
    visit(root.i, root.j);
    for (size_t n = 0; n < cells.size(); ++n) {
        const auto [i, j] = cells[n];
        visit(i + 1, j), visit(i - 1, j), visit(i, j + 1), visit(i, j - 1);
        const auto& d = world_->district(i, j);
        for (const auto& l : d.streets) net.add(l, false);
        // Its four sides, each once. As in a superblock one with blocks on
        // both sides is an arterial.
        const struct { int64_t i, j; int side; int64_t oi, oj; size_t here, there; bool own; } sides[4] = {
            {i, j, 0, i, j - 1, 0, 2, true}, {i, j, 3, i - 1, j, 3, 1, true}, {i, j + 1, 0, i, j + 1, 2, 0, false}, {i + 1, j, 3, i + 1, j, 1, 3, false}};
        for (const auto& b : sides) {
            if (!b.own && mine(b.oi, b.oj)) continue;
            const auto& o = world_->district(b.oi, b.oj);
            const bool arterial = d.side[b.here] && o.built && o.side[b.there];
            for (const auto& run : world_->along(b.i, b.j, b.side)) net.add(run.line, arterial);
        }
    }
    net.meet();

    // Where one can go from here.
    std::vector<Place> places;
    for (const Link* l : world_->roadsOf(s)) {
        const Road& r = laid(*l);
        const bool starts = l->from == key;
        const int way = starts ? 1 : -1, last = int(r.points.size()) - 1;
        const auto by = [&](int k) { return net.nearest({r.points[size_t(k)].gx, r.points[size_t(k)].gz}); };
        // A road that runs along the streets at first is taken where it
        // leaves them.
        int k = starts ? 0 : last;
        Net::Hit from = by(k);
        if (from.line < 0) continue;
        for (int n = k + way; n > 0 && n < last; n += way) {
            const Net::Hit h = by(n);
            if (h.line < 0 || h.off > Alongside) break;
            k = n, from = h;
        }
        const LinkPoint& p = r.points[size_t(k)];
        const int64_t length = (starts ? r.along.back() - r.along[size_t(k)] : r.along[size_t(k)]) + from.off, far = length + apart({s.gx, s.gz}, {p.gx, p.gz});
        if (length < 300) continue;
        const Stand go = at(r, r.along[size_t(k)] + way * 150);
        const int node = net.enter(from);
        const uint64_t to = starts ? l->to : l->from;
        auto it = std::ranges::find(places, to, &Place::key);
        if (it == places.end()) places.push_back({to, false, INT64_MAX, {}, {}}), it = places.end() - 1;
        it->highway |= l->kind == LinkKind::Highway;
        if (far < it->far) it->far = far, it->way = {p.gx - s.gx, p.gz - s.gz};
        it->exits.push_back({l, node, length, way * go.ux, way * go.uz});
    }
    net.link();
    // Highways first, then what is near; at first only ways that part by 40
    // degrees and more, so that there is one for every side of the town.
    std::ranges::sort(places, {}, [](const Place& p) { return std::tuple(!p.highway, p.far, p.key); });
    std::vector<const Place*> chosen;
    for (const bool apartOnly : {true, false})
        for (const Place& p : places) {
            if (chosen.size() == MostPlaces || std::ranges::find(chosen, &p) != chosen.end()) continue;
            const bool beside = std::ranges::any_of(chosen, [&](const Place* o) {
                const int64_t lengths = std::max<int64_t>(1, apart({}, p.way) * apart({}, o->way));
                return (p.way.x * o->way.x + p.way.z * o->way.z) * 100 > 77 * lengths;
            });
            if (!apartOnly || !beside) chosen.push_back(&p);
        }
    std::vector<Tree> trees;
    for (const Place* p : chosen) trees.push_back(waysTo(net, *p));

    // Which way a place lies at a corner, for those who do not come from there.
    const auto onward = [&](const Tree& t, int at, int64_t& ux, int64_t& uz) {
        const int k = t.next[size_t(at)];
        if (k < 0) ux = t.exit[size_t(at)]->ux, uz = t.exit[size_t(at)]->uz;
        else ux = net.arms[size_t(at)][size_t(k)].ux, uz = net.arms[size_t(at)][size_t(k)].uz;
    };
    const auto junction = [&](int n) { return std::ranges::count_if(net.arms[size_t(n)], &Net::Arm::arterial) >= 3; };
    const auto sign = [&](int n, int arm) {
        const Net::Arm& a = net.arms[size_t(n)][size_t(arm)];
        Approach p{net.nodes[size_t(n)].x, net.nodes[size_t(n)].z, a.ux, a.uz, a.length, a.line, {}};
        for (const Tree& t : trees) {
            if (t.cost[size_t(n)] == INT64_MAX || t.next[size_t(n)] == arm) continue;
            int64_t gx, gz;
            onward(t, n, gx, gz);
            if ((a.ux * gx + a.uz * gz) / Unit > Unit * 9 / 10) continue; // A road that starts back the way one came.
            p.lines.push_back({settlement(t.place), turn(-a.ux, -a.uz, gx, gz), int32_t(t.length[size_t(n)] / 10), t.place, road(*t.exit[size_t(n)]->link)});
        }
        if (p.lines.empty()) return;
        std::ranges::stable_sort(p.lines, {}, [](const SignLine& l) { return std::pair(l.arrow, l.metres); });
        out[cellKey(floorDiv(p.gx, SuperblockSize), floorDiv(p.gz, SuperblockSize))].push_back(std::move(p));
    };
    // Before every junction of arterials, and wherever else the way from one
    // of those to a place turns.
    std::vector<std::vector<bool>> signed_(net.nodes.size());
    for (size_t n = 0; n < net.nodes.size(); ++n) signed_[n].resize(net.arms[n].size());
    for (size_t n = 0; n < net.nodes.size(); ++n) {
        if (!junction(int(n))) continue;
        for (size_t a = 0; a < net.arms[n].size(); ++a)
            if (net.arms[n][a].arterial) signed_[n][a] = true, sign(int(n), int(a));
    }
    for (const Tree& t : trees) {
        std::vector<bool> walked(net.nodes.size());
        for (size_t start = 0; start < net.nodes.size(); ++start) {
            if (!junction(int(start)) || t.cost[start] == INT64_MAX) continue;
            for (int at = int(start); !walked[size_t(at)] && t.next[size_t(at)] >= 0;) {
                walked[size_t(at)] = true;
                const Net::Arm& a = net.arms[size_t(at)][size_t(t.next[size_t(at)])];
                at = a.to;
                int64_t gx, gz;
                onward(t, at, gx, gz);
                if (signed_[size_t(at)][size_t(a.twin)] || turn(a.ux, a.uz, gx, gz) == Arrow::Ahead) continue;
                signed_[size_t(at)][size_t(a.twin)] = true;
                sign(at, a.twin);
            }
        }
    }
    return out;
}

// Puts up the signs before the junctions of one square: at the outer edge of
// the pavement, on the right, clear of the poles by the kerb.
const std::vector<RoadSign>& Names::outward(const Settlement& s, int64_t i, int64_t j) {
    const uint64_t key = det::child(s.key(), i, j);
    if (const auto it = outward_.find(key); it != outward_.end()) return it->second;
    std::vector<RoadSign> out;
    const Guide& all = guide(s);
    if (const auto found = all.find(cellKey(i, j)); found != all.end()) {
        std::vector<const Street*> near;
        for (int64_t z = j - 1; z <= j + 1; ++z)
            for (int64_t x = i - 1; x <= i + 1; ++x)
                for (const Street& t : world_->superblock(x, z).streets) near.push_back(&t);
        for (const Approach& a : found->second) {
            const int64_t hx = -a.ux, hz = -a.uz;
            const auto stands = [&](int64_t back, int64_t room, int right) {
                const Spot middle{a.gx + a.ux * back / Unit, a.gz + a.uz * back / Unit};
                const auto on = std::ranges::find_if(near, [&](const Street* t) { return t->kind != StreetKind::Alley && offMiddle(*t, middle) <= 15; });
                if (back + 60 > room || on == near.end()) return false;
                const int64_t side = right * ((*on)->width / 2 - ((*on)->kind == StreetKind::Arterial ? 14 : 5));
                const Spot foot{middle.x + hz * side / Unit, middle.z - hx * side / Unit};
                if (std::ranges::any_of(near, [&](const Street* t) { return t != *on && offMiddle(*t, foot) <= t->width / 2 + 9; })) return false;
                const Sample g = world_->sample(foot.x, foot.z);
                if (g.water || world_->sample(middle.x, middle.z).water) return false; // On a bridge.
                RoadSign sign;
                sign.kind = SignKind::Directions, sign.gx = foot.x, sign.gz = foot.z, sign.height = g.height;
                sign.dirX = int32_t(hz), sign.dirZ = int32_t(-hx);
                sign.lines = a.lines;
                for (SignLine& l : sign.lines) l.metres += int32_t(back / 10);
                sign.key = det::child(det::child(world_->seed(), Outward), foot.x, foot.z);
                out.push_back(std::move(sign));
                return true;
            };
            // Some 40 m ahead, further off where something is in the way, or
            // else closer. Failing that before a side street close to the
            // junction, or on the left.
            bool up = false;
            for (const int right : {1, -1})
                for (const int64_t room : {a.length, a.line}) {
                    for (int64_t back = 400; back <= Before && !up; back += 40) up = stands(back, room, right);
                    for (int64_t back = 360; back >= 200 && !up; back -= 40) up = stands(back, room, right);
                }
        }
    }
    return outward_.emplace(key, std::move(out)).first->second;
}

} // namespace be::world
