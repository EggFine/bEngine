#include "Modules/World/Streetscape.hpp"

#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

namespace be::world {
namespace {

enum Tag : uint64_t { Along = 0x57ee7001, Bank = 0x57ee7002 };

// How far apart things stand, decimetres.
constexpr int64_t PoleSpacing[StreetKindCount] = {350, 320, 300};
constexpr int64_t WireReach = 600, LinkReach = 450, FeedReach = 600;
constexpr int64_t FrontClear = 10; // Between a pole and the front of a plot.
constexpr int32_t BayLength = 55, BayWidth = 25, KerbWidth = 21;

struct Spot { int64_t x = 0, z = 0; };

int64_t apart(Spot a, Spot b) { return int64_t(isqrt(uint64_t((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)))); }

// A point in the frame of a plot: along the front, and inwards.
Spot within(const Plot& p, Spot s) {
    const int64_t dx = s.x - p.gx, dz = s.z - p.gz;
    return {(dx * p.dirX + dz * p.dirZ) / Unit, (dz * p.dirX - dx * p.dirZ) / Unit};
}
Spot doorstep(const Plot& p, int64_t before) {
    return {p.gx + p.dirZ * (p.depth / 2 + before) / Unit, p.gz - p.dirX * (p.depth / 2 + before) / Unit};
}

// Decimetres from a point to the middle of a street.
int64_t offMiddle(const Street& s, Spot p) {
    const int64_t dx = s.bx - s.ax, dz = s.bz - s.az;
    const int64_t t = std::clamp<int64_t>(((p.x - s.ax) * dx + (p.z - s.az) * dz) * One / std::max<int64_t>(1, dx * dx + dz * dz), 0, One);
    return apart({s.ax + dx * t / One, s.az + dz * t / One}, p);
}

// A street with a direction, and what lies close to it.
struct Reach {
    const Street* street = nullptr;
    int64_t length = 0, ux = 0, uz = 0;
    int64_t half = 0, road = 0; // From the middle to its edge, and to the kerb.
    std::vector<const Street*> streets;
    std::vector<const Street*> next; // Where this one goes on, round a bend perhaps.
    std::vector<const Plot*> plots;

    Spot at(int64_t t, int64_t right) const { return {street->ax + (ux * t + uz * right) / Unit, street->az + (uz * t - ux * right) / Unit}; }
    // Clear of the other streets by a margin, and off the carriageway of its own.
    bool aside(Spot p, int64_t margin) const {
        const int64_t kerb = road < half ? road : half - 8;
        return std::ranges::none_of(streets, [&](const Street* o) { return offMiddle(*o, p) <= o->width / 2 + margin; }) &&
               std::ranges::none_of(next, [&](const Street* o) { return offMiddle(*o, p) < kerb; });
    }
    // Room for something slim, this far before the sides of plots it faces.
    bool open(Spot p, int64_t front) const {
        return std::ranges::none_of(plots, [&](const Plot* q) {
            const Spot s = within(*q, p);
            const int64_t u = std::abs(s.x) - q->width / 2, v = std::abs(s.z) - q->depth / 2;
            return u <= 0 ? v < front : v <= 0 ? u < front : std::max(u, v) < 3;
        });
    }
    // Decimetres to the nearest end of the side of a plot that a point stands
    // before: nothing between two houses, most in the middle of one.
    int64_t before(Spot p) const {
        int64_t worst = 0;
        for (const Plot* q : plots) {
            const Spot s = within(*q, p);
            const int64_t u = std::abs(s.x) - q->width / 2, v = std::abs(s.z) - q->depth / 2;
            if (std::max(u, v) < 60 && std::min(u, v) < 0) worst = std::max(worst, u < v ? -u : -v);
        }
        return worst;
    }
};

// Whether a line runs over a plot other than `but`.
bool crosses(const std::vector<const Plot*>& plots, Spot a, Spot b, const Plot* but) {
    const int64_t n = apart(a, b) / 4 + 1;
    for (const Plot* p : plots) {
        const int64_t m = (p->width + p->depth) / 2;
        if (p == but || std::max(a.x, b.x) < p->gx - m || std::min(a.x, b.x) > p->gx + m || std::max(a.z, b.z) < p->gz - m || std::min(a.z, b.z) > p->gz + m) continue;
        for (int64_t k = 0; k <= n; ++k) {
            const Spot s = within(*p, {a.x + (b.x - a.x) * k / n, a.z + (b.z - a.z) * k / n});
            if (std::abs(s.x) < p->width / 2 - 2 && std::abs(s.z) < p->depth / 2 - 2) return true;
        }
    }
    return false;
}

struct Pole { size_t fixture; const Street* street; int chain; };
struct Held { int side; int64_t from, to; }; // A length of kerb that is taken.

bool isHeld(const std::vector<Held>& held, int side, int64_t t, int64_t margin) {
    return std::ranges::any_of(held, [&](const Held& h) { return h.side == side && t >= h.from - margin && t <= h.to + margin; });
}

} // namespace

std::string_view name(FixtureKind k) {
    static constexpr std::string_view names[FixtureKindCount] = {"street_lamp", "power_pole", "bus_stop", "bin", "guard_rail"};
    return names[size_t(k)];
}
std::string_view name(BayKind k) {
    static constexpr std::string_view names[BayKindCount] = {"kerb", "estate", "lot", "yard"};
    return names[size_t(k)];
}

// Fills one superblock or village: along the streets it owns.
struct Furnisher {
    Generator& world;
    const Superblock& own;
    bool village;
    std::vector<const Superblock*> around; // Itself among them; nothing further can come near its streets.
    Streetscape::Set& out;
    uint64_t seed;
    uint64_t count = 0;
    std::vector<Pole> poles;
    std::vector<int> joined; // Union-find over rows of poles.

