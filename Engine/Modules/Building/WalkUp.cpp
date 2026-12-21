#include "Modules/Building/Plan.hpp"

#include <algorithm>

// Old brick walk-ups: rows of stair units, each a stair core on the back
// facade with two flats per landing. The flat on one side also takes the strip
// in front of the stair as its living room, the usual way these plans use the
// full depth.
namespace be::building {
namespace {

struct NorthRoom {
    RoomType type;
    int32_t width;
};

// One flat's plan in three rows: south rooms, the hall, north rooms. Each
// flat has its own row depths, because the stair ties the two flats of a
// landing to different constraints.
struct FlatDesign {
    int32_t width = 0;
    int32_t south = 0, hallEnd = 0; // Depths from the front facade.
    std::vector<int32_t> southBays;  // From the gable inwards.
    std::vector<NorthRoom> north;
};

inline constexpr int32_t ShaftSize = 400;

// One stair unit, shared by every unit of a building and every building of an estate.
struct Design {
    int32_t depth = 0, stairWidth = 0, stairLength = 0;
    int32_t storeys = 0;
    bool ownerLeft = true;
    FlatDesign owner, other; // The owner flat also takes the strip in front of the stair.
    int32_t width() const { return owner.width + stairWidth + other.width; }
    int32_t landing() const { return depth - stairLength; }
};

// Kitchen and bath always; what width is left becomes a north bedroom, or a
// dining room open to the hall, or is shared out when too narrow for either.
std::vector<NorthRoom> northRooms(det::Rng& rng, int32_t width) {
    int32_t kitchen = gridRange(rng, 2100, 2700), bath = gridRange(rng, 1500, 2100);
    const int32_t rest = width - kitchen - bath;
    std::vector<NorthRoom> rooms;
    if (rest >= 2400) {
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Bedroom, rest}};
    } else if (rest >= 1800) {
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Dining, rest}};
    } else {
        const int32_t half = rest / 2 / Grid * Grid;
        rooms = {{RoomType::Kitchen, kitchen + half}, {RoomType::Bath, bath + rest - half}};
    }
    // Kitchen and bath share the wet wall, with the pipe shaft at its outer end.
    if (rng.chance(1, 2)) std::swap(rooms[0], rooms[1]);
    if (rooms.size() == 3 && rng.chance(1, 2)) std::rotate(rooms.begin(), rooms.begin() + 2, rooms.end());
    return rooms;
}

std::vector<int32_t> bays(det::Rng& rng, int32_t width, int32_t count, int32_t least) {
    std::vector<int32_t> cells = split(rng, width / Grid, count, least / Grid);
    for (int32_t& c : cells) c *= Grid;
    return cells;
}

// Row depths: north rooms 2.4 to 3.6 m, south rooms 3.3 to 5.1 m, the hall
// between. The ranges below are ordered so none is ever empty for the depths
// and stair lengths `design` allows; Docs/Buildings.md derives them.
void rows(det::Rng& rng, FlatDesign& f, int32_t depth, int32_t landing, bool owner) {
    if (owner) {
        // The hall meets the strip in front of the stair along at least 1.3 m.
        f.south = gridRange(rng, std::max(3300, depth - 3600 - 2900), std::min(5100, landing - 1300));
        const int32_t rest = depth - f.south;
        const int32_t north = gridRange(rng, std::max(2400, rest - 2900), std::min(3600, rest - 1500));
        f.hallEnd = depth - north;
    } else {
        // The hall runs 1.3 m past the floor landing, where the front door opens.
        const int32_t north = gridRange(rng, std::max(2400, depth - 7500), std::min(3600, depth - landing - 1300));
        const int32_t hall = gridRange(rng, std::max(1500, depth - north - 5100), std::min(2400, depth - north - 3300));
        f.hallEnd = depth - north;
        f.south = f.hallEnd - hall;
    }
}

