#include "Modules/Building/Facade.hpp"
#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Routes.hpp"

#include <algorithm>
#include <climits>
#include <tuple>
#include <utility>

// What belongs to the building as a whole: canopies over its doors, rain
// pipes down its walls, and what stands on its roof.
namespace be::building {
namespace {

inline constexpr int32_t PipeWidth = 110, PipeNear = 20, PipeFar = 140;

// A pipe down every storey of a front at one place along it, or nothing.
bool pipe(Fitter& fitter, const Face& front, int32_t at) {
    const Building& b = fitter.building;
    std::vector<Fitting> run;
    for (int32_t k = front.floor; k >= b.ground; --k) {
        const Face* here = nullptr;
        for (const Face& o : fitter.walls(k))
            if (o.along(front) && o.from <= at && at + PipeWidth <= o.to) here = &o;
        if (!here) { // It may only end over the roof of a lower wing.
            if (run.empty() || !minus(run.back().box, roofs(b, k)).empty()) return false;
            break;
        }
        Fitting x;
        x.type = Fixture::Downpipe, x.host = Host::Wall, x.floor = k, x.source = here->wall, x.facing = front.out;
        x.box = here->box(at, at + PipeWidth, PipeNear, PipeFar);
        const Floor& f = b.floors[size_t(k)];
        x.bottom = f.elevation, x.top = f.elevation + f.height;
        if (!fitter.fits(x)) return false;
        run.push_back(x);
    }
    for (const Fitting& x : run) fitter.put(x);
    return !run.empty();
}

void pipes(Fitter& fitter) {
    const Building& b = fitter.building;
    for (const Face& k : fronts(fitter, b.top())) {
        const int32_t length = k.to - k.from;
        const bool side = (int(k.out) - int(b.front)) % 2 != 0;
        if (length < 3000 || side) continue;
        // One at each end and more along a long front, each within reach of its place.
        const int32_t count = length < 9000 ? 1 : length / 14000 + 2;
        for (int32_t i = 0; i < count; ++i) {
            const int32_t want = k.from + 200 + (count == 1 ? 0 : int32_t(int64_t(length - 400 - PipeWidth) * i / (count - 1)));
            for (int32_t off = 0; off <= 2400; off += 100) {
                const int32_t right = want + off, left = want - off;
                if (right + PipeWidth <= k.to - 60 && pipe(fitter, k, right)) break;
                if (off && left >= k.from + 60 && pipe(fitter, k, left)) break;
            }
        }
    }
}

void canopies(Fitter& fitter, const Manner& m) {
    const Building& b = fitter.building;
    const Floor& ground = b.floors[size_t(b.ground)];
    const bool concrete = b.kind != Kind::SelfBuilt && b.kind != Kind::Shophouse;
    for (const Face& k : fitter.walls(b.ground))
        for (int32_t i = 0; i < int32_t(ground.doors.size()); ++i) {
            const Door& d = ground.doors[size_t(i)];
            if (d.wall != k.wall || !d.leaf) continue;
            Fitting x;
            x.type = concrete ? Fixture::Canopy : Fixture::Awning;
            x.style = concrete ? 0 : uint8_t(m.seed & 1 ? style::Arched : style::Pitched);
            x.host = Host::Door, x.floor = b.ground, x.source = i, x.facing = k.out;
            x.bottom = ground.elevation + size::HomeDoorHeight + (concrete ? 150 : 100), x.top = x.bottom + (concrete ? SlabThickness : 250);
            const int32_t from = k.from + d.offset, to = from + d.width;
            if (b.framed && d.width >= 2000) {
                if (porch(fitter, k, i)) continue;
                // Right across the entrance hall, over its glass.
                x.bottom = ground.elevation + ground.height - 700, x.top = x.bottom + SlabThickness;
                for (const int32_t reach : {3000, 2400, 1800, 1200, 800}) {
                    x.box = k.box(k.from + 20, k.to - 20, 0, reach);
                    if (fitter.put(x)) break;
                }
                continue;
            }
            bool hung = false;
            for (const int32_t reach : {1400, 1000, 750, 550})
                for (const int32_t past : {300, 100, 0}) { // No wider than the windows beside the door allow.
                    if (hung || (reach > 1000 && b.kind != Kind::Tower)) continue;
                    x.box = k.box(std::max(from - past, k.from + 20), std::min(to + past, k.to - 20), 0, reach);
                    hung = fitter.put(x);
                }
        }
    // The top balcony of every stack has nothing over it.
    for (int32_t fi = 0; fi < int32_t(b.floors.size()); ++fi) {
        const Floor& f = b.floors[size_t(fi)];
        for (int32_t i = 0; i < int32_t(f.balconies.size()); ++i) {
            const Balcony& c = f.balconies[size_t(i)];
            if (size_t(fi) + 1 < b.floors.size() &&
                std::ranges::any_of(b.floors[size_t(fi) + 1].balconies, [&](const Balcony& o) { return !intersect(o.box, c.box).empty(); }))
                continue;
            Fitting x;
            x.type = Fixture::Canopy, x.host = Host::Balcony, x.floor = fi, x.source = i, x.facing = facing(b, c);
            x.box = outside(b, c, f);
            x.top = f.elevation + f.height, x.bottom = x.top - SlabThickness;
            fitter.put(x);
        }
    }
}

// A board over each shop, and for a shophouse one more across its front,
// between the arcade and the windows upstairs.
void signs(Fitter& fitter, const Manner& m) {
    const Building& b = fitter.building;
    det::Rng rng(det::child(m.seed, 0x0e6)), brush(det::child(m.seed, 0x0e8));
    Fitting x;
    x.type = Fixture::Signboard, x.style = uint8_t(brush.below(style::Boards));
    // No two boards next to each other look alike.
    const auto repaint = [&] { x.style = uint8_t((x.style + 1 + brush.below(style::Boards - 1)) % style::Boards); };
    std::vector<int32_t> shops;
    for (const Component& c : fitter.shutters())
        if (c.floor == 0) shops.push_back(c.source);
    const std::vector<int32_t> open = waysIn(b, shops);
    for (const Component& c : fitter.shutters()) {
        const Floor& f = b.floors[size_t(c.floor)];
        const Face k = shopfront(b, c);
        const Door& d = f.doors[size_t(c.source)];
        const int32_t from = k.from + d.offset, to = from + d.width, high = 100 * rng.range(6, 9);
        x.host = Host::Door, x.floor = c.floor, x.source = c.source, x.facing = k.out;
        // Most shops are shut for good, but not the one people go upstairs through.
        Fitting roll = x;
        const uint32_t state = rng.below(100);
        const bool way = c.floor == 0 && std::ranges::find(open, c.source) != open.end();
        roll.type = Fixture::Shutter, roll.style = way ? style::Up : state < 62 ? style::Down : state < 80 ? style::Stuck : style::Up;
        roll.box = c.box, roll.bottom = c.bottom, roll.top = c.top;
        fitter.put(roll);
        x.box = k.box(std::max(from - 100, k.from + 20), std::min(to + 100, k.to - 20), 0, 160);
        // Up over the edge of the floor above, or where a balcony or an arcade
        // closes the wall off, down over the box the shutter rolls into.
        const int32_t ceiling = f.elevation + f.height - SlabThickness;
        const bool arcade = !f.facade(f.walls[size_t(k.wall)]);
        for (const auto& [bottom, limit] : {std::pair{c.top + 40, ceiling + 600}, std::pair{c.top - 200, ceiling - 20}}) {
            x.bottom = bottom, x.top = std::min(bottom + high, limit);
            if (!(arcade && x.top > ceiling) && fitter.put(x)) break;
        }
        repaint();
    }
    if (b.kind != Kind::Shophouse || fitter.shutters().empty() || b.floors.size() < 2 || rng.chance(1, 4)) return;
    const Floor& up = b.floors[size_t(b.ground) + 1];
    int32_t sill = up.elevation + 900;
    for (const Component& w : fitter.windows(b.ground + 1))
        if (w.facing == b.front) sill = std::min(sill, w.bottom);
    for (const Face& k : fitter.walls(b.ground + 1)) {
        if (k.out != b.front || k.to - k.from < 1600) continue;
        x.host = Host::Wall, x.floor = b.ground + 1, x.source = k.wall, x.facing = k.out;
        x.box = k.box(k.from + 250, k.to - 250, 0, 160);
        x.bottom = up.elevation + 20, x.top = std::min(x.bottom + 700, sill - 120);
        if (x.top - x.bottom >= 350) fitter.put(x), repaint();
    }
}

// The walls of a storey that stand foremost towards the street, not those
// across a courtyard behind them.
std::vector<Face> foremost(const Building& b, std::vector<Face> all) {
    std::erase_if(all, [&](const Face& k) { return k.out != b.front; });
    const int32_t sign = b.front == Side::Back || b.front == Side::Right ? 1 : -1;
    int32_t edge = INT32_MIN;
    for (const Face& k : all) edge = std::max(edge, k.at * sign);
    std::erase_if(all, [&](const Face& k) { return k.at * sign != edge; });
    return all;
}

// Ledges across a house's front at every floor, and a crest on its parapet.
void trim(Fitter& fitter, const Manner& m) {
    const Building& b = fitter.building;
    det::Rng rng(det::child(m.seed, 0x0e7));
    Fitting x;
    x.host = Host::Wall;
    for (int32_t fi = b.ground + 1; m.bands && fi <= b.top(); ++fi) {
        std::vector<Fitting> run;
        bool whole = true;
        for (const Face& k : foremost(b, {fitter.walls(fi).begin(), fitter.walls(fi).end()})) {
            x.type = Fixture::Band, x.floor = fi, x.source = k.wall, x.facing = k.out;
            x.box = k.box(k.from, k.to, 0, 90);
            x.top = b.floors[size_t(fi)].elevation, x.bottom = x.top - SlabThickness;
            run.push_back(x), whole = whole && fitter.fits(x);
        }
        // Right across, or not at all where a sign is in the way.
        for (size_t k = 0; whole && k < run.size(); ++k) fitter.put(run[k]);
    }
    if (!m.crest) return;
    const int32_t last = b.top();
    const Floor& f = b.floors[size_t(last)];
    for (const Face& k : foremost(b, fronts(fitter, last))) {
        if (k.to - k.from < 3000) continue;
        const int32_t width = std::min(b.kind == Kind::Office ? 9000 : 3600, (k.to - k.from) * 3 / 5 / Grid * Grid), middle = (k.from + k.to) / 2;
        x.type = Fixture::Crest, x.style = uint8_t(rng.below(3)), x.floor = last, x.source = k.wall, x.facing = k.out;
        x.box = k.box(middle - width / 2, middle + width / 2, -f.walls[size_t(k.wall)].thickness - 15, 15);
        x.bottom = f.elevation + f.height, x.top = x.bottom + ParapetHeight + 100 * rng.range(5, 11);
        fitter.put(x);
    }
}

// The roofs of the top storey, and room to stand things on them.
struct Terrace {
    Fitter& fitter;
    const Building& b = fitter.building;
    const int32_t floor = b.top();
    const Floor& f = b.floors[size_t(floor)];
    const std::vector<Rect> open = roofs(b, floor);
    const int32_t level = f.elevation + f.height;