    Region region() const { return Region(own.region); }
    bool wired() const { return village || region() != Region::NewCity; }
    uint64_t nextKey() { return det::child(seed, ++count); }
    int32_t ground(Spot p) { return world.sample(p.x, p.z).height; }
    bool dry(Spot p) { return !world.sample(p.x, p.z).water; }
    int root(int c) const { return joined[size_t(c)] == c ? c : root(joined[size_t(c)]); }

    Reach survey(const Street& s) const {
        Reach r;
        r.street = &s;
        r.length = apart({s.ax, s.az}, {s.bx, s.bz});
        direction(s.bx - s.ax, s.bz - s.az, r.ux, r.uz);
        r.half = s.width / 2;
        // Pavements as the mesh lays them.
        const int64_t walk = village || s.kind == StreetKind::Alley ? 0 : s.kind == StreetKind::Arterial ? 40 : s.width >= 120 ? 25 : 20;
        r.road = r.half - walk;
        const int64_t m = r.half + 80, x0 = std::min(s.ax, s.bx) - m, x1 = std::max(s.ax, s.bx) + m, z0 = std::min(s.az, s.bz) - m, z1 = std::max(s.az, s.bz) + m;
        const auto goesOn = [&](const Street& o) {
            // The next stretch of the same street is no junction.
            int64_t ox, oz;
            direction(o.bx - o.ax, o.bz - o.az, ox, oz);
            const Spot a{s.ax, s.az}, b{s.bx, s.bz}, c{o.ax, o.az}, d{o.bx, o.bz};
            return o.width == s.width && std::abs(ox * r.uz - oz * r.ux) < int64_t(Unit) * Unit / 4 && offMiddle(o, {(s.ax + s.bx) / 2, (s.az + s.bz) / 2}) > 20 &&
                   std::min({apart(a, c), apart(a, d), apart(b, c), apart(b, d)}) <= 5;
        };
        for (const Superblock* b : around) {
            for (const Street& o : b->streets) {
                const int64_t w = o.width / 2;
                if (&o != &s && std::max(o.ax, o.bx) + w >= x0 && std::min(o.ax, o.bx) - w <= x1 && std::max(o.az, o.bz) + w >= z0 && std::min(o.az, o.bz) - w <= z1)
                    (goesOn(o) ? r.next : r.streets).push_back(&o);
            }
            for (const Plot& p : b->plots) {
                const int64_t w = (p.width + p.depth) / 2;
                if (p.gx + w >= x0 && p.gx - w <= x1 && p.gz + w >= z0 && p.gz - w <= z1) r.plots.push_back(&p);
            }
        }
        return r;
    }

