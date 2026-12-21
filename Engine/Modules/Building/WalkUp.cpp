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

// One stair unit, shared by every unit of a building and every building of an estate.
struct Design {
    int32_t depth = 0, stairWidth = 0, stairLength = 0;
    int32_t south = 0, hallEnd = 0; // Back of the south rooms and of the hall.
    int32_t ownerWidth = 0, otherWidth = 0;
    int32_t storeys = 0;
    bool ownerLeft = true;
    std::vector<int32_t> ownerSouth, otherSouth; // Bay widths from the gable inwards.
    std::vector<NorthRoom> ownerNorth, otherNorth;
    int32_t width() const { return ownerWidth + stairWidth + otherWidth; }
};

std::vector<NorthRoom> northRooms(det::Rng& rng, int32_t width) {
    int32_t kitchen = gridRange(rng, 1800, 2400), bath = gridRange(rng, 1500, 2100);
    std::vector<NorthRoom> rooms;
    const int32_t rest = width - kitchen - bath;
    if (rest >= 2700) {
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Bedroom, rest}};
    } else {
        const int32_t half = rest / 2 / Grid * Grid;
        rooms = {{RoomType::Kitchen, kitchen + half}, {RoomType::Bath, bath + rest - half}};
    }
    for (size_t i = rooms.size(); i > 1; --i) std::swap(rooms[i - 1], rooms[rng.below(uint32_t(i))]);
    return rooms;
}

std::vector<int32_t> bays(det::Rng& rng, int32_t width, int32_t count, int32_t least) {
    std::vector<int32_t> cells = split(rng, width / Grid, count, least / Grid);
    for (int32_t& c : cells) c *= Grid;
    return cells;
}

Design design(det::Rng& rng, int32_t maxDepth) {
    Design d;
    d.depth = std::min(gridRange(rng, 9600, 12000), maxDepth / Grid * Grid);
    d.stairWidth = gridRange(rng, 2400, 2700);
    d.stairLength = gridRange(rng, 4800, std::min(5700, d.depth - 4600));
    const int32_t landing = d.depth - d.stairLength;
    // The hall must run past the floor landing so the far flat's door opens into it.
    d.hallEnd = gridRange(rng, landing + 1300, std::min({d.depth - 2400, landing + 2300, 9000}));
    d.south = gridRange(rng, std::max(3300, d.hallEnd - 3600), std::min({5400, d.hallEnd - 1200, landing - 1300}));
    d.ownerWidth = gridRange(rng, 5400, 7200);
    d.otherWidth = gridRange(rng, 6000, 7800);
    d.ownerLeft = rng.chance(1, 2);
    d.storeys = rng.range(5, 7);
    d.ownerSouth = bays(rng, d.ownerWidth, 2, 2700);
    d.otherSouth = bays(rng, d.otherWidth, 2, 2700);
    if (d.otherSouth[0] < 3300) std::swap(d.otherSouth[0], d.otherSouth[1]); // The living room takes the wide bay.
    d.ownerNorth = northRooms(rng, d.ownerWidth);
    d.otherNorth = northRooms(rng, d.otherWidth);
    return d;
}

int32_t addRoom(Floor& f, RoomType type, int32_t household, Rect box) {
    f.rooms.push_back({type, household, box});
    return int32_t(f.rooms.size()) - 1;
}

struct Flat {
    int32_t household = 0, hall = -1;
    std::vector<int32_t> south, north;
};

// Lays a flat across [x0, x0 + width) with bays listed from the gable inwards.
Flat flat(Floor& f, const Design& d, int32_t household, int32_t x0, int32_t width, bool gableLeft,
          const std::vector<int32_t>& south, const std::vector<NorthRoom>& north, bool living, int32_t oy) {
    Flat out{household};
    auto span = [&](int32_t from, int32_t w) {
        return gableLeft ? std::pair{x0 + from, x0 + from + w} : std::pair{x0 + width - from - w, x0 + width - from};
    };
    int32_t at = 0;
    for (size_t i = 0; i < south.size(); ++i) {
        const auto [a, b] = span(at, south[i]);
        const RoomType type = living && i == 0 ? RoomType::Living : RoomType::Bedroom;
        out.south.push_back(addRoom(f, type, household, {a, oy, b, oy + d.south}));
        at += south[i];
    }
    out.hall = addRoom(f, RoomType::Hall, household, {x0, oy + d.south, x0 + width, oy + d.hallEnd});
    at = 0;
    for (const NorthRoom& r : north) {
        const auto [a, b] = span(at, r.width);
        out.north.push_back(addRoom(f, r.type, household, {a, oy + d.hallEnd, b, oy + d.depth}));
        at += r.width;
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
    case RoomType::Stair: return 1200;
    default: return 0;
    }
}

void connect(Floor& f, det::Rng& rng, const Flat& flat) {
    for (const auto* list : {&flat.south, &flat.north})
        for (int32_t room : *list) {
            const RoomType type = f.rooms[size_t(room)].type;
            if (type == RoomType::Living) {
                const int32_t wall = findWall(f, flat.hall, room, 1300);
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
        const int32_t leftWidth = d.ownerLeft ? d.ownerWidth : d.otherWidth;
        const int32_t sx0 = x0 + leftWidth, sx1 = sx0 + d.stairWidth;
        const int32_t landing = oy + d.depth - d.stairLength;
        const int32_t ownerX = d.ownerLeft ? x0 : sx1, otherX = d.ownerLeft ? sx1 : x0;
        const int32_t first = int32_t(b.households.size());
        Pending p;
        p.stair = addRoom(f, RoomType::Stair, -1, {sx0, landing, sx1, oy + d.depth});
        p.strip = addRoom(f, RoomType::Living, first, {sx0, oy, sx1, landing});
        p.owner = flat(f, d, first, ownerX, d.ownerWidth, d.ownerLeft, d.ownerSouth, d.ownerNorth, false, oy);
        p.other = flat(f, d, first + 1, otherX, d.otherWidth, !d.ownerLeft, d.otherSouth, d.otherNorth, true, oy);
        pending.push_back(p);
        for (int32_t h = 0; h < 2; ++h)
            b.households.push_back({level, -1, det::child(req.building, uint64_t(first + h)), {}});
    }
    buildWalls(f, BrickWall, Partition);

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
}

} // namespace

Building generateWalkUp(const Request& req) {
    const Plot& plot = req.plot;
    det::Rng estate(det::child(req.estate, uint64_t(Kind::WalkUp)));
    if (plot.depth - 2000 < 9600) return {};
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
