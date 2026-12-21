#include "Modules/Building/Validate.hpp"

#include <format>

namespace be::building {

const char* name(Rule r) {
    static constexpr const char* names[Rules] = {"reach", "window", "overlap", "tiling", "door"};
    return int(r) < Rules ? names[int(r)] : "?";
}

int32_t Report::total() const {
    int32_t n = 0;
    for (int32_t v : violations) n += v;
    return n;
}

void Report::add(Rule r, std::string what) {
    ++violations[size_t(r)];
    if (first.empty()) first = std::format("{}: {}", name(r), what);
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
        const RoomType t = f.rooms[i].type;
        if (t != RoomType::Bedroom && t != RoomType::Living) continue;
        bool lit = false;
        for (const Window& w : f.windows) {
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
        const Floor& f = b.floors[size_t(hh.floor)];
        if (hh.entrance < 0 || hh.entrance >= int32_t(f.doors.size())) {
            rep.add(Rule::Reach, std::format("household {} has no entrance", h));
            continue;
        }
        const Door& in = f.doors[size_t(hh.entrance)];
        const int32_t start = in.to;
        const bool fromShared = in.from >= 0 && f.rooms[size_t(in.from)].household < 0;
        if (start < 0 || f.rooms[size_t(start)].household != int32_t(h) || !fromShared) {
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
                if (next < 0 || seen[size_t(next)] || f.rooms[size_t(next)].household != int32_t(h)) continue;
                seen[size_t(next)] = 1;
                open.push_back(next);
            }
        }
        for (int32_t r : hh.rooms)
            if (!seen[size_t(r)])
                rep.add(Rule::Reach, std::format("household {} {} {} unreachable", h, name(f.rooms[size_t(r)].type), r));
    }
}

} // namespace

Report validate(const Building& b) {
    Report rep;
    for (const Floor& f : b.floors) {
        checkDoors(f, rep);
        checkRooms(b, f, rep);
    }
    checkReach(b, rep);
    return rep;
}

} // namespace be::building