    // Stands something on a side of a street, 1 its right and -1 its left,
    // facing the carriageway.
    size_t stand(const Reach& r, FixtureKind kind, int side, Spot p, int64_t length = 0) {
        Fixture f;
        f.kind = kind, f.gx = p.x, f.gz = p.z, f.height = ground(p), f.length = int32_t(length);
        f.dirX = int32_t(-side * r.ux), f.dirZ = int32_t(-side * r.uz);
        f.key = nextKey(), f.seed = det::hash(f.key);
        out.fixtures.push_back(f);
        return out.fixtures.size() - 1;
    }

    // A stop on either side of an arterial, each where the bus has crossed
    // most of the way; of a village one, on its main street.
    void stops(const Reach& r, std::vector<Held>& held) {
        const bool arterial = r.street->kind == StreetKind::Arterial && r.length >= 2000;
        if (village ? r.street->kind != StreetKind::Local || out.stops > 0 : !arterial) return;
        const int64_t back = village ? r.half + 6 : r.road + 16, wide = village ? 6 : 32, deep = village ? 3 : 8;
        for (const int side : {1, -1}) {
            const int64_t aim = village ? r.length / 2 : side > 0 ? r.length * 3 / 5 : r.length * 2 / 5;
            for (int64_t off = 0; off <= r.length * 2 / 5; off = off > 0 ? -off : 20 - off) {
                const int64_t t = aim + off;
                const Spot p = r.at(t, side * back);
                bool fits = t > 40 && t < r.length - 40;
                for (int64_t d = -wide; fits && d <= wide; d += wide)
                    for (const int64_t b : {-deep, deep}) {
                        const Spot q = r.at(t + d, side * (back + b));
                        fits = fits && r.aside(q, 40) && r.open(q, village ? 3 : FrontClear);
                    }
                if (!fits || !dry(p)) continue;
                stand(r, FixtureKind::BusStop, side, p);
                held.push_back({side, t - 40, t + 40});
                ++out.stops;
                break;
            }
            if (village && out.stops > 0) return;
        }
    }

    // Poles or lamps, on both sides of an arterial and on one of any other
    // street, and bins beside some of them.
    void row(const Reach& r, int side, std::vector<Held>& held) {
        const StreetKind street = r.street->kind;
        const bool alley = street == StreetKind::Alley, arterial = street == StreetKind::Arterial;
        const FixtureKind kind = wired() ? FixtureKind::PowerPole : FixtureKind::StreetLamp;
        const int64_t spacing = PoleSpacing[size_t(street)], n = std::max<int64_t>(1, (r.length + spacing / 2) / spacing);
        const int chain = int(joined.size());
        joined.push_back(chain);
        int64_t last = -1000;
        for (int64_t k = 0; k < n; ++k) {
            const int64_t aim = r.length * (2 * k + 1) / (2 * n);
            int64_t best = INT64_MAX, where = 0;
            Spot place;
            for (int64_t off = -spacing * 2 / 5; off <= spacing * 2 / 5; off += 6) {
                const int64_t t = aim + off;
                if (t < 15 || t > r.length - 15 || t < last + 100 || isHeld(held, side, t, 12)) continue;
                // On the pavement behind the kerb, or at the edge of a lane, a
                // little further in where a house stands close.
                const int64_t edge = r.road < r.half ? r.road + 6 : r.half + 2;
                for (const int64_t back : {edge, r.half - 2, r.half - 6}) {
                    const Spot p = r.at(t, side * back);
                    if (!r.aside(p, alley ? 12 : 25) || !r.open(p, FrontClear)) continue;
                    const int64_t score = r.before(p) * 5 + std::abs(off);
                    if (score < best && dry(p)) best = score, where = t, place = p;
                    break;
                }
            }
            if (best == INT64_MAX) continue;
            const size_t f = stand(r, kind, side, place);
            out.fixtures[f].lamp = kind == FixtureKind::StreetLamp || !alley || k % 2 == 0;
            if (wired()) poles.push_back({f, r.street, chain});
            last = where;
            if (wired()) out.fixtures[f].wide = stands(r, side, where, place, alley ? 3 : 12);
            const int64_t reach = out.fixtures[f].wide ? 16 : 4;
            held.push_back({side, where - reach, where + reach});
            if (alley || k % (arterial ? 2 : 3) != 0 || region() == Region::Suburb) continue;
            const Spot bin = r.at(where + reach + 8, side * (r.road < r.half ? r.road + 8 : r.half - 2));
            if (where + 40 < r.length && r.aside(bin, 25) && r.open(bin, FrontClear) && dry(bin)) stand(r, FixtureKind::Bin, side, bin);
        }
    }

