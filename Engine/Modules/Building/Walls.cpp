#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>

namespace be::building {

Rect intersect(Rect a, Rect b) {
    Rect r{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
    return r.empty() ? Rect{} : r;
}

namespace {
// One room edge on a grid line: the span it covers and which side the room is on.
struct Edge {
    int32_t from, to, room;
    bool high; // The room lies on the high side of the line.
};

// Splits every line into pieces with one space on each side, so a wall piece
// never changes neighbour along its length.
void sweep(Floor& f, const std::map<int32_t, std::vector<Edge>>& lines, bool vertical, int32_t exterior,
           int32_t interior) {
    for (const auto& [at, edges] : lines) {
        std::vector<int32_t> cuts;
        for (const Edge& e : edges) cuts.insert(cuts.end(), {e.from, e.to});
        std::ranges::sort(cuts);
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        Wall open{};
        bool running = false;
        auto flush = [&] {
            if (running) f.walls.push_back(open);
            running = false;
        };
        for (size_t i = 0; i + 1 < cuts.size(); ++i) {
            const int32_t a = cuts[i], b = cuts[i + 1];
            int32_t low = Outside, high = Outside;
            for (const Edge& e : edges)
                if (e.from <= a && b <= e.to) (e.high ? high : low) = e.room;
            if (low == Outside && high == Outside) {
                flush();
                continue;
            }
            if (running && open.low == low && open.high == high && (vertical ? open.y1 : open.x1) == a) {
                (vertical ? open.y1 : open.x1) = b;
                continue;
            }
            flush();
            open = vertical ? Wall{at, a, at, b} : Wall{a, at, b, at};
            open.low = low;
            open.high = high;
            open.thickness = (low == Outside || high == Outside) ? exterior : interior;
            running = true;
        }
        flush();
    }
}
} // namespace

void buildWalls(Floor& f, int32_t exterior, int32_t interior) {
    std::map<int32_t, std::vector<Edge>> columns, rows;
    for (int32_t i = 0; i < int32_t(f.rooms.size()); ++i) {
        const Rect& r = f.rooms[size_t(i)].box;
        columns[r.x0].push_back({r.y0, r.y1, i, true});
        columns[r.x1].push_back({r.y0, r.y1, i, false});
        rows[r.y0].push_back({r.x0, r.x1, i, true});
        rows[r.y1].push_back({r.x0, r.x1, i, false});
    }
    f.walls.clear();
    sweep(f, columns, true, exterior, interior);
    sweep(f, rows, false, exterior, interior);
}

int32_t findWall(const Floor& f, int32_t a, int32_t b, int32_t minLength) {
    int32_t best = -1;
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        const bool pair = (w.low == a && w.high == b) || (w.low == b && w.high == a);
        if (pair && w.length() >= minLength && (best < 0 || w.length() > f.walls[size_t(best)].length())) best = i;
    }
    return best;
}

int32_t facadeWall(const Floor& f, int32_t room, Side side, Rect fp) {
    int32_t best = -1;
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (!f.facade(w) || (w.low != room && w.high != room)) continue;
        const bool on = side == Side::Front ? !w.vertical() && w.y0 == fp.y0
                        : side == Side::Back ? !w.vertical() && w.y0 == fp.y1
                        : side == Side::Left ? w.vertical() && w.x0 == fp.x0
                                             : w.vertical() && w.x0 == fp.x1;
        if (on && (best < 0 || w.length() > f.walls[size_t(best)].length())) best = i;
    }
    return best;
}

int32_t addDoor(Floor& f, int32_t from, int32_t to, int32_t width, bool leaf, DoorAt at) {
    return addDoorOn(f, findWall(f, from, to, width + 4 * Grid), from, to, width, leaf, at);
}

std::vector<std::pair<int32_t, int32_t>> between(const Floor& f, int32_t wall, int32_t margin, int32_t reach) {
    const Wall& w = f.walls[size_t(wall)];
    const Rect line = w.vertical() ? Rect{w.x0 - reach, w.y0, w.x0 + reach, w.y1} : Rect{w.x0, w.y0 - reach, w.x1, w.y0 + reach};
    std::vector<std::pair<int32_t, int32_t>> taken;
    for (const Rect& c : f.columns)
        if (const Rect r = intersect(c, line); !r.empty())
            taken.push_back(w.vertical() ? std::pair{r.y0 - w.y0, r.y1 - w.y0} : std::pair{r.x0 - w.x0, r.x1 - w.x0});
    std::ranges::sort(taken);
    std::vector<std::pair<int32_t, int32_t>> out;
    int32_t at = 0;
    taken.push_back({w.length(), w.length()});
    for (const auto& [a, b] : taken) {
        if (a - at > 2 * margin) out.push_back({at + margin, a - margin});
        at = std::max(at, b);
    }
    return out;
}

