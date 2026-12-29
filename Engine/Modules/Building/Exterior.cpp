#include "Modules/Building/Facade.hpp"

#include <algorithm>
#include <bit>
#include <utility>

// What each household did to its own part of the outside. Everything stays
// within its storey, so neighbours above and below never get in each other's way.
namespace be::building {

const char* name(Fixture f) {
    static constexpr const char* names[Fixtures] = {"sash",        "grille",   "enclosure", "apron",      "canopy",     "awning",      "air_conditioner",
                                                     "drying_rack", "downpipe", "signboard", "stair_head", "water_tank", "solar_heater",
                                                     "shutter",     "band",     "crest",      "cooling_tower", "wreck", "pier", "steps", "porch"};
    return int(f) < Fixtures ? names[int(f)] : "?";
}

namespace {

// A window of the household, as it lies on the facade.
struct Opening {
    int32_t window = -1;
    Face face;
    int32_t from = 0, to = 0, sill = 0, head = 0; // Along the wall, and elevations.
    int32_t balcony = -1; // It looks out onto that balcony.
    RoomType room = RoomType::Living;
};

struct Unit {
    int32_t width = 0, height = 0, depth = 0;
};
inline constexpr Unit Large{900, 700, 340}, Small{800, 560, 300};
// What the shops sold over the years: three for a bedroom, and three for a living room.
inline constexpr Unit Sold[] = {{720, 480, 260}, {780, 540, 280}, Small, {860, 620, 320}, Large, {940, 780, 360}};
inline constexpr int32_t Bracket = 90; // Between a unit and its wall.

// What the household is like, from its own seed.
struct Taste {
    uint8_t sash = 0, awning = 0;
    bool grilles = false, cages = false, awnings = false, rack = false;
    bool enclosed = false, barred = false;
    int32_t units = 0;
    bool alike = false, spare = false; // All bought at once; an old one still hangs where a new one came.
    int32_t model = 0;
    int32_t lower = 0, higher = 0; // By how much its fitters missed the neighbours' height, for units and for awnings.
};

Taste taste(const Building& b, const Manner& m, const Household& h, det::Rng& rng) {
    Taste t;
    const int32_t storey = h.floor - b.ground, last = b.top() - h.floor;
    const bool vacant = h.occupants.archetype == Archetype::Vacant, tower = b.kind == Kind::Tower;
    const bool old = b.kind == Kind::WalkUp;
    // Every household had its own fitters, and none of them brought a level.
    det::Rng hands(det::child(h.seed, 0x0e9));
    t.lower = 20 * hands.range(0, 7), t.higher = 20 * hands.range(0, 6);
    det::Rng shop(det::child(h.seed, 0x0ea));
    t.alike = shop.chance(1, 2), t.spare = !vacant && !tower && shop.chance(1, 8), t.model = shop.range(0, 2);
    const uint32_t means = shop.below(100);
    if (b.kind == Kind::Office) {
        // The windows are the landlord's. In a building without a plant of its
        // own every firm hangs up its own units, and bars where burglars reach.
        t.sash = m.sash;
        if (!m.plant) t.units = vacant ? 1 : rng.range(2, 5);
        if (!curtain(b.cladding)) t.grilles = storey == 0 && rng.chance(1, 2);
        return t;
    }
    // Drawn whether they are used or not, so one never shifts the next.
    const bool replaced = rng.chance(2, 5), fearful = rng.chance(1, 5);
    const uint32_t bars = rng.below(100), cage = rng.below(100), closed = rng.below(100), shade = rng.below(100);
    t.sash = !tower && replaced && !vacant ? uint8_t(style::Replaced) : m.sash;
    // Burglars reach the lowest storeys and, over the roof, the top one.
    const uint32_t reach = tower ? 8 : storey == 0 ? 92 : storey == 1 ? 72 : last == 0 ? 55 : 38;
    t.grilles = bars < reach;
    t.cages = !tower && !vacant && storey > 0 && cage < 55;
    t.enclosed = closed < (vacant ? 15u : tower ? 28u : old ? 58u : 30u);
    t.barred = !t.enclosed && !tower && (fearful || (t.grilles && closed < 80));
    t.awnings = !tower && !vacant && shade < (last == 0 ? 60u : 32u);
    t.awning = uint8_t(rng.chance(1, 4) ? style::Arched : style::Pitched);
    t.rack = !tower && !vacant && rng.chance(3, 5);
    t.units = vacant ? rng.range(0, 1) : rng.range(1, tower ? 3 : 2) + (h.occupants.members >= 4 ? 1 : 0);
    // Some made do with fans, and some cooled every room.
    if (!vacant) t.units = means < 11 ? 0 : t.units + (means >= 88);
    return t;
}

struct Dresser {
    Fitter& fitter;
    const Manner& manner;
    const int32_t who;
    const Building& b = fitter.building;
    const Household& home = b.households[size_t(who)];
    det::Rng rng{det::child(home.seed, 0x0e1)};
    const Taste t = taste(b, manner, home, rng);
    std::vector<Opening> openings{};

