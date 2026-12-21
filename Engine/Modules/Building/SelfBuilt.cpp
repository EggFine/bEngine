#include "Modules/Building/Flats.hpp"

#include <algorithm>

// Self-built town houses: two to four storeys of brick and concrete on a
// narrow plot, three rows deep. The front row faces the street (a shop or the
// main room with a bedroom), the middle row is the dining room or upstairs
// hall, the back row holds kitchen and bath. A straight stair runs along one
// side wall behind the front row. One family owns the whole house, or the
// ground floor and the floors above are let apart; then the stair gets its
// own street door and belongs to the upper household.
//
// The same plan, four to six storeys high with one flat on every floor off a
// shared stair, is the narrow walk-up of old quarters: a plot too narrow for
// a stair unit with flats either side.
//
// A shophouse (qilou) puts an arcade along the street in front of the same
// plan: a public walkway three to four metres deep, its street side a beam on
// columns and its sides arches through the party walls into the neighbours'
// arcades. The shop opens onto the arcade, and the floors above reach over it
// to the street line.
namespace be::building {
namespace {

enum class Mode : uint8_t { House, Tenement, Shophouse };

struct House {
    int32_t width = 0, front = 0, middle = 0, back = 0, stair = 0, arcade = 0;
    int32_t storeys = 0, balcony = 0;
    bool stairLeft = true, split = false, shop = false, tenement = false;
    std::vector<int32_t> frontBays, upperBays;
    std::vector<NorthRoom> backRooms;
    int32_t depth() const { return arcade + front + middle + back; }
};

House house(det::Rng& village, det::Rng& rng, const Plot& plot, Mode mode) {
    House h;
    const bool tenement = mode == Mode::Tenement;
    h.tenement = tenement;
    // A house fills its plot from side to side, or leaves a side yard wide enough to use.
    h.width = (plot.width <= 12000 ? plot.width : 10800) / Grid * Grid;
    h.stair = gridRange(rng, 1100, 1300);
    // A back row narrower than a 2.1 m kitchen and a 1.5 m bath goes deeper
    // where it can, so the kitchen has wall enough for its stove and sink.
    const bool tight = h.width - h.stair < 3600;
    const auto back = [&](int32_t most) { return gridRange(rng, std::min(tight ? 3000 : 2400, most), most); };
    // Depth the rows may use: back rooms look onto a yard at least 1.2 m
    // deep where the least rows leave room for one.
    const auto usable = [&](int32_t least) { return plot.depth - (plot.depth >= least + YardDepth ? YardDepth : 0); };
    if (mode == Mode::Shophouse && plot.depth < ShophouseDepth) {
        // A shallow shophouse: a narrower arcade and no middle row, at least 8.1 m deep.
        const int32_t depth = usable(ShallowShophouse);
        h.arcade = gridRange(rng, 2400, std::min(3000, depth - 5700));
        const int32_t room = depth - h.arcade;
        h.back = back(std::min(3300, room - 3300));
        h.front = gridRange(rng, 3300, std::min(5100, room - h.back));
    } else if (mode == Mode::Shophouse) {
        // The arcade, then rows that use the plot's depth: a deep shop, a long
        // middle room; what is left is a back yard. The plot is at least 11.4 m deep.
        const int32_t depth = usable(ShophouseDepth);
        h.arcade = gridRange(rng, 3000, std::min(4000, depth - 8400));
        const int32_t room = depth - h.arcade;
        h.middle = gridRange(rng, 2400, std::min(4800, room - 6000));
        h.back = back(std::min(3600, room - h.middle - 3600));
        h.front = gridRange(rng, 3600, std::min(5400, room - h.middle - h.back));
    } else if (plot.depth < 9000) {
        // A shallow narrow walk-up: no middle row, and the stair runs the
        // whole depth beside the front and back rooms. At least 5.7 m deep.
        const int32_t depth = usable(TenementDepth);
        h.back = back(std::min(3300, depth - 3300));
        h.front = gridRange(rng, 3300, std::min(5100, depth - h.back));
    } else {
        // Each range leaves room for the next: the plot is at least 9 m deep.
        const int32_t depth = usable(8400);
        h.middle = gridRange(rng, 2400, std::min(3600, depth - 6000));
        h.back = back(std::min(3300, depth - h.middle - 3600));
        h.front = gridRange(rng, 3600, std::min(5100, depth - h.middle - h.back));
    }
    // A strip too shallow for a yard goes to the front row.
    if (const int32_t rest = plot.depth - h.depth(); rest < 1000) h.front += rest;
    if (tenement) {
        h.storeys = village.range(4, 6);
    } else if (mode == Mode::Shophouse) {
        h.storeys = std::clamp(village.range(3, 4) + (rng.chance(1, 3) ? rng.range(-1, 1) : 0), 2, 5);
    } else {
        h.storeys = village.range(2, 4) + (rng.chance(1, 4) ? rng.range(-1, 1) : 0);
        h.storeys = std::clamp(h.storeys, 2, 4);
    }
    h.stairLeft = rng.chance(1, 2);
    h.split = rng.chance(2, 5) || tenement;
    h.shop = mode == Mode::Shophouse || (!tenement && (plot.streets & bit(Side::Front)) && rng.chance(3, 5));
    // Ground front row: in a split house the stair passage takes one side,
    // and in a shallow one it does on every floor.
    const int32_t groundFront = h.width - (h.split || h.middle == 0 ? h.stair : 0);
    const int32_t upperFront = h.width - (h.middle == 0 ? h.stair : 0);
    // A shallow house keeps its front room whole, since every back room opens off it.
    // A wide house has three bays, the main room (tangwu) in the middle; a
    // narrower one the main room and a bedroom.
    const auto frontage = [&](int32_t width) {
        std::vector<int32_t> out = bays(rng, width, width >= 8400 ? 3 : 2, 2700);
        const size_t main = out.size() == 3 ? 1 : 0;
        std::swap(out[main], *std::max_element(out.begin(), out.end()));
        return out;
    };
    if (!h.shop && groundFront >= 6000 && h.middle > 0) {
        h.frontBays = frontage(groundFront);
    } else {
        h.frontBays = {groundFront};
    }
    h.upperBays = upperFront >= 6000 && h.middle > 0 ? frontage(upperFront) : std::vector{upperFront};
    h.backRooms = northRooms(rng, h.width - h.stair, h.back);
    // A shophouse stands on the street line, with no room for balconies.
    h.balcony = rng.chance(1, 2) && !h.arcade ? gridRange(rng, 1000, 1200) : 0;
    return h;
}

struct Layout {
    int32_t stair = -1, middle = -1, arcade = -1, nook = -1;
    std::vector<int32_t> front, back;
    Rect shaft;
};

// Lays one storey with the stair on the left; `mirror` flips it.
Layout storey(Floor& f, const House& h, int32_t level, int32_t ox, int32_t oy, int32_t upper) {
    const int32_t cx = ox + h.stair, x1 = ox + h.width;
    const int32_t yf = oy + h.arcade + h.front, ym = yf + h.middle, yb = oy + h.depth();
    const bool ground = level == 0;
    // Downstairs the house begins behind the arcade; upstairs it reaches over it.
    const int32_t start = oy + (ground ? h.arcade : 0);
    // A tenement has a flat on every floor and a shared stair.
    const int32_t owner = h.tenement ? level : ground ? 0 : upper;
    Layout l;
    const bool passage = (ground && h.split) || h.middle == 0;
    if (ground && h.arcade) l.arcade = addRoom(f, RoomType::Arcade, -1, {ox, oy, x1, start});
    // A stair running the whole depth starts behind the arcade on every
    // floor, so its walls stand on walls; upstairs the corner over the arcade
    // in front of it is a store room.
    const int32_t stairFrom = passage ? oy + h.arcade : yf;
    l.stair = addRoom(f, RoomType::Stair, h.tenement ? -1 : ground ? upper : owner, {ox, stairFrom, cx, yb});
    if (!ground && passage && h.arcade) l.nook = addRoom(f, RoomType::Storage, owner, {ox, oy, cx, stairFrom});
    // Front row.
    int32_t x = passage ? cx : ox;
    const std::vector<int32_t>& bays = ground ? h.frontBays : h.upperBays;
    for (size_t i = 0; i < bays.size(); ++i) {
        RoomType type = RoomType::Bedroom;
        if (ground && h.shop) type = RoomType::Shop;
        else if (i == (bays.size() == 3 ? 1 : 0) && (ground || level == 1 || h.tenement)) type = RoomType::Living;
        l.front.push_back(addRoom(f, type, owner, {x, start, x + bays[i], yf}));
        x += bays[i];
    }
    // Middle row: the main room downstairs, a hall upstairs. Without one the
    // front room is the way in and the back rooms open off it.
    l.middle = h.middle ? addRoom(f, ground ? RoomType::Dining : RoomType::Hall, owner, {cx, yf, x1, ym}) : l.front[0];
    // Back row: kitchen and bath below and on the upper household's first
    // floor; above that the kitchen's place becomes a bedroom or a store room.
    const bool kitchens = ground || h.tenement || (h.split && level == 1);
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

namespace {
Building lay(const Request& req, Mode mode) {
    const Plot& plot = req.plot;
    const bool tenement = mode == Mode::Tenement;
    if (plot.width < (mode == Mode::House ? 5400 : TenementWidth)) return refuse(Refusal::Narrow);
    if (plot.depth < (tenement ? TenementDepth : mode == Mode::Shophouse ? ShallowShophouse : 9000)) return refuse(Refusal::Shallow);
    det::Rng village(det::child(req.estate, uint64_t(Kind::SelfBuilt)));
    det::Rng rng(det::child(req.building, 1));
    const House h = house(village, rng, plot, mode);
    Building b;
    b.kind = req.kind;
    // A shop or a narrow walk-up in an old quarter stands on the street line
    // with its yard behind; a house keeps its larger yard in front.
    const int32_t spare = plot.depth - h.depth();
    int32_t oy = 0;
    if (!h.shop && !h.tenement && spare >= 1000 + YardDepth) oy = spare - gridRange(rng, YardDepth, std::min(3000, spare - 1000));
    const int32_t ox = rng.chance(1, 2) ? 0 : plot.width - h.width;
    b.plot = {0, 0, plot.width, plot.depth};
    b.footprint = {ox, oy, ox + h.width, oy + h.depth()};
    const int32_t households = h.tenement ? h.storeys : h.split ? 2 : 1;
    for (int32_t i = 0; i < households; ++i)
        b.households.push_back({h.tenement ? i : 0, -1, det::child(req.building, uint64_t(i)), {}});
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
        f.outline = {b.footprint};
        if (level == 0) addYards(b, f, 0);
        buildWalls(f, BrickWall, Partition);
        // The envelope, the row walls behind the front row and the main room,
        // and the stair walls carry the floors; the rest are partitions.
        const int32_t yf = oy + h.arcade + h.front, ym = yf + h.middle;
        auto stair = [&](int32_t room) { return room >= 0 && f.rooms[size_t(room)].type == RoomType::Stair; };
        for (Wall& w : f.walls) {
            const bool row = !w.vertical() && (w.y0 == yf || w.y0 == ym) && !stair(w.low) && !stair(w.high);
            w.bearing = f.facade(w) || row || (w.vertical() && (stair(w.low) || stair(w.high)));
            w.thickness = w.bearing ? BrickWall : Partition;
            // The arcade's street side: no wall, a beam carrying the front wall above.
            w.open = l.arcade >= 0 && !w.vertical() && w.y0 == oy && (w.low == l.arcade || w.high == l.arcade);
        }
        markPlotWalls(b, f, plot.streets);
        // The space at the street door: the front yard, or the street itself.
        const auto before = [&](int32_t room) {
            const int32_t wall = facadeWall(f, room, Side::Front, b.footprint);
            return wall < 0 ? Outside : f.walls[size_t(wall)].low == room ? f.walls[size_t(wall)].high : f.walls[size_t(wall)].low;
        };

        auto door = [&](int32_t a, int32_t c, RoomType t) {
            return addDoor(f, a, c, doorWidth(t), true, doors.chance(1, 2) ? DoorAt::Start : DoorAt::End);
        };
        auto arch = [&](int32_t a, int32_t c) {
            return addArch(f, a, c, 1800);
        };
        if (level == 0 && l.arcade >= 0) {
            // The arcade is open to the street along its whole front and to the
            // neighbours' arcades through arches; the shop and the stair open onto it.
            for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
                const Wall& w = f.walls[size_t(i)];
                if (w.low != l.arcade && w.high != l.arcade) continue;
                if (w.open) {
                    f.doors.push_back({i, 0, w.length(), Outside, l.arcade, false});
                    b.entrances.push_back(int32_t(f.doors.size()) - 1);
                } else if (w.exterior()) {
                    addDoorOn(f, i, Outside, l.arcade, w.length() - 4 * Grid, false, DoorAt::Middle);
                }
            }
            const int32_t shopWall = findWall(f, l.arcade, l.front[0], 1300);
            const int32_t length = shopWall < 0 ? 0 : f.walls[size_t(shopWall)].length();
            b.households[0].entrance = addDoorOn(f, shopWall, l.arcade, l.front[0], std::min(3600, length - 6 * Grid), false, DoorAt::Middle);
            if (h.split) b.households[1].entrance = addDoor(f, l.arcade, l.stair, std::min(900, h.stair - 4 * Grid), true, DoorAt::Middle);
        } else if (level == 0) {
            // The main door opens into the living room, or the shop.
            int32_t main = l.front[0];
            for (int32_t r : l.front)
                if (f.rooms[size_t(r)].type == RoomType::Living) main = r;
            const int32_t mainWall = facadeWall(f, main, Side::Front, b.footprint);
            const int32_t length = mainWall < 0 ? 0 : f.walls[size_t(mainWall)].length();
            const int32_t yard = before(main);
            // A shop opens to the street behind a roller shutter; a house through double doors.
            b.households[0].entrance =
                h.shop ? addDoorOn(f, mainWall, yard, main, std::min(3600, length - 6 * Grid), false, DoorAt::Middle)
                       : length >= 3600 ? addDoorOn(f, mainWall, yard, main, 1200, true, DoorAt::Middle)
                                        // A narrow front keeps room for its window beside a single door.
                                        : addDoorOn(f, mainWall, yard, main, 1000, true, DoorAt::Start);
            if (yard == Outside) b.entrances.push_back(b.households[0].entrance);
            if (h.split) {
                const int32_t width = std::min(900, h.stair - 4 * Grid);
                const int32_t wall = facadeWall(f, l.stair, Side::Front, b.footprint);
                const int32_t street = addDoorOn(f, wall, yard, l.stair, width, true, DoorAt::Middle);
                if (!h.tenement) b.households[1].entrance = street;
                if (yard == Outside) b.entrances.push_back(street);
            }
        }
        // Rooms off the main room or hall; front bedrooms open off the living room beside them.
        int32_t living = -1;
        for (int32_t r : l.front)
            if (f.rooms[size_t(r)].type == RoomType::Living) living = r;
        for (size_t i = 0; i < l.front.size(); ++i) {
            const RoomType t = f.rooms[size_t(l.front[i])].type;
            if (l.front[i] == l.middle) continue;
            if (t == RoomType::Living) arch(l.middle, l.front[i]);
            else if (t == RoomType::Shop) door(l.middle, l.front[i], t);
            else if (living < 0 || door(living, l.front[i], t) < 0) door(l.middle, l.front[i], t);
        }
        if (l.nook >= 0) door(l.front[0], l.nook, RoomType::Storage);
        if (h.tenement && level > 0)
            b.households[size_t(level)].entrance = addDoor(f, l.stair, l.middle, 900, true, DoorAt::Start);
        else if (level > 0 || !h.split)
            arch(l.middle, l.stair);
        // Back rooms open off the middle row, or in a shallow house off the
        // front room they stand behind.
        for (int32_t r : l.back) {
            const RoomType t = f.rooms[size_t(r)].type;
            auto connect = [&](int32_t from) { return t == RoomType::Dining ? arch(from, r) : door(from, r, t); };
            if (connect(l.middle) < 0)
                for (int32_t fr : l.front)
                    if (fr != l.middle && connect(fr) >= 0) break;
        }
        if (below >= 0) b.flights.push_back({level - 1, below, l.stair});
        below = l.stair;
        if (level == 0) {
            // The back door: through the stair passage where it is the ground
            // floor's own, else through the back rooms.
            std::vector<int32_t> backs;
            if (f.rooms[size_t(l.stair)].household <= 0) backs.push_back(l.stair);
            for (const RoomType t : {RoomType::Dining, RoomType::Storage, RoomType::Kitchen, RoomType::Bedroom})
                for (int32_t r : l.back)
                    if (f.rooms[size_t(r)].type == t) backs.push_back(r);
            backs.push_back(l.stair);
            openYards(b, f, plot.streets, backs);
        }
        // Upper rooms step out onto balconies over the yard, or at the back
        // when that is the south side and the plot leaves room behind.
        if (level > 0 && h.balcony > 0) {
            const bool back = plot.south == bit(Side::Back);
            for (int32_t r : back ? l.back : l.front) {
                const Room& room = f.rooms[size_t(r)];
                const bool use = room.type == RoomType::Bedroom || room.type == RoomType::Living;
                // A small back bedroom needs its walls for the bed.
                const bool roomy = !back || (std::min(room.box.width(), room.box.depth()) >= 2700 && room.box.area() >= 8'000'000);
                if (use && roomy) addBalcony(f, r, back ? Side::Back : Side::Front, b, h.balcony);
            }
        }
        for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
            Room& room = f.rooms[size_t(r)];
            if (room.household >= 0) b.households[size_t(room.household)].rooms.push_back({level, r});
            const int32_t w = windowWidth(room.type);
            // A back room against the neighbour's wall gets no light to live by.
            if (w && addWindow(f, r, w) < 0) room.type = unlit(room.type);
        }
        renovate(f, b.households);
        furnish(f, b.shafts, b.households);
    }
    settle(b);
    return b;
}
} // namespace

Building generateSelfBuilt(const Request& req) { return lay(req, Mode::House); }
Building generateTenement(const Request& req) { return lay(req, Mode::Tenement); }
Building generateShophouse(const Request& req) { return lay(req, Mode::Shophouse); }

} // namespace be::building
