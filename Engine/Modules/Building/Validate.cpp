#include "Modules/Building/Validate.hpp"

#include "Modules/Building/Space.hpp"

#include <algorithm>
#include <format>

namespace be::building {

const char* name(Rule r) {
    static constexpr const char* names[Rules] = {"reach", "window", "overlap", "tiling", "door", "storey", "bearing", "wet", "size", "furniture", "passage", "fitted"};
    return int(r) < Rules ? names[int(r)] : "?";
}

int32_t Report::total() const {
    int32_t n = 0;
    for (int32_t v : violations) n += v;
    return n;
}

void Report::add(Rule r, std::string what) {
    ++violations[size_t(r)];
    if (example[size_t(r)].empty()) example[size_t(r)] = what;
    if (first.empty()) first = std::format("{}: {}", name(r), what);
}

// After the Chinese residential code (GB 50096), loosened where old walk-ups
// were built smaller: a living room as narrow as the strip before a stair.
Least least(RoomType t) {
    switch (t) {
    case RoomType::Living: return {2400, 10'000'000};
    case RoomType::Bedroom: return {2100, 6'000'000};
    case RoomType::Kitchen: return {1800, 4'000'000};
    case RoomType::Bath: return {1200, 2'500'000};
    case RoomType::Hall: return {1200, 0};
    case RoomType::Dining: return {1800, 4'000'000};
    case RoomType::Stair: return {2400, 0};
    default: return {};
    }
}

namespace {

bool touches(const Wall& w, int32_t room) { return w.low == room || w.high == room; }

void checkDoors(const Floor& f, Report& rep) {
    for (const Door& d : f.doors) {
        if (d.wall < 0 || d.wall >= int32_t(f.walls.size())) {
            rep.add(Rule::Door, std::format("floor {} door without a wall", f.level));
            continue;
        }
        const Wall& w = f.walls[size_t(d.wall)];
        const bool pair = (w.low == d.from && w.high == d.to) || (w.low == d.to && w.high == d.from);
        if (!pair || d.offset < 0 || d.width <= 0 || d.offset + d.width > w.length())
            rep.add(Rule::Door, std::format("floor {} door {}-{} off its wall", f.level, d.from, d.to));
    }
}

void checkRooms(const Building& b, const Floor& f, Report& rep) {
    int64_t area = 0;
    for (size_t i = 0; i < f.rooms.size(); ++i) {
        const Rect& r = f.rooms[i].box;
        area += r.area();
        if (r.empty() || intersect(r, b.footprint) != r)
            rep.add(Rule::Tiling, std::format("floor {} room {} ({},{})-({},{}) outside the footprint ({},{})-({},{})", f.level, i,
                                              r.x0, r.y0, r.x1, r.y1, b.footprint.x0, b.footprint.y0, b.footprint.x1,
                                              b.footprint.y1));
        for (size_t j = i + 1; j < f.rooms.size(); ++j)
            if (!intersect(r, f.rooms[j].box).empty())
                rep.add(Rule::Overlap, std::format("floor {} rooms {} and {}", f.level, i, j));
    }
    if (area != b.footprint.area())
        rep.add(Rule::Tiling, std::format("floor {} rooms cover {} of {} mm2", f.level, area, b.footprint.area()));

    for (size_t i = 0; i < f.rooms.size(); ++i) {
        const Room& room = f.rooms[i];
        const Least l = least(room.type);
        if (std::min(room.box.width(), room.box.depth()) < l.width || room.box.area() < l.area)
            rep.add(Rule::Size, std::format("floor {} {} {} is {}x{}", f.level, name(room.type), i, room.box.width(),
                                            room.box.depth()));
    }
    for (size_t i = 0; i < f.rooms.size(); ++i) {
        const RoomType t = f.rooms[i].type;
        if (t != RoomType::Bedroom && t != RoomType::Living) continue;
        bool lit = false;
        for (const Window& w : f.windows) {
            if (w.wall < 0 || w.wall >= int32_t(f.walls.size())) continue;
            const Wall& wall = f.walls[size_t(w.wall)];
            lit = lit || (wall.exterior() && touches(wall, int32_t(i)));
        }
        if (!lit) rep.add(Rule::Window, std::format("floor {} {} {} has no outside window", f.level, name(t), i));
    }
}

// Walks from the entrance through doors between rooms of the same flat only,
// so a room reachable just through a neighbour's flat still fails.
void checkReach(const Building& b, Report& rep) {
    for (size_t h = 0; h < b.households.size(); ++h) {
        const Household& hh = b.households[h];
        if (hh.floor < 0 || hh.floor >= int32_t(b.floors.size())) {
            rep.add(Rule::Reach, std::format("household {} on a missing floor", h));
            continue;
        }
        const Floor& f = b.floors[size_t(hh.floor)];
        if (hh.entrance < 0 || hh.entrance >= int32_t(f.doors.size())) {
            rep.add(Rule::Reach, std::format("household {} has no entrance", h));
            continue;
        }
        const Door& in = f.doors[size_t(hh.entrance)];
        const int32_t start = in.to, rooms = int32_t(f.rooms.size());
        const bool fromShared = in.from >= 0 && in.from < rooms && f.rooms[size_t(in.from)].household < 0;
        if (start < 0 || start >= rooms || f.rooms[size_t(start)].household != int32_t(h) || !fromShared) {
            rep.add(Rule::Reach, std::format("household {} entrance does not lead in from a shared space", h));
            continue;
        }
        std::vector<char> seen(f.rooms.size(), 0);
        std::vector<int32_t> open{start};
        seen[size_t(start)] = 1;
        while (!open.empty()) {
            const int32_t at = open.back();
            open.pop_back();
            for (const Door& d : f.doors) {
                const int32_t next = d.from == at ? d.to : d.to == at ? d.from : Outside;
                if (next < 0 || next >= rooms || seen[size_t(next)] || f.rooms[size_t(next)].household != int32_t(h)) continue;
                seen[size_t(next)] = 1;
                open.push_back(next);
            }
        }
        for (int32_t r : hh.rooms)
            if (r < 0 || r >= int32_t(f.rooms.size()))
                rep.add(Rule::Reach, std::format("household {} lists a missing room {}", h, r));
            else if (!seen[size_t(r)])
                rep.add(Rule::Reach, std::format("household {} {} {} unreachable", h, name(f.rooms[size_t(r)].type), r));
    }
}

// Walks the shared spaces from the street doors, across floors by stair
// flights. Flats are not crossed: a stair reached only through a flat fails.
void checkStoreys(const Building& b, Report& rep) {
    std::vector<std::vector<char>> seen(b.floors.size());
    for (size_t i = 0; i < b.floors.size(); ++i) seen[i].assign(b.floors[i].rooms.size(), 0);
    std::vector<std::pair<int32_t, int32_t>> open;
    auto visit = [&](int32_t floor, int32_t room) {
        if (room < 0 || floor < 0 || floor >= int32_t(b.floors.size())) return;
        const Floor& f = b.floors[size_t(floor)];
        if (room >= int32_t(f.rooms.size()) || f.rooms[size_t(room)].household >= 0) return;
        if (!seen[size_t(floor)][size_t(room)]) open.push_back({floor, room});
        seen[size_t(floor)][size_t(room)] = 1;
    };
    if (b.floors.empty()) return;
    for (int32_t door : b.entrances) {
        const Floor& ground = b.floors[0];
        if (door < 0 || door >= int32_t(ground.doors.size())) continue;
        const Door& d = ground.doors[size_t(door)];
        if (d.from == Outside || d.to == Outside) visit(0, d.from == Outside ? d.to : d.from);
    }
    while (!open.empty()) {
        const auto [floor, room] = open.back();
        open.pop_back();
        for (const Door& d : b.floors[size_t(floor)].doors) {
            if (d.from == room) visit(floor, d.to);
            if (d.to == room) visit(floor, d.from);
        }
        for (const Flight& s : b.flights) {
            if (s.floor == floor && s.lower == room) visit(floor + 1, s.upper);
            if (s.floor + 1 == floor && s.upper == room) visit(floor - 1, s.lower);
        }
    }
    for (size_t i = 0; i < b.floors.size(); ++i) {
        bool any = false;
        for (char c : seen[i]) any = any || c;
        if (!any) rep.add(Rule::Storey, std::format("floor {} cannot be reached by stairs", i));
    }
    for (size_t h = 0; h < b.households.size(); ++h) {
        const Household& hh = b.households[h];
        if (hh.floor < 0 || hh.floor >= int32_t(b.floors.size())) continue;
        const Floor& f = b.floors[size_t(hh.floor)];
        if (hh.entrance < 0 || hh.entrance >= int32_t(f.doors.size())) continue;
        const int32_t from = f.doors[size_t(hh.entrance)].from;
        if (from < 0 || from >= int32_t(f.rooms.size()) || !seen[size_t(hh.floor)][size_t(from)])
            rep.add(Rule::Storey, std::format("household {} front door cannot be reached from the street", h));
    }
}

// Bearing walls on one grid line below, as merged spans along that line.
bool supported(const Floor& below, const Wall& w) {
    std::vector<std::pair<int32_t, int32_t>> spans;
    for (const Wall& u : below.walls)
        if (u.bearing && u.vertical() == w.vertical() && (w.vertical() ? u.x0 == w.x0 : u.y0 == w.y0))
            spans.push_back(w.vertical() ? std::pair{u.y0, u.y1} : std::pair{u.x0, u.x1});
    std::ranges::sort(spans);
    int32_t reach = w.vertical() ? w.y0 : w.x0;
    const int32_t end = w.vertical() ? w.y1 : w.x1;
    for (const auto& [a, b] : spans)
        if (a <= reach) reach = std::max(reach, b);
    return reach >= end;
}

void checkStructure(const Building& b, Report& rep) {
    for (size_t i = 0; i < b.floors.size(); ++i)
        for (const Wall& w : b.floors[i].walls) {
            if (w.exterior() && !w.bearing)
                rep.add(Rule::Bearing, std::format("floor {} outside wall at ({},{}) does not bear", i, w.x0, w.y0));
            if (i > 0 && w.bearing && !supported(b.floors[i - 1], w))
                rep.add(Rule::Bearing, std::format("floor {} bearing wall at ({},{}) stands on nothing", i, w.x0, w.y0));
        }
    for (const Floor& f : b.floors)
        for (size_t r = 0; r < f.rooms.size(); ++r) {
            const RoomType t = f.rooms[r].type;
            if (t != RoomType::Kitchen && t != RoomType::Bath) continue;
            bool piped = false;
            for (const Rect& s : b.shafts) piped = piped || !intersect(s, f.rooms[r].box).empty();
            if (!piped) rep.add(Rule::Wet, std::format("floor {} {} {} has no pipe shaft", f.level, name(t), r));
        }
}

void checkFurniture(const Building& b, const Floor& f, Report& rep) {
    std::vector<std::vector<Furniture>> byRoom(f.rooms.size());
    for (const Furniture& item : f.furniture) {
        if (item.room < 0 || item.room >= int32_t(f.rooms.size())) {
            rep.add(Rule::Furniture, std::format("floor {} {} in no room", f.level, name(item.type)));
            continue;
        }
        byRoom[size_t(item.room)].push_back(item);
    }
    for (size_t r = 0; r < f.rooms.size(); ++r) {
        const std::vector<Furniture>& items = byRoom[r];
        for (size_t i = 0; i < items.size(); ++i) {
            std::vector<Furniture> others = items;
            others.erase(others.begin() + std::ptrdiff_t(i));
            if (!fits(f, items[i], others, b.shafts))
                rep.add(Rule::Furniture, std::format("floor {} {} in room {} at ({},{}) does not fit", f.level,
                                                     name(items[i].type), r, items[i].box.x0, items[i].box.y0));
        }
        if (!passable(f, int32_t(r), items, b.shafts))
            rep.add(Rule::Passage, std::format("floor {} {} {} is blocked", f.level, name(f.rooms[r].type), r));
        for (const auto& need : requirements(f.rooms[r].type)) {
            bool met = false;
            for (const Furniture& item : items) met = met || std::ranges::find(need, item.type) != need.end();
            if (!met)
                rep.add(Rule::Fitted, std::format("floor {} {} {} lacks a {}", f.level, name(f.rooms[r].type), r,
                                                  name(need[0])));
        }
    }
}

} // namespace

Report validate(const Building& b) {
    Report rep;
    for (const Floor& f : b.floors) {
        checkDoors(f, rep);
        checkRooms(b, f, rep);
        checkFurniture(b, f, rep);
    }
    checkReach(b, rep);
    checkStoreys(b, rep);
    checkStructure(b, rep);
    return rep;
}

} // namespace be::building