    // Whether a stand with a transformer fits around a pole: off the
    // carriageway, a metre from the plots and before nobody's door.
    static bool stands(const Reach& r, int side, int64_t t, Spot pole, int64_t margin) {
        if (r.before(pole) > 8 || t < 20 || t > r.length - 20) return false;
        for (const int64_t along : {-15, 0, 15})
            for (const int64_t across : {-5, 5}) {
                const Spot p{pole.x + (r.ux * along + r.uz * side * across) / Unit, pole.z + (r.uz * along - r.ux * side * across) / Unit};
                const bool paved = r.road < r.half || offMiddle(*r.street, p) >= r.half - 8;
                if (!paved || !r.aside(p, margin) || !r.open(p, FrontClear - 1)) return false;
            }
        return true;
    }

    // Rails along the kerbs of an arterial on the way to its junctions.
    void kerbRails(const Reach& r, const std::vector<Held>& busStops) {
        for (const int side : {1, -1})
            for (const bool far : {false, true}) {
                const auto fits = [&](int64_t d) {
                    const int64_t t = far ? r.length - d : d;
                    return d > 0 && d < r.length / 2 && !isHeld(busStops, side, t, 6) && r.aside(r.at(t, side * (r.road + 2)), 40);
                };
                int64_t from = 0;
                while (from < 600 && !fits(from)) from += 10;
                int64_t to = from;
                while (to < from + 300 && fits(to + 10)) to += 10;
                if (from >= 600 || to - from < 60) continue;
                const int64_t middle = (from + to) / 2;
                const Spot p = r.at(far ? r.length - middle : middle, side * (r.road + 2));
                if (dry(p)) stand(r, FixtureKind::GuardRail, side, p, to - from);
            }
    }

    void furnish(const Street& s) {
        if (s.width <= PathWidth) return;
        const Reach r = survey(s);
        if (r.length < 120) return;
        const uint64_t luck = nextKey();
        const int first = (luck & 1) ? 1 : -1;
        const bool arterial = s.kind == StreetKind::Arterial;
        std::vector<Held> held;
        stops(r, held);
        const std::vector<Held> busStops = held;
        row(r, first, held);
        if (arterial) row(r, -first, held);
        if (arterial && region() == Region::NewCity) kerbRails(r, busStops);
        if (village || s.bridge || s.stairs) return;
        det::Rng rng(det::child(luck, 1));
        if (s.kind == StreetKind::Local) kerbBays(r, first, rng);
        if (s.kind == StreetKind::Alley && region() == Region::NewCity) estateBays(r, held, rng);
    }

    // Cars at the kerb of side streets that leave room to pass, on the side
    // without poles or on both, heading the way that side drives.
    void kerbBays(const Reach& r, int first, det::Rng& rng) {
        for (const int side : {-first, first}) {
            if (side == first && r.road < 50) break;
            bool here = false;
            int64_t slot = 0;
            for (int64_t t = 60; t + 60 <= r.length; t += 60, ++slot) {
                if (slot % 5 == 0) here = rng.chance(3, 4);
                const bool taken = rng.chance(region() == Region::NewCity ? 3u : 2u, 5);
                if (!here || !r.aside(r.at(t - 28, side * r.road), 50) || !r.aside(r.at(t + 28, side * r.road), 50)) continue;
                park(BayKind::Kerb, r.at(t, side * (r.road - KerbWidth / 2 - 1)), side * r.ux, side * r.uz, KerbWidth, taken);
            }
        }
    }

    // On the green along the lanes of an estate, nose away from the lane.
    void estateBays(const Reach& r, const std::vector<Held>& held, det::Rng& rng) {
        for (const int side : {1, -1}) {
            bool here = false;
            int64_t slot = 0;
            for (int64_t t = 30; t + 30 <= r.length; t += BayWidth + 1, ++slot) {
                if (slot % 6 == 0) here = rng.chance(1, 2);
                const bool taken = rng.chance(3, 5);
                if (!here || isHeld(held, side, t, 16)) continue;
                const Spot p = r.at(t, side * (r.half + 4 + BayLength / 2));
                if (roomFor(p, side * r.uz, -side * r.ux, r.streets, r.plots, 8)) park(BayKind::Estate, p, side * r.uz, -side * r.ux, BayWidth, taken);
            }
        }
    }

