#include "Modules/Building/Flats.hpp"

#include <algorithm>

// Self-built town houses: two to four storeys of brick and concrete on a
// narrow plot, three rows deep. The front row faces the street (a shop or the
// main room with a bedroom), the middle row is the dining room or upstairs
// hall, the back row holds kitchen and bath. A straight stair runs along one
// side wall behind the front row. One family owns the whole house, or the
// ground floor and the floors above are let apart; then the stair gets its
// own street door and belongs to the upper household.
namespace be::building {
namespace {

struct House {
    int32_t width = 0, front = 0, middle = 0, back = 0, stair = 0;
    int32_t storeys = 0, balcony = 0;
    bool stairLeft = true, split = false, shop = false;
    std::vector<int32_t> frontBays, upperBays;
    std::vector<NorthRoom> backRooms;
    int32_t depth() const { return front + middle + back; }
};

House house(det::Rng& village, det::Rng& rng, const Plot& plot) {
    House h;
    h.width = std::min(plot.width, 10800) / Grid * Grid;
    h.stair = gridRange(rng, 1100, 1300);
    // Each range leaves room for the next: the plot is at least 9 m deep.
    h.middle = gridRange(rng, 2400, std::min(3600, plot.depth - 6000));
    h.back = gridRange(rng, 2400, std::min(3300, plot.depth - h.middle - 3600));
    h.front = gridRange(rng, 3600, std::min(5100, plot.depth - h.middle - h.back));
    h.storeys = village.range(2, 4) + (rng.chance(1, 4) ? rng.range(-1, 1) : 0);
    h.storeys = std::clamp(h.storeys, 2, 4);
    h.stairLeft = rng.chance(1, 2);
    h.split = rng.chance(2, 5);
    h.shop = (plot.streets & bit(Side::Front)) && rng.chance(3, 5);
    // Ground front row: in a split house the stair passage takes one side.
    const int32_t groundFront = h.width - (h.split ? h.stair : 0);
    if (!h.shop && groundFront >= 6000) {
        h.frontBays = bays(rng, groundFront, 2, 2700);
        if (h.frontBays[0] < 3300) std::swap(h.frontBays[0], h.frontBays[1]);
    } else {
        h.frontBays = {groundFront};
    }
    h.upperBays = h.width >= 6000 ? bays(rng, h.width, 2, 2700) : std::vector{h.width};
    if (h.upperBays[0] < 3300) std::swap(h.upperBays.front(), h.upperBays.back());
    h.backRooms = northRooms(rng, h.width - h.stair, h.back);
    h.balcony = rng.chance(1, 2) ? gridRange(rng, 1000, 1200) : 0;
    return h;
}

struct Layout {
    int32_t stair = -1, middle = -1;
    std::vector<int32_t> front, back;
    Rect shaft;
};

// Lays one storey with the stair on the left; `mirror` flips it.
Layout storey(Floor& f, const House& h, int32_t level, int32_t ox, int32_t oy, int32_t upper) {
    const int32_t cx = ox + h.stair, x1 = ox + h.width;
    const int32_t yf = oy + h.front, ym = yf + h.middle, yb = oy + h.depth();
    const bool ground = level == 0;
    const int32_t owner = ground ? 0 : upper;
    Layout l;
    const bool passage = ground && h.split;
    l.stair = addRoom(f, RoomType::Stair, ground ? upper : owner, {ox, passage ? oy : yf, cx, yb});
    // Front row.
    int32_t x = passage ? cx : ox;
    const std::vector<int32_t>& bays = ground ? h.frontBays : h.upperBays;
    for (size_t i = 0; i < bays.size(); ++i) {
        RoomType type = RoomType::Bedroom;
        if (ground && h.shop) type = RoomType::Shop;
        else if (i == 0 && (ground || level == 1)) type = RoomType::Living;
        l.front.push_back(addRoom(f, type, owner, {x, oy, x + bays[i], yf}));
        x += bays[i];
    }
    // Middle row: the main room downstairs, a hall upstairs.
    l.middle = addRoom(f, ground ? RoomType::Dining : RoomType::Hall, owner, {cx, yf, x1, ym});
    // Back row: kitchen and bath below and on the upper household's first
    // floor; above that the kitchen's place becomes a bedroom or a store room.
    const bool kitchens = ground || (h.split && level == 1);
    x = cx;
    for (size_t i = 0; i < h.backRooms.size(); ++i) {
        const NorthRoom& r = h.backRooms[i];
        RoomType type = r.type;
        if (!kitchens && (type == RoomType::Kitchen || type == RoomType::Dining))
            type = r.width >= 2400 && int64_t(r.width) * h.back >= 6'000'000 ? RoomType::Bedroom : RoomType::Storage;
        l.back.push_back(addRoom(f, type, owner, {x, ym, x + r.width, yb}));
        x += r.width;
        const bool wet = r.type == RoomType::Kitchen || r.type == RoomType::Bath;
        if (wet && i + 1 < h.backRooms.size() && (h.backRooms[i + 1].type == RoomType::Kitchen ||
                                                  h.backRooms[i + 1].type == RoomType::Bath))
            l.shaft = {x - ShaftSize / 2, yb - ShaftSize, x + ShaftSize / 2, yb};
    }
    return l;
}

Rect mirrored(Rect r, int32_t ox, int32_t width) { return {2 * ox + width - r.x1, r.y0, 2 * ox + width - r.x0, r.y1}; }

} // namespace

Building generateSelfBuilt(const Request& req) {
    const Plot& plot = req.plot;
    if (plot.width < 5400 || plot.depth < 9000) return {};
    det::Rng village(det::child(req.estate, uint64_t(Kind::SelfBuilt)));
    det::Rng rng(det::child(req.building, 1));
    const House h = house(village, rng, plot);
    Building b;
    b.kind = Kind::SelfBuilt;
    // A shop stands on the street line; a house keeps a yard in front.
    const int32_t ox = (plot.width - h.width) / 2 / Grid * Grid;
    const int32_t spare = plot.depth - h.depth();
    const int32_t oy = h.shop ? 0 : spare - gridRange(rng, 0, std::min(spare, 600));
    b.plot = {0, 0, plot.width, plot.depth};
    b.footprint = {ox, oy, ox + h.width, oy + h.depth()};
    const int32_t households = h.split ? 2 : 1;
    for (int32_t i = 0; i < households; ++i) b.households.push_back({0, -1, det::child(req.building, uint64_t(i)), {}});
    const int32_t upper = households - 1;

    det::Rng doors(det::child(req.building, 2));
    int32_t below = -1;
    for (int32_t level = 0; level < h.storeys; ++level) {
        Floor& f = b.floors.emplace_back();
        f.level = level;
        // A shop floor stands taller than the rooms above it.
        f.height = level == 0 && h.shop ? 3300 : 3000;
        f.elevation = level == 0 ? 0 : b.floors[size_t(level - 1)].elevation + b.floors[size_t(level - 1)].height;
        Layout l = storey(f, h, level, ox, oy, upper);
        if (!h.stairLeft) {
            for (Room& r : f.rooms) r.box = mirrored(r.box, ox, h.width);
            l.shaft = mirrored(l.shaft, ox, h.width);
        }
        if (level == 0 && !l.shaft.empty()) b.shafts.push_back(l.shaft);
        buildWalls(f, BrickWall, Partition);
        // The envelope, the row walls behind the front row and the main room,
        // and the stair walls carry the floors; the rest are partitions.
        const int32_t yf = oy + h.front, ym = yf + h.middle;
        auto stair = [&](int32_t room) { return room >= 0 && f.rooms[size_t(room)].type == RoomType::Stair; };
        for (Wall& w : f.walls) {
            const bool row = !w.vertical() && (w.y0 == yf || w.y0 == ym) && !stair(w.low) && !stair(w.high);
            w.bearing = w.exterior() || row || (w.vertical() && (stair(w.low) || stair(w.high)));
            w.thickness = w.bearing ? BrickWall : Partition;
        }

        auto door = [&](int32_t a, int32_t c, RoomType t) {
            return addDoor(f, a, c, doorWidth(t), true, doors.chance(1, 2) ? DoorAt::Start : DoorAt::End);
        };
        auto arch = [&](int32_t a, int32_t c) {
            const int32_t wall = findWall(f, a, c, 1100);
            const int32_t open = wall < 0 ? 900 : std::min(1800, f.walls[size_t(wall)].length() - 4 * Grid);
            return addDoor(f, a, c, open, false, DoorAt::Middle);
        };
        if (level == 0) {
            const int32_t main = l.front[0];
            const int32_t mainWall = facadeWall(f, main, Side::Front, b.footprint);
            const int32_t length = mainWall < 0 ? 0 : f.walls[size_t(mainWall)].length();
            // A shop opens to the street behind a roller shutter; a house through double doors.
            b.households[0].entrance =
                h.shop ? addDoorOn(f, mainWall, Outside, main, std::min(3600, length - 6 * Grid), false, DoorAt::Middle)
                       : length >= 3600 ? addDoorOn(f, mainWall, Outside, main, 1200, true, DoorAt::Middle)
                                        // A narrow front keeps room for its window beside a single door.
                                        : addDoorOn(f, mainWall, Outside, main, 1000, true, DoorAt::Start);
            b.entrances.push_back(b.households[0].entrance);
            if (h.split) {
                const int32_t width = std::min(900, h.stair - 4 * Grid);
                const int32_t wall = facadeWall(f, l.stair, Side::Front, b.footprint);
                b.households[1].entrance = addDoorOn(f, wall, Outside, l.stair, width, true, DoorAt::Middle);
                b.entrances.push_back(b.households[1].entrance);
            }
        }
        // Rooms off the main room or hall; the front bedroom opens off the living room.
        for (size_t i = 0; i < l.front.size(); ++i) {
            const RoomType t = f.rooms[size_t(l.front[i])].type;
            if (t == RoomType::Living) arch(l.middle, l.front[i]);
            else if (t == RoomType::Shop) door(l.middle, l.front[i], t);
            else if (f.rooms[size_t(l.front[0])].type == RoomType::Living) door(l.front[0], l.front[i], t);
            else door(l.middle, l.front[i], t);
        }
        if (level > 0 || !h.split) arch(l.middle, l.stair);
        for (int32_t r : l.back) {
            const RoomType t = f.rooms[size_t(r)].type;
            if (t == RoomType::Dining) arch(l.middle, r);
            else door(l.middle, r, t);
        }
        if (below >= 0) b.flights.push_back({level - 1, below, l.stair});
        below = l.stair;
        // Upper front rooms step out onto balconies over the yard.
        if (level > 0 && h.balcony > 0)
            for (int32_t r : l.front) addBalcony(f, r, Side::Front, b, h.balcony);
        for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
            const Room& room = f.rooms[size_t(r)];
            if (room.household >= 0) b.households[size_t(room.household)].rooms.push_back({level, r});
            if (const int32_t w = windowWidth(room.type)) addWindow(f, r, w);
        }
        renovate(f, b.households);
        furnish(f, b.shafts, b.households);
    }
    settle(b);
    return b;
}

} // namespace be::building
