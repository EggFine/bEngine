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
    if (rest >= 5000 && int64_t(rest / 2) * depth >= 6'000'000) { // A large flat.
        const int32_t first = rest / 2 / Grid * Grid;
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Bedroom, first}, {RoomType::Bedroom, rest - first}};
    } else if (rest >= 2400 && int64_t(rest) * depth >= 6'000'000) {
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
    if (rooms.size() >= 3 && rng.chance(1, 2)) std::rotate(rooms.begin(), rooms.begin() + 2, rooms.end());
    return rooms;
}

std::vector<int32_t> bays(det::Rng& rng, int32_t width, int32_t count, int32_t least) {
    std::vector<int32_t> cells = split(rng, width / Grid, count, least / Grid);
    for (int32_t& c : cells) c *= Grid;
    return cells;
}

// Row depths: north rooms 2.4 to 3.6 m, south rooms 3.3 to 5.1 m, the hall
// between. The ranges below are ordered so none is ever empty for the depths
// and stair lengths `design` allows; Docs/Buildings.md derives them. Two flats
// in three keep the hall about as narrow as that allows, a passage with the
// depth given to the rooms either side; the third has a hall to eat in.
void rows(det::Rng& rng, FlatDesign& f, int32_t depth, int32_t landing, bool owner) {
    const bool slim = rng.chance(2, 3);
    if (owner) {
        // The hall meets the strip in front of the stair along at least 1.3 m.
        const int32_t least = std::max(3300, depth - 3600 - 2900), most = std::min(5100, landing - 1300);
        f.south = gridRange(rng, slim ? std::max(least, most - 300) : least, most);
        const int32_t rest = depth - f.south, low = std::max(2400, rest - 2900), high = std::min(3600, rest - 1500);
        const int32_t north = gridRange(rng, slim ? std::max(low, high - 300) : low, high);
        f.hallEnd = depth - north;
    } else {
        // The hall runs 1.3 m past the floor landing, where the front door opens.
        const int32_t north = gridRange(rng, std::max(2400, depth - 7500), std::min(3600, depth - landing - 1300));
        const int32_t least = std::max(1500, depth - north - 5100), most = std::min(2400, depth - north - 3300);
        const int32_t hall = gridRange(rng, least, slim ? std::min(most, least + 300) : most);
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
        const bool here = living && int32_t(i) == fd.livingBay;
        out.south.push_back(addRoom(f, here ? RoomType::Living : RoomType::Bedroom, household, {a, oy, b, oy + fd.south}));
        if (here) out.living = out.south.back();
        at += fd.southBays[i];
    }
    if (fd.eat != 0) {
        const int32_t eat = std::abs(fd.eat);
        const auto [a, b] = span(0, eat);
        const RoomType type = fd.eat > 0 ? RoomType::Dining : RoomType::Storage;
        (fd.eat > 0 ? out.dining : out.store) = addRoom(f, type, household, {a, oy + fd.south, b, oy + fd.hallEnd});
        const auto [c, d] = span(eat, width - eat);
        out.hall = addRoom(f, RoomType::Hall, household, {c, oy + fd.south, d, oy + fd.hallEnd});
    } else {
        out.hall = addRoom(f, RoomType::Hall, household, {x0, oy + fd.south, x0 + width, oy + fd.hallEnd});
    }
    out.offLiving = fd.offLiving;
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

std::vector<int32_t> wetRow(Floor& f, const std::vector<NorthRoom>& row, int32_t household, Rect box, bool kitchens, Rect& shaft) {
    const auto wet = [](RoomType t) { return t == RoomType::Kitchen || t == RoomType::Bath; };
    std::vector<int32_t> out;
    int32_t x = box.x0;
    for (size_t i = 0; i < row.size(); ++i) {
        const NorthRoom& r = row[i];
        RoomType type = r.type;
        if (!kitchens && (type == RoomType::Kitchen || type == RoomType::Dining))
            type = r.width >= 2400 && int64_t(r.width) * box.depth() >= 6'000'000 ? RoomType::Bedroom : RoomType::Storage;
        out.push_back(addRoom(f, type, household, {x, box.y0, x + r.width, box.y1}));
        x += r.width;
        if (i + 1 < row.size() && wet(r.type) && wet(row[i + 1].type))
            shaft = {x - ShaftSize / 2, box.y1 - ShaftSize, x + ShaftSize / 2, box.y1};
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

RoomType unlit(RoomType t) {
    return t == RoomType::Bedroom ? RoomType::Storage : t == RoomType::Living ? RoomType::Hall : t;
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

void vary(det::Rng& rng, FlatDesign& fd, bool living) {
    // The living room on the gable side or the stair side, in the wide bay.
    if (living && fd.southBays.size() > 1) {
        fd.livingBay = rng.chance(1, 2) ? 0 : int32_t(fd.southBays.size()) - 1;
        size_t wide = 0;
        for (size_t i = 1; i < fd.southBays.size(); ++i)
            if (fd.southBays[i] > fd.southBays[wide]) wide = i;
        std::swap(fd.southBays[wide], fd.southBays[size_t(fd.livingBay)]);
    }
    fd.offLiving = rng.chance(1, 3);
    // A dining room at the gable end of the hall row, so the hall is only the
    // stretch the doors need, deep enough for a table; where the row is too
    // shallow for one or the flat already dines on the north side, a store
    // room. Wherever the line falls, every room north and south must keep
    // wall enough for its door to one side of it that people walk through.
    bool northDining = false;
    for (const NorthRoom& r : fd.north) northDining = northDining || r.type == RoomType::Dining;
    const int32_t deep = fd.hallEnd - fd.south;
    const auto serves = [&](int32_t at, bool dining) {
        const auto meets = [&](int32_t from, int32_t width, int32_t door) {
            const int32_t beyond = from + width - std::max(from, at), before = std::min(from + width, at) - from;
            return beyond >= door + 4 * Grid || (dining && before >= door + 4 * Grid);
        };
        int32_t x = 0;
        for (const NorthRoom& r : fd.north) {
            if (!meets(x, r.width, doorWidth(r.type))) return false;
            x += r.width;
        }
        x = 0;
        for (int32_t w : fd.southBays) {
            if (!meets(x, w, 900)) return false;
            x += w;
        }
        return true;
    };
    std::vector<int32_t> spots;
    const auto choose = [&](int32_t from, int32_t to, bool dining) {
        for (int32_t at = from; at <= to; at += Grid)
            if (serves(at, dining)) spots.push_back(at);
        return spots.empty() ? 0 : spots[rng.below(uint32_t(spots.size()))];
    };
    if (deep >= 2300 && !northDining) fd.eat = choose(2800, std::min(fd.width - 2400, 4500), true);
    if (fd.eat == 0) fd.eat = -choose(1200, 2000, false);
}

namespace {
// The middle-row room that shares the longest wall with `room`.
int32_t across(const Floor& f, const Flat& flat, int32_t room, int32_t least) {
    const int32_t hall = findWall(f, flat.hall, room, least);
    if (flat.dining < 0) return hall >= 0 ? flat.hall : -1;
    const int32_t dining = findWall(f, flat.dining, room, least);
    if (dining < 0) return hall >= 0 ? flat.hall : -1;
    if (hall < 0) return flat.dining;
    return f.walls[size_t(dining)].length() > f.walls[size_t(hall)].length() ? flat.dining : flat.hall;
}
} // namespace

void connect(Floor& f, det::Rng& rng, const Flat& flat) {
    if (flat.store >= 0) addDoor(f, flat.hall, flat.store, 800, true, DoorAt::Middle);
    if (flat.dining >= 0) {
        const int32_t wall = findWall(f, flat.hall, flat.dining, 1100);
        const int32_t open = wall < 0 ? 900 : std::min(1800, f.walls[size_t(wall)].length() - 4 * Grid);
        addDoor(f, flat.hall, flat.dining, open, false, DoorAt::Middle);
    }
    for (const auto* list : {&flat.south, &flat.north})
        for (int32_t room : *list) {
            const RoomType type = f.rooms[size_t(room)].type;
            const DoorAt at = rng.chance(1, 2) ? DoorAt::Start : DoorAt::End;
            if (type == RoomType::Living || type == RoomType::Dining) {
                const int32_t from = across(f, flat, room, 1100);
                if (from < 0) continue;
                const int32_t wall = findWall(f, from, room, 1100);
                addDoor(f, from, room, std::min(1500, f.walls[size_t(wall)].length() - 4 * Grid), false, DoorAt::Middle);
                continue;
            }
            // A bedroom beside the living room may open off it, as in many flats.
            if (flat.offLiving && type == RoomType::Bedroom && flat.living >= 0 &&
                addDoor(f, flat.living, room, doorWidth(type), true, at) >= 0)
                continue;
            const int32_t from = across(f, flat, room, doorWidth(type) + 4 * Grid);
            if (from >= 0) addDoor(f, from, room, doorWidth(type), true, at);
        }
}

} // namespace be::building
