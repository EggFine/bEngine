#include "Modules/Building/Flats.hpp"

#include <algorithm>

// Self-built town houses: two to four storeys of brick and concrete on a
// narrow plot, three rows deep. The front row faces the street (a shop or the
// main room with a bedroom), the middle row is the dining room or upstairs
// hall, the back row holds kitchen and bath. A stair that doubles back runs
// along one side wall behind the front row, and every storey is entered at its
// front end. One family owns the whole house, or the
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
// to the street line. On a narrow or shallow plot its stair stands across the
// house between the shop and the back rooms, with a hall beside it where there
// is room for one; else its landing is the way from front to back.
namespace be::building {
namespace {

enum class Mode : uint8_t { House, Tenement, Shophouse };

struct House {
    int32_t width = 0, front = 0, middle = 0, back = 0, stair = 0, arcade = 0; // `stair` is what it takes of the width.
    int32_t storeys = 0, balcony = 0;
    bool stairLeft = true, split = false, shop = false, tenement = false, across = false;
    std::vector<int32_t> frontBays, upperBays;
    std::vector<NorthRoom> backRooms;
    int32_t depth() const { return arcade + front + middle + back; }
};

House house(det::Rng& village, det::Rng& rng, const Plot& plot, Mode mode) {
    House h;
    const bool tenement = mode == Mode::Tenement;
    h.tenement = tenement;
    // A house fills its plot from side to side, or leaves a side yard wide enough to use.
    h.width = (plot.width <= 12500 ? plot.width : 11200) / Grid * Grid;
    h.across = mode == Mode::Shophouse && h.width < HouseWidth;
    h.stair = gridRange(rng, HouseStair, std::clamp(h.width - 4500, HouseStair, HouseStair + 200));
    if (h.across) h.stair = h.width;
    h.shop = mode == Mode::Shophouse || (!tenement && plot.depth >= size::South + ShopStairLength && (plot.streets & bit(Side::Front)) && rng.chance(3, 5));
    // The stair stands beside the middle and back rows, which give it the length to turn round in.
    const auto behind = [&](int32_t room) {
        const int32_t least = h.shop ? ShopStairLength : HouseStairLength;
        const int32_t both = gridRange(rng, least, std::min(least + 900, room - size::South));
        h.back = gridRange(rng, size::North, std::min(3700, both - size::Hall));
        h.middle = both - h.back;
        h.front = gridRange(rng, size::South, std::min(5700, room - both));
    };
    // Depth the rows may use: back rooms look onto a yard at least 1.2 m
    // deep where the least rows leave room for one.
    const auto usable = [&](int32_t least) { return plot.depth - (plot.depth >= least + YardDepth ? YardDepth : 0); };
    if (h.across) {
        // The middle row is as deep as the stair is wide.
        const int32_t depth = usable(ShallowShophouse);
        h.middle = HouseStair;
        h.arcade = gridRange(rng, 2400, std::min(3600, depth - ShallowShophouse + 2400));
        const int32_t room = depth - h.arcade - h.middle;
        h.back = gridRange(rng, size::North, std::min(3700, room - size::South));
        h.front = gridRange(rng, size::South, std::min(5700, room - h.back));
    } else if (mode == Mode::Shophouse) {
        // The arcade, then rows that use the plot's depth; what is left is a back yard.
        const int32_t depth = usable(ShophouseDepth);
        h.arcade = gridRange(rng, std::min(3000, depth - ShophouseDepth + 2400), std::min(4000, depth - ShophouseDepth + 2400));
        behind(depth - h.arcade);
    } else if (plot.depth < HouseDepth) {
        // A shallow narrow walk-up: no middle row, and the stair runs the
        // whole depth beside the front and back rooms.
        const int32_t depth = usable(TenementDepth);
        h.back = gridRange(rng, size::North, std::min(3700, depth - size::South));
        h.front = gridRange(rng, size::South, std::min(5700, depth - h.back));
    } else {
        behind(usable(size::South + (h.shop ? ShopStairLength : HouseStairLength)));
    }
    // A strip too shallow for a yard goes to the front row.
    if (const int32_t rest = plot.depth - h.depth(); rest < YardDepth) h.front += rest;
    if (tenement) {
        h.storeys = village.range(4, 6);
    } else if (mode == Mode::Shophouse) {
        h.storeys = std::clamp(village.range(3, 4) + (rng.chance(1, 3) ? rng.range(-1, 1) : 0), 2, 5);
    } else {
        h.storeys = village.range(2, 4) + (rng.chance(1, 4) ? rng.range(-1, 1) : 0);
        h.storeys = std::clamp(h.storeys, 2, 4);
    }
    h.stairLeft = rng.chance(1, 2);
    h.split = (rng.chance(2, 5) && !h.across) || tenement;
    // Ground front row: in a split house the stair passage takes one side,
    // and in a shallow one it does on every floor.
    const int32_t groundFront = h.width - (h.split || h.middle == 0 ? h.stair : 0);
    const int32_t upperFront = h.width - (h.middle == 0 ? h.stair : 0);
    // A shallow house keeps its front room whole, since every back room opens off it.
    // A wide house has three bays, the main room (tangwu) in the middle; a
    // narrower one the main room and a bedroom.
    // The room before the stair opens off its landing. Where all share the
    // stair it is the flat's main room instead, and reaches past the stair to
    // meet the middle row.
    const auto frontage = [&](int32_t width) {
        const int32_t past = tenement && width == h.width ? h.stair + 1900 - size::Bay : 0, least = 2 * size::Bay + 400;
        if (width - past < least || h.middle == 0) return std::vector{width};
        std::vector<int32_t> out = bays(rng, width - past, width - past >= 3 * size::Bay + 400 ? 3 : 2, size::Bay);
        const size_t main = out.size() == 3 || !tenement ? 1 : 0;
        std::swap(out[main], *std::max_element(out.begin(), out.end()));
        out[0] += past;
        return out;
    };
    h.frontBays = h.shop ? std::vector{groundFront} : frontage(groundFront);
    h.upperBays = h.across ? std::vector{upperFront} : frontage(upperFront);
    h.backRooms = northRooms(rng, h.across ? h.width : h.width - h.stair, h.back);
    if (h.across) {
        // One room leads to the next from the landing's side: bath last, kitchen before it.
        std::ranges::stable_sort(h.backRooms, {}, [](const NorthRoom& r) { return r.type == RoomType::Bath ? 0 : r.type == RoomType::Kitchen ? 1 : 2; });
        // People go to the kitchen by the room before it, so that is no bedroom,
        // and with a door in either side the kitchen wants more wall between them.
        if (h.backRooms.size() > 2) {
            h.backRooms[2].type = RoomType::Dining;
            for (const auto& [from, least] : {std::pair{2, size::Dining}, {0, size::Bath}}) {
                const int32_t more = std::clamp(h.backRooms[size_t(from)].width - least, 0, std::max(0, size::WideKitchen - h.backRooms[1].width));
                h.backRooms[1].width += more, h.backRooms[size_t(from)].width -= more;
            }
        }
    }
    // A shophouse stands on the street line, with no room for balconies.
    h.balcony = rng.chance(1, 2) && !h.arcade ? gridRange(rng, 1000, 1200) : 0;
    return h;
}

struct Layout {
    int32_t stair = -1, middle = -1, arcade = -1, nook = -1, ante = -1;
    std::vector<int32_t> front, back;
    Rect shaft;
};

// Lays one storey with the stair on the left; the caller flips it.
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
    l.stair = addRoom(f, RoomType::Stair, h.tenement ? -1 : ground ? upper : owner, {ox, stairFrom, cx, h.across ? ym : yb});
    if (!ground && passage && h.arcade) l.nook = addRoom(f, RoomType::Storage, owner, {ox, oy, cx, stairFrom});
    // Front row. Upstairs in a shophouse it reaches over the arcade; too deep
    // for its street windows, it parts into rooms on the street and an
    // anteroom behind them that leads to them, with a store room off it.
    int32_t x = passage ? cx : ox;
    const int32_t from = x;
    const int32_t part = !ground && h.arcade && yf - start > 6600 ? std::max(start + size::South, yf - 3400) : yf;
    const std::vector<int32_t>& bays = ground ? h.frontBays : h.upperBays;
    for (size_t i = 0; i < bays.size(); ++i) {
        RoomType type = RoomType::Bedroom;
        if (ground && h.shop) type = RoomType::Shop;
        else if (i == (bays.size() == 3 || (bays.size() == 2 && !h.tenement) ? 1 : 0) && (ground || level == 1 || h.tenement)) type = RoomType::Living;
        l.front.push_back(addRoom(f, type, owner, {x, start, x + bays[i], part}));
        x += bays[i];
    }
    if (part < yf) {
        // Every front room meets the anteroom beside the store room along 1.5 m.
        const int32_t store = h.middle > 0 && !h.across && bays.back() - 1500 >= 1600 && x1 - from >= 6400 ? std::min(2200, bays.back() - 1500) : 0;
        l.ante = addRoom(f, RoomType::Hall, owner, {from, part, x1 - store, yf});
        if (store) l.front.push_back(addRoom(f, RoomType::Storage, owner, {x1 - store, part, x1, yf}));
    }
    // Middle row: the main room downstairs, a hall upstairs. Without one the
    // front room is the way in and the back rooms open off it.
    // Nor is there one beside a stair that fills it: then all open off its landing.
    const bool dining = ground;
    l.middle = !h.middle   ? l.ante >= 0 ? l.ante : l.front[0]
               : cx < x1 ? addRoom(f, dining ? RoomType::Dining : RoomType::Hall, owner, {cx, yf, x1, ym})
                           : l.stair;
    // Back row: kitchen and bath below and on the upper household's first
    // floor; above that the kitchen's place becomes a bedroom or a store room.
    const bool kitchens = ground || h.tenement || (h.split && level == 1);
    l.back = wetRow(f, h.backRooms, owner, {h.across ? ox : cx, ym, x1, yb}, kitchens, l.shaft);
    return l;
}

} // namespace

