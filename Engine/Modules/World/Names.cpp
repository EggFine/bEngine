#include "Modules/World/Names.hpp"

#include "Modules/World/NameLists.hpp"
#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

#include <map>

namespace be::world {
namespace {

enum Tag : uint64_t { Cities = 0x4a3e01, Towns, Villages, Highways, Rurals, Avenues, Streets_, Marks, Boards, Posts };

struct Spot { int64_t x = 0, z = 0; };
int64_t apart(Spot a, Spot b) { return int64_t(isqrt(uint64_t((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)))); }

// How far along a stretch, fixed point, a point is, and how far off it.
int64_t share(Spot a, Spot b, Spot p) {
    const int64_t dx = b.x - a.x, dz = b.z - a.z;
    return std::clamp<int64_t>(((p.x - a.x) * dx + (p.z - a.z) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
}
Spot between(Spot a, Spot b, int64_t t) { return {a.x + (b.x - a.x) * t / One, a.z + (b.z - a.z) * t / One}; }
int64_t offMiddle(const Street& s, Spot p) {
    const Spot a{s.ax, s.az}, b{s.bx, s.bz};
    return apart(between(a, b, share(a, b, p)), p);
}

// The region cell a settlement's key was made from, see Settlement::key.
void cellOf(uint64_t key, int64_t& cx, int64_t& cz) {
    cz = int64_t(uint64_t(key >> 8) << 36) >> 36;                   // 28 bits, signed.
    const uint64_t low = uint64_t(uint32_t(cz)) << 8;
    cx = int64_t((key ^ low) >> 36 << 36) >> 36;
}

// The first letter, three bytes of UTF-8.
std::string initial(const std::string& s) { return s.substr(0, 3); }

} // namespace

std::string_view name(SignKind k) {
    static constexpr std::string_view names[SignKindCount] = {"directions", "place", "distance", "street"};
    return names[size_t(k)];
}

// Cells are numbered within squares of 98 km, and every number has a word of
// its own, so no name comes twice within that distance.
std::string Names::plain(const Settlement& s) {
    const uint64_t seed = world_->seed();
    const auto slot = [&](int64_t step, int64_t square) {
        return size_t(floorMod(floorDiv(s.cellX, step), square) * square + floorMod(floorDiv(s.cellZ, step), square));
    };
    const auto pick = [&](const std::vector<std::string>& pool, Tag tag, size_t n) { return pool[lists::shuffled(det::child(seed, tag), n, pool.size())]; };
    switch (s.kind) {
    // Of four cells that touch only one is the centre of a city.
    case SettlementKind::City: return pick(lists::cities(), Cities, slot(2, 16));
    case SettlementKind::Town: return pick(lists::towns(), Towns, slot(1, 32));
    default: return pick(lists::villages(), Villages, slot(1, 32) * 4 + s.id % 4);
    }
}

std::string Names::settlement(const Settlement& s) {
    return plain(s) + (s.kind == SettlementKind::City ? "市" : s.kind == SettlementKind::Town ? "镇" : "村");
}

const Settlement* Names::find(uint64_t key) {
    int64_t cx, cz;
    cellOf(key, cx, cz);
    for (const Settlement& s : world_->settlements(cx, cz))
        if (s.key() == key) return &s;
    return nullptr;
}

std::string Names::settlement(uint64_t key) {
    const Settlement* s = find(key);
    return s ? settlement(*s) : std::string();
}

std::string Names::road(const Link& l) {
    const Settlement *a = find(l.from), *b = find(l.to);
    if (!a || !b) return {};
    if (l.kind == LinkKind::Rail) return initial(plain(*a)) + initial(plain(*b)) + "线";
    // The how manieth of its kind that starts in its cell.
    int64_t nth = 0;
    for (const Link* o : world_->links(a->cellX, a->cellZ)) {
        if (o->from == l.from && o->to == l.to && o->kind == l.kind) break;
        nth += o->kind == l.kind;
    }
    const bool highway = l.kind == LinkKind::Highway;
    const int64_t square = highway ? 16 : 12, each = highway ? 3 : 6, numbers = highway ? 900 : 999, first = highway ? 100 : 1;
    const int64_t slot = (floorMod(a->cellX, square) * square + floorMod(a->cellZ, square)) * each + nth % each;
    const std::string n = std::to_string(first + int64_t(lists::shuffled(det::child(world_->seed(), highway ? Highways : Rurals), size_t(slot), size_t(numbers))));
    return (highway ? "S" : "X") + std::string(3 - n.size(), '0') + n;
}

const Superblock* Names::owner(int64_t gx, int64_t gz, const std::function<bool(const Superblock&)>& holds) {
    const int64_t i = floorDiv(gx, SuperblockSize), j = floorDiv(gz, SuperblockSize);
    for (int64_t z = j - 1; z <= j + 1; ++z)
        for (int64_t x = i - 1; x <= i + 1; ++x)
            if (const Superblock& s = world_->superblock(x, z); s.built && holds(s)) return &s;
    return nullptr;
}

// The name of an arterial or a local street of a superblock. Arterials and
// local streets follow lines numbered across the whole world, so each stretch
// knows by its place which street it is part of.
std::string Names::through(const Superblock& sb, const Street& s) {
    const uint64_t seed = det::child(world_->seed(), sb.settlement);
    const Spot middle{(s.ax + s.bx) / 2, (s.az + s.bz) / 2};
    const Region region = Region(sb.region);
    if (s.kind == StreetKind::Arterial) {
        Spot corner, east, north;
        world_->latticeNode(sb.i, sb.j, corner.x, corner.z);
        world_->latticeNode(sb.i + 1, sb.j, east.x, east.z);
        world_->latticeNode(sb.i, sb.j + 1, north.x, north.z);
        const bool upright = apart(between(corner, north, share(corner, north, middle)), middle) < apart(between(corner, east, share(corner, east, middle)), middle);
        const size_t slot = size_t(floorMod(upright ? sb.i : sb.j, 24) * 2 + upright);
        const auto& pool = lists::avenues();
        const Settlement* town = find(sb.settlement);
        return pool[lists::shuffled(det::child(seed, Avenues), slot, pool.size())] + (town && town->kind == SettlementKind::City ? "大道" : "路");
    }
    const urban::Line line = urban::nearestLine(world_->seed(), region, s);
    if (line.off > urban::style(region).block / 5) { // None of the lines: it runs along the water.
        const auto& pool = lists::quays();
        return pool[size_t(det::child(seed, uint64_t(Avenues) + 1) % pool.size())] + "路";
    }
    const int64_t kind = region == Region::NewCity ? 0 : region == Region::OldCity ? 1 : region == Region::Town ? 2 : 3;
    const size_t slot = size_t((kind * 2 + line.upright) * 64 + floorMod(line.number, 64));
    const auto& pool = lists::streets();
    const size_t word = lists::shuffled(det::child(seed, Streets_), slot, pool.size());
    return pool[word] + (region != Region::NewCity && word % 2 ? "街" : "路");
}

const Names::Town& Names::town(const Superblock& sb) {
    const uint64_t key = cellKey(sb.i, sb.j);
    if (const auto it = towns_.find(key); it != towns_.end()) return it->second;
    Town out;
    out.streets.resize(sb.streets.size());
    // Alleys are numbered along the street they start from: through its
    // superblocks, and in each from one end to the other.
    struct Side { size_t alley; const Superblock* by; const Street* from; int64_t at; };
    std::map<std::string, std::vector<Side>> rows;
    const Superblock* near[3] = {&sb, &world_->superblock(sb.i, sb.j + 1), &world_->superblock(sb.i + 1, sb.j)};
    for (size_t n = 0; n < sb.streets.size(); ++n) {
        const Street& s = sb.streets[n];
        if (s.kind != StreetKind::Alley) {
            out.streets[n] = through(sb, s);
            continue;
        }
        if (Region(sb.region) == Region::NewCity) continue;
        for (const Spot end : {Spot{s.ax, s.az}, Spot{s.bx, s.bz}}) {
            Side found{n, nullptr, nullptr, 0};
            for (const Superblock* b : near)
                for (const Street& o : b->streets)
                    if (o.kind != StreetKind::Alley && (b == &sb || o.kind == StreetKind::Arterial) && offMiddle(o, end) <= 8 && !found.from) found.by = b, found.from = &o;
            if (!found.from) continue;
            const bool upright = std::abs(found.from->bz - found.from->az) > std::abs(found.from->bx - found.from->ax);
            found.at = upright ? end.z : end.x;
            rows[through(*found.by, *found.from) + (upright ? "|" : "-")].push_back(found);
            break;
        }
    }
    for (auto& [name, row] : rows) {
        std::ranges::sort(row, [](const Side& a, const Side& b) { return a.at != b.at ? a.at < b.at : a.alley < b.alley; });
        const int64_t block = floorMod(name.back() == '|' ? sb.j : sb.i, 8);
        for (size_t n = 0; n < row.size(); ++n) out.streets[row[n].alley] = name.substr(0, name.size() - 1) + lists::numeral(int(block * 24 + int64_t(n) + 1)) + "巷";
    }
    return towns_.emplace(key, std::move(out)).first->second;
}

std::string Names::street(const Street& s) {
    size_t at = 0;
    const Superblock* sb = owner((s.ax + s.bx) / 2, (s.az + s.bz) / 2, [&](const Superblock& b) {
        const auto it = std::ranges::find(b.streets, s);
        at = size_t(it - b.streets.begin());
        return it != b.streets.end();
    });
    return sb ? town(*sb).streets[at] : std::string();
}

std::string Names::landmark(const Landmark& l) {
    const uint64_t seed = det::child(world_->seed(), Marks), own = det::child(seed, l.gx, l.gz);
    size_t nth = 0;
    const Superblock* sb = owner(l.gx, l.gz, [&](const Superblock& b) {
        const auto it = std::ranges::find(b.landmarks, l);
        nth = size_t(it - b.landmarks.begin());
        return it != b.landmarks.end();
    });
    if (!sb) { // The hall of a village.
        const auto& pool = lists::surnames();
        return l.kind == LandmarkKind::Temple ? pool[size_t(own % pool.size())] + "氏宗祠" : std::string();
    }
    const Settlement* at = find(sb->settlement);
    const std::string base = at ? plain(*at) : std::string();
    const auto word = [&] {
        const auto& pool = lists::streets();
        const size_t slot = size_t((floorMod(sb->i, 16) * 16 + floorMod(sb->j, 16)) * 2 + int64_t(nth % 2));
        return pool[lists::shuffled(det::child(seed, sb->settlement), slot, pool.size())];
    };
    switch (l.kind) {
    case LandmarkKind::Plaza: return word() + "广场";
    case LandmarkKind::Tower: return base + "电视塔";
    case LandmarkKind::Hospital: return word() + "医院";
    case LandmarkKind::School: return word() + (own % 3 ? "小学" : "中学");
    case LandmarkKind::Temple: return lists::temples()[size_t(own % lists::temples().size())];
    case LandmarkKind::Chimney: return word() + lists::works()[size_t(own % lists::works().size())];
    case LandmarkKind::WaterTower: return base + "水厂";
    default: return base + "市场";
    }
}

std::string Names::shop(const Plot& p) {
    det::Rng rng(det::child(det::child(world_->seed(), Boards), p.seed));
    const auto any = [&](const std::vector<std::string>& pool) { return pool[rng.below(uint32_t(pool.size()))]; };
    const auto base = [&] {
        const Superblock* sb = owner(p.gx, p.gz, [&](const Superblock& b) { return std::ranges::find(b.plots, p) != b.plots.end(); });
        const Settlement* at = sb ? find(sb->settlement) : nullptr;
        return at ? plain(*at) : std::string();
    };
    switch (p.building) {
    case BuildingType::Shophouse: {
        const std::string who = any(lists::shopNames());
        return who + any(lists::trades());
    }
    case BuildingType::Office: return any(lists::streets()) + "大厦";
    case BuildingType::Mall: return any(lists::avenues()) + (rng.chance(1, 2) ? "百货" : "购物广场");
    case BuildingType::Factory: {
        const std::string who = any(lists::streets());
        return who + any(lists::works());
    }
    case BuildingType::Warehouse: return any(lists::streets()) + (rng.chance(1, 2) ? "仓储" : "物流");
    case BuildingType::GasStation: return base() + "加油站";
    case BuildingType::Police: return base() + "派出所";
    default: return {};
    }
}

// A road as it is laid, with the way along it to every vertex. It ends where
// the streets of its two places take over.
const Names::Road& Names::laid(const Link& l) {
    if (const auto it = roads_.find(&l); it != roads_.end()) return it->second;
    Road r;
    r.name = road(l);
    for (size_t i = 0; i < l.points.size(); ++i) {
        r.points.push_back(world_->laid(l, i));
        const LinkPoint &p = r.points.back(), &q = r.points[i ? i - 1 : 0];
        r.along.push_back((i ? r.along.back() : 0) + apart({p.gx, p.gz}, {q.gx, q.gz}));
    }
    return roads_.emplace(&l, std::move(r)).first->second;
}

// The point some way along a road, and the direction it runs there.
Names::Stand Names::at(const Road& r, int64_t t) const {
    size_t i = 0;
    while (i + 2 < r.points.size() && r.along[i + 1] <= t) ++i;
    const LinkPoint &a = r.points[i], &b = r.points[i + 1];
    const int64_t run = std::max<int64_t>(1, r.along[i + 1] - r.along[i]), d = std::clamp<int64_t>(t - r.along[i], 0, run);
    Stand s;
    s.gx = a.gx + (b.gx - a.gx) * d / run, s.gz = a.gz + (b.gz - a.gz) * d / run;
    s.height = int32_t(a.height + int64_t(b.height - a.height) * d / run), s.flags = a.flags;
    if (a.gx != b.gx || a.gz != b.gz) direction(b.gx - a.gx, b.gz - a.gz, s.ux, s.uz);
    return s;
}

// Whether something at a point would stand on a road other than the one it
// belongs to.
bool Names::onRoad(Point p, const Link& own) {
    for (const Link* o : world_->linksNear(p.x - 400, p.z - 400, p.x + 400, p.z + 400)) {
        if (o == &own) continue;
        const int64_t clear = LinkWidth[int(o->kind)] / 2 + 6;
        for (size_t k = 0; k + 1 < o->points.size(); ++k) {
            const LinkPoint &a = o->points[k], &b = o->points[k + 1];
            // As laid it strays a little from its own route.
            if (std::min(a.gx, b.gx) - 600 > p.x || std::max(a.gx, b.gx) + 600 < p.x || std::min(a.gz, b.gz) - 600 > p.z || std::max(a.gz, b.gz) + 600 < p.z) continue;
            const LinkPoint c = world_->laid(*o, k), d = world_->laid(*o, k + 1);
            const Spot e{c.gx, c.gz}, f{d.gx, d.gz}, at{p.x, p.z};
            if (!(c.flags & Tunnel) && apart(between(e, f, share(e, f, at)), at) < clear) return true;
        }
    }
    return false;
}

// Puts a sign on the right of those who travel along a road, `way` 1 with its
// points and -1 against them.
void Names::post(const Link& l, const Road& r, int64_t t, int way, SignKind kind, std::vector<SignLine> lines, uint64_t key, std::vector<RoadSign>& out) {
    // Not on a bridge, in a tunnel or among the streets of a town.
    Stand s = at(r, t);
    for (int64_t back = 0; back <= 1200; back += 100) {
        const int64_t u = t - way * back;
        if (u < 0 || u > r.along.back()) return;
        s = at(r, u);
        const int64_t hx = way * s.ux, hz = way * s.uz, off = LinkWidth[int(l.kind)] / 2 + 14;
        // Nor on another road, where two meet at a sharp angle.
        if ((s.flags & (Bridge | Tunnel | Streets)) || onRoad({s.gx + hz * off / Unit, s.gz - hx * off / Unit}, l)) continue;
        // The way there grows by what the sign stands further back.
        for (SignLine& n : lines)
            if (n.metres) n.metres += int32_t(back / 10);
        RoadSign sign;
        sign.kind = kind, sign.lines = std::move(lines), sign.road = r.name;
        sign.gx = s.gx + hz * off / Unit, sign.gz = s.gz - hx * off / Unit;
        sign.dirX = int32_t(hz), sign.dirZ = int32_t(-hx);
        const Sample g = world_->sample(sign.gx, sign.gz);
        sign.height = g.water || std::abs(g.height - s.height) > 150 ? s.height : g.height;
        sign.key = det::child(det::child(world_->seed(), Posts), key);
        out.push_back(std::move(sign));
        return;
    }
}

// The signs a road brings: at its two ends, and where it meets a bigger one.
const std::vector<RoadSign>& Names::along(const Link& l) {
    if (const auto it = posted_.find(&l); it != posted_.end()) return it->second;
    std::vector<RoadSign> out;
    const Road& r = laid(l);
    const int64_t length = r.along.back();
    const uint64_t own = det::child(det::child(l.from, l.to), uint64_t(l.kind));
    uint64_t count = 0;
    const auto place = [&](uint64_t key, int64_t dm, Arrow arrow, const std::string& road) { return SignLine{settlement(key), arrow, int32_t(dm / 10), key, road}; };

    if (length > 1500)
        for (const bool end : {false, true}) {
            const int64_t t = end ? length - 400 : 400;
            // Where two roads leave a town as one, the bigger tells its name,
            // and the other says a little further on where it goes.
            const bool shared = at(r, t).flags & Shared;
            const int64_t u = shared ? (end ? length - 600 : 600) : t;
            post(l, r, u, end ? -1 : 1, SignKind::Distance, {place(end ? l.from : l.to, end ? u : length - u, Arrow::None, r.name)}, det::child(own, ++count), out);
            if (!shared) post(l, r, t, end ? 1 : -1, SignKind::Place, {place(end ? l.to : l.from, 0, Arrow::None, {})}, det::child(own, ++count), out);
        }

    // Runs of vertices that lie on the same bigger road.
    for (size_t k = 0; k < l.points.size(); ++k) {
        const Link* by = world_->join(l, k).by;
        if (!by || by->kind == LinkKind::Rail || (k > 0 && world_->join(l, k - 1).by == by)) continue;
        size_t last = k;
        while (last + 1 < l.points.size() && world_->join(l, last + 1).by == by) ++last;
        const Road& big = laid(*by);
        const auto placeOn = [&](size_t v) {
            const Spot p{r.points[v].gx, r.points[v].gz};
            int64_t best = INT64_MAX, t = 0;
            for (size_t i = 0; i + 1 < big.points.size(); ++i) {
                const Spot a{big.points[i].gx, big.points[i].gz}, b{big.points[i + 1].gx, big.points[i + 1].gz};
                const int64_t s = share(a, b, p), off = apart(between(a, b, s), p);
                if (off < best) best = off, t = big.along[i] + (big.along[i + 1] - big.along[i]) * s / One;
            }
            return t;
        };
        const int64_t t0 = placeOn(k), t1 = placeOn(last);
        // Which way the bigger road goes where this one goes on along it.
        const int onward = t1 >= t0 ? 1 : -1;
        for (const bool leaves : {false, true}) {
            // The joint where this road comes on to the other, and the one
            // where it leaves it again; a mere crossing is both at once.
            if (leaves && last == k) continue;
            const size_t v = leaves ? last : k;
            const int64_t here = r.along[v], there = leaves ? t1 : t0;
            struct Way { const Link* link; const Road* road; int64_t t; int way; std::vector<std::pair<uint64_t, int64_t>> to; };
            std::vector<Way> ways;
            const auto big_ = [&](int way) {
                Way w{by, &big, there, way, {{way > 0 ? by->to : by->from, way > 0 ? big.along.back() - there : there}}};
                // This road runs along with the bigger one that way.
                if (last > k && (leaves ? way == -onward : way == onward)) w.to.push_back({leaves ? l.from : l.to, leaves ? here : length - here});
                ways.push_back(std::move(w));
            };
            if (there > 200) big_(-1);
            if (big.along.back() - there > 200) big_(1);
            if (!leaves && here > 200) ways.push_back({&l, &r, here, -1, {{l.from, here}}});
            if ((leaves || last == k) && length - here > 200) ways.push_back({&l, &r, here, 1, {{l.to, length - here}}});
            if (ways.size() < 3) continue; // Nothing to choose.
            for (const Way& w : ways) {
                // Before the joint, a little apart from the signs of others.
                const int64_t back = 450 + 50 * int64_t(det::child(own, count) % 4);
                ++count;
                const int64_t room = w.way > 0 ? w.road->along.back() - w.t : w.t;
                if (room < back + 200) continue;
                const Stand come = at(*w.road, w.t + w.way * back);
                const int64_t hx = -w.way * come.ux, hz = -w.way * come.uz; // Towards the joint.
                std::vector<SignLine> lines;
                for (const Way& o : ways) {
                    if (&o == &w) continue;
                    const Stand go = at(*o.road, o.t + o.way * 150);
                    const int64_t gx = o.way * go.ux, gz = o.way * go.uz;
                    const int64_t ahead = (hx * gx + hz * gz) / Unit, left = (hx * gz - hz * gx) / Unit;
                    const Arrow arrow = ahead > std::abs(left) ? Arrow::Ahead : left > 0 ? Arrow::Left : Arrow::Right;
                    // Where two ways lead to one place, the shorter.
                    for (const auto& [key, dm] : o.to) {
                        const auto same = std::ranges::find(lines, key, &SignLine::settlement);
                        const SignLine line = place(key, dm + back, arrow, o.road->name);
                        if (same == lines.end()) lines.push_back(line);
                        else if (line.metres < same->metres) *same = line;
                    }
                }
                // Straight on first, then left, then right.
                std::ranges::stable_sort(lines, [](const SignLine& a, const SignLine& b) { return a.arrow < b.arrow; });
                post(*w.link, *w.road, w.t + w.way * back, -w.way, SignKind::Directions, std::move(lines), det::child(own, 1000 + count), out);
            }
        }
        k = last;
    }
    return posted_.emplace(&l, std::move(out)).first->second;
}

// Name plates at both ends of every stretch of a street, on the right of
// those who turn into it.
const std::vector<RoadSign>& Names::plates(const Superblock& sb) {
    const uint64_t key = cellKey(sb.i, sb.j);
    if (const auto it = plates_.find(key); it != plates_.end()) return it->second;
    std::vector<RoadSign> out;
    const Town& names = town(sb);
    std::vector<const Street*> near;
    for (int64_t z = sb.j - 1; z <= sb.j + 1; ++z)
        for (int64_t x = sb.i - 1; x <= sb.i + 1; ++x)
            for (const Street& s : world_->superblock(x, z).streets)
                if (s.kind != StreetKind::Alley) near.push_back(&s);
    for (size_t n = 0; n < sb.streets.size(); ++n) {
        const Street& s = sb.streets[n];
        if (s.kind == StreetKind::Alley || names.streets[n].empty() || s.bridge) continue;
        const int64_t length = apart({s.ax, s.az}, {s.bx, s.bz});
        if (length < 300) continue;
        for (const int way : {1, -1}) {
            int64_t ux, uz;
            direction(way * (s.bx - s.ax), way * (s.bz - s.az), ux, uz);
            const Spot from = way > 0 ? Spot{s.ax, s.az} : Spot{s.bx, s.bz};
            const int64_t side = s.width / 2 - (s.kind == StreetKind::Arterial ? 40 : s.width >= 120 ? 25 : 20) + 8;
            const auto foot = [&](int64_t t) { return Spot{from.x + (ux * t + uz * side) / Unit, from.z + (uz * t - ux * side) / Unit}; };
            // Clear of the street it starts from, before the first pole.
            const auto meets = [&](int64_t t) {
                return std::ranges::any_of(near, [&](const Street* o) { return o != &s && offMiddle(*o, foot(t)) <= o->width / 2 + 9; });
            };
            if (std::ranges::none_of(near, [&](const Street* o) { return o != &s && offMiddle(*o, from) <= 8; })) continue; // No corner.
            int64_t t = 0;
            while (t < 400 && meets(t)) t += 4;
            if (t >= 400 || t * 2 > length) continue;
            const Spot p = foot(t);
            const Sample g = world_->sample(p.x, p.z);
            if (g.water) continue;
            RoadSign sign;
            sign.kind = SignKind::Street, sign.gx = p.x, sign.gz = p.z, sign.height = g.height;
            sign.dirX = int32_t(uz), sign.dirZ = int32_t(-ux);
            sign.lines.push_back({names.streets[n], Arrow::None, 0, 0, {}});
            sign.key = det::child(det::child(det::child(world_->seed(), Posts), sb.i, sb.j), n * 2 + (way > 0));
            out.push_back(std::move(sign));
        }
    }
    return plates_.emplace(key, std::move(out)).first->second;
}

std::vector<RoadSign> Names::signs(ChunkPos c) {
    const int64_t x0 = int64_t(c.x) * ChunkSize, z0 = int64_t(c.z) * ChunkSize, x1 = x0 + ChunkSize, z1 = z0 + ChunkSize;
    std::vector<RoadSign> all;
    const auto take = [&](const std::vector<RoadSign>& from) {
        for (const RoadSign& s : from)
            if (floorDiv(s.gx, ChunkSize) == c.x && floorDiv(s.gz, ChunkSize) == c.z) all.push_back(s);
    };
    // A sign on the bigger road belongs to the one that joins it near by.
    constexpr int64_t Reach = 2200;
    for (const Link* l : world_->linksNear(x0 - Reach, z0 - Reach, x1 + Reach, z1 + Reach))
        if (l->kind != LinkKind::Rail) take(along(*l));
    for (int64_t j = floorDiv(z0, SuperblockSize) - 1; j <= floorDiv(z1, SuperblockSize) + 1; ++j)
        for (int64_t i = floorDiv(x0, SuperblockSize) - 1; i <= floorDiv(x1, SuperblockSize) + 1; ++i) {
            const Superblock& s = world_->superblock(i, j);
            const bool reaches = std::ranges::any_of(s.streets, [&](const Street& t) {
                return std::min(t.ax, t.bx) - 200 <= x1 && std::max(t.ax, t.bx) + 200 >= x0 && std::min(t.az, t.bz) - 200 <= z1 && std::max(t.az, t.bz) + 200 >= z0;
            });
            if (reaches) take(plates(s));
        }
    return all;
}

} // namespace be::world