    Fitting on(const Face& k, Fixture type, uint8_t style) const {
        Fitting x;
        x.type = type, x.style = style, x.host = Host::Wall, x.floor = k.floor, x.source = k.wall, x.household = who, x.facing = k.out;
        return x;
    }
    Fitting over(const Opening& o, Fixture type, uint8_t style) const {
        Fitting x = on(o.face, type, style);
        x.host = Host::Window, x.source = o.window;
        return x;
    }

    void survey() {
        for (const RoomRef& r : home.rooms) {
            const Floor& f = b.floors[size_t(r.floor)];
            for (const Face& k : fitter.walls(r.floor)) {
                if (k.room != r.room) continue;
                for (const Component& c : fitter.windows(r.floor)) {
                    if (f.windows[size_t(c.source)].wall != k.wall) continue;
                    const Window& w = f.windows[size_t(c.source)];
                    Opening o{c.source, k, k.from + w.offset, k.from + w.offset + w.width, c.bottom, c.top, -1, f.rooms[size_t(r.room)].type};
                    for (int32_t i = 0; i < int32_t(f.balconies.size()); ++i)
                        if (!intersect(k.box(o.from, o.to, 0, 300), f.balconies[size_t(i)].box).empty()) o.balcony = i;
                    openings.push_back(o);
                }
            }
        }
    }

    void windows() {
        for (const Opening& o : openings) {
            Fitting x = over(o, Fixture::Sash, t.sash);
            x.box = o.face.box(o.from, o.to, -b.floors[size_t(o.face.floor)].walls[size_t(o.face.wall)].thickness, 0);
            x.bottom = o.sill, x.top = o.head;
            fitter.put(x);
            if (b.floors[size_t(o.face.floor)].windows[size_t(o.window)].pane != Pane::Barred) continue;
            const auto bars = [&](uint8_t style, int32_t beside, int32_t near, int32_t far) {
                Fitting g = over(o, Fixture::Grille, style);
                g.box = o.face.box(std::max(o.from - beside, o.face.from + 20), std::min(o.to + beside, o.face.to - 20), near, far);
                g.bottom = o.sill - beside, g.top = o.head + beside;
                return fitter.put(g);
            };
            const bool room = o.room == RoomType::Living || o.room == RoomType::Bedroom || o.room == RoomType::Dining;
            // Low over a street they go into the opening, not onto the wall.
            if (t.cages && room && bars(style::Cage, 100, 0, 450)) continue;
            if (!bars(style::Flat, 40, 0, 50)) bars(style::Flat, 0, -50, 0);
        }
    }