namespace {
Building lay(const Request& req, Mode mode) {
    const Plot& plot = req.plot;
    const bool tenement = mode == Mode::Tenement;
    // Narrower shophouses are deep ones: a stair across the house has no length to turn round in there.
    if (plot.width < (mode == Mode::Shophouse ? ShopStairLength : HouseWidth)) return refuse(Refusal::Narrow);
    if (plot.depth < (tenement ? TenementDepth : mode == Mode::House ? HouseDepth : plot.width < HouseWidth ? ShallowShophouse : ShophouseDepth)) return refuse(Refusal::Shallow);
    det::Rng village(det::child(req.estate, uint64_t(Kind::SelfBuilt)));
    det::Rng rng(det::child(req.building, 1));
    const House h = house(village, rng, plot, mode);
    Building b;
    b.kind = req.kind;
    // A shop or a narrow walk-up in an old quarter stands on the street line
    // with its yard behind; a house keeps its larger yard in front.
    const int32_t spare = plot.depth - h.depth();
    int32_t oy = 0;
    if (!h.shop && !h.tenement && spare >= 2 * YardDepth) oy = spare - gridRange(rng, YardDepth, std::min(3000, spare - YardDepth));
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
        f.height = level == 0 && h.shop ? size::ShopStorey : size::HomeStorey;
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
            const bool row = !w.vertical() && (w.y0 == yf || w.y0 == ym) && (h.across || (!stair(w.low) && !stair(w.high)));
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

        // Whatever opens onto the stair does so at its landing: the front end,
        // or the side of the hall when it stands across the house.
        const DoorAt landing = !h.across ? DoorAt::Start : l.middle != l.stair ? DoorAt::Middle : h.stairLeft ? DoorAt::End : DoorAt::Start;
        auto door = [&](int32_t a, int32_t c, RoomType t) {
            const bool any = doors.chance(1, 2);
            return addDoor(f, a, c, doorWidth(t), true, stair(a) || stair(c) ? landing : any ? DoorAt::Start : DoorAt::End);
        };
        auto arch = [&](int32_t a, int32_t c) {
            if (stair(a) || stair(c)) return addDoorOn(f, findWall(f, a, c, 1700), a, c, 1300, false, landing);
            return addArch(f, a, c, size::Arch);
        };
        if (level == 0 && l.arcade >= 0) {
            openArcade(b, f, l.arcade);
            const int32_t shopWall = findWall(f, l.arcade, l.front[0], 1300);
            const int32_t length = shopWall < 0 ? 0 : f.walls[size_t(shopWall)].length();
            b.households[0].entrance = addDoorOn(f, shopWall, l.arcade, l.front[0], std::min(3600, length - 6 * Grid), false, DoorAt::Middle);
            if (h.split) b.households[1].entrance = addDoor(f, l.arcade, l.stair, size::HomeDoor, true, DoorAt::Middle);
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
                       : length >= 3600 ? addDoorOn(f, mainWall, yard, main, size::UnitDoor, true, DoorAt::Middle)
                                        // A narrow front keeps room for its window beside a single door.
                                        : addDoorOn(f, mainWall, yard, main, size::HomeDoor, true, DoorAt::Start);
            if (yard == Outside) b.entrances.push_back(b.households[0].entrance);
            if (h.split) {
                const int32_t wall = facadeWall(f, l.stair, Side::Front, b.footprint);
                const int32_t street = addDoorOn(f, wall, yard, l.stair, size::HomeDoor, true, DoorAt::Middle);
                if (!h.tenement) b.households[1].entrance = street;
                if (yard == Outside) b.entrances.push_back(street);
            }
        }
        // Rooms off the main room or hall; front bedrooms open off the living room beside them.
        int32_t living = -1;
        for (int32_t r : l.front)
            if (f.rooms[size_t(r)].type == RoomType::Living) living = r;
        const int32_t access = l.ante >= 0 ? l.ante : l.middle;
        if (access != l.middle) arch(l.middle, access);
        for (size_t i = 0; i < l.front.size(); ++i) {
            const RoomType t = f.rooms[size_t(l.front[i])].type;
            if (l.front[i] == l.middle) continue;
            if (l.ante >= 0) {
                if (t == RoomType::Living) arch(access, l.front[i]);
                else door(access, l.front[i], t);
                continue;
            }
            if (t == RoomType::Living) arch(l.middle, l.front[i]);
            else if (t == RoomType::Shop) door(l.middle, l.front[i], t);
            else {
                // Off the main room beside it, the middle row, or the family's own landing.
                const bool own = f.rooms[size_t(l.stair)].household == f.rooms[size_t(l.front[i])].household;
                if (living >= 0 && door(living, l.front[i], t) >= 0) continue;
                if (door(l.middle, l.front[i], t) < 0 && own) door(l.stair, l.front[i], t);
            }
        }
        if (l.nook >= 0) door(l.front[0], l.nook, RoomType::Storage);
        if (h.tenement && level > 0)
            b.households[size_t(level)].entrance = addDoor(f, l.stair, l.middle, size::HomeDoor, true, DoorAt::Start);
        else if (l.middle != l.stair && (level > 0 || !h.split))
            arch(l.middle, l.stair);
        // Back rooms open off the middle row, or in a shallow house off the
        // front room they stand behind.
        int32_t beside = -1; // With the stair across, those out of the hall's reach open off the next one.
        if (h.across) std::ranges::reverse(l.back);
        for (int32_t r : l.back) {
            const RoomType t = f.rooms[size_t(r)].type;
            auto connect = [&](int32_t from) { return t == RoomType::Dining ? arch(from, r) : door(from, r, t); };
            const bool off = l.middle != l.stair || beside < 0;
            if (h.across) {
                // Beside the front wall: at the other end the pipes come down between kitchen and bath.
                if (!off || connect(l.middle) < 0) addDoor(f, beside, r, doorWidth(t), true, DoorAt::Start);
                beside = r;
            } else if (connect(l.middle) < 0)
                for (int32_t fr : l.front)
                    if (fr != l.middle && connect(fr) >= 0) break;
        }
        if (below >= 0) b.flights.push_back({level - 1, below, l.stair});
        below = l.stair;
        if (level == 0) {
            // The back door goes through the back rooms: the half landing is
            // too low over that end of the stair.
            std::vector<int32_t> backs;
            for (const RoomType t : {RoomType::Dining, RoomType::Storage, RoomType::Kitchen, RoomType::Bedroom, RoomType::Bath})
                for (int32_t r : l.back)
                    if (f.rooms[size_t(r)].type == t) backs.push_back(r);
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
        finishStorey(b, f);
    }
    settle(b);
    return b;
}
} // namespace

Building generateSelfBuilt(const Request& req) { return lay(req, Mode::House); }
Building generateTenement(const Request& req) { return lay(req, Mode::Tenement); }
Building generateShophouse(const Request& req) {
    Building deep;
    return generateDeep(req, deep) ? deep : lay(req, Mode::Shophouse);
}

} // namespace be::building