Design design(det::Rng& rng, int32_t maxDepth) {
    Design d;
    d.depth = std::min(gridRange(rng, 9300, 10800), maxDepth / Grid * Grid);
    d.stairWidth = gridRange(rng, 2400, 2700);
    // Two flights of a 2.8 m storey plus both landings.
    d.stairLength = gridRange(rng, std::max(4600, d.depth - 6200), std::min(5200, d.depth - 4600));
    d.ownerLeft = rng.chance(1, 2);
    d.storeys = rng.range(5, 7);
    d.owner.width = gridRange(rng, 5400, 7200);
    d.other.width = gridRange(rng, 6000, 7800);
    rows(rng, d.owner, d.depth, d.landing(), true);
    rows(rng, d.other, d.depth, d.landing(), false);
    d.owner.southBays = bays(rng, d.owner.width, 2, 2700);
    d.other.southBays = bays(rng, d.other.width, 2, 2700);
    auto& living = d.other.southBays;
    if (living[0] < 3300) std::swap(living[0], living[1]); // The living room takes the wide bay.
    d.owner.north = northRooms(rng, d.owner.width);
    d.other.north = northRooms(rng, d.other.width);
    return d;
}

int32_t addRoom(Floor& f, RoomType type, int32_t household, Rect box) {
    f.rooms.push_back({type, household, box});
    return int32_t(f.rooms.size()) - 1;
}

struct Flat {
    int32_t household = 0, hall = -1;
    std::vector<int32_t> south, north;
    Rect shaft;
};

// Lays a flat across [x0, x0 + width) with bays listed from the gable inwards.
Flat flat(Floor& f, const Design& d, const FlatDesign& fd, int32_t household, int32_t x0, bool gableLeft, bool living,
          int32_t oy) {
    Flat out{household};
    const int32_t width = fd.width;
    auto span = [&](int32_t from, int32_t w) {
        return gableLeft ? std::pair{x0 + from, x0 + from + w} : std::pair{x0 + width - from - w, x0 + width - from};
    };
    int32_t at = 0;
    for (size_t i = 0; i < fd.southBays.size(); ++i) {
        const auto [a, b] = span(at, fd.southBays[i]);
        const RoomType type = living && i == 0 ? RoomType::Living : RoomType::Bedroom;
        out.south.push_back(addRoom(f, type, household, {a, oy, b, oy + fd.south}));
        at += fd.southBays[i];
    }
    out.hall = addRoom(f, RoomType::Hall, household, {x0, oy + fd.south, x0 + width, oy + fd.hallEnd});
    at = 0;
    for (size_t i = 0; i < fd.north.size(); ++i) {
        const NorthRoom& r = fd.north[i];
        const auto [a, b] = span(at, r.width);
        out.north.push_back(addRoom(f, r.type, household, {a, oy + fd.hallEnd, b, oy + d.depth}));
        at += r.width;
        const bool wet = r.type == RoomType::Kitchen || r.type == RoomType::Bath;
        if (wet && i + 1 < fd.north.size() && fd.north[i + 1].type != RoomType::Bedroom &&
            fd.north[i + 1].type != RoomType::Dining) {
            const int32_t x = span(at, 0).first;
            out.shaft = {x - ShaftSize / 2, oy + d.depth - ShaftSize, x + ShaftSize / 2, oy + d.depth};
        }
    }
    return out;
}

int32_t doorWidth(RoomType t) {
    switch (t) {
    case RoomType::Bath: return 700;
    case RoomType::Kitchen: return 800;
    default: return 900;
    }
}

int32_t windowWidth(RoomType t) {
    switch (t) {
    case RoomType::Living: return 1800;
    case RoomType::Bedroom: return 1500;
    case RoomType::Kitchen: return 900;
    case RoomType::Bath: return 600;
    case RoomType::Dining: return 1200;
    case RoomType::Stair: return 1200;
    default: return 0;
    }
}

void connect(Floor& f, det::Rng& rng, const Flat& flat) {
    for (const auto* list : {&flat.south, &flat.north})
        for (int32_t room : *list) {
            const RoomType type = f.rooms[size_t(room)].type;
            if (type == RoomType::Living || type == RoomType::Dining) {
                const int32_t wall = findWall(f, flat.hall, room, 1100);
                const int32_t open = wall < 0 ? 900 : std::min(1500, f.walls[size_t(wall)].length() - 4 * Grid);
                addDoor(f, flat.hall, room, open, false, DoorAt::Middle);
            } else {
                addDoor(f, flat.hall, room, doorWidth(type), true, rng.chance(1, 2) ? DoorAt::Start : DoorAt::End);
            }
        }
}

