#include "Modules/Building/Validate.hpp"

#include "Modules/Building/Space.hpp"
#include "Modules/Building/Routes.hpp"

#include <algorithm>
#include <format>

namespace be::building {

const char* name(Rule r) {
    static constexpr const char* names[Rules] = {"reach", "window", "overlap", "tiling", "door", "storey", "bearing", "wet", "size", "furniture", "passage", "fitted", "removal", "egress", "stairs", "balcony", "bounds", "clear", "held"};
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

// Rooms two of the dead and a person can move round each other in.
Least least(RoomType t) {
    switch (t) {
    case RoomType::Living: return {3000, 11'000'000};
    case RoomType::Bedroom: return {2800, 8'000'000};
    case RoomType::Kitchen: return {2000, 5'000'000};
    case RoomType::Bath: return {1900, 4'000'000};
    case RoomType::Hall: return {1900, 0};
    case RoomType::Dining: return {2200, 5'000'000};
    case RoomType::Stair: return {1700, 0}; // A private straight stair in a self-built house.
    case RoomType::Shop: return {2400, 8'000'000};
    case RoomType::Arcade: return {2400, 0};
    case RoomType::Courtyard: return {2100, 5'000'000}; // Enough sky for the rooms round it.
    case RoomType::Yard: return {1000, 0};
    case RoomType::Lobby: return {2300, 0};
    case RoomType::Lift: return {2300, 0};
    case RoomType::Office: return {2700, 9'000'000};
    case RoomType::Meeting: return {2400, 8'000'000};
    case RoomType::Restroom: return {1800, 8'000'000};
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
    // Openings on one wall keep apart, and two leaves swinging into the same
    // room never sweep the same ground.
    struct Span {
        int32_t wall, from, to;
    };
    std::vector<Span> spans;
    for (const Door& d : f.doors)
        if (d.wall >= 0 && d.wall < int32_t(f.walls.size())) spans.push_back({d.wall, d.offset, d.offset + d.width});
    for (const Window& w : f.windows)
        if (w.wall >= 0 && w.wall < int32_t(f.walls.size())) spans.push_back({w.wall, w.offset, w.offset + w.width});
    for (size_t i = 0; i < spans.size(); ++i)
        for (size_t j = i + 1; j < spans.size(); ++j)
            if (spans[i].wall == spans[j].wall && spans[i].from < spans[j].to && spans[j].from < spans[i].to)
                rep.add(Rule::Door, std::format("floor {} openings overlap on wall {}", f.level, spans[i].wall));
    for (size_t i = 0; i < f.doors.size(); ++i)
        for (size_t j = i + 1; j < f.doors.size(); ++j) {
            const Door& a = f.doors[i];
            const Door& c = f.doors[j];
            if (!a.leaf || !c.leaf || a.to != c.to || a.to < 0 || a.wall < 0 || c.wall < 0) continue;
            if (!intersect(doorZone(f, a, a.to), doorZone(f, c, c.to)).empty())
                rep.add(Rule::Door, std::format("floor {} doors into room {} swing into each other", f.level, a.to));
        }
}

void checkRooms(const Building& b, const Floor& f, Report& rep) {
    int64_t area = 0, covered = 0;
    for (size_t i = 0; i < f.outline.size(); ++i) {
        covered += f.outline[i].area();
        if (f.outline[i].empty() || intersect(f.outline[i], b.plot) != f.outline[i])
            rep.add(Rule::Tiling, std::format("floor {} outline {} leaves the plot", f.level, i));
        for (size_t j = i + 1; j < f.outline.size(); ++j)
            if (!intersect(f.outline[i], f.outline[j]).empty())
                rep.add(Rule::Overlap, std::format("floor {} outlines {} and {}", f.level, i, j));
    }
    for (size_t i = 0; i < f.rooms.size(); ++i) {
        const Rect& r = f.rooms[i].box;
        area += r.area();
        int64_t inside = 0;
        for (const Rect& o : f.outline) inside += intersect(r, o).area();
        const bool house = !openAir(f.rooms[i].type);
        if (r.empty() || inside != r.area() || (house && intersect(r, b.footprint) != r))
            rep.add(Rule::Tiling, std::format("floor {} room {} ({},{})-({},{}) outside the outline", f.level, i, r.x0, r.y0, r.x1, r.y1));
        for (size_t j = i + 1; j < f.rooms.size(); ++j)
            if (!intersect(r, f.rooms[j].box).empty())
                rep.add(Rule::Overlap, std::format("floor {} rooms {} and {}", f.level, i, j));
    }
    if (area != covered) rep.add(Rule::Tiling, std::format("floor {} rooms cover {} of {} mm2", f.level, area, covered));

    // Nothing opens through a wall shared with the neighbours, but for the
    // arches of an arcade; windows sit in the house's own facades.
    const auto arcade = [&](int32_t r) { return r >= 0 && f.rooms[size_t(r)].type == RoomType::Arcade; };
    for (const Window& w : f.windows)
        if (w.wall >= 0 && w.wall < int32_t(f.walls.size()))
            if (const Wall& wall = f.walls[size_t(w.wall)]; wall.party || !f.facade(wall))
                rep.add(Rule::Window, std::format("floor {} window in a blind wall at ({},{})", f.level, wall.x0, wall.y0));
    for (const Door& d : f.doors)
        if (d.wall >= 0 && d.wall < int32_t(f.walls.size()))
            if (const Wall& wall = f.walls[size_t(d.wall)]; wall.party && !arcade(wall.low) && !arcade(wall.high))
                rep.add(Rule::Door, std::format("floor {} door through the neighbour's wall at ({},{})", f.level, wall.x0, wall.y0));

    for (size_t i = 0; i < f.rooms.size(); ++i) {
        const Room& room = f.rooms[i];
        const Least l = least(room.type);
        if (std::min(room.box.width(), room.box.depth()) < l.width || room.box.area() < l.area)
            rep.add(Rule::Size, std::format("floor {} {} {} is {}x{}", f.level, name(room.type), i, room.box.width(),
                                            room.box.depth()));
    }
    for (size_t i = 0; i < f.rooms.size(); ++i) {
        const RoomType t = f.rooms[i].type;
        if (t != RoomType::Bedroom && t != RoomType::Living && t != RoomType::Office) continue;
        bool lit = false;
        for (const Window& w : f.windows) {
            if (w.wall < 0 || w.wall >= int32_t(f.walls.size())) continue;
            const Wall& wall = f.walls[size_t(w.wall)];
            lit = lit || (f.facade(wall) && touches(wall, int32_t(i)));
        }
        if (!lit) rep.add(Rule::Window, std::format("floor {} {} {} has no outside window", f.level, name(t), i));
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

// Columns stand on columns, and no beam along a facade spans further than one can.
void checkFrame(const Building& b, Report& rep) {
    constexpr int32_t Span = 9600;
    for (size_t i = 0; i < b.floors.size(); ++i) {
        const Floor& f = b.floors[i];
        if (!b.framed && !f.columns.empty()) rep.add(Rule::Bearing, std::format("floor {} has columns and no frame", i));
        for (const Rect& c : f.columns)
            if (i > 0 && std::ranges::find(b.floors[i - 1].columns, c) == b.floors[i - 1].columns.end())
                rep.add(Rule::Bearing, std::format("floor {} column at ({},{}) stands on nothing", i, c.x0, c.y0));
        if (!b.framed || (b.attic && i + 1 == b.floors.size())) continue; // The walls of a stair's head carry its roof.
        for (const Rect& o : f.outline)
            for (const bool vertical : {false, true})
                for (const int32_t line : {vertical ? o.x0 : o.y0, vertical ? o.x1 : o.y1}) {
                    std::vector<std::pair<int32_t, int32_t>> held;
                    for (const Rect& c : f.columns)
                        if (vertical ? c.x0 <= line && line <= c.x1 : c.y0 <= line && line <= c.y1)
                            held.push_back(vertical ? std::pair{c.y0, c.y1} : std::pair{c.x0, c.x1});
                    for (const Wall& w : f.walls)
                        if (w.bearing && w.vertical() == vertical && (vertical ? w.x0 : w.y0) == line)
                            held.push_back(vertical ? std::pair{w.y0, w.y1} : std::pair{w.x0, w.x1});
                    std::ranges::sort(held);
                    held.push_back({vertical ? o.y1 : o.x1, 0});
                    int32_t reach = vertical ? o.y0 : o.x0;
                    for (const auto& [a, c] : held) {
                        if (a - reach > Span) rep.add(Rule::Bearing, std::format("floor {} nothing carries its edge at {} for {} mm", i, line, a - reach));
                        reach = std::max(reach, c);
                    }
                }
    }
}

void checkStructure(const Building& b, Report& rep) {
    for (size_t i = 0; i < b.floors.size(); ++i) {
        const Floor& f = b.floors[i];
        for (int32_t k = 0; k < int32_t(f.walls.size()); ++k) {
            const Wall& w = f.walls[size_t(k)];
            if (!w.removed) continue;
            const bool inside = !w.exterior() && f.rooms[size_t(w.low)].household >= 0 &&
                                f.rooms[size_t(w.low)].household == f.rooms[size_t(w.high)].household;
            bool open = false;
            for (const Door& d : f.doors) open = open || (d.wall == k && !d.leaf && d.offset == 0 && d.width == w.length());
            if (w.bearing || !inside || !open)
                rep.add(Rule::Removal, std::format("floor {} wall at ({},{}) knocked out wrongly", i, w.x0, w.y0));
        }
    }
    for (size_t i = 0; i < b.floors.size(); ++i)
        for (const Wall& w : b.floors[i].walls) {
            const Floor& f = b.floors[i];
            if (f.facade(w) && !w.bearing && !b.framed)
                rep.add(Rule::Bearing, std::format("floor {} outside wall at ({},{}) does not bear", i, w.x0, w.y0));
            if (w.fence && (w.bearing || !w.exterior() || f.facade(w)))
                rep.add(Rule::Bearing, std::format("floor {} garden wall at ({},{}) is part of the house", i, w.x0, w.y0));
            // Only an arcade's street side is open, and it is a beam; or the ground between two yards.
            if (w.open && f.outdoors(w.low) && f.outdoors(w.high) && !w.exterior()) continue;
            // Or a beam where a passage runs on from one wing of a home into the next.
            const auto hall = [&](int32_t r) { return r >= 0 && f.rooms[size_t(r)].type == RoomType::Hall; };
            const bool passage = w.open && w.bearing && hall(w.low) && hall(w.high) &&
                                 f.rooms[size_t(w.low)].household == f.rooms[size_t(w.high)].household;
            const auto arcade = [&](int32_t r) {
                return r >= 0 && r < int32_t(b.floors[i].rooms.size()) && b.floors[i].rooms[size_t(r)].type == RoomType::Arcade;
            };
            if (w.open && !passage && (!w.bearing || !w.exterior() || !(arcade(w.low) || arcade(w.high))))
                rep.add(Rule::Bearing, std::format("floor {} open wall at ({},{}) is not an arcade beam", i, w.x0, w.y0));
            // The head of a stair is light enough for the roof to carry.
            if (i > 0 && !(b.attic && i + 1 == b.floors.size()) && w.bearing && !supported(b.floors[i - 1], w))
                rep.add(Rule::Bearing, std::format("floor {} bearing wall at ({},{}) stands on nothing", i, w.x0, w.y0));
        }
    checkFrame(b, rep);
    for (const Floor& f : b.floors)
        for (size_t r = 0; r < f.rooms.size(); ++r) {
            const RoomType t = f.rooms[r].type;
            if (t != RoomType::Kitchen && t != RoomType::Bath && t != RoomType::Restroom) continue;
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

void checkBalconies(const Building& b, const Floor& f, Report& rep) {
    for (size_t i = 0; i < f.balconies.size(); ++i) {
        const Balcony& c = f.balconies[i];
        auto fail = [&](const char* why) { rep.add(Rule::Balcony, std::format("floor {} balcony {} {}", f.level, i, why)); };
        if (c.room < 0 || c.room >= int32_t(f.rooms.size()) || c.door < 0 || c.door >= int32_t(f.doors.size())) {
            fail("refers to nothing");
            continue;
        }
        const Room& room = f.rooms[size_t(c.room)];
        const Door& d = f.doors[size_t(c.door)];
        const Wall& w = f.walls[size_t(d.wall)];
        const bool use = room.type == RoomType::Living || room.type == RoomType::Bedroom || room.type == RoomType::Dining;
        if (!use) fail("serves no living room or bedroom");
        if (c.box.empty() || !intersect(c.box, b.footprint).empty() || intersect(c.box, b.plot) != c.box)
            fail("is not outside the footprint and inside the plot");
        // It hangs on the door's wall: the box touches the wall line and covers the door's span.
        const int32_t start = (w.vertical() ? w.y0 : w.x0) + d.offset, end = start + d.width;
        const bool touches = w.vertical() ? (c.box.x0 == w.x0 || c.box.x1 == w.x0) && c.box.y0 <= start && end <= c.box.y1
                                          : (c.box.y0 == w.y0 || c.box.y1 == w.y0) && c.box.x0 <= start && end <= c.box.x1;
        if (!w.exterior() || d.to != c.room || d.from != Outside || !touches) fail("is not reached through its room's facade door");
        for (size_t j = i + 1; j < f.balconies.size(); ++j)
            if (!intersect(c.box, f.balconies[j].box).empty()) fail("overlaps another");
    }
}

} // namespace

Report validate(const Building& b) {
    Report rep;
    for (const Floor& f : b.floors) {
        checkDoors(f, rep);
        checkRooms(b, f, rep);
        checkFurniture(b, f, rep);
        checkBalconies(b, f, rep);
    }
    checkReach(b, rep);
    checkStoreys(b, rep);
    checkEgress(b, rep);
    checkStairs(b, rep);
    checkStructure(b, rep);
    // Fittings are laid out over the plan, so a broken one has none worth checking.
    if (!rep.total()) checkExterior(b, exterior(b), rep);
    return rep;
}

} // namespace be::building