int32_t addDoorOn(Floor& f, int32_t w, int32_t from, int32_t to, int32_t width, bool leaf, DoorAt at) {
    const int32_t margin = 2 * Grid;
    if (w < 0 || f.walls[size_t(w)].length() < width + 2 * margin) return -1;
    const int32_t length = f.walls[size_t(w)].length();
    int32_t offset = margin;
    if (at == DoorAt::Middle) offset = (length - width) / 2 / Grid * Grid;
    if (at == DoorAt::End) offset = length - width - margin;
    if (!f.columns.empty()) {
        // The place between columns nearest to the one wanted, with room to step through.
        int32_t best = -1;
        for (const auto& [a, b] : between(f, w, margin, 900)) {
            if (b - a < width) continue;
            const int32_t here = std::clamp(offset, a, b - width);
            if (best < 0 || std::abs(here - offset) < std::abs(best - offset)) best = here;
        }
        if (best < 0) return -1;
        offset = best;
    }
    f.doors.push_back({w, offset, width, from, to, leaf});
    return int32_t(f.doors.size()) - 1;
}

int32_t addArch(Floor& f, int32_t a, int32_t b, int32_t most) {
    const int32_t wall = findWall(f, a, b, 1100);
    if (wall < 0) return -1;
    int32_t width = std::min(most, f.walls[size_t(wall)].length() - 4 * Grid);
    if (!f.columns.empty()) {
        int32_t widest = 0;
        for (const auto& [from, to] : between(f, wall, 2 * Grid, 900)) widest = std::max(widest, (to - from) / Grid * Grid);
        width = std::min(width, widest);
        if (width < 900) return -1;
    }
    return addDoorOn(f, wall, a, b, width, false, DoorAt::Middle);
}

int32_t addBalcony(Floor& f, int32_t room, Side side, const Building& b, int32_t depth) {
    const int32_t wall = facadeWall(f, room, side, b.footprint);
    if (wall < 0 || f.walls[size_t(wall)].length() < size::BalconyDoor + 1400) return -1;
    const Wall& w = f.walls[size_t(wall)];
    Rect box;
    switch (side) {
    case Side::Front: box = {w.x0, w.y0 - depth, w.x1, w.y0}; break;
    case Side::Back: box = {w.x0, w.y0, w.x1, w.y0 + depth}; break;
    case Side::Left: box = {w.x0 - depth, w.y0, w.x0, w.y1}; break;
    case Side::Right: box = {w.x0, w.y0, w.x0 + depth, w.y1}; break;
    }
    if (intersect(box, b.plot) != box) return -1;
    // The door slides, at whichever end of the wall keeps clear of the room's
    // other doors; the rest takes a window.
    for (DoorAt at : {DoorAt::Start, DoorAt::End}) {
        const int32_t door = addDoorOn(f, wall, Outside, room, size::BalconyDoor, true, at);
        if (door < 0) return -1;
        f.doors.back().slides = true;
        bool clash = false;
        for (int32_t i = 0; i < door; ++i) {
            const Door& d = f.doors[size_t(i)];
            clash = clash || (d.leaf && (d.to == room || d.from == room) && !intersect(doorZone(f, d, room), doorZone(f, f.doors.back(), room)).empty());
        }
        if (!clash) {
            f.balconies.push_back({room, door, box});
            return int32_t(f.balconies.size()) - 1;
        }
        f.doors.pop_back();
    }
    return -1;
}

// The longest stretch of the wall that no door takes, keeping 300 mm from
// the wall's ends and 100 mm from each door.
std::pair<int32_t, int32_t> freeSpan(const Floor& f, int32_t wall) {
    std::vector<std::pair<int32_t, int32_t>> taken;
    for (const Door& d : f.doors)
        if (d.wall == wall) taken.push_back({d.offset - Grid, d.offset + d.width + Grid});
    std::ranges::sort(taken);
    std::pair<int32_t, int32_t> best{0, 0};
    int32_t at = 3 * Grid;
    const int32_t end = f.walls[size_t(wall)].length() - 3 * Grid;
    for (const auto& [a, c] : taken) {
        if (a - at > best.second - best.first) best = {at, a};
        at = std::max(at, c);
    }
    if (end - at > best.second - best.first) best = {at, end};
    return best;
}

int32_t addWindow(Floor& f, int32_t room, int32_t width) {
    int32_t best = -1;
    std::pair<int32_t, int32_t> span{};
    // Facades before gable ends: old walk-ups keep their end walls blind.
    const auto score = [&](int32_t i, std::pair<int32_t, int32_t> s) {
        return int64_t(s.second - s.first) + (f.walls[size_t(i)].vertical() ? 0 : 1'000'000);
    };
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (!f.facade(w) || w.party || (w.low != room && w.high != room)) continue;
        auto s = freeSpan(f, i);
        if (!f.columns.empty()) {
            const std::pair<int32_t, int32_t> free = s;
            s = {};
            for (const auto& [a, b] : between(f, i, Grid))
                if (const int32_t from = std::max(a, free.first), to = std::min(b, free.second); to - from > s.second - s.first) s = {from, to};
        }
        if (s.second - s.first < 6 * Grid) continue;
        if (best < 0 || score(i, s) > score(best, span)) best = i, span = s;
    }
    if (best < 0) return -1;
    const int32_t room_ = span.second - span.first;
    const int32_t fit = std::min(width, room_ / Grid * Grid);
    f.windows.push_back({best, span.first + (room_ - fit) / 2 / Grid * Grid, fit});
    return int32_t(f.windows.size()) - 1;
}

} // namespace be::building
