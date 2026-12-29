#include "Modules/Building/Flats.hpp"
#include "Modules/Building/Sizes.hpp"

#include <algorithm>

namespace be::building {

// Kitchen and bath always; what width is left becomes a north bedroom, or a
// dining room open to the hall, or is shared out when too narrow for either.
std::vector<NorthRoom> northRooms(det::Rng& rng, int32_t width, int32_t depth) {
    // Beside a stair there is barely room for both: the kitchen, which may take
    // the back door too, gets all but the least bath.
    if (width < size::Kitchen + size::Bath + 400) {
        std::vector<NorthRoom> rooms{{RoomType::Kitchen, width - size::Bath}, {RoomType::Bath, size::Bath}};
        if (rng.chance(1, 2)) std::swap(rooms[0], rooms[1]);
        return rooms;
    }
    int32_t kitchen = gridRange(rng, size::Kitchen, size::WideKitchen), bath = gridRange(rng, size::Bath, size::WideBath);
    const int32_t rest = width - kitchen - bath;
    std::vector<NorthRoom> rooms;
    if (rest >= 2 * size::Bedroom && int64_t(rest / 2) * depth >= size::BedroomArea) { // A large flat.
        const int32_t first = rest / 2 / Grid * Grid;
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Bedroom, first}, {RoomType::Bedroom, rest - first}};
    } else if (rest >= size::Bedroom && int64_t(rest) * depth >= size::BedroomArea) {
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Bedroom, rest}};
    } else if (rest >= size::Dining) {
        rooms = {{RoomType::Kitchen, kitchen}, {RoomType::Bath, bath}, {RoomType::Dining, rest}};
    } else {
        // Share out what is left; short of room, both keep their least.
        const int32_t half = rest / 2 / Grid * Grid;
        const int32_t cook = rest >= 0 ? kitchen + half : std::clamp(kitchen + half, size::Kitchen, width - size::Bath);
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

// Row depths: north rooms 2.9 to 5.2 m, south rooms 3.9 to 6 m, the hall
// between. The ranges below are ordered so none is ever empty for the depths
// and stair lengths `design` allows; Docs/Buildings.md derives them. Two flats
// in three keep the hall about as narrow as that allows, a passage with the
// depth given to the rooms either side; the third has a hall to eat in.
void rows(det::Rng& rng, FlatDesign& f, int32_t depth, int32_t landing, bool owner) {
    const bool slim = rng.chance(2, 3);
    if (owner) {
        // The hall meets the strip in front of the stair along at least 1.5 m.
        const int32_t least = std::max(size::South, depth - size::DeepNorth - size::DeepHall), most = std::min(size::DeepSouth, landing - 1500);
        f.south = gridRange(rng, slim ? std::max(least, most - 300) : least, most);
        const int32_t rest = depth - f.south, low = std::max(size::North, rest - size::DeepHall), high = std::min(size::DeepNorth, rest - size::Hall);
        const int32_t north = gridRange(rng, slim ? std::max(low, high - 200) : low, high);
        f.hallEnd = depth - north;
    } else {
        // The hall runs past the floor landing as far as the front door needs.
        const int32_t north = gridRange(rng, std::max(size::North, depth - size::DeepSouth - size::DeepHall),
                                        std::min(size::DeepNorth, depth - landing - size::HomeDoor - 4 * Grid));
        const int32_t least = std::max(size::Hall, depth - north - size::DeepSouth), most = std::min(size::DeepHall, depth - north - size::South);
        const int32_t hall = gridRange(rng, least, slim ? std::min(most, least + 200) : most);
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
    Flat out;
    out.household = household;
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
            type = r.width >= size::Bedroom && int64_t(r.width) * box.depth() >= size::BedroomArea ? RoomType::Bedroom : RoomType::Storage;
        out.push_back(addRoom(f, type, household, {x, box.y0, x + r.width, box.y1}));
        x += r.width;
        if (i + 1 < row.size() && wet(r.type) && wet(row[i + 1].type))
            shaft = {x - ShaftSize / 2, box.y1 - ShaftSize, x + ShaftSize / 2, box.y1};
    }
    return out;
}

int32_t doorWidth(RoomType) { return size::RoomDoor; }

RoomType unlit(RoomType t) {
    return t == RoomType::Bedroom ? RoomType::Storage : t == RoomType::Living ? RoomType::Hall : t;
}

int32_t windowWidth(RoomType t) {
    switch (t) {
    case RoomType::Living: return 2400;
    case RoomType::Bedroom: return 1800;
    case RoomType::Kitchen: return 1200;
    case RoomType::Bath: return 700;
    case RoomType::Dining: return 1500;
    case RoomType::Stair: return 1500;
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
            if (!meets(x, w, size::RoomDoor)) return false;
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
    if (deep >= size::Hall && !northDining && rng.chance(2, 3)) fd.eat = choose(3300, std::min(fd.width - size::Bedroom, 5000), true);
    if (fd.eat == 0) fd.eat = -choose(1600, 2300, false);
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
    if (flat.store >= 0) addDoor(f, flat.hall, flat.store, size::RoomDoor, true, DoorAt::Middle);
    if (flat.dining >= 0) {
        const int32_t wall = findWall(f, flat.hall, flat.dining, 1100);
        const int32_t open = wall < 0 ? 900 : std::min(size::Arch, f.walls[size_t(wall)].length() - 4 * Grid);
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
                addDoor(f, from, room, std::min(size::Arch, f.walls[size_t(wall)].length() - 4 * Grid), false, DoorAt::Middle);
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
