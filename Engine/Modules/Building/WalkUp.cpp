#include "Modules/Building/Flats.hpp"
#include "Modules/Building/Sizes.hpp"

#include <algorithm>

// Old brick walk-ups: rows of stair units, each a stair core on the back
// facade with two or three flats per landing.
//
// Two flats: the flat on one side also takes the strip in front of the stair
// as its living room, the usual way these plans use the full depth.
// Three flats: a one-bedroom flat sits in front of the stair, with its kitchen
// and bath to either side of its hall; the side flats reach the landing
// through entry passages beside the stair.
namespace be::building {
namespace {

// One stair unit, shared by every unit of a building and every building of an estate.
struct Design {
    int32_t depth = 0, stairWidth = 0, stairLength = 0;
    int32_t storeys = 0, flats = 2;
    // Two flats.
    bool ownerLeft = true;
    FlatDesign owner, other; // The owner flat also takes the strip in front of the stair.
    // Three flats: side flats and the middle flat's passages, rooms and rows.
    FlatDesign left, right;
    int32_t notchLeft = 0, notchRight = 0, midSouth = 0, midLiving = 0;
    bool kitchenLeft = true;
    // Balconies: how far they stand out, and whether main bedrooms get one too.
    int32_t balcony = 0;
    bool bedroomBalcony = false;
    int32_t width() const {
        return flats == 2 ? owner.width + stairWidth + other.width
                          : left.width + notchLeft + stairWidth + notchRight + right.width;
    }
    int32_t landing() const { return depth - stairLength; }
};

// The least flat that has a living room of its own beside a bedroom, and the
// narrowest stair unit with three flats.
inline constexpr int32_t SideFlat = 7000;
inline constexpr int32_t ThreeFlatsWidth = 2 * SideFlat + size::Kitchen + size::StairWell + size::Hall;
// A stair of the usual storey with both landings, the strip before it in two
// flats, and in three the middle flat's south rooms and hall.
inline constexpr int32_t StairLength = 6400, Strip = size::South + 1500, MiddleRows = 4000 + size::WideHall;
static_assert(StairUnitDepth == Strip + StairLength);

// Flat widths keep to their ranges but shrink to fit `maxWidth` on a narrow
// plot, so a block's design adapts to its plots instead of refusing them.
Design design(det::Rng& rng, int32_t maxDepth, int32_t maxWidth) {
    Design d;
    det::Rng extras(rng.next());
    d.balcony = gridRange(extras, 1200, 1500);
    d.bedroomBalcony = extras.chance(1, 3);
    // Three flats need more in front of the stair for the middle flat's two
    // rows, so a deeper block; the rows of the side flats limit it.
    const int32_t deep = MiddleRows + StairLength;
    d.flats = maxDepth >= deep && rng.chance(2, 5) && maxWidth >= ThreeFlatsWidth + 300 ? 3 : 2;
    const bool three = d.flats == 3;
    d.depth = std::min(three ? gridRange(rng, deep, deep + 600) : gridRange(rng, StairUnitDepth, StairUnitDepth + 1400), maxDepth / Grid * Grid);
    d.stairWidth = gridRange(rng, size::StairWell, size::StairWell + 200);
    d.stairLength = gridRange(rng, std::max(StairLength, d.depth - 6800), std::min(StairLength + 400, d.depth - (three ? MiddleRows : Strip)));
    d.storeys = rng.range(5, 7);
    if (d.flats == 2) {
        d.ownerLeft = rng.chance(1, 2);
        const int32_t room = maxWidth - d.stairWidth;
        d.owner.width = gridRange(rng, OwnerFlat, std::clamp(room - SideFlat, OwnerFlat, 8400));
        // A block's larger flats take three bays to the south, where the plots allow.
        const int32_t left = room - d.owner.width;
        const bool large = rng.chance(1, 2) && left >= 3 * size::Bay;
        d.other.width = large ? gridRange(rng, 3 * size::Bay, std::min(left, 11200)) : gridRange(rng, SideFlat, std::clamp(left, SideFlat, 9200));
        rows(rng, d.owner, d.depth, d.landing(), true);
        rows(rng, d.other, d.depth, d.landing(), false);
        d.owner.southBays = bays(rng, d.owner.width, 2, size::Bay);
        d.other.southBays = bays(rng, d.other.width, large ? 3 : 2, large ? size::Bedroom : size::Bay);
        d.owner.north = northRooms(rng, d.owner.width, d.depth - d.owner.hallEnd);
        d.other.north = northRooms(rng, d.other.width, d.depth - d.other.hallEnd);
        vary(rng, d.owner, false);
        vary(rng, d.other, true);
        return d;
    }
    for (FlatDesign* side : {&d.left, &d.right}) {
        const int32_t taken = side == &d.right ? d.left.width : SideFlat;
        side->width = gridRange(rng, SideFlat, std::clamp(maxWidth - d.stairWidth - size::Kitchen - size::Hall - taken, SideFlat, 9200));
        rows(rng, *side, d.depth, d.landing(), false);
        side->southBays = bays(rng, side->width, 2, size::Bay);
        if (side->southBays[0] < size::Living) std::swap(side->southBays[0], side->southBays[1]);
        side->north = northRooms(rng, side->width, d.depth - side->hallEnd);
        vary(rng, *side, true);
    }
    d.kitchenLeft = rng.chance(1, 2);
    const int32_t notches = maxWidth - d.stairWidth - d.left.width - d.right.width;
    // Behind them these strips are the side flats' halls.
    const int32_t kitchen = gridRange(rng, size::Kitchen, std::clamp(notches - size::Hall, size::Kitchen, size::WideKitchen));
    const int32_t bath = gridRange(rng, size::Hall, std::clamp(notches - kitchen, size::Hall, size::WideHall));
    d.notchLeft = d.kitchenLeft ? kitchen : bath;
    d.notchRight = d.kitchenLeft ? bath : kitchen;
    d.midSouth = gridRange(rng, MiddleRows - size::WideHall, std::min(size::DeepSouth, d.landing() - size::WideHall));
    // The living room meets the middle hall along 1.5 m; the bedroom keeps its least.
    const int32_t mid = d.notchLeft + d.stairWidth + d.notchRight;
    d.midLiving = gridRange(rng, std::max(size::Living, d.notchLeft + 1500), mid - size::Bedroom);
    return d;
}

struct Pending {
    int32_t stair = -1;
    // Two flats.
    Flat owner, other;
    int32_t strip = -1;
    // Three flats.
    Flat left, right;
    int32_t passLeft = -1, passRight = -1;
    int32_t midHall = -1, midLiving = -1, midBedroom = -1, midWetLeft = -1, midWetRight = -1;
    std::vector<Rect> shafts;
};

Pending twoFlats(Floor& f, Building& b, const Design& d, int32_t x0, int32_t oy) {
    const int32_t leftWidth = d.ownerLeft ? d.owner.width : d.other.width;
    const int32_t sx0 = x0 + leftWidth, sx1 = sx0 + d.stairWidth;
    const int32_t landing = oy + d.landing();
    const int32_t first = int32_t(b.households.size());
    Pending p;
    p.stair = addRoom(f, RoomType::Stair, -1, {sx0, landing, sx1, oy + d.depth});
    p.strip = addRoom(f, RoomType::Living, first, {sx0, oy, sx1, landing});
    p.owner = flat(f, d.depth, d.owner, first, d.ownerLeft ? x0 : sx1, d.ownerLeft, false, oy);
    p.owner.living = p.strip; // The owner's living room is the strip before the stair.
    p.other = flat(f, d.depth, d.other, first + 1, d.ownerLeft ? sx1 : x0, !d.ownerLeft, true, oy);
    for (const Flat* fl : {&p.owner, &p.other})
        if (!fl->shaft.empty()) p.shafts.push_back(fl->shaft);
    return p;
}

Pending threeFlats(Floor& f, Building& b, const Design& d, int32_t x0, int32_t oy) {
    const int32_t mx0 = x0 + d.left.width, sx0 = mx0 + d.notchLeft, sx1 = sx0 + d.stairWidth;
    const int32_t mx1 = sx1 + d.notchRight, back = oy + d.depth;
    const int32_t landing = oy + d.landing(), split = oy + d.midSouth;
    const int32_t first = int32_t(b.households.size()), middle = first + 1;
    Pending p;
    p.stair = addRoom(f, RoomType::Stair, -1, {sx0, landing, sx1, back});
    p.left = flat(f, d.depth, d.left, first, x0, true, true, oy);
    p.right = flat(f, d.depth, d.right, first + 2, mx1, false, true, oy);
    p.passLeft = addRoom(f, RoomType::Hall, first, {mx0, landing, sx0, back});
    p.passRight = addRoom(f, RoomType::Hall, first + 2, {sx1, landing, mx1, back});
    const int32_t livingEnd = mx0 + d.midLiving;
    p.midLiving = addRoom(f, RoomType::Living, middle, {mx0, oy, livingEnd, split});
    p.midBedroom = addRoom(f, RoomType::Bedroom, middle, {livingEnd, oy, mx1, split});
    const RoomType wetLeft = d.kitchenLeft ? RoomType::Kitchen : RoomType::Bath;
    const RoomType wetRight = d.kitchenLeft ? RoomType::Bath : RoomType::Kitchen;
    p.midWetLeft = addRoom(f, wetLeft, middle, {mx0, split, sx0, landing});
    p.midHall = addRoom(f, RoomType::Hall, middle, {sx0, split, sx1, landing});
    p.midWetRight = addRoom(f, wetRight, middle, {sx1, split, mx1, landing});
    // The middle flat's wet rooms are apart, so each has its own shaft at the back corner.
    p.shafts = {{mx0, landing - ShaftSize, mx0 + ShaftSize, landing}, {mx1 - ShaftSize, landing - ShaftSize, mx1, landing}};
    for (const Flat* fl : {&p.left, &p.right})
        if (!fl->shaft.empty()) p.shafts.push_back(fl->shaft);
    return p;
}

int32_t arch(Floor& f, int32_t a, int32_t b) {
    const int32_t wall = findWall(f, a, b, 1100);
    const int32_t open = wall < 0 ? 900 : std::min(size::Arch, f.walls[size_t(wall)].length() - 4 * Grid);
    return addDoor(f, a, b, open, false, DoorAt::Middle);
}

void doors(Floor& f, Building& b, det::Rng& rng, const Pending& p, const Design& d) {
    auto entrance = [&](int32_t household, int32_t room, DoorAt at) {
        b.households[size_t(household)].entrance = addDoor(f, p.stair, room, size::HomeDoor, true, at);
    };
    if (d.flats == 2) {
        entrance(p.owner.household, p.strip, DoorAt::Middle);
        entrance(p.other.household, p.other.hall, DoorAt::Start);
        arch(f, p.owner.hall, p.strip);
        connect(f, rng, p.owner);
        connect(f, rng, p.other);
        return;
    }
    const int32_t middle = f.rooms[size_t(p.midHall)].household;
    entrance(p.left.household, p.passLeft, DoorAt::Start);
    entrance(middle, p.midHall, DoorAt::Middle);
    entrance(p.right.household, p.passRight, DoorAt::Start);
    arch(f, p.passLeft, p.left.hall);
    arch(f, p.passRight, p.right.hall);
    connect(f, rng, p.left);
    connect(f, rng, p.right);
    arch(f, p.midHall, p.midLiving);
    addDoor(f, p.midLiving, p.midBedroom, size::RoomDoor, true, rng.chance(1, 2) ? DoorAt::Start : DoorAt::End);
    for (int32_t wet : {p.midWetLeft, p.midWetRight})
        addDoor(f, p.midHall, wet, doorWidth(f.rooms[size_t(wet)].type), true, DoorAt::Middle);
}

// Lays one storey. Every storey of a brick walk-up repeats the same plan, so
// the door choices come from the estate seed and not from the storey.
void storey(Building& b, const Design& d, const Request& req, int32_t level, int32_t units, int32_t ox, int32_t oy) {
    det::Rng rng(det::child(req.estate, 2));
    Floor& f = b.floors.emplace_back();
    f.level = level;
    f.height = size::HomeStorey;
    f.elevation = level * f.height;
    std::vector<Pending> pending;
    for (int32_t u = 0; u < units; ++u) {
        const int32_t first = int32_t(b.households.size());
        const int32_t x0 = ox + u * d.width();
        pending.push_back(d.flats == 2 ? twoFlats(f, b, d, x0, oy) : threeFlats(f, b, d, x0, oy));
        for (int32_t h = 0; h < d.flats; ++h)
            b.households.push_back({level, -1, det::child(req.building, uint64_t(first + h)), {}});
    }
    f.outline = {b.footprint};
    buildWalls(f, BrickWall, Partition);
    // Brick walk-ups carry their slabs on cross walls: the envelope, walls
    // between flats and the stair, the bay walls of the south rooms and the
    // spine behind them. The rest are partitions a tenant can take out.
    const int32_t front = oy;
    auto south = [&](int32_t room) { return room >= 0 && f.rooms[size_t(room)].box.y0 == front; };
    auto holder = [&](int32_t room) { return room < 0 ? -2 : f.rooms[size_t(room)].household; };
    for (Wall& w : f.walls) {
        w.bearing = w.exterior() || holder(w.low) != holder(w.high) || holder(w.low) < 0 ||
                    (w.vertical() && south(w.low) && south(w.high)) || (!w.vertical() && (south(w.low) || south(w.high)));
        w.thickness = w.bearing ? BrickWall : Partition;
    }
    if (level == 0)
        for (const Pending& p : pending) b.shafts.insert(b.shafts.end(), p.shafts.begin(), p.shafts.end());

    for (const Pending& p : pending) {
        doors(f, b, rng, p, d);
        // The unit door sits under the half landing on the back facade; upstairs
        // the same wall carries the landing window.
        if (level == 0) b.entrances.push_back(addDoor(f, Outside, p.stair, size::UnitDoor, true, DoorAt::Middle));
        if (level > 0) b.flights.push_back({level - 1, p.stair, p.stair});
    }
    // Upstairs, living rooms step out onto a south balcony; in some estates
    // the bedrooms beside them too.
    if (level > 0)
        for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
            const Room& room = f.rooms[size_t(r)];
            const bool wanted = room.type == RoomType::Living || (room.type == RoomType::Bedroom && d.bedroomBalcony);
            if (wanted && room.box.y0 == oy) addBalcony(f, r, Side::Front, b, d.balcony);
        }
    for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
        const Room& room = f.rooms[size_t(r)];
        if (room.household >= 0) b.households[size_t(room.household)].rooms.push_back({level, r});
        if (room.type == RoomType::Stair && level == 0) continue;
        if (const int32_t w = windowWidth(room.type)) addWindow(f, r, w);
    }
    renovate(f, b.households);
    furnish(f, b.shafts, b.households);
}

} // namespace

