#include "Modules/Building/Flats.hpp"
#include "Modules/Building/Sizes.hpp"

#include <algorithm>

// Estate towers of 11 to 33 storeys, two lifts to a landing of three or four
// flats. Shear walls carry them, so every storey repeats one plan:
//
//   |  end   | notch |  core: stairs, lifts, | notch |  end   |  north
//   |  flat  |       |  lobby before them    |       |  flat  |
//   | (runs  |-------- corridor --------------------|  (runs  |
//   |  the   |  middle flat  |  middle flat         |  the   |
//   | depth) |  (south only) |                      | depth) |  y = 0, south
//
// The core stands out behind the corridor. The notches beside it light the
// corridor and the rooms of the end flats that face them, and make the
// outline anything but a rectangle. Downstairs one middle flat gives way to
// the entrance hall.
namespace be::building {
namespace {

inline constexpr int32_t ShearWall = 200, StairWidth = size::StairWell, LiftSize = 2500, LiftDoor = 1100;
// The core is as deep as a stair needs to turn round; with two stairs the
// lifts stand at the back of it, behind their lobby.
inline constexpr int32_t CoreDepth = 6400, LiftLobby = 3600;

struct Design {
    int32_t storeys = 0, flats = 0; // Flats counts the middle ones, one or two.
    int32_t south = 0, hallEnd = 0, corridor = 0, end = 0, coreEnd = 0; // Row lines from the south facade.
    FlatDesign side[2];  // The end flats, left and right.
    int32_t foyer = 0;   // Width of the way in along an end flat's inner side.
    int32_t middle = 0;  // Width of a middle flat.
    int32_t kitchen = 0, bath = 0, living = 0; // Widths inside a middle flat.
    int32_t core = 0, coreAt = 0; // Width of the core, and where it starts in the middle zone.
    int32_t balcony = 0;
    bool secondStair = false;
    int32_t centre() const { return flats * middle; }
    int32_t width() const { return side[0].width + centre() + side[1].width; }
    int32_t depth() const { return std::max(end, coreEnd); }
};

// The least unit has one middle flat between two end flats and before a core
// with one stair. A narrow plot still takes two middle flats, and so its
// kitchens are a little less than elsewhere.
inline constexpr int32_t TowerKitchen = 2300, EndFlat = size::Bedroom + TowerKitchen + size::Hall, MiddleFlat = size::Kitchen + size::Hall + size::Bath;
inline constexpr int32_t SmallCore = StairWidth + size::WideHall + LiftSize, LargeCore = 2 * StairWidth + 2 * LiftSize;

bool design(det::Rng& rng, int32_t maxWidth, int32_t maxDepth, Design& d) {
    const int32_t two = 2 * EndFlat + std::max(LargeCore, 2 * MiddleFlat), one = 2 * EndFlat + SmallCore;
    if (maxWidth < one) return false;
    d.flats = maxWidth >= two && rng.chance(3, 4) ? 2 : 1;
    d.secondStair = d.flats == 2;
    d.storeys = d.secondStair ? rng.range(18, 33) : rng.range(11, 18);
    // Rows grow past their least depths only as far as the plot lets them.
    int32_t slack = maxDepth - leastTower().depth;
    if (slack < 0) return false;
    const auto grow = [&](int32_t least, int32_t most) {
        const int32_t size = gridRange(rng, least, std::min(most, least + slack));
        slack -= size - least;
        return size;
    };
    d.south = grow(size::South, 5000);
    d.hallEnd = d.south + grow(size::Hall, 2800);
    d.corridor = d.hallEnd + grow(size::Hall, size::WideHall);
    d.end = d.corridor + gridRange(rng, size::Bath, size::WideBath);
    d.coreEnd = d.corridor + CoreDepth;
    // Middle flats first, then the end flats share what is left.
    int32_t room = maxWidth - 2 * EndFlat;
    d.middle = d.flats == 2 ? gridRange(rng, MiddleFlat, std::clamp(room / 2, MiddleFlat, 8200)) : gridRange(rng, SmallCore, std::clamp(room, SmallCore, 9900));
    room = maxWidth - d.centre();
    const int32_t each = gridRange(rng, EndFlat, std::clamp(room / 2, EndFlat, 9600));
    d.foyer = gridRange(rng, size::Hall, std::min(size::WideHall, each - size::Bedroom - TowerKitchen));
    for (FlatDesign& s : d.side) {
        s.width = each;
        s.south = d.south, s.hallEnd = d.hallEnd;
        s.southBays = bays(rng, s.width, 2, size::Bay);
        // North of the hall: a bedroom at the gable, the kitchen beside the foyer.
        const int32_t north = s.width - d.foyer;
        const int32_t kitchen = gridRange(rng, TowerKitchen, std::clamp(north - size::Bedroom, TowerKitchen, 3000));
        s.north = {{RoomType::Bedroom, north - kitchen}, {RoomType::Kitchen, kitchen}};
        vary(rng, s, true);
    }
    // A narrow core takes the whole middle zone; otherwise a notch wide
    // enough to give light is left at one side or both.
    const int32_t least = d.secondStair ? LargeCore : SmallCore, spare = d.centre() - least;
    if (spare >= 2800 && d.secondStair) d.core = d.centre() - spare / 2 / Grid * Grid * 2, d.coreAt = spare / 2 / Grid * Grid;
    else if (spare >= 1400) d.core = least, d.coreAt = rng.chance(1, 2) ? 0 : spare;
    else d.core = d.centre();
    d.bath = gridRange(rng, size::Bath, std::min(size::WideBath, d.middle - size::Kitchen - size::Hall));
    d.kitchen = gridRange(rng, size::Kitchen, std::min(3000, d.middle - d.bath - size::Hall));
    // The living room meets the hall between kitchen and bath along 1.5 m.
    const int32_t beyond = std::max(size::Living, d.kitchen + 1500);
    d.living = gridRange(rng, beyond, std::clamp(d.middle - size::Bedroom, beyond, 5400));
    d.balcony = gridRange(rng, 1200, 1500);
    return true;
}

struct Unit {
    int32_t corridor = -1, lobby = -1, hall = -1; // Hall: the entrance hall, downstairs only.
    std::vector<int32_t> stairs, lifts;
    struct End {
        Flat flat;
        int32_t foyer = -1, bath = -1;
    } ends[2];
    struct Middle {
        int32_t household = -1, hall = -1, living = -1, bedroom = -1, kitchen = -1, bath = -1;
    };
    std::vector<Middle> middles;
    std::vector<Rect> shafts;
};

Unit lay(Floor& f, Building& b, const Design& d, int32_t x0, int32_t oy, int32_t level) {
    Unit u;
    const auto row = [&](int32_t y) { return oy + y; };
    const int32_t mx0 = x0 + d.side[0].width, mx1 = mx0 + d.centre();
    const auto settleIn = [&] {
        b.households.push_back({level, -1, 0, {}});
        return int32_t(b.households.size()) - 1;
    };
    for (int s = 0; s < 2; ++s) {
        const FlatDesign& fd = d.side[s];
        Unit::End& e = u.ends[s];
        const int32_t h = settleIn(), left = s == 0 ? x0 : mx1;
        e.flat = flat(f, d.end, fd, h, left, s == 0, true, oy);
        // The inner strip: the foyer beside the corridor, and the bath behind it.
        const int32_t a = s == 0 ? mx0 - d.foyer : mx1, c = a + d.foyer;
        e.foyer = addRoom(f, RoomType::Hall, h, {a, row(d.hallEnd), c, row(d.corridor)});
        e.bath = addRoom(f, RoomType::Bath, h, {a, row(d.corridor), c, row(d.end)});
        const int32_t wall = s == 0 ? a : c; // Shared by kitchen and bath.
        u.shafts.push_back({wall - ShaftSize / 2, row(d.end) - ShaftSize, wall + ShaftSize / 2, row(d.end)});
    }
    u.corridor = addRoom(f, RoomType::Lobby, -1, {mx0, row(d.hallEnd), mx1, row(d.corridor)});
    const bool ground = level == 0;
    for (int32_t i = 0; i < d.flats; ++i) {
        // Downstairs the entrance hall takes the first middle flat's place.
        const int32_t a = mx0 + i * d.middle, c = a + d.middle;
        // Its shafts run on down through the entrance hall's corners.
        const bool flip = i == 1; // The second mirrors the first, so their living rooms stand together.
        const auto span = [&](int32_t from, int32_t to, int32_t y0, int32_t y1) {
            return flip ? Rect{c - to, row(y0), c - from, row(y1)} : Rect{a + from, row(y0), a + to, row(y1)};
        };
        u.shafts.push_back(span(0, ShaftSize, d.hallEnd - ShaftSize, d.hallEnd));
        u.shafts.push_back(span(d.middle - ShaftSize, d.middle, d.hallEnd - ShaftSize, d.hallEnd));
        if (ground && i == 0) {
            u.hall = addRoom(f, RoomType::Lobby, -1, {a, oy, c, row(d.hallEnd)});
            continue;
        }
        Unit::Middle m;
        m.household = settleIn();
        m.living = addRoom(f, RoomType::Living, m.household, span(0, d.living, 0, d.south));
        m.bedroom = addRoom(f, RoomType::Bedroom, m.household, span(d.living, d.middle, 0, d.south));
        m.kitchen = addRoom(f, RoomType::Kitchen, m.household, span(0, d.kitchen, d.south, d.hallEnd));
        m.hall = addRoom(f, RoomType::Hall, m.household, span(d.kitchen, d.middle - d.bath, d.south, d.hallEnd));
        m.bath = addRoom(f, RoomType::Bath, m.household, span(d.middle - d.bath, d.middle, d.south, d.hallEnd));
        u.middles.push_back(m);
    }
    // The core.
    const int32_t c0 = mx0 + d.coreAt, c1 = c0 + d.core, back = row(d.coreEnd);
    const auto shared = [&](RoomType t, Rect box) { return addRoom(f, t, -1, box); };
    if (d.secondStair) {
        const int32_t s0 = c0 + StairWidth, s1 = c1 - StairWidth, door = row(d.corridor) + LiftLobby;
        u.stairs = {shared(RoomType::Stair, {c0, row(d.corridor), s0, back}), shared(RoomType::Stair, {s1, row(d.corridor), c1, back})};
        u.lobby = shared(RoomType::Lobby, {s0, row(d.corridor), s1, door});
        // Two lifts side by side; what width is left is the plant room.
        const int32_t rest = s1 - s0 - 2 * LiftSize, lift = LiftSize + (rest < 1600 ? rest / 2 / Grid * Grid : 0);
        u.lifts = {shared(RoomType::Lift, {s0, door, s0 + lift, back}), shared(RoomType::Lift, {s0 + lift, door, rest < 1600 ? s1 : s0 + 2 * lift, back})};
        if (rest >= 1600) shared(RoomType::Storage, {s0 + 2 * lift, door, s1, back});
    } else {
        const int32_t s0 = c0 + StairWidth, s1 = c1 - LiftSize, half = row(d.corridor) + (d.coreEnd - d.corridor) / 2 / Grid * Grid;
        u.stairs = {shared(RoomType::Stair, {c0, row(d.corridor), s0, back})};
        u.lobby = shared(RoomType::Lobby, {s0, row(d.corridor), s1, back});
        u.lifts = {shared(RoomType::Lift, {s1, row(d.corridor), c1, half}), shared(RoomType::Lift, {s1, half, c1, back})};
    }
    f.outline.push_back({x0, oy, mx0, row(d.end)});
    f.outline.push_back({mx0, oy, mx1, row(d.corridor)});
    f.outline.push_back({c0, row(d.corridor), c1, back});
    f.outline.push_back({mx1, oy, x0 + d.width(), row(d.end)});
    return u;
}

void doors(Building& b, Floor& f, const Unit& u, det::Rng& rng) {
    const auto enter = [&](int32_t household, int32_t room, DoorAt at) {
        b.households[size_t(household)].entrance = addDoor(f, u.corridor, room, size::HomeDoor, true, at);
    };
    for (const Unit::End& e : u.ends) {
        enter(e.flat.household, e.foyer, DoorAt::Middle);
        addArch(f, e.flat.hall, e.foyer, size::Arch);
        addDoor(f, e.foyer, e.bath, size::RoomDoor, true, DoorAt::Start);
        connect(f, rng, e.flat);
    }
    for (const Unit::Middle& m : u.middles) {
        enter(m.household, m.hall, DoorAt::Middle);
        addArch(f, m.hall, m.living, size::Arch);
        addDoor(f, m.living, m.bedroom, size::RoomDoor, true, rng.chance(1, 2) ? DoorAt::Start : DoorAt::End);
        addDoor(f, m.hall, m.kitchen, size::RoomDoor, true, DoorAt::Middle);
        addDoor(f, m.hall, m.bath, size::RoomDoor, true, DoorAt::Middle);
    }
    // Fire doors between the corridor, the lobby before the lifts and the stairs.
    addDoor(f, u.corridor, u.lobby, size::UnitDoor, true, DoorAt::Middle);
    // By the corridor, where the landing is; further along they would open onto the steps.
    for (int32_t s : u.stairs) addDoor(f, u.lobby, s, size::HomeDoor, true, DoorAt::Start);
    for (int32_t l : u.lifts) addDoor(f, u.lobby, l, LiftDoor, false, DoorAt::Middle);
    for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r)
        if (f.rooms[size_t(r)].type == RoomType::Storage && f.rooms[size_t(r)].household < 0 && findWall(f, u.lobby, r, 1500) >= 0)
            addDoor(f, u.lobby, r, size::RoomDoor, true, DoorAt::Middle);
    if (u.hall >= 0) {
        addArch(f, u.hall, u.corridor, 3000);
        b.entrances.push_back(addDoorOn(f, facadeWall(f, u.hall, Side::Front, b.footprint), Outside, u.hall, 2400, true, DoorAt::Middle));
    }
}

} // namespace

