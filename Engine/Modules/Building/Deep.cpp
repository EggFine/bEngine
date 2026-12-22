#include "Modules/Building/Flats.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>

// Deep houses on narrow plots, the "bamboo tubes" of old southern streets: a
// front house on the street, then courtyards and back rooms one behind the
// other, and kitchen and bath at the far end before the back yard. The stair
// and a passage beside it run along one side; every bedroom looks onto the
// street, a courtyard or the yard. A family climbs a straight stair and walks
// back along the passage to the next flight; flats share one that doubles
// back, so nobody passes through another's home.
//
//   | front rooms (over the arcade) | y = 0, the street
//   | stair | passage | middle room |
//   | stair | passage | courtyard   |
//   | store | passage | back room   | as many rooms and courtyards as fit
//   | gallery                       |
//   | kitchen | bath | spare room   |
//   | back yard                     |
namespace be::building {
namespace {

inline constexpr int32_t DeepWidth = 8400; // Wider plots take rooms side by side instead.
// A shop's storey in one run with an opening at either end, and what a street
// door swinging in at its foot adds.
inline constexpr int32_t StraightStair = 6000, FootDoor = 500;

struct Band {
    bool court = false;
    int32_t y0 = 0, y1 = 0;
};

struct Deep {
    int32_t width = 0, stair = 0, pass = 0; // The passage's far edge, from the stair's side.
    int32_t front = 0, middle = 0;          // Backs of the front rooms and of the middle room.
    std::vector<Band> bands;                // The first is the courtyard beside the stair.
    int32_t gallery = 0, wet = 0, end = 0;  // Starts of the gallery and the wet row, and the back wall.
    int32_t storeys = 0, back = 0;          // The back house may be lower than the front.
    int32_t split = 0;                      // Where two front rooms part upstairs, 0 for one room.
    bool shop = false, two = false, stairLeft = true, hallLiving = false;
    // A straight stair starts at the arcade when it has its own door there, else from the passage behind the shop.
    DoorAt foot() const { return two || !shop ? DoorAt::Start : DoorAt::End; }
    std::vector<NorthRoom> wetRooms;
    int32_t stairEnd() const { return bands[0].y1; }
};

int32_t roundUp(int64_t v) { return int32_t((v + Grid - 1) / Grid) * Grid; }

struct Extent {
    int32_t least, most;
};

// The rows a plot takes: the least house first, then back rooms and further
// courtyards while they fit, and the depth left over shared out at random.
bool measure(det::Rng& rng, const Plot& plot, bool shop, Deep& d) {
    d.shop = shop;
    d.width = plot.width;
    d.stair = shop ? gridRange(rng, 1100, std::clamp(plot.width - 3600, 1100, 1300))
                   : gridRange(rng, HouseStair, std::clamp(plot.width - 3600, HouseStair, 2100));
    d.pass = d.stair + gridRange(rng, 1200, std::clamp(plot.width - d.stair - 2400, 1200, 1500));
    const int32_t side = d.width - d.pass; // Width of the rooms beside the passage.
    const int32_t climb = shop ? StraightStair + (d.two ? FootDoor : 0) : 0;
    const int32_t middle = std::max({2700, roundUp(6'000'000 / side + 1), climb - 3600});
    // A straight stair takes the length of the middle room and the courtyard.
    std::vector<Extent> parts{shop ? Extent{3000, 4000} : Extent{3300, 4500}, {middle, 4200}, {std::max(2400, climb - middle), 3600}};
    const Extent tail[] = {{1200, 1500}, {2400, 3300}, {YardDepth, 3000}}; // Gallery, wet row, yard.
    int32_t need = 0;
    for (const Extent& p : parts) need += p.least;
    for (const Extent& p : tail) need += p.least;
    if (need > plot.depth) return false;
    std::vector<bool> courts;
    const Extent room{3000, 3900}, court{2400, 3600};
    if (need + room.least <= plot.depth) parts.push_back(room), courts.push_back(false), need += room.least;
    while (!courts.empty() && need + court.least + room.least <= plot.depth && !rng.chance(1, 6)) {
        parts.push_back(court), parts.push_back(room);
        courts.push_back(true), courts.push_back(false);
        need += court.least + room.least;
    }
    parts.insert(parts.end(), std::begin(tail), std::end(tail));
    std::vector<int32_t> size;
    for (const Extent& p : parts) size.push_back(p.least);
    for (int32_t left = plot.depth - need; left > 0; left -= Grid) {
        const size_t i = rng.below(uint32_t(size.size()));
        // What no row can use falls to the yard, the last part.
        size[size[i] < parts[i].most ? i : size.size() - 1] += Grid;
    }
    d.front = size[0];
    d.middle = d.front + size[1];
    int32_t y = d.middle;
    d.bands.push_back({true, y, y + size[2]});
    y += size[2];
    for (size_t i = 0; i < courts.size(); ++i) {
        d.bands.push_back({courts[i], y, y + size[3 + i]});
        y += size[3 + i];
    }
    d.gallery = y;
    d.wet = y + size[size.size() - 3];
    d.end = d.wet + size[size.size() - 2];
    return true;
}

struct Layout {
    int32_t arcade = -1, stair = -1, hall = -1, middle = -1, gallery = -1, passage = -1;
    std::vector<int32_t> front, rooms, stores, courts, wet;
    Rect shaft;
};

// Lays one storey with the stair on the left.
Layout storey(Floor& f, const Deep& d, int32_t level, int32_t owner, int32_t stairOwner) {
    const bool ground = level == 0, back = level < d.back;
    const bool home = ground || level == 1; // A living room of its own on these floors.
    Layout l;
    if (ground && d.shop) {
        l.arcade = addRoom(f, RoomType::Arcade, -1, {0, 0, d.width, d.front});
        l.stair = addRoom(f, RoomType::Stair, stairOwner, {0, d.front, d.stair, d.stairEnd()});
        l.middle = addRoom(f, RoomType::Shop, owner, {d.stair, d.front, d.width, d.middle});
        l.hall = addRoom(f, RoomType::Hall, owner, {d.stair, d.middle, d.pass, d.stairEnd()});
    } else {
        // Downstairs in a narrow walk-up the stair passage runs to the street.
        const int32_t from = ground ? d.stair : 0;
        l.stair = addRoom(f, RoomType::Stair, stairOwner, {0, ground ? 0 : d.front, d.stair, d.stairEnd()});
        // The living room takes the 10 m2 it needs, or a little over half.
        const int32_t main = std::max((d.width - from + 600) / 2 / Grid * Grid, roundUp(10'000'000 / d.front + 1));
        const int32_t cut = !ground ? d.split : d.width - from - main >= 2400 ? from + main : 0;
        const bool cluster = !ground && cut && d.hallLiving; // Front bedrooms round a living room in the middle.
        const RoomType street = cluster || !(home || !d.shop) ? RoomType::Bedroom : RoomType::Living;
        l.front.push_back(addRoom(f, street, owner, {from, 0, cut && (ground || cluster) ? cut : d.width, d.front}));
        if (cut && (ground || cluster)) l.front.push_back(addRoom(f, RoomType::Bedroom, owner, {cut, 0, d.width, d.front}));
        l.hall = addRoom(f, RoomType::Hall, owner, {d.stair, d.front, d.pass, d.stairEnd()});
        l.middle = addRoom(f, cluster ? RoomType::Living : RoomType::Bedroom, owner, {d.pass, d.front, d.width, d.middle});
    }
    f.outline = ground ? std::vector<Rect>{{0, 0, d.width, d.end}}
                       : std::vector<Rect>{{0, 0, d.width, d.middle}, {0, d.middle, d.pass, d.stairEnd()}};
    if (ground) l.courts.push_back(addRoom(f, RoomType::Courtyard, owner, {d.pass, d.middle, d.width, d.stairEnd()}));
    if (!back) return l;
    // The back house: the passage goes on past store rooms, back rooms and
    // further courtyards to a gallery across the whole width.
    if (d.gallery > d.stairEnd()) l.passage = addRoom(f, RoomType::Hall, owner, {d.stair, d.stairEnd(), d.pass, d.gallery});
    for (size_t i = 1; i < d.bands.size(); ++i) {
        const Band& b = d.bands[i];
        l.stores.push_back(addRoom(f, RoomType::Storage, owner, {0, b.y0, d.stair, b.y1}));
        const Rect box{d.pass, b.y0, d.width, b.y1};
        if (!ground) f.outline.push_back({0, b.y0, b.court ? d.pass : d.width, b.y1});
        if (!b.court) {
            const bool dining = ground && i == 1 && !d.two && d.shop;
            l.rooms.push_back(addRoom(f, dining ? RoomType::Dining : RoomType::Bedroom, owner, box));
        } else if (ground) {
            l.courts.push_back(addRoom(f, RoomType::Courtyard, owner, box));
        }
    }
    l.gallery = addRoom(f, RoomType::Hall, owner, {0, d.gallery, d.width, d.wet});
    if (!ground) f.outline.push_back({0, d.gallery, d.width, d.end});
    const bool kitchens = ground || !d.shop || (d.two && level == 1);
    l.wet = wetRow(f, d.wetRooms, owner, {0, d.wet, d.width, d.end}, kitchens, l.shaft);
    return l;
}

// Doors of one storey, and which walls carry the floors above.
void wire(Building& b, Floor& f, const Deep& d, const Layout& l, const Plot& plot, det::Rng& rng) {
    const bool ground = f.level == 0;
    std::vector<int32_t> rows{d.middle, d.gallery, d.wet};
    for (const Band& band : d.bands) rows.push_back(band.y1);
    const auto type = [&](int32_t r) { return r < 0 ? RoomType::Count : f.rooms[size_t(r)].type; };
    for (Wall& w : f.walls) {
        const bool stair = type(w.low) == RoomType::Stair || type(w.high) == RoomType::Stair;
        const bool row = !w.vertical() && ((w.y0 == d.front && !stair) || std::ranges::find(rows, w.y0) != rows.end());
        w.bearing = f.facade(w) || (row && !w.exterior()) || (w.vertical() && stair);
        w.thickness = w.bearing ? BrickWall : Partition;
        // The passage runs on under a beam into the back house and the gallery.
        const bool on = !w.vertical() && type(w.low) == RoomType::Hall && type(w.high) == RoomType::Hall;
        w.open = on || (l.arcade >= 0 && !w.vertical() && w.y0 == 0);
        if (w.open) w.bearing = true;
    }
    markPlotWalls(b, f, plot.streets);

    const auto door = [&](int32_t from, int32_t to, int32_t width) {
        return addDoor(f, from, to, width, true, rng.chance(1, 2) ? DoorAt::Start : DoorAt::End);
    };
    const int32_t narrow = std::min(900, d.pass - d.stair - 4 * Grid); // Doors at the end of the passage.
    Household& home = b.households[size_t(f.rooms[size_t(l.hall)].household)];
    const auto landing = [&](DoorAt at) { addDoorOn(f, findWall(f, l.hall, l.stair, 1300), l.hall, l.stair, 900, false, at); };
    if (l.arcade >= 0) {
        openArcade(b, f, l.arcade);
        const int32_t shop = findWall(f, l.arcade, l.middle, 1300);
        home.entrance = addDoorOn(f, shop, l.arcade, l.middle, std::min(3600, d.width - d.stair - 6 * Grid), false, DoorAt::Middle);
        if (d.two) b.households[1].entrance = addDoor(f, l.arcade, l.stair, d.stair - 4 * Grid, true, DoorAt::Middle);
        door(l.middle, l.hall, narrow);
        if (!d.two) landing(d.foot());
    } else if (ground) {
        // A narrow walk-up: the ground floor flat's own door, and the stair's.
        const int32_t main = facadeWall(f, l.front[0], Side::Front, b.footprint);
        home.entrance = addDoorOn(f, main, Outside, l.front[0], 1000, true, DoorAt::Start);
        b.entrances.push_back(home.entrance);
        b.entrances.push_back(addDoorOn(f, facadeWall(f, l.stair, Side::Front, b.footprint), Outside, l.stair, 1000, true, DoorAt::Middle));
    } else if (f.rooms[size_t(l.stair)].household < 0) {
        home.entrance = addDoor(f, l.stair, l.hall, 900, true, DoorAt::Start);
    } else {
        // Up at one end, and on to the next flight at the other.
        landing(d.foot() == DoorAt::Start ? DoorAt::End : DoorAt::Start);
        if (f.level + 1 < d.storeys) landing(d.foot());
    }
    if (l.arcade < 0) {
        // The front rooms open off the end of the passage, the second off the
        // living room beside or behind it.
        if (type(l.front[0]) == RoomType::Living) addArch(f, l.hall, l.front[0], 1500);
        else door(l.hall, l.front[0], narrow);
        if (type(l.middle) == RoomType::Living) addArch(f, l.hall, l.middle, 1500);
        else door(l.hall, l.middle, 900);
        if (l.front.size() > 1) door(type(l.middle) == RoomType::Living ? l.middle : l.front[0], l.front[1], 900);
    }
    const auto passage = [&](int32_t room, int32_t width) { // From whichever stretch of the passage runs beside it.
        return door(findWall(f, l.hall, room, width + 4 * Grid) >= 0 ? l.hall : l.passage, room, width);
    };
    for (int32_t r : l.courts) {
        const int32_t from = findWall(f, l.hall, r, 1300) >= 0 ? l.hall : l.passage;
        addDoor(f, from, r, 900, true, DoorAt::Middle);
    }
    for (int32_t r : l.rooms)
        if (type(r) == RoomType::Dining) addArch(f, l.passage, r, 1500);
        else passage(r, 900);
    for (int32_t r : l.stores) passage(r, 800);
    for (int32_t r : l.wet)
        if (type(r) == RoomType::Dining) addArch(f, l.gallery, r, 1500);
        else door(l.gallery, r, doorWidth(type(r)));
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (w.open && !w.exterior() && type(w.low) == RoomType::Hall) f.doors.push_back({i, 0, w.length(), w.low, w.high, false});
    }
}

} // namespace