    void balconies() {
        for (const RoomRef& r : home.rooms) {
            const Floor& f = b.floors[size_t(r.floor)];
            for (int32_t i = 0; i < int32_t(f.balconies.size()); ++i) {
                const Balcony& c = f.balconies[size_t(i)];
                if (c.room != r.room) continue;
                Fitting x;
                x.host = Host::Balcony, x.floor = r.floor, x.source = i, x.household = who;
                x.facing = facing(b, c);
                x.box = outside(b, c, f);
                if (manner.aprons || t.enclosed) {
                    x.type = Fixture::Apron, x.style = manner.aprons ? manner.apron : uint8_t(style::Panel);
                    x.bottom = f.elevation - SlabThickness, x.top = f.elevation + RailingHeight;
                    fitter.put(x);
                }
                if (t.enclosed || t.barred) {
                    x.type = Fixture::Enclosure, x.style = t.enclosed ? style::Glazed : style::Barred;
                    x.bottom = f.elevation + RailingHeight, x.top = f.elevation + f.height - SlabThickness;
                    fitter.put(x);
                } else if (t.rack) {
                    // Poles held out over the rail, where the plot leaves room.
                    const bool along = x.facing == Side::Front || x.facing == Side::Back;
                    const Rect& k = x.box;
                    Face front{r.floor, -1, c.room, x.facing, 0, along ? k.x0 : k.y0, along ? k.x1 : k.y1};
                    front.at = x.facing == Side::Front ? k.y0 : x.facing == Side::Back ? k.y1 : x.facing == Side::Left ? k.x0 : k.x1;
                    x.type = Fixture::DryingRack, x.style = 0;
                    x.bottom = f.elevation + RailingHeight - 80, x.top = f.elevation + RailingHeight;
                    for (const int32_t reach : {700, 500, 400}) {
                        x.box = front.box(front.from + 200, front.to - 200, 0, reach);
                        if (fitter.put(x)) break;
                    }
                }
            }
        }
    }

    // An outdoor unit for the room, near its window: under it, beside it, or
    // high up on the ground floor, where people walk past.
    bool unit(int32_t floor, int32_t room, const Unit& u, int32_t lower, det::Rng& at) {
        const Floor& f = b.floors[size_t(floor)];
        std::vector<Fitting> spots;
        const uint8_t stand = manner.ledges ? style::Louvre : style::Bracket;
        const auto spot = [&](const Face& k, int32_t a, int32_t bottom) {
            if (a < k.from + 60 || a + u.width > k.to - 60) return;
            Fitting x = on(k, Fixture::AirConditioner, stand);
            x.box = k.box(a, a + u.width, 0, Bracket + u.depth);
            x.bottom = bottom, x.top = bottom + u.height;
            if (x.top < f.elevation + f.height - SlabThickness) spots.push_back(x);
        };
        // At the household's own height first, then wherever there is room. On
        // an architect's ledges they all stand level.
        for (int32_t off = lower; ; off = 0) {
            for (const Opening& o : openings) {
                if (o.face.floor != floor || o.face.room != room || o.balcony >= 0) continue;
                const int32_t low = o.sill - 200 - u.height - off, middle = (o.from + o.to - u.width) / 2;
                for (const int32_t bottom : {low, low - 100})
                    for (const int32_t a : {middle, o.from, o.to - u.width}) spot(o.face, a, bottom);
                for (const int32_t bottom : {o.sill - 100 - off, o.sill + 300 - off, f.elevation + Headroom + off})
                    for (const int32_t a : {o.from - u.width - 160, o.to + 160}) spot(o.face, a, bottom);
            }
            for (const Face& k : fitter.walls(floor))
                if (k.room == room)
                    for (const int32_t bottom : {f.elevation + 300 + off, f.elevation + Headroom + off})
                        for (const int32_t a : {k.from + 200, k.to - 200 - u.width}) spot(k, a, bottom);
            if (!off) break;
        }
        // Off the end of the room's own balcony.
        for (int32_t i = 0; i < int32_t(f.balconies.size()); ++i) {
            const Balcony& c = f.balconies[size_t(i)];
            if (c.room != room) continue;
            const Rect r = outside(b, c, f);
            const Side out = facing(b, c);
            const bool along = out == Side::Front || out == Side::Back;
            for (const bool end : {false, true}) {
                const Side side = along ? (end ? Side::Right : Side::Left) : (end ? Side::Back : Side::Front);
                Face k{floor, -1, room, side, end ? (along ? r.x1 : r.y1) : (along ? r.x0 : r.y0), along ? r.y0 : r.x0, along ? r.y1 : r.x1};
                if (k.to - k.from < u.width + 160) continue;
                Fitting x = on(k, Fixture::AirConditioner, stand);
                x.host = Host::Balcony, x.source = i;
                const int32_t a = (k.from + k.to - u.width) / 2;
                x.box = k.box(a, a + u.width, 0, Bracket + u.depth);
                x.bottom = f.elevation + 100 + lower, x.top = x.bottom + u.height;
                spots.push_back(x);
            }
        }
        if (spots.empty()) return false;
        const size_t first = at.below(uint32_t(std::min<size_t>(spots.size(), 4)));
        for (size_t i = 0; i < spots.size(); ++i)
            if (fitter.put(spots[(first + i) % spots.size()])) return true;
        return false;
    }

