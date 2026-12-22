#include "Modules/Building/Flats.hpp"
#include "Modules/Building/Space.hpp"
#include "Modules/Building/Stairs.hpp"

#include <algorithm>

// Deep shophouses on narrow plots, the "bamboo tubes" of old southern streets:
// a front house over the arcade, then courtyards and back rooms one behind the
// other, and kitchen and bath at the far end before the back yard. A straight
// stair runs along one side, and people walk back beside it to the next
// flight. Every bedroom looks onto the street, a courtyard or the yard.
//
//   | front rooms (over the arcade) | y = 0, the street
//   | stair | passage | middle room |
//   | stair | passage | courtyard   |
//   | store | passage | back room   | as many rooms and courtyards as fit
//   | gallery                       |
//   | kitchen | bath | spare room   |
//   | back yard                     |
//
// Under seven metres there is no width for a room beside the passage. The hall
// takes all of it then, and further back come a courtyard and a room beside a
// passage along the other side, where even that fits.
namespace be::building {
namespace {

// Room for a passage with a bedroom beside it.
inline constexpr int32_t Abreast = size::Hall + size::Bedroom;
inline constexpr int32_t DeepStair = size::StraightRun + 300; // Axis to axis, on the grid.
inline constexpr int32_t DeepGallery = 1900;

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
    bool two = false, stairLeft = true, hallLiving = false;
    bool slim = false; // The hall takes the whole width beside the stair.
    // The stair starts at the arcade when it has its own door there, else from the hall behind the shop.
    DoorAt foot() const { return two ? DoorAt::Start : DoorAt::End; }
    std::vector<NorthRoom> wetRooms;
    int32_t stairEnd() const { return bands[0].y1; }
    // The passage past the back rooms, and what lies beside it.
    int32_t alley() const { return slim ? width - size::Hall : stair; }
    int32_t alleyEnd() const { return slim ? width : pass; }
    int32_t roomFrom() const { return slim ? 0 : pass; }
    int32_t roomTo() const { return slim ? alley() : width; }
};

int32_t roundUp(int64_t v) { return int32_t((v + Grid - 1) / Grid) * Grid; }
// The length of a straight stair between the axes of its end walls.
int32_t deepStair(int32_t width, bool door) {
    // Landings as deep as the flight is wide; a street door swinging in at its foot wants more.
    const int32_t landing = width - 2 * HalfWall, foot = door ? std::max(landing, size::HomeDoor + 650) : landing;
    return roundUp(landing + foot + (size::ShopStorey / 190 - 1) * 220 + 2 * HalfWall);
}

struct Extent {
    int32_t least, most;
};

// The rows a plot takes: the least house first, then back rooms and further
// courtyards while they fit, and the depth left over shared out at random.
bool measure(det::Rng& rng, const Plot& plot, Deep& d) {
    d.width = plot.width;
    d.slim = d.width < DeepStair + Abreast;
    d.stair = gridRange(rng, DeepStair, std::clamp(d.width - (d.slim ? 3400 : Abreast), DeepStair, size::Run + 300));
    // A wider stair is a longer one, so the least depths take the narrowest.
    constexpr int32_t others = 3000 + DeepGallery + size::North + YardDepth; // Front rooms, gallery, wet row and yard.
    while (d.stair > DeepStair && deepStair(d.stair, d.two) + others > plot.depth) d.stair -= Grid;
    d.pass = d.slim ? d.width : d.stair + gridRange(rng, size::Hall, std::clamp(d.width - d.stair - size::Bedroom, size::Hall, size::WideHall));
    // The stair climbs a shop's storey in one run between two landings.
    const int32_t least = deepStair(d.stair, d.two), middle = 4200;
    std::vector<Extent> parts{{3000, 4000}, {middle, 5000}, {least - middle, least - middle + 600}};
    const Extent tail[] = {{DeepGallery, size::WideHall}, {size::North, 3700}, {YardDepth, 3000}}; // Gallery, wet row, yard.
    int32_t need = 0;
    for (const Extent& p : parts) need += p.least;
    for (const Extent& p : tail) need += p.least;
    if (need > plot.depth) return false;
    std::vector<bool> courts;
    const Extent room{size::Bay, 4200}, court{2400, 3600};
    // The first back room has its light from the courtyard beside the stair.
    if (!d.slim && need + room.least <= plot.depth) parts.push_back(room), courts.push_back(false), need += room.least;
    while ((d.slim ? d.width >= Abreast : !courts.empty()) && need + court.least + room.least <= plot.depth && !rng.chance(1, 6)) {
        parts.push_back(court), parts.push_back(room);
        courts.push_back(true), courts.push_back(false);
        need += court.least + room.least;
    }
    parts.insert(parts.end(), std::begin(tail), std::end(tail));
    std::vector<int32_t> size;
    for (const Extent& p : parts) size.push_back(p.least);
    int32_t left = plot.depth - need;
    const size_t gallery = size.size() - 3;
    for (; left > 0 && size[gallery] < size::Hall; left -= Grid) size[gallery] += Grid;
    for (; left > 0; left -= Grid) {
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
    Layout l;
    if (ground) l.arcade = addRoom(f, RoomType::Arcade, -1, {0, 0, d.width, d.front});
    l.stair = addRoom(f, RoomType::Stair, stairOwner, {0, d.front, d.stair, d.stairEnd()});
    if (ground) {
        l.middle = addRoom(f, RoomType::Shop, owner, {d.stair, d.front, d.width, d.middle});
        l.hall = addRoom(f, RoomType::Hall, owner, {d.stair, d.middle, d.pass, d.stairEnd()});
        if (!d.slim) l.courts.push_back(addRoom(f, RoomType::Courtyard, owner, {d.pass, d.middle, d.width, d.stairEnd()}));
        f.outline = {{0, 0, d.width, d.end}};
    } else {
        const bool cluster = d.split && d.hallLiving; // Front bedrooms round a living room in the middle.
        const RoomType street = cluster || level > 1 ? RoomType::Bedroom : RoomType::Living;
        const bool parts = d.split && (cluster || d.slim);
        l.front.push_back(addRoom(f, street, owner, {0, 0, parts ? d.split : d.width, d.front}));
        if (parts) l.front.push_back(addRoom(f, RoomType::Bedroom, owner, {d.split, 0, d.width, d.front}));
        l.hall = addRoom(f, RoomType::Hall, owner, {d.stair, d.front, d.pass, d.stairEnd()});
        if (!d.slim) l.middle = addRoom(f, cluster ? RoomType::Living : RoomType::Bedroom, owner, {d.pass, d.front, d.width, d.middle});
        if (d.slim) f.outline = {{0, 0, d.width, d.stairEnd()}};
        else f.outline = {{0, 0, d.width, d.middle}, {0, d.middle, d.pass, d.stairEnd()}};
    }
    if (!back) return l;
    // The back house: the passage goes on past store rooms, back rooms and
    // further courtyards to a gallery across the whole width.
    if (d.gallery > d.stairEnd()) l.passage = addRoom(f, RoomType::Hall, owner, {d.alley(), d.stairEnd(), d.alleyEnd(), d.gallery});
    for (size_t i = 1; i < d.bands.size(); ++i) {
        const Band& b = d.bands[i];
        if (!d.slim) l.stores.push_back(addRoom(f, RoomType::Storage, owner, {0, b.y0, d.stair, b.y1}));
        const Rect box{d.roomFrom(), b.y0, d.roomTo(), b.y1};
        if (!ground) f.outline.push_back({b.court && d.slim ? d.alley() : 0, b.y0, b.court ? d.alleyEnd() : d.width, b.y1});
        if (!b.court) {
            const bool dining = ground && l.rooms.empty() && !d.two;
            l.rooms.push_back(addRoom(f, dining ? RoomType::Dining : RoomType::Bedroom, owner, box));
        } else if (ground) {
            l.courts.push_back(addRoom(f, RoomType::Courtyard, owner, box));
        }
    }
    l.gallery = addRoom(f, RoomType::Hall, owner, {0, d.gallery, d.width, d.wet});
    if (!ground) f.outline.push_back({0, d.gallery, d.width, d.end});
    l.wet = wetRow(f, d.wetRooms, owner, {0, d.wet, d.width, d.end}, ground || (d.two && level == 1), l.shaft);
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
        // The passage runs on under a beam into the gallery. A door parts it
        // from the hall, or one could see from the front rooms to the back wall.
        const bool on = !w.vertical() && type(w.low) == RoomType::Hall && type(w.high) == RoomType::Hall &&
                        !(l.passage >= 0 && (w.low == l.hall || w.high == l.hall));
        w.open = on || (l.arcade >= 0 && !w.vertical() && w.y0 == 0);
        if (w.open) w.bearing = true;
    }
    markPlotWalls(b, f, plot.streets);

    const auto door = [&](int32_t from, int32_t to) {
        return addDoor(f, from, to, size::RoomDoor, true, rng.chance(1, 2) ? DoorAt::Start : DoorAt::End);
    };
    Household& home = b.households[size_t(f.rooms[size_t(l.hall)].household)];
    const auto landing = [&](DoorAt at) { addDoorOn(f, findWall(f, l.hall, l.stair, 1700), l.hall, l.stair, 1300, false, at); };
    if (ground) {
        openArcade(b, f, l.arcade);
        const int32_t shop = findWall(f, l.arcade, l.middle, 1300);
        home.entrance = addDoorOn(f, shop, l.arcade, l.middle, std::min(3600, d.width - d.stair - 6 * Grid), false, DoorAt::Middle);
        if (d.two) b.households[1].entrance = addDoor(f, l.arcade, l.stair, size::HomeDoor, true, DoorAt::Middle);
        door(l.middle, l.hall);
        if (!d.two) landing(d.foot());
    } else {
        // Up at one end, and on to the next flight, or the roof, at the other.
        landing(d.foot() == DoorAt::Start ? DoorAt::End : DoorAt::Start);
        landing(d.foot());
        // The front rooms open off the near end of the hall, or the second off
        // the living room beside or behind it.
        if (type(l.front[0]) == RoomType::Living) addArch(f, l.hall, l.front[0], size::Arch);
        else door(l.hall, l.front[0]);
        const bool cluster = type(l.middle) == RoomType::Living;
        if (cluster) addArch(f, l.hall, l.middle, size::Arch);
        else if (l.middle >= 0) door(l.hall, l.middle);
        if (l.front.size() > 1) door(cluster ? l.middle : l.hall, l.front[1]);
    }
    const auto passage = [&](int32_t room) { // From whichever stretch of the passage runs beside it.
        return door(!d.slim && findWall(f, l.hall, room, size::RoomDoor + 4 * Grid) >= 0 ? l.hall : l.passage, room);
    };
    if (l.passage >= 0) addDoorOn(f, findWall(f, l.hall, l.passage, size::DoubleDoor + 2 * Grid), l.hall, l.passage, size::DoubleDoor, true, DoorAt::Middle);
    for (int32_t r : l.courts) {
        const int32_t from = !d.slim && findWall(f, l.hall, r, 1500) >= 0 ? l.hall : l.passage;
        addDoor(f, from, r, size::RoomDoor, true, DoorAt::Middle);
    }
    for (int32_t r : l.rooms)
        if (type(r) == RoomType::Dining) addArch(f, l.passage, r, size::Arch);
        else passage(r);
    for (int32_t r : l.stores) passage(r);
    for (int32_t r : l.wet)
        if (type(r) == RoomType::Dining) addArch(f, l.gallery, r, size::Arch);
        else door(l.gallery, r);
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (w.open && !w.exterior() && type(w.low) == RoomType::Hall) f.doors.push_back({i, 0, w.length(), w.low, w.high, false});
    }
}

} // namespace