    bool roomFor(Spot p, int64_t nx, int64_t nz, const std::vector<const Street*>& streets, const std::vector<const Plot*>& plots, int64_t margin) const {
        for (const int64_t a : {-BayLength / 2, 0, BayLength / 2})
            for (const int64_t b : {-BayWidth / 2, BayWidth / 2}) {
                const Spot c{p.x + (nx * a - nz * b) / Unit, p.z + (nz * a + nx * b) / Unit};
                for (const Street* o : streets)
                    if (offMiddle(*o, c) <= o->width / 2 + 3) return false;
                for (const Plot* q : plots) {
                    const Spot s = within(*q, c);
                    if (std::abs(s.x) < q->width / 2 + margin && std::abs(s.z) < q->depth / 2 + margin) return false;
                }
            }
        const auto rectangle = [](Spot c, int64_t dx, int64_t dz, int32_t length, int32_t width) {
            Plot r;
            r.gx = c.x, r.gz = c.z, r.dirX = int32_t(dx), r.dirZ = int32_t(dz), r.width = length, r.depth = width;
            return r;
        };
        const Plot here = rectangle(p, nx, nz, BayLength, BayWidth);
        return std::ranges::none_of(out.bays, [&](const Bay& b) {
            return std::abs(b.gx - p.x) < 70 && std::abs(b.gz - p.z) < 70 && urban::touches(rectangle({b.gx, b.gz}, b.dirX, b.dirZ, b.length, b.width), here, 0);
        });
    }

    void park(BayKind kind, Spot p, int64_t nx, int64_t nz, int32_t width, bool taken) {
        const Sample g = world.sample(p.x, p.z);
        if (g.water) return;
        Bay b;
        b.kind = kind, b.taken = taken, b.gx = p.x, b.gz = p.z, b.height = g.height;
        b.dirX = int32_t(nx), b.dirZ = int32_t(nz), b.length = BayLength, b.width = width;
        b.key = nextKey(), b.seed = det::hash(b.key);
        out.bays.push_back(b);
    }

    // Two double rows in the middle of a block of offices or works.
    void lots() {
        det::Rng rng(nextKey());
        for (const Block& b : own.blocks) {
            if (b.use != LandUse::Commercial && b.use != LandUse::Industrial) continue;
            const Spot c{(b.x[0] + b.x[1] + b.x[2] + b.x[3]) / 4, (b.z[0] + b.z[1] + b.z[2] + b.z[3]) / 4};
            size_t side = 0;
            int64_t longest = 0;
            for (size_t k = 0; k < 4; ++k)
                if (const int64_t len = apart({b.x[k], b.z[k]}, {b.x[(k + 1) % 4], b.z[(k + 1) % 4]}); len > longest) longest = len, side = k;
            int64_t ux, uz;
            direction(b.x[(side + 1) % 4] - b.x[side], b.z[(side + 1) % 4] - b.z[side], ux, uz);
            std::vector<const Plot*> plots;
            std::vector<const Street*> streets;
            for (const Superblock* s : around) {
                for (const Plot& p : s->plots)
                    if (std::abs(p.gx - c.x) < longest && std::abs(p.gz - c.z) < longest) plots.push_back(&p);
                for (const Street& t : s->streets)
                    if (std::max(t.ax, t.bx) > c.x - longest && std::min(t.ax, t.bx) < c.x + longest && std::max(t.az, t.bz) > c.z - longest && std::min(t.az, t.bz) < c.z + longest) streets.push_back(&t);
            }
            urban::Quad q{};
            for (size_t k = 0; k < 4; ++k) q.x[k] = b.x[k] - c.x, q.z[k] = b.z[k] - c.z;
            for (const int64_t aisle : {-85, 85})
                for (const int row : {1, -1})
                    for (int64_t u = -20 * (BayWidth + 1); u <= 20 * (BayWidth + 1); u += BayWidth + 1) {
                        const bool taken = rng.chance(3, 10);
                        const int64_t v = aisle + row * (30 + BayLength / 2), nx = -row * uz, nz = row * ux;
                        const Spot p{(ux * u - uz * v) / Unit, (uz * u + ux * v) / Unit}, nose{nx * 40 / Unit, nz * 40 / Unit};
                        if (!urban::inside(q, p.x + nose.x, p.z + nose.z) || !urban::inside(q, p.x - nose.x, p.z - nose.z)) continue;
                        if (roomFor({c.x + p.x, c.z + p.z}, nx, nz, streets, plots, 25)) park(BayKind::Lot, {c.x + p.x, c.z + p.z}, nx, nz, BayWidth, taken);
                    }
        }
    }