    void coolers() {
        struct Want {
            RoomRef at;
            RoomType type;
            int64_t area;
        };
        std::vector<Want> rooms;
        for (const RoomRef& r : home.rooms) {
            const Room& k = b.floors[size_t(r.floor)].rooms[size_t(r.room)];
            if (k.type == RoomType::Living || k.type == RoomType::Bedroom || k.type == RoomType::Shop || k.type == RoomType::Office) rooms.push_back({r, k.type, k.box.area()});
        }
        // The largest bedroom first, then the living room, then the rest.
        std::ranges::stable_sort(rooms, std::greater{}, [](const Want& w) { return w.area + (w.type == RoomType::Bedroom ? 6'000'000 : 0); });
        bool spared = false;
        // A large office needs one for every other bay.
        for (size_t i = 0, all = rooms.size(); b.kind == Kind::Office && i < all; ++i)
            for (int64_t rest = rooms[i].area - 50'000'000; rest > 0; rest -= 50'000'000) rooms.push_back(rooms[i]);
        // An architect draws a ledge for every room; what stands on it nobody sees.
        int32_t left = manner.ledges ? int32_t(rooms.size()) : t.units + (t.units ? int32_t(rooms.size()) / 5 : 0);
        for (const Want& w : rooms) {
            if (left <= 0) break;
            // On ledges every storey's unit stands in the same place.
            det::Rng at(manner.ledges ? det::child(manner.seed, uint64_t(w.at.room)) : det::child(home.seed, uint64_t(0x0e2 + w.at.floor * 64 + w.at.room)));
            const bool bedroom = w.type == RoomType::Bedroom;
            const Unit& usual = bedroom ? Small : Large;
            if (manner.ledges) {
                left -= unit(w.at.floor, w.at.room, usual, 0, at);
                continue;
            }
            det::Rng own(det::child(home.seed, uint64_t(0x0ea00 + w.at.floor * 64 + w.at.room)));
            const int32_t model = own.range(0, 2), lower = std::max(0, t.lower + 20 * own.range(-3, 3));
            if (!unit(w.at.floor, w.at.room, Sold[(bedroom ? 0 : 3) + (t.alike ? t.model : model)], lower, at) &&
                !unit(w.at.floor, w.at.room, usual, lower, at)) continue;
            --left;
            if (t.spare && !spared) spared = unit(w.at.floor, w.at.room, Sold[own.range(0, 2)], lower + 20 * own.range(0, 4), at);
        }
    }