Building generateWalkUp(const Request& req) {
    const Plot& plot = req.plot;
    if (plot.width < StairUnitWidth || plot.depth < StairUnitDepth) return generateTenement(req);
    det::Rng estate(det::child(req.estate, uint64_t(Kind::WalkUp)));
    // A metre front and back where the plot allows, less on a shallow one.
    const Design d = design(estate, std::max(StairUnitDepth, plot.depth - 2000), plot.width - UnitSides);
    const int32_t units = std::min(4, (plot.width - UnitSides) / d.width());
    if (units < 1) return refuse(Refusal::Narrow);

    Building b;
    b.kind = Kind::WalkUp;
    const int32_t ox = (plot.width - units * d.width()) / 2 / Grid * Grid;
    // In the middle, or as far back as the balconies need, if that leaves a way to the doors behind.
    const int32_t spare = plot.depth - d.depth;
    const int32_t oy = std::max(spare / 2 / Grid * Grid, spare >= d.balcony + 600 ? d.balcony : 0);
    b.plot = {0, 0, plot.width, plot.depth};
    b.footprint = {ox, oy, ox + units * d.width(), oy + d.depth};
    for (int32_t level = 0; level < d.storeys; ++level) storey(b, d, req, level, units, ox, oy);
    settle(b);
    return b;
}

} // namespace be::building