PlotSize leastTower() { return {2 * EndFlat + SmallCore, size::South + 2 * size::Hall + CoreDepth}; }

Building generateTower(const Request& req) {
    const Plot& plot = req.plot;
    const PlotSize least = leastTower();
    if (plot.width < least.width) return refuse(Refusal::Narrow);
    // Half a metre at the sides, and a metre and a balcony before the south front, where the plot allows.
    det::Rng estate(det::child(req.estate, uint64_t(Kind::Tower)));
    Design d;
    const int32_t sides = std::min(1000, (plot.width - least.width) / Grid * Grid);
    if (!design(estate, plot.width - sides, plot.depth, d)) return refuse(Refusal::Shallow);
    const int32_t units = std::min(3, (plot.width - sides) / d.width());

    Building b;
    b.kind = Kind::Tower;
    const int32_t ox = (plot.width - units * d.width()) / 2 / Grid * Grid;
    const int32_t oy = (plot.depth - d.depth()) / 2 / Grid * Grid;
    b.plot = {0, 0, plot.width, plot.depth};
    b.footprint = {ox, oy, ox + units * d.width(), oy + d.depth()};
    std::vector<Unit> below;
    for (int32_t level = 0; level < d.storeys; ++level) {
        Floor& f = b.floors.emplace_back();
        f.level = level;
        f.height = level == 0 ? size::ShopStorey : size::HomeStorey;
        f.elevation = level == 0 ? 0 : b.floors[size_t(level - 1)].elevation + b.floors[size_t(level - 1)].height;
        const size_t first = b.households.size();
        std::vector<Unit> now;
        for (int32_t u = 0; u < units; ++u) now.push_back(lay(f, b, d, ox + u * d.width(), oy, level));
        for (size_t h = first; h < b.households.size(); ++h) b.households[h].seed = det::child(req.building, h);
        if (level == 0)
            for (const Unit& u : now) b.shafts.insert(b.shafts.end(), u.shafts.begin(), u.shafts.end());
        buildWalls(f, ShearWall, Partition);
        // Shear walls: the envelope, the core, walls between flats, the cross
        // walls of the south rooms and the spine behind them.
        const auto holder = [&](int32_t r) { return r < 0 ? -2 : f.rooms[size_t(r)].household; };
        // Middle flats span from wall to wall: below them is the entrance hall.
        const auto south = [&](int32_t r) {
            if (r < 0 || f.rooms[size_t(r)].box.y0 != oy) return false;
            const int32_t x = (f.rooms[size_t(r)].box.x0 - ox) % d.width();
            return x < d.side[0].width || x >= d.side[0].width + d.centre();
        };
        for (Wall& w : f.walls) {
            w.bearing = w.exterior() || holder(w.low) != holder(w.high) || holder(w.low) < 0 ||
                        (w.vertical() && south(w.low) && south(w.high)) || (!w.vertical() && (south(w.low) || south(w.high)));
            w.thickness = w.bearing ? ShearWall : Partition;
        }
        det::Rng choices(det::child(req.estate, 3)); // One plan for every storey.
        for (const Unit& u : now) doors(b, f, u, choices);
        for (size_t u = 0; level > 0 && u < now.size(); ++u) {
            for (size_t s = 0; s < now[u].stairs.size(); ++s) b.flights.push_back({level - 1, below[u].stairs[s], now[u].stairs[s], false});
            for (size_t s = 0; s < now[u].lifts.size(); ++s) b.flights.push_back({level - 1, below[u].lifts[s], now[u].lifts[s], true});
        }
        if (level > 0)
            for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r)
                if (f.rooms[size_t(r)].type == RoomType::Living && f.rooms[size_t(r)].box.y0 == oy) addBalcony(f, r, Side::Front, b, d.balcony);
        for (const Unit& u : now) addWindow(f, u.corridor, 1500); // Onto a notch, where there is one.
        if (now[0].hall >= 0)
            for (const Unit& u : now) addWindow(f, u.hall, 3000);
        if (level + 1 == d.storeys)
            for (const Unit& u : now) b.roofStairs.insert(b.roofStairs.end(), u.stairs.begin(), u.stairs.end());
        finishStorey(b, f);
        below = std::move(now);
    }
    settle(b);
    return b;
}

} // namespace be::building