    bool roofed(const Rect& r) const { return minus(r, open).empty(); }
    static Rect wider(const Rect& r, int32_t by) { return {r.x0 - by, r.y0 - by, r.x1 + by, r.y1 + by}; }
    int32_t under(const Rect& r) const {
        for (int32_t i = 0; i < int32_t(f.rooms.size()); ++i)
            if (!openAir(f.rooms[size_t(i)].type) && !intersect(f.rooms[size_t(i)].box, {r.x0, r.y0, r.x0 + 1, r.y0 + 1}).empty()) return i;
        return -1;
    }
    // Stands on the roof with room to walk round it.
    bool stand(Fitting x, int32_t round) {
        if (!roofed(wider(x.box, round))) return false;
        x.host = Host::Roof, x.floor = floor, x.source = under(x.box);
        Fitting wide = x;
        wide.box = wider(x.box, round);
        return x.source >= 0 && fitter.fits(wide) && fitter.put(x);
    }

    void heads(const Manner& m) {
        // An office has its machine room over all its lifts, and the tank room
        // on that where it is large. The stairs beside them lead out on the roof.
        Rect plant;
        if (b.kind == Kind::Office) {
            const auto join = [&](const Rect& o) {
                plant = plant.empty() ? o : Rect{std::min(plant.x0, o.x0), std::min(plant.y0, o.y0), std::max(plant.x1, o.x1), std::max(plant.y1, o.y1)};
            };
            for (const Room& r : f.rooms)
                if (r.type == RoomType::Lift) join(r.box);
            Fitting x;
            x.type = Fixture::StairHead, x.style = style::Plant, x.facing = b.front;
            x.host = Host::Roof, x.floor = floor, x.source = under(plant), x.box = plant;
            x.bottom = level, x.top = level + (floor >= 12 ? 7200 : 5400);
            if (!m.heads || x.source < 0 || !fitter.put(x)) plant = {};
        }
        for (int32_t i = 0; i < int32_t(f.rooms.size()); ++i) {
            const Room& r = f.rooms[size_t(i)];
            const bool lift = r.type == RoomType::Lift;
            if ((r.type != RoomType::Stair && !lift) || !m.heads || !intersect(r.box, plant).empty()) continue;
            if (!lift && std::ranges::find(b.roofStairs, i) != b.roofStairs.end()) continue; // It is a real one.
            // A straight stair along a whole side wall comes up at its far
            // end, one that doubles back where it began.
            Rect box = r.box;
            const bool tall = box.depth() >= box.width();
            const bool twin = std::min(box.width(), box.depth()) >= HouseStair;
            if (const int32_t length = twin ? ShopStairLength : 4200; std::max(box.width(), box.depth()) > length) {
                const bool low = (b.front == Side::Back || b.front == Side::Right) != twin;
                if (tall) (low ? box.y1 : box.y0) = low ? box.y0 + length : box.y1 - length;
                else (low ? box.x1 : box.x0) = low ? box.x0 + length : box.x1 - length;
            }
            // Its door opens where the roof reaches furthest.
            Side best = Side::Front;
            int64_t most = -1;
            for (const Side s : {Side::Front, Side::Right, Side::Back, Side::Left}) {
                Rect step = box;
                switch (s) {
                case Side::Front: step.y1 = box.y0, step.y0 = box.y0 - 1200; break;
                case Side::Back: step.y0 = box.y1, step.y1 = box.y1 + 1200; break;
                case Side::Left: step.x1 = box.x0, step.x0 = box.x0 - 1200; break;
                case Side::Right: step.x0 = box.x1, step.x1 = box.x1 + 1200; break;
                }
                int64_t area = 0;
                for (const Rect& o : open) area += intersect(o, step).empty() ? 0 : intersect(o, step).area();
                for (const Room& o : f.rooms) // Not onto the next stair's head.
                    if ((o.type == RoomType::Stair || o.type == RoomType::Lift) && !intersect(o.box, step).empty()) area -= 2 * intersect(o.box, step).area();
                if (area > most) most = area, best = s;
            }
            Fitting x;
            x.type = Fixture::StairHead, x.style = lift ? style::Plant : style::Stair, x.host = Host::Roof;
            x.floor = floor, x.source = i, x.box = box, x.facing = best;
            x.bottom = level, x.top = level + (lift ? 3600 : 2700);
            fitter.put(x);
        }
    }

