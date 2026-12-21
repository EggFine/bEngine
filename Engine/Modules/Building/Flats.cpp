#include "Modules/Building/Flats.hpp"

#include <algorithm>

namespace be::building {

// Kitchen and bath always; what width is left becomes a north bedroom, or a
// dining room open to the hall, or is shared out when too narrow for either.
std::vector<NorthRoom> northRooms(det::Rng& rng, int32_t width, int32_t depth) {
    // A narrow walk-up has barely room for both: the least kitchen and a bath of what is left.
    if (width < 3600) {
        const int32_t bath = std::clamp(width - 1800, 1200, 1500);
        std::vector<NorthRoom> rooms{{RoomType::Kitchen, width - bath}, {RoomType::Bath, bath}};
        if (rng.chance(1, 2)) std::swap(rooms[0], rooms[1]);
        return rooms;
    }
    int32_t kitchen = gridRange(rng, 2100, 2700), bath = gridRange(rng, 1500, 2100);
    const int32_t rest = width - kitchen - bath;
    std::vector<NorthRoom> rooms;
    if (rest >= 2400 && int64_t(rest) * depth >= 6'000'000) {
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Bedroom, rest}};
    } else if (rest >= 1800) {
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Dining, rest}};
    } else {
        // Share out what is left; short of room, keep the 2.1 m a kitchen needs
        // for stove and sink and the 1.5 m a bath needs for toilet and basin.
        const int32_t half = rest / 2 / Grid * Grid;
        const int32_t cook = rest >= 0 ? kitchen + half : std::clamp(kitchen + half, 2100, width - 1500);
        rooms = {{RoomType::Kitchen, cook}, {RoomType::Bath, width - cook}};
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

int32_t addRoom(Floor& f, RoomType type, int32_t household, Rect box) {
    f.rooms.push_back({type, household, box});
    return int32_t(f.rooms.size()) - 1;
}

Flat flat(Floor& f, int32_t depth, const FlatDesign& fd, int32_t household, int32_t x0, bool gableLeft, bool living,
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
        out.north.push_back(addRoom(f, r.type, household, {a, oy + fd.hallEnd, b, oy + depth}));
        at += r.width;
        const bool wet = r.type == RoomType::Kitchen || r.type == RoomType::Bath;
        if (wet && i + 1 < fd.north.size() && fd.north[i + 1].type != RoomType::Bedroom &&
            fd.north[i + 1].type != RoomType::Dining) {
            const int32_t x = span(at, 0).first;
            out.shaft = {x - ShaftSize / 2, oy + depth - ShaftSize, x + ShaftSize / 2, oy + depth};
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

} // namespace be::building