bool generateDeep(const Request& req, bool shop, Building& b) {
    const Plot& plot = req.plot;
    if (plot.width > DeepWidth || plot.width < (shop ? ShophouseWidth : TenementWidth)) return false;
    det::Rng village(det::child(req.estate, uint64_t(Kind::Shophouse)));
    det::Rng rng(det::child(req.building, 1));
    Deep d;
    d.two = shop && rng.chance(2, 5);
    if (!measure(rng, plot, shop, d)) return false;
    d.stairLeft = rng.chance(1, 2);
    d.storeys = shop ? std::clamp(village.range(3, 4) + (rng.chance(1, 3) ? rng.range(-1, 1) : 0), 2, 5) : village.range(4, 6);
    // One family lets its back house be lower; flats need a kitchen each.
    d.back = !shop ? d.storeys : rng.range(d.two ? 2 : 1, d.storeys);
    d.wetRooms = northRooms(rng, d.width, d.end - d.wet);
    // Two front bedrooms upstairs where a living room behind them can serve both.
    const int64_t behind = int64_t(d.width - d.pass) * (d.middle - d.front);
    if (d.width >= 5400 && behind >= 10'000'000 && d.width - d.pass >= 2400) {
        const int32_t least = std::max(2700, d.pass);
        if (least <= d.width - 2400) d.split = gridRange(rng, least, d.width - 2400), d.hallLiving = true;
    }

    b = {};
    b.kind = req.kind;
    b.plot = {0, 0, plot.width, plot.depth};
    b.footprint = {0, 0, d.width, d.end};
    const int32_t households = !shop ? d.storeys : d.two ? 2 : 1;
    for (int32_t i = 0; i < households; ++i) b.households.push_back({shop ? 0 : i, -1, det::child(req.building, uint64_t(i)), {}});
    int32_t below = -1;
    for (int32_t level = 0; level < d.storeys; ++level) {
        Floor& f = b.floors.emplace_back();
        f.level = level;
        f.height = level == 0 && shop ? 3300 : 3000;
        f.elevation = level == 0 ? 0 : b.floors[size_t(level - 1)].elevation + b.floors[size_t(level - 1)].height;
        const int32_t owner = !shop ? level : level == 0 ? 0 : households - 1;
        Layout l = storey(f, d, level, owner, shop ? households - 1 : -1);
        if (!d.stairLeft) {
            for (Room& r : f.rooms) r.box = mirrored(r.box, 0, d.width);
            for (Rect& r : f.outline) r = mirrored(r, 0, d.width);
            l.shaft = mirrored(l.shaft, 0, d.width);
        }
        if (level == 0) {
            b.shafts.push_back(l.shaft);
            addYards(b, f, 0);
        }
        buildWalls(f, BrickWall, Partition);
        det::Rng doors(det::child(req.building, uint64_t(0x100 + level)));
        wire(b, f, d, l, plot, doors);
        if (below >= 0) b.flights.push_back({level - 1, below, l.stair});
        below = l.stair;
        if (level == 0) {
            std::vector<int32_t> backs;
            for (const RoomType t : {RoomType::Dining, RoomType::Storage, RoomType::Kitchen, RoomType::Bedroom, RoomType::Bath})
                for (int32_t r : l.wet)
                    if (f.rooms[size_t(r)].type == t) backs.push_back(r);
            openYards(b, f, plot.streets, backs);
        }
        finishStorey(b, f);
    }
    settle(b);
    return true;
}

} // namespace be::building