    // One or two cars on the threshing ground of a village.
    void yards() {
        det::Rng rng(nextKey());
        for (const Court& c : own.courts) {
            if (c.kind != CourtKind::Threshing) continue;
            int64_t ux, uz;
            direction(c.x[1] - c.x[0], c.z[1] - c.z[0], ux, uz);
            const Spot m{(c.x[0] + c.x[1] + c.x[2] + c.x[3]) / 4, (c.z[0] + c.z[1] + c.z[2] + c.z[3]) / 4};
            for (const int side : {1, -1}) park(BayKind::Yard, {m.x + side * ux * 18 / Unit, m.z + side * uz * 18 / Unit}, -uz, ux, BayWidth, rng.chance(1, 2));
        }
    }

    Wire::End foot(const Pole& p) const {
        const Fixture& f = out.fixtures[p.fixture];
        return {f.gx, f.gz, f.height};
    }
    void join(const Pole& a, const Pole& b) {
        Wire w;
        w.pole = out.fixtures[a.fixture].key, w.next = out.fixtures[b.fixture].key, w.from = foot(a), w.to = foot(b);
        out.wires.push_back(w);
    }

    void wire() {
        std::vector<const Plot*> plots;
        for (const Superblock* b : around)
            for (const Plot& p : b->plots) plots.push_back(&p);
        const auto spot = [&](const Pole& p) { return Spot{foot(p).gx, foot(p).gz}; };
        for (size_t n = 1; n < poles.size(); ++n) {
            if (poles[n].chain != poles[n - 1].chain) continue;
            if (apart(spot(poles[n]), spot(poles[n - 1])) <= WireReach) join(poles[n - 1], poles[n]);
        }
        // The ends of each row reach over to the nearest other row that does
        // not hang together with it already.
        for (size_t n = 0; n < poles.size(); ++n) {
            if (n > 0 && n + 1 < poles.size() && poles[n - 1].chain == poles[n].chain && poles[n + 1].chain == poles[n].chain) continue;
            const Spot a = spot(poles[n]);
            const Pole* best = nullptr;
            int64_t least = LinkReach;
            for (const Pole& o : poles) {
                if (root(o.chain) == root(poles[n].chain)) continue;
                const int64_t d = apart(a, spot(o));
                if (d < least && !crosses(plots, a, spot(o), nullptr)) least = d, best = &o;
            }
            if (!best) continue;
            join(poles[n], *best);
            joined[size_t(root(best->chain))] = root(poles[n].chain);
        }
        feed(plots);
    }

    // The street before a plot, and whose it is: its own superblock's, or,
    // an arterial to the north or the east, that of the next one.
    std::pair<const Superblock*, const Street*> facing(const Superblock& b, const Plot& p) const {
        const Spot step = doorstep(p, 15);
        std::pair<const Superblock*, const Street*> found{nullptr, nullptr};
        int64_t least = 60;
        for (const Superblock* o : around) {
            const bool north = o->i == b.i && o->j == b.j + 1, east = o->i == b.i + 1 && o->j == b.j;
            if (o != &b && (village || (!north && !east))) continue;
            for (const Street& s : o->streets) {
                const int64_t m = s.width / 2 + 60;
                if (s.width <= PathWidth || std::max(s.ax, s.bx) + m < step.x || std::min(s.ax, s.bx) - m > step.x || std::max(s.az, s.bz) + m < step.z || std::min(s.az, s.bz) - m > step.z) continue;
                if (const int64_t off = offMiddle(s, step) - s.width / 2; off < least) least = off, found = {o, &s};
            }
        }
        return found;
    }

