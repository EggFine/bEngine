#include "Modules/Building/Facade.hpp"
#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Stairs.hpp"

#include <algorithm>
#include <optional>

// The way onto the roof: every stair climbs one storey more and comes up in a
// small house of its own, with a door to the open.
namespace be::building {
namespace {

inline constexpr int32_t HeadHeight = 2700; // Room for a door and the beam over it.
inline constexpr int32_t Step = 1200, Jamb = 120; // Of roof before the door, and of wall beside it.

// Rooms and walls of the heads over the given stairs of the storey below.
Floor heads(const Building& b, const Floor& below, std::span<const int32_t> stairs, uint8_t streets) {
    Floor f;
    f.level = below.level + 1, f.elevation = below.elevation + below.height, f.height = HeadHeight;
    for (const int32_t s : stairs) f.rooms.push_back(below.rooms[size_t(s)]), f.outline.push_back(f.rooms.back().box);
    int32_t thick = BrickWall;
    for (const Wall& w : below.walls)
        if (std::ranges::find(stairs, w.low) != stairs.end() || std::ranges::find(stairs, w.high) != stairs.end()) thick = std::max(thick, w.thickness);
    buildWalls(f, thick, thick);
    for (Wall& w : f.walls) w.bearing = true;
    if (b.kind == Kind::SelfBuilt || b.kind == Kind::Shophouse) markPlotWalls(b, f, streets);
    return f;
}

struct Way {
    int32_t wall = -1, offset = 0;
    int64_t roof = 0; // What lies before it, to choose by.
};

// A door from where the flight arrives onto the most open part of the roof.
std::optional<Way> way(const Floor& f, int32_t room, const Staircase& s, std::span<const Rect> open) {
    std::optional<Way> best;
    // The stretch of the well's length people step off onto.
    const bool low = s.second ? !s.highEnd : s.highEnd;
    const int32_t from = s.alongY ? s.well.y0 : s.well.x0, to = s.alongY ? s.well.y1 : s.well.x1;
    const int32_t deep = s.second ? s.landing : s.length - s.turnAt();
    const int32_t near = low ? from : to - deep, far = low ? from + deep : to;
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (!w.exterior() || w.party || (w.low != room && w.high != room)) continue;
        const bool end = w.vertical() != s.alongY;
        const int32_t line = s.alongY ? w.y0 : w.x0, start = w.vertical() ? w.y0 : w.x0;
        if (end && (low ? line > from : line < to)) continue;
        int32_t a = Jamb + w.thickness / 2, z = w.length() - Jamb - w.thickness / 2;
        if (!end) a = std::max(a, near - start), z = std::min(z, far - start);
        const Side out = w.low == room ? (w.vertical() ? Side::Right : Side::Back) : (w.vertical() ? Side::Left : Side::Front);
        const auto before = [&](int32_t at, int32_t reach) -> Rect {
            const int32_t p = start + at, q = p + size::HomeDoor;
            switch (out) {
            case Side::Front: return {p, w.y0 - reach, q, w.y0};
            case Side::Back: return {p, w.y0, q, w.y0 + reach};
            case Side::Left: return {w.x0 - reach, p, w.x0, q};
            default: return {w.x0, p, w.x0 + reach, q};
            }
        };
        const int32_t middle = (a + z - size::HomeDoor) / 2 / Grid * Grid;
        for (int32_t at = (a + Grid - 1) / Grid * Grid; at + size::HomeDoor <= z; at += Grid) {
            if (!minus(before(at, Step + BrickWall), open).empty()) continue;
            int64_t roof = end ? 1'000'000 : 0; // Straight on rather than round the corner, and in the middle.
            for (const Rect& o : open) roof += intersect(o, before(at, 5000)).area();
            roof -= std::abs(at - middle);
            if (!best || roof > best->roof) best = Way{i, at, roof};
        }
    }
    return best;
}

} // namespace

void openRoof(Building& b, uint8_t streets) {
    if (b.empty()) return;
    const int32_t top = int32_t(b.floors.size()) - 1;
    std::vector<int32_t> stairs = b.roofStairs;
    if (stairs.empty())
        for (int32_t i = 0; i < int32_t(b.floors.back().rooms.size()); ++i)
            if (b.floors.back().rooms[size_t(i)].type == RoomType::Stair) stairs.push_back(i);
    // A head without room for a door leaves, and may make room for the others.
    while (!stairs.empty()) {
        Building trial = b;
        trial.floors.push_back(heads(b, b.floors.back(), stairs, streets));
        trial.attic = true;
        for (size_t k = 0; k < stairs.size(); ++k) trial.flights.push_back({top, stairs[k], int32_t(k)});
        const std::vector<Rect> open = roofs(trial, top);
        Floor& f = trial.floors.back();
        int32_t shut = -1;
        for (const Staircase& s : staircases(trial)) {
            if (s.floor != top) continue;
            const int32_t room = trial.flights[size_t(s.flight)].upper;
            const auto w = way(f, room, s, open);
            if (!w) {
                shut = room;
                break;
            }
            f.doors.push_back({w->wall, w->offset, size::HomeDoor, Outside, room});
        }
        if (shut >= 0) {
            stairs.erase(stairs.begin() + shut);
            continue;
        }
        for (size_t k = 0; k < stairs.size(); ++k)
            if (const int32_t h = f.rooms[k].household; h >= 0) trial.households[size_t(h)].rooms.push_back({top + 1, int32_t(k)});
        trial.roofStairs = stairs;
        b = std::move(trial);
        return;
    }
    b.roofStairs.clear();
}

} // namespace be::building