bool generateDeep(const Request& req, Building& b) {
    const Plot& plot = req.plot;
    if (plot.width >= HouseWidth || plot.width < ShophouseWidth) return false;
    det::Rng village(det::child(req.estate, uint64_t(Kind::Shophouse)));
    det::Rng rng(det::child(req.building, 1));
    Deep d;
    d.two = rng.chance(2, 5) && plot.depth >= DeepShophouse + 1000;
    if (!measure(rng, plot, d)) return false;
    d.stairLeft = rng.chance(1, 2);
    d.storeys = std::clamp(village.range(3, 4) + (rng.chance(1, 3) ? rng.range(-1, 1) : 0), 2, 5);
    d.back = rng.range(d.two ? 2 : 1, d.storeys); // The back house may be lower.
    d.wetRooms = northRooms(rng, d.width, d.end - d.wet);
    // Two front rooms upstairs, both off the hall; or with a living room behind them that serves both.
    const int32_t least = d.slim ? std::max({size::Living, d.stair + 1500, roundUp(11'400'000 / d.front)}) : d.pass, most = d.width - size::Bedroom;
    if (least <= most) d.split = gridRange(rng, least, most), d.hallLiving = !d.slim && d.width - d.pass >= size::Bay && rng.chance(2, 3);

    b = {};
    b.kind = req.kind;
    b.plot = {0, 0, plot.width, plot.depth};
    b.footprint = {0, 0, d.width, d.end};
    const int32_t households = d.two ? 2 : 1;
    for (int32_t i = 0; i < households; ++i) b.households.push_back({0, -1, det::child(req.building, uint64_t(i)), {}});
    int32_t below = -1;
    for (int32_t level = 0; level < d.storeys; ++level) {
        Floor& f = b.floors.emplace_back();
        f.level = level;
        f.height = level == 0 ? size::ShopStorey : size::HomeStorey;
        f.elevation = level == 0 ? 0 : b.floors[size_t(level - 1)].elevation + b.floors[size_t(level - 1)].height;
        Layout l = storey(f, d, level, level == 0 ? 0 : households - 1, households - 1);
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