    // Every building hangs on a pole of the street before it.
    void feed(const std::vector<const Plot*>& plots) {
        for (const Superblock* b : around) {
            const bool south = b->i == own.i && b->j == own.j - 1, west = b->i == own.i - 1 && b->j == own.j;
            if (b != &own && !south && !west) continue;
            if (!village && Region(b->region) == Region::NewCity) continue;
            for (const Plot& p : b->plots) {
                if (p.building == BuildingType::None || p.use == LandUse::Green) continue;
                const auto [owner, street] = facing(*b, p);
                if (owner != &own) continue;
                const Spot door = doorstep(p, 0);
                std::vector<std::pair<int64_t, const Pole*>> near;
                for (const Pole& o : poles) {
                    const Spot a{foot(o).gx, foot(o).gz};
                    if (std::abs(a.x - door.x) > FeedReach || std::abs(a.z - door.z) > FeedReach) continue;
                    // Rather one of its own street.
                    if (const int64_t d = apart(a, door); d <= FeedReach) near.push_back({d + (o.street == street ? 0 : 200), &o});
                }
                std::ranges::sort(near);
                const auto free = std::ranges::find_if(near, [&](const auto& n) { return !crosses(plots, {foot(*n.second).gx, foot(*n.second).gz}, door, &p); });
                if (free == near.end()) continue;
                const Pole* best = free->second;
                Wire w;
                w.pole = out.fixtures[best->fixture].key, w.plot = p.seed, w.from = foot(*best), w.to = {door.x, door.z, ground(doorstep(p, 15))};
                out.wires.push_back(w);
            }
        }
    }