    // Calls `at` for places over the roof, row by row from its sunny or its shady side.
    template <class Place> void rows(Side from, int32_t step, Place at) const {
        Rect all = open.front();
        for (const Rect& r : open) all = {std::min(all.x0, r.x0), std::min(all.y0, r.y0), std::max(all.x1, r.x1), std::max(all.y1, r.y1)};
        const bool along = from == Side::Front || from == Side::Back;
        const int32_t deep = along ? all.depth() : all.width(), wide = along ? all.width() : all.depth();
        for (int32_t row = 0; row < deep; row += 300)
            for (int32_t col = 0; col < wide; col += step) {
                const int32_t x = along ? all.x0 + col : from == Side::Left ? all.x0 + row : all.x1 - row;
                const int32_t y = !along ? all.y0 + col : from == Side::Front ? all.y0 + row : all.y1 - row;
                if (at(x, y)) return;
            }
    }

    void tanks(const Manner& m) {
        if (!m.tanks) return;
        const bool large = m.tank == style::Concrete, tower = b.kind == Kind::Tower || b.kind == Kind::Office;
        const int32_t w = large ? (tower ? 3600 : 2600) : m.tank == style::Upright ? 1200 : 1800, d = large ? (tower ? 3000 : 2200) : 1200;
        const int32_t high = large ? (tower ? 3000 : 2300) : m.tank == style::Upright ? 2200 : 1700;
        // One for each stair of an estate block, one for a house.
        int32_t left = large ? std::max<int32_t>(1, int32_t(std::ranges::count(f.rooms, RoomType::Stair, &Room::type)) / (tower ? 2 : 1)) : 1;
        rows(Side((int(b.front) + 2) % 4), 600, [&](int32_t x, int32_t y) {
            Fitting t;
            t.type = Fixture::WaterTank, t.style = m.tank, t.facing = b.front;
            t.box = {x, y, x + w, y + d};
            t.bottom = level, t.top = level + high;
            // Two units' tanks stand well apart.
            for (const Fitting& o : fitter.placed)
                if (o.type == Fixture::WaterTank && !intersect(wider(t.box, 6000), o.box).empty()) return false;
            left -= stand(t, 500);
            return left <= 0;
        });
    }