// Lays one storey. Every storey of a brick walk-up repeats the same plan, so
// the door choices come from the estate seed and not from the storey.
void storey(Building& b, const Design& d, const Request& req, int32_t level, int32_t units, int32_t ox, int32_t oy) {
    det::Rng rng(det::child(req.estate, 2));
    Floor& f = b.floors.emplace_back();
    f.level = level;
    struct Pending {
        Flat owner, other;
        int32_t stair, strip;
    };
    std::vector<Pending> pending;
    const int32_t unitWidth = d.width();
    for (int32_t u = 0; u < units; ++u) {
        const int32_t x0 = ox + u * unitWidth;
        const int32_t leftWidth = d.ownerLeft ? d.owner.width : d.other.width;
        const int32_t sx0 = x0 + leftWidth, sx1 = sx0 + d.stairWidth;
        const int32_t landing = oy + d.depth - d.stairLength;
        const int32_t ownerX = d.ownerLeft ? x0 : sx1, otherX = d.ownerLeft ? sx1 : x0;
        const int32_t first = int32_t(b.households.size());
        Pending p;
        p.stair = addRoom(f, RoomType::Stair, -1, {sx0, landing, sx1, oy + d.depth});
        p.strip = addRoom(f, RoomType::Living, first, {sx0, oy, sx1, landing});
        p.owner = flat(f, d, d.owner, first, ownerX, d.ownerLeft, false, oy);
        p.other = flat(f, d, d.other, first + 1, otherX, !d.ownerLeft, true, oy);
        pending.push_back(p);
        for (int32_t h = 0; h < 2; ++h)
            b.households.push_back({level, -1, det::child(req.building, uint64_t(first + h)), {}});
    }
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
        for (const Pending& p : pending)
            for (const Flat* flat : {&p.owner, &p.other})
                if (!flat->shaft.empty()) b.shafts.push_back(flat->shaft);

    for (const Pending& p : pending) {
        Household& owner = b.households[size_t(p.owner.household)];
        Household& other = b.households[size_t(p.other.household)];
        owner.entrance = addDoor(f, p.stair, p.strip, 900, true, DoorAt::Middle);
        other.entrance = addDoor(f, p.stair, p.other.hall, 900, true, DoorAt::Start);
        const int32_t wall = findWall(f, p.owner.hall, p.strip, 1300);
        const int32_t open = wall < 0 ? 900 : std::min(1500, f.walls[size_t(wall)].length() - 4 * Grid);
        addDoor(f, p.owner.hall, p.strip, open, false, DoorAt::Middle);
        connect(f, rng, p.owner);
        connect(f, rng, p.other);
        // The unit door sits under the half landing on the back facade; upstairs
        // the same wall carries the landing window.
        if (level == 0) b.entrances.push_back(addDoor(f, Outside, p.stair, 1200, true, DoorAt::Middle));
        if (level > 0) b.flights.push_back({level - 1, p.stair, p.stair});
    }
    for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
        const Room& room = f.rooms[size_t(r)];
        if (room.household >= 0) b.households[size_t(room.household)].rooms.push_back(r);
        if (room.type == RoomType::Stair && level == 0) continue;
        if (const int32_t w = windowWidth(room.type)) addWindow(f, r, w);
    }
    furnish(f, b.shafts, b.households);
}

} // namespace

Building generateWalkUp(const Request& req) {
    const Plot& plot = req.plot;
    det::Rng estate(det::child(req.estate, uint64_t(Kind::WalkUp)));
    if (plot.depth - 2000 < 9300) return {};
    const Design d = design(estate, plot.depth - 2000);
    const int32_t unitWidth = d.width();
    const int32_t units = std::min(4, (plot.width - 2000) / unitWidth);
    if (units < 1) return {};

    Building b;
    b.kind = Kind::WalkUp;
    const int32_t ox = (plot.width - units * unitWidth) / 2 / Grid * Grid;
    const int32_t oy = (plot.depth - d.depth) / 2 / Grid * Grid;
    b.footprint = {ox, oy, ox + units * unitWidth, oy + d.depth};
    for (int32_t level = 0; level < d.storeys; ++level) storey(b, d, req, level, units, ox, oy);
    return b;
}

} // namespace be::building