    void run() {
        for (const Street& s : own.streets) furnish(s);
        if (village) yards();
        else lots();
        if (wired()) wire();
    }
};

const Streetscape::Set& Streetscape::town(int64_t i, int64_t j) {
    const uint64_t key = cellKey(i, j);
    if (const auto it = towns_.find(key); it != towns_.end()) return it->second;
    Set out;
    const Superblock& own = world_->superblock(i, j);
    if (!own.streets.empty()) {
        std::vector<const Superblock*> around;
        for (int64_t z = j - 1; z <= j + 1; ++z)
            for (int64_t x = i - 1; x <= i + 1; ++x) around.push_back(&world_->superblock(x, z));
        Furnisher{*world_, own, false, std::move(around), out, det::child(det::child(world_->seed(), Along), i, j)}.run();
    }
    return towns_.emplace(key, std::move(out)).first->second;
}

const Streetscape::Set& Streetscape::village(const Superblock& v) {
    if (const auto it = villages_.find(v.settlement); it != villages_.end()) return it->second;
    Set out;
    Furnisher{*world_, v, true, {&v}, out, det::child(det::child(world_->seed(), Along), v.settlement)}.run();
    return villages_.emplace(v.settlement, std::move(out)).first->second;
}

std::vector<const Streetscape::Set*> Streetscape::sets(ChunkPos c) {
    const int64_t x0 = int64_t(c.x) * ChunkSize, z0 = int64_t(c.z) * ChunkSize, x1 = x0 + ChunkSize, z1 = z0 + ChunkSize;
    std::vector<const Set*> all;
    for (int64_t j = floorDiv(z0, SuperblockSize) - 1; j <= floorDiv(z1, SuperblockSize) + 1; ++j)
        for (int64_t i = floorDiv(x0, SuperblockSize) - 1; i <= floorDiv(x1, SuperblockSize) + 1; ++i) {
            // Nothing stands far from the streets and blocks it belongs to.
            const Superblock& s = world_->superblock(i, j);
            int64_t west = INT64_MAX, east = INT64_MIN, south = INT64_MAX, north = INT64_MIN;
            const auto grow = [&](int64_t x, int64_t z) { west = std::min(west, x), east = std::max(east, x), south = std::min(south, z), north = std::max(north, z); };
            for (const Street& t : s.streets) grow(t.ax, t.az), grow(t.bx, t.bz);
            for (const Block& b : s.blocks)
                for (size_t k = 0; k < 4; ++k) grow(b.x[k], b.z[k]);
            if (s.streets.empty() || west > x1 + 250 || east < x0 - 250 || south > z1 + 250 || north < z0 - 250) continue;
            all.push_back(&town(i, j));
        }
    for (const Superblock* v : world_->villagesNear(x0, z0, x1, z1)) all.push_back(&village(*v));
    return all;
}

namespace {
bool holds(ChunkPos c, int64_t gx, int64_t gz) { return floorDiv(gx, ChunkSize) == c.x && floorDiv(gz, ChunkSize) == c.z; }
} // namespace

std::vector<Fixture> Streetscape::fixtures(ChunkPos c) {
    std::vector<Fixture> all;
    for (const Set* s : sets(c))
        for (const Fixture& f : s->fixtures)
            if (holds(c, f.gx, f.gz)) all.push_back(f);
    rails(c, all);
    return all;
}

std::vector<Wire> Streetscape::wires(ChunkPos c) {
    std::vector<Wire> all;
    for (const Set* s : sets(c))
        for (const Wire& w : s->wires)
            if (holds(c, w.from.gx, w.from.gz)) all.push_back(w);
    return all;
}

std::vector<Bay> Streetscape::bays(ChunkPos c) {
    std::vector<Bay> all;
    for (const Set* s : sets(c))
        for (const Bay& b : s->bays)
            if (holds(c, b.gx, b.gz)) all.push_back(b);
    return all;
}

// Guard rails where a highway runs high over the land beside it.
void Streetscape::rails(ChunkPos c, std::vector<Fixture>& all) {
    const int64_t x0 = int64_t(c.x) * ChunkSize, z0 = int64_t(c.z) * ChunkSize, x1 = x0 + ChunkSize, z1 = z0 + ChunkSize;
    constexpr int64_t Edge = LinkWidth[int(LinkKind::Highway)] / 2, Piece = 200, Drop = 250;
    const std::vector<const Link*> links = world_->linksNear(x0 - 600, z0 - 600, x1 + 600, z1 + 600);
    // The mouth of another road leaves a gap.
    const auto mouth = [&](const Link* self, Spot p) {
        for (const Link* o : links) {
            if (o == self || o->kind == LinkKind::Rail) continue;
            for (size_t m = 0; m + 1 < o->points.size(); ++m) {
                if (std::abs(o->points[m].gx - p.x) > 1500 || std::abs(o->points[m].gz - p.z) > 1500) continue;
                const LinkPoint a = world_->laid(*o, m), b = world_->laid(*o, m + 1);
                Street s;
                s.ax = a.gx, s.az = a.gz, s.bx = b.gx, s.bz = b.gz;
                if (!(a.flags & Shared) && offMiddle(s, p) <= LinkWidth[int(o->kind)] / 2 + Piece / 2 + 30) return true;
            }
        }
        return false;
    };
    for (const Link* l : links) {
        if (l->kind != LinkKind::Highway) continue;
        for (size_t i = 0; i + 1 < l->points.size(); ++i) {
            // As laid it strays a little from its own route.
            const LinkPoint &p = l->points[i], &q = l->points[i + 1];
            if (std::max(p.gx, q.gx) + 600 < x0 || std::min(p.gx, q.gx) - 600 > x1 || std::max(p.gz, q.gz) + 600 < z0 || std::min(p.gz, q.gz) - 600 > z1) continue;
            const LinkPoint a = world_->laid(*l, i), b = world_->laid(*l, i + 1);
            if (a.flags & (Bridge | Tunnel | Streets | Shared)) continue;
            const int64_t length = apart({a.gx, a.gz}, {b.gx, b.gz}), n = (length + Piece / 2) / Piece;
            int64_t ux, uz;
            direction(b.gx - a.gx, b.gz - a.gz, ux, uz);
            for (int64_t k = 0; k < n; ++k)
                for (const int side : {1, -1}) {
                    const int64_t t = length * (2 * k + 1) / (2 * n);
                    const auto at = [&](int64_t right) { return Spot{a.gx + (ux * t + uz * side * right) / Unit, a.gz + (uz * t - ux * side * right) / Unit}; };
                    const Spot foot = at(Edge + 3), below = at(Edge + 60);
                    if (!holds(c, foot.x, foot.z)) continue;
                    const int32_t road = int32_t(a.height + int64_t(b.height - a.height) * t / length);
                    const Sample g = world_->sample(below.x, below.z);
                    if (road - (g.water ? g.level : g.height) < Drop || mouth(l, foot)) continue;
                    Fixture f;
                    f.kind = FixtureKind::GuardRail, f.highway = true, f.gx = foot.x, f.gz = foot.z, f.height = road, f.length = int32_t(length / n);
                    f.dirX = int32_t(-side * ux), f.dirZ = int32_t(-side * uz);
                    f.key = det::child(det::child(det::child(world_->seed(), Bank), l->from ^ det::hash(l->to)), int64_t(i), k * 2 + (side > 0));
                    f.seed = det::hash(f.key);
                    all.push_back(f);
                }
        }
    }
}

} // namespace be::world