    // A row of them, on the side away from the street.
    void coolers(const Manner& m) {
        if (!m.plant) return;
        int32_t left = std::clamp(int32_t(f.outline.front().area() / 300'000'000), 2, 4);
        rows(Side((int(b.front) + 2) % 4), 300, [&](int32_t x, int32_t y) {
            Fitting t;
            t.type = Fixture::CoolingTower, t.facing = b.front;
            t.box = {x, y, x + 2400, y + 2400};
            t.bottom = level, t.top = level + 2800;
            left -= stand(t, 400);
            return left <= 0;
        });
    }

    void collectors(const Manner& m) {
        if (!m.solar) return;
        det::Rng rng(det::child(b.request.building, 0x0e5));
        const uint8_t south = b.request.plot.south;
        Side sun = b.front;
        for (int s = 0; s < 4; ++s)
            if (south == bit(Side(s))) sun = Side(s);
        const bool along = sun == Side::Front || sun == Side::Back;
        const int32_t homes = int32_t(std::ranges::count_if(b.households, [&](const Household& h) { return h.floor >= floor - 1; }));
        int32_t left = b.kind == Kind::SelfBuilt || b.kind == Kind::Shophouse ? 1 : homes;
        std::vector<int32_t> gaps; // Not every household has one.
        rows(sun, 100, [&](int32_t x, int32_t y) {
            const int32_t wide = 1900, deep = 1500;
            Fitting c;
            c.type = Fixture::SolarHeater, c.facing = sun;
            c.box = along ? Rect{x, y, x + wide, y + deep} : Rect{x, y, x + deep, y + wide};
            c.bottom = level, c.top = level + 1500;
            if (!stand(c, 400)) return false;
            if (left > 1 && rng.chance(1, 3)) gaps.push_back(int32_t(fitter.placed.size()) - 1);
            return --left <= 0;
        });
        fitter.withdraw(gaps);
    }
};

} // namespace

void hangServices(Fitter& fitter, const Manner& m) {
    const Building& b = fitter.building;
    for (int32_t fi = 0; fi < int32_t(b.floors.size()); ++fi) {
        const Floor& f = b.floors[size_t(fi)];
        for (const Component& c : fitter.windows(fi)) {
            const Wall& w = f.walls[size_t(f.windows[size_t(c.source)].wall)];
            if (f.rooms[size_t(f.outdoors(w.low) ? w.high : w.low)].household >= 0) continue;
            Fitting x;
            x.type = Fixture::Sash, x.style = m.sash, x.host = Host::Window, x.floor = fi, x.source = c.source;
            x.box = c.box, x.bottom = c.bottom, x.top = c.top, x.facing = c.facing;
            fitter.put(x);
        }
    }
    canopies(fitter, m);
    climbs(fitter);
    ribs(fitter);
    signs(fitter, m);
    trim(fitter, m);
    // Rain runs down inside behind glass and ledges.
    if (!curtain(b.cladding) && b.cladding != Cladding::Strips) pipes(fitter);
}

void topOut(Fitter& fitter, const Manner& m) {
    Terrace t{fitter};
    if (t.open.empty()) return;
    t.heads(m);
    t.tanks(m);
    t.coolers(m);
    t.collectors(m);
}

} // namespace be::building
