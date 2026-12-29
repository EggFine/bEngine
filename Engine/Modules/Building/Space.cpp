#include "Modules/Building/RoomLayout.hpp"

#include <algorithm>

namespace be::building {

// Every size is a whole number of grid cells, so boxes and strips stay on the
// grid however a building is turned. No strip is narrower than the way a
// person needs, or its middle would be out of reach.
FurnitureSpec spec(FurnitureType t) {
    switch (t) {
    case FurnitureType::Bed: return {1500, 2000};
    case FurnitureType::SingleBed: return {2000, 1000}; // Long side against the wall, as in small rooms.
    case FurnitureType::Wardrobe: return {1200, 600, Passage, true};
    case FurnitureType::Desk: return {1000, 500};
    case FurnitureType::Sofa: return {1800, 900};
    case FurnitureType::TvStand: return {1400, 500};
    case FurnitureType::Table: return {1200, 800};
    case FurnitureType::Stove: return {800, 600};
    case FurnitureType::Sink: return {800, 600};
    case FurnitureType::Fridge: return {600, 700, Passage, true};
    case FurnitureType::Toilet: return {400, 700};
    case FurnitureType::Basin: return {600, 500};
    case FurnitureType::Shower: return {900, 900};
    case FurnitureType::ShoeCabinet: return {900, 400};
    case FurnitureType::Counter: return {1500, 600};
    case FurnitureType::Shelf: return {1200, 400, Passage, true};
    case FurnitureType::Workstation: return {1400, 700};
    case FurnitureType::MeetingTable: return {2400, 1200};
    case FurnitureType::Stall: return {900, 1200, Passage, true};
    case FurnitureType::Urinal: return {600, 400};
    case FurnitureType::Bicycle: return {1700, 500};
    case FurnitureType::Clutter: return {900, 400};
    default: return {};
    }
}

Rect grow(Rect r, int32_t by) { return {r.x0 - by, r.y0 - by, r.x1 + by, r.y1 + by}; }

Rect clearBox(const Room& room) { return grow(room.box, -ClearInset); }

namespace {
bool inside(Rect inner, Rect outer) { return intersect(inner, outer) == inner && !inner.empty(); }
bool meets(Rect a, Rect b) { return !intersect(a, b).empty(); }
} // namespace

Rect accessStrip(const Furniture& f) {
    const int32_t a = spec(f.type).access;
    const Rect& b = f.box;
    switch (f.facing) {
    case Side::Front: return {b.x0, b.y0 - a, b.x1, b.y0};
    case Side::Back: return {b.x0, b.y1, b.x1, b.y1 + a};
    case Side::Left: return {b.x0 - a, b.y0, b.x0, b.y1};
    default: return {b.x1, b.y0, b.x1 + a, b.y1};
    }
}

namespace {
// The door's span on its wall line, and which way is into the room.
struct Opening {
    int32_t line, from, to;
    bool vertical;
    int32_t into; // +1 when the room is on the high side.
};
Opening opening(const Floor& f, const Door& d, int32_t room) {
    const Wall& w = f.walls[size_t(d.wall)];
    const int32_t start = (w.vertical() ? w.y0 : w.x0) + d.offset;
    return {w.vertical() ? w.x0 : w.y0, start, start + d.width, w.vertical(), w.high == room ? 1 : -1};
}
Rect band(const Opening& o, int32_t near, int32_t far) {
    const int32_t a = o.line + o.into * near, b = o.line + o.into * far;
    const int32_t lo = std::min(a, b), hi = std::max(a, b);
    return o.vertical ? Rect{lo, o.from, hi, o.to} : Rect{o.from, lo, o.to, hi};
}
} // namespace

Rect doorZone(const Floor& f, const Door& d, int32_t room) {
    const Opening o = opening(f, d, room);
    const int32_t leaf = d.width >= size::DoubleDoor ? d.width / 2 : d.width;
    return band(o, 0, d.leaf && !d.slides && d.to == room ? std::max(leaf, Passage) : Passage);
}

namespace {
// Where a leaf stands open in the room: from its hinge out from the wall, and
// to either side of the jamb by so much.
Rect standing(const Floor& f, const Door& d, int32_t room, bool start, int32_t before, int32_t behind) {
    Opening o = opening(f, d, room);
    const int32_t at = start ? o.from : o.to, in = start ? 1 : -1;
    o.from = std::min(at - in * before, at + in * behind), o.to = std::max(at - in * before, at + in * behind);
    return band(o, 0, d.width >= size::DoubleDoor ? d.width / 2 : d.width);
}
} // namespace

bool standsBefore(const Floor& f, int32_t door, int32_t other, int32_t room) {
    const Door& d = f.doors[size_t(door)];
    if (!d.leaf || d.slides || d.to != room || d.width < size::DoubleDoor) return false;
    const Rect way = doorZone(f, f.doors[size_t(other)], room);
    return meets(way, standing(f, d, room, true, Grid, Grid)) || meets(way, standing(f, d, room, false, Grid, Grid));
}

bool hungFromStart(const Floor& f, int32_t door, int32_t room) {
    const Door& d = f.doors[size_t(door)];
    const bool nearer = d.offset <= f.walls[size_t(d.wall)].length() - d.offset - d.width;
    // How much way it leaves before the other doors of the room.
    const auto leaves = [&](bool start) {
        const Rect leaf = standing(f, d, room, start, Grid, Grid);
        int32_t least = INT32_MAX;
        for (int32_t i = 0; i < int32_t(f.doors.size()); ++i) {
            const Door& e = f.doors[size_t(i)];
            if (i == door || e.wall == d.wall || (e.from != room && e.to != room) || !meets(doorZone(f, e, room), leaf)) continue;
            int32_t way = 0;
            while (!meets(band(opening(f, e, room), 0, way + Grid), leaf)) way += Grid;
            least = std::min(least, way);
        }
        return least;
    };
    return leaves(nearer) < leaves(!nearer) ? !nearer : nearer;
}

Rect windowBand(const Floor& f, const Window& w) {
    const Wall& wall = f.walls[size_t(w.wall)];
    const int32_t start = (wall.vertical() ? wall.y0 : wall.x0) + w.offset;
    const Opening o{wall.vertical() ? wall.x0 : wall.y0, start, start + w.width, wall.vertical(), 1};
    return band(o, -ClearInset - Grid, ClearInset + Grid);
}

bool fits(const Floor& f, const Furniture& item, std::span<const Furniture> others, std::span<const Rect> shafts) {
    if (item.room < 0 || item.room >= int32_t(f.rooms.size())) return false;
    const Rect& b = item.box;
    if (b.x0 % Grid || b.y0 % Grid || b.x1 % Grid || b.y1 % Grid) return false;
    const Rect room = clearBox(f.rooms[size_t(item.room)]);
    const Rect strip = accessStrip(item);
    if (!inside(item.box, room) || !inside(strip, room)) return false;
    for (const Rect& s : shafts)
        if (meets(item.box, s) || meets(strip, s)) return false;
    for (const Rect& c : f.columns)
        if (meets(item.box, c) || meets(strip, c)) return false;
    for (const Furniture& o : others) {
        if (&o == &item) continue;
        if (meets(item.box, o.box) || meets(strip, o.box) || meets(item.box, accessStrip(o))) return false;
    }
    // A knocked-out wall leaves an open span, not a doorway: nothing stands
    // against it, but the passage check alone decides whether people get through.
    for (const Door& d : f.doors) {
        if (d.from != item.room && d.to != item.room) continue;
        const bool open = f.walls[size_t(d.wall)].removed;
        const Rect zone = open ? band(opening(f, d, item.room), 0, ClearInset + Grid) : doorZone(f, d, item.room);
        if (meets(item.box, zone)) return false;
    }
    if (spec(item.type).tall)
        for (const Window& w : f.windows)
            if (meets(grow(item.box, Grid), windowBand(f, w))) return false;
    return true;
}

bool passable(const Floor& f, int32_t room, std::span<const Furniture> items, std::span<const Rect> shafts, bool ajar) {
    return RoomLayout(f, room, shafts).passable(items, ajar);
}

// Round free space inwards and obstacles outwards on the 100 mm raster.
void RoomLayout::mark(Rect box, uint8_t value) {
    const Rect c = intersect(box, area);
    if (c.empty()) return;
    const int32_t out = value ? 0 : Grid - 1, in = value ? Grid - 1 : 0;
    const auto left = (c.x0 - area.x0 + in) / Grid, right = (c.x1 - area.x0 + out) / Grid;
    for (int32_t y = (c.y0 - area.y0 + in) / Grid; y < (c.y1 - area.y0 + out) / Grid; ++y)
        for (int32_t x = left; x < right; ++x) cells[size_t(y * nx + x)] = value;
}

void RoomLayout::prepare(bool ajar) {
    cells.assign(size_t(nx * ny), 0);
    mark(clearBox(f.rooms[size_t(room)]), 1);
    // Store all doorway spans together. A wide opening is reached if any
    // lattice point within its span fits a person.
    points.clear();
    doorEnds.clear();
    for (const Door& d : f.doors) {
        if (d.from != room && d.to != room) continue;
        const auto o = opening(f, d, room);
        mark(band(o, -Passage / 2, Passage / 2), 1);
        for (int32_t t = (o.from + Passage / 2 + Grid - 1) / Grid * Grid; t <= o.to - Passage / 2; t += Grid) {
            const auto x = o.vertical ? o.line : t, y = o.vertical ? t : o.line;
            points.emplace_back((x - area.x0) / Grid, (y - area.y0) / Grid);
        }
        doorEnds.push_back(points.size());
    }
    // A door too narrow to lose anything keeps its width, and one in the middle
    // of its wall may hang from either side, as the building is turned to its
    // street.
    for (int32_t i = 0; ajar && i < int32_t(f.doors.size()); ++i) {
        const Door& d = f.doors[size_t(i)];
        if (!d.leaf || d.slides || d.to != room || d.width < Passage + 2 * Grid) continue;
        if (d.width >= size::DoubleDoor) {
            for (const bool start : {true, false}) mark(standing(f, d, room, start, 0, Grid), 0);
            continue;
        }
        const bool start = hungFromStart(f, i, room);
        mark(standing(f, d, room, start, 0, Grid), 0);
        if (2 * d.offset + d.width == f.walls[size_t(d.wall)].length()) mark(standing(f, d, room, !start, 0, Grid), 0);
    }
    for (const Rect& s : shafts) mark(s, 0);
    for (const Rect& c : f.columns) mark(c, 0);
    base.swap(cells);
    prepared = ajar;
}

bool RoomLayout::passable(std::span<const Furniture> items, bool ajar) {
    if (prepared != ajar) prepare(ajar);
    if (doorEnds.empty()) return true;
    cells = base;
    for (const Furniture& item : items) mark(item.box, 0);

    // The top row and left column stay zero between trials.
    const auto stride = nx + 1;
    sum.resize(size_t(stride * (ny + 1)));
    for (int32_t y = 0; y < ny; ++y) {
        int32_t row = 0;
        for (int32_t x = 0; x < nx; ++x) {
            row += cells[size_t(y * nx + x)];
            sum[size_t((y + 1) * stride + x + 1)] = row + sum[size_t(y * stride + x + 1)];
        }
    }
    const int32_t half = Passage / 2 / Grid;
    auto walkable = [&](int32_t px, int32_t py) { // Lattice indices.
        if (px - half < 0 || py - half < 0 || px + half > nx || py + half > ny) return false;
        auto at = [&](int32_t x, int32_t y) { return sum[size_t(y * (nx + 1) + x)]; };
        const int32_t n = at(px + half, py + half) - at(px - half, py + half) - at(px + half, py - half) +
                          at(px - half, py - half);
        return n == 4 * half * half;
    };
    seen.assign(sum.size(), 0);
    open.clear();
    for (size_t i = 0; i < doorEnds.front(); ++i) {
        const auto [sx, sy] = points[i];
        if (walkable(sx, sy) && !seen[size_t(sy * stride + sx)]) {
            seen[size_t(sy * stride + sx)] = 1;
            open.emplace_back(sx, sy);
        }
    }
    if (open.empty()) return false;
    while (!open.empty()) {
        const auto [x, y] = open.back();
        open.pop_back();
        const std::pair<int32_t, int32_t> next[] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
        for (const auto& [a, b] : next) {
            if (a < 0 || b < 0 || a > nx || b > ny || seen[size_t(b * stride + a)] || !walkable(a, b)) continue;
            seen[size_t(b * stride + a)] = 1;
            open.push_back({a, b});
        }
    }
    auto visited = [&](int32_t a, int32_t b) {
        return a >= 0 && b >= 0 && a <= nx && b <= ny && seen[size_t(b * stride + a)];
    };
    for (size_t door = 1; door < doorEnds.size(); ++door) {
        bool in = false;
        for (size_t i = doorEnds[door - 1]; i < doorEnds[door] && !in; ++i)
            in = visited(points[i].first, points[i].second);
        if (!in) return false;
    }
    auto reached = [&](int32_t x, int32_t y) { return visited((x - area.x0) / Grid, (y - area.y0) / Grid); };
    // Each item is usable when a person can stand anywhere along the middle of its strip.
    for (const Furniture& item : items) {
        const Rect s = accessStrip(item);
        const bool across = item.facing == Side::Front || item.facing == Side::Back;
        const int32_t mid = across ? (s.y0 + s.y1) / 2 / Grid * Grid : (s.x0 + s.x1) / 2 / Grid * Grid;
        const int32_t lo = across ? s.x0 : s.y0, hi = across ? s.x1 : s.y1;
        bool ok = false;
        for (int32_t t = (lo + Grid - 1) / Grid * Grid; t <= hi && !ok; t += Grid) ok = across ? reached(t, mid) : reached(mid, t);
        if (!ok) return false;
    }
    return true;
}

} // namespace be::building