    void shades() {
        bool racked = false;
        for (const Opening& o : openings) {
            const bool room = o.room == RoomType::Living || o.room == RoomType::Bedroom;
            if (o.balcony >= 0) continue;
            if (t.awnings && o.room != RoomType::Bath) {
                Fitting x = over(o, Fixture::Awning, t.awning);
                for (const auto& [reach, off] : {std::pair{650, t.higher}, std::pair{450, t.higher}, std::pair{650, 0}, std::pair{450, 0}}) {
                    x.box = o.face.box(std::max(o.from - 150, o.face.from + 20), std::min(o.to + 150, o.face.to - 20), 0, reach);
                    x.bottom = o.head + (t.grilles ? 100 : 40) + off, x.top = std::min(x.bottom + 260, b.floors[size_t(o.face.floor)].elevation + b.floors[size_t(o.face.floor)].height + 40);
                    if (x.top - x.bottom >= 160 && fitter.put(x)) break;
                }
            }
            // One rack under a sunny window.
            if (t.rack && !racked && room && o.face.out == b.front && home.floor > b.ground) {
                Fitting x = over(o, Fixture::DryingRack, 0);
                x.bottom = o.sill - 100, x.top = o.sill - 20;
                for (const int32_t reach : {700, 450}) {
                    x.box = o.face.box(o.from + 50, o.to - 50, 0, reach);
                    if (racked = fitter.put(x); racked) break;
                }
            }
        }
    }
};

} // namespace

Manner manner(const Building& b) {
    Manner m;
    const bool estate = b.kind == Kind::WalkUp || b.kind == Kind::Tower;
    m.seed = det::child(estate ? b.request.estate : b.request.building, 0x0e3 + uint64_t(b.kind));
    det::Rng rng(m.seed);
    const uint32_t sash = rng.below(100), apron = rng.below(100), heads = rng.below(100), tanks = rng.below(100), solar = rng.below(100), tank = rng.below(100),
                   bands = rng.below(100), crest = rng.below(100);
    switch (b.kind) {
    case Kind::Tower:
        m.sash = style::Sliding, m.aprons = apron < 70, m.apron = style::Glass, m.ledges = true;
        m.heads = m.tanks = true, m.tank = style::Concrete, m.solar = b.top() < 18 && solar < 25;
        break;
    case Kind::Office:
        // Behind glass, and in some of the other tall ones, the air is cooled from the roof.
        m.plant = curtain(b.cladding) || (b.top() >= 12 && solar < 50);
        m.sash = b.cladding == Cladding::Bronze ? style::Bronze : b.cladding == Cladding::Teal ? style::Teal : b.cladding == Cladding::Strips || sash < 40 ? style::Film : style::Sliding;
        m.heads = m.tanks = true, m.tank = style::Concrete;
        m.bands = (b.cladding == Cladding::Painted || b.cladding == Cladding::Tiled) && bands < 50;
        m.crest = b.top() < 5 && crest < 60;
        break;
    case Kind::WalkUp:
        m.sash = sash < 65 ? style::Casement : style::Sliding;
        m.aprons = apron < 60, m.apron = style::Masonry;
        m.heads = heads < 60, m.tanks = tanks < 60, m.tank = style::Concrete, m.solar = solar < 60;
        break;
    default:
        m.sash = sash < 40 ? style::Casement : sash < 80 ? style::Sliding : style::Replaced;
        m.aprons = apron < 45, m.apron = style::Masonry;
        m.heads = heads < 75, m.tanks = tanks < 60, m.tank = tank < 60 ? style::Upright : style::Lying, m.solar = solar < 55;
        // Shophouses put on a show towards the street.
        m.bands = bands < (b.kind == Kind::Shophouse ? 60u : 35u), m.crest = crest < (b.kind == Kind::Shophouse ? 45u : 12u);
        break;
    }
    return m;
}

void dress(Fitter& fitter, const Manner& m, int32_t household) {
    Dresser d{fitter, m, household};
    d.survey();
    d.balconies();
    d.windows();
    d.coolers();
    d.shades();
}

void settleWindows(Building& b) {
    if (b.empty()) return;
    const Manner m = manner(b);
    std::vector<std::vector<Face>> walls;
    for (int32_t k = 0; k < int32_t(b.floors.size()); ++k) walls.push_back(faces(b, k));
    const auto behind = [&](int32_t floor, const Window& w) -> const Face* {
        for (const Face& k : walls[size_t(floor)])
            if (k.wall == w.wall) return &k;
        return nullptr;
    };
    const auto wayOut = [](const Window& w) { return w.pane == Pane::Open || w.pane == Pane::Broken; };
    // The great panes of an office are out of reach above the ground floor, and most of them still whole.
    const auto spared = [&](int32_t floor) { return b.request.kind == Kind::Office && floor > b.ground; };
    const auto leave = [&](det::Rng& rng, bool vacant, int32_t floor) { // Nobody opens the fixed panes of a glass front.
        const uint32_t k = rng.below(100);
        if (spared(floor)) return k < 5 ? Pane::Broken : k < 15 && !style::fixed(m.sash) ? Pane::Open : Pane::Shut;
        return k < (vacant ? 35u : 20u) ? Pane::Broken : k < (vacant ? 45u : 42u) ? (style::fixed(m.sash) ? Pane::Broken : Pane::Open) : Pane::Shut;
    };
    // The stairs and passages everybody shares.
    det::Rng common(det::child(b.request.building, 0x0d7));
    for (int32_t k = 0; k < int32_t(b.floors.size()); ++k)
        for (Window& w : b.floors[size_t(k)].windows) w.pane = common.chance(1, spared(k) ? 16 : 4) ? Pane::Broken : Pane::Shut;
    for (const Household& home : b.households) {
        det::Rng rng(det::child(home.seed, 0x0e1)), luck(det::child(home.seed, 0x0d7));
        const Taste t = taste(b, m, home, rng);
        const bool vacant = home.occupants.archetype == Archetype::Vacant;
        bool out = false;
        std::vector<Window*> large;
        for (const RoomRef& r : home.rooms) {
            Floor& f = b.floors[size_t(r.floor)];
            for (const Balcony& c : f.balconies) out = out || (c.room == r.room && !t.barred);
            for (int32_t i = 0; r.floor == b.ground && i < int32_t(f.doors.size()); ++i) {
                const Door& d = f.doors[size_t(i)];
                const int32_t other = d.from == r.room ? d.to : d.to == r.room ? d.from : r.room;
                out = out || (other != r.room && i != home.entrance && (other == Outside || f.outdoors(other)));
            }
            for (Window& w : f.windows) {
                const Face* k = behind(r.floor, w);
                if (!k || k->room != r.room) continue;
                // Behind a balcony's own bars or panes a window needs none.
                const Rect before = k->box(k->from + w.offset, k->from + w.offset + w.width, 0, 300);
                const bool sheltered = std::ranges::any_of(f.balconies, [&](const Balcony& c) { return !intersect(before, c.box).empty(); });
                w.pane = t.grilles && !sheltered ? Pane::Barred : leave(luck, vacant, r.floor);
                if (!climbable(f, w) || sheltered) continue;
                large.push_back(&w);
                out = out || wayOut(w);
            }
        }
        if (!out && !large.empty()) large[luck.below(uint32_t(large.size()))]->pane = style::fixed(m.sash) || luck.chance(1, 2) ? Pane::Broken : Pane::Open;
    }
    // Two ways in on the ground, on different sides.
    Floor& ground = b.floors[size_t(b.ground)];
    uint32_t sides = 0;
    const auto count = [&] { return std::popcount(sides); };
    for (const Door& d : ground.doors)
        if ((d.from == Outside || d.to == Outside) && d.leaf) {
            const Wall& w = ground.walls[size_t(d.wall)];
            sides |= bit(w.low == Outside ? (w.vertical() ? Side::Left : Side::Front) : (w.vertical() ? Side::Right : Side::Back));
        }
    const auto open = [&](const Window& w) -> const Face* {
        const Face* k = behind(b.ground, w);
        return k && ground.walls[size_t(w.wall)].exterior() && climbable(ground, w) ? k : nullptr;
    };
    for (const Window& w : ground.windows)
        if (const Face* k = open(w); k && wayOut(w)) sides |= bit(k->out);
    while (count() < 2) {
        Window* best = nullptr;
        for (Window& w : ground.windows)
            if (const Face* k = open(w); k && !(sides & bit(k->out)) && (!best || w.width > best->width)) best = &w;
        if (!best) break;
        best->pane = Pane::Broken;
        sides |= bit(open(*best)->out);
    }
}

std::vector<Fitting> exterior(const Building& b) {
    if (b.empty()) return {};
    Fitter fitter(b);
    const Manner m = manner(b);
    hangServices(fitter, m);
    for (int32_t h = 0; h < int32_t(b.households.size()); ++h) dress(fitter, m, h);
    topOut(fitter, m);
    return std::move(fitter.placed);
}

} // namespace be::building
