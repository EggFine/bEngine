#include "Modules/Building/Plan.hpp"

#include <algorithm>

// Generators lay buildings out with the street on the front edge. This turns
// a finished building in whole quarter turns onto the plot as it lies.
namespace be::building {
namespace {

struct Turn {
    Side front; // Where the canonical front edge lands.
    int32_t width, depth; // The plot's own size.
    // Canonical point to plot point.
    std::pair<int32_t, int32_t> point(int32_t x, int32_t y) const {
        switch (front) {
        case Side::Back: return {width - x, depth - y};
        case Side::Left: return {y, depth - x};
        case Side::Right: return {width - y, x};
        default: return {x, y};
        }
    }
    Rect rect(Rect r) const {
        const auto [ax, ay] = point(r.x0, r.y0);
        const auto [bx, by] = point(r.x1, r.y1);
        return {std::min(ax, bx), std::min(ay, by), std::max(ax, bx), std::max(ay, by)};
    }
    // A direction turns with the building.
    Side side(Side s) const {
        static constexpr int32_t dx[] = {0, 1, 0, -1}, dy[] = {-1, 0, 1, 0};
        const auto [ox, oy] = point(0, 0);
        const auto [px, py] = point(dx[int(s)], dy[int(s)]);
        for (int k = 0; k < 4; ++k)
            if (px - ox == dx[k] && py - oy == dy[k]) return Side(k);
        return s;
    }
};

} // namespace

// A canonical side c lies on plot side (front + c) mod 4: the turns are
// rotations, so the sides keep their order round the plot.
Plot canonical(const Plot& plot, Side front) {
    const bool quarter = front == Side::Left || front == Side::Right;
    Plot c{quarter ? plot.depth : plot.width, quarter ? plot.width : plot.depth, 0, 0};
    for (int s = 0; s < 4; ++s) {
        const uint8_t turned = bit(Side((s - int(front) + 4) % 4));
        if (plot.streets & bit(Side(s))) c.streets |= turned;
        if (plot.south == bit(Side(s))) c.south = turned;
    }
    return c;
}

void orient(Building& b, Side front, const Plot& plot) {
    b.front = front;
    if (front == Side::Front || b.empty()) return;
    const Turn t{front, plot.width, plot.depth};
    b.plot = {0, 0, plot.width, plot.depth};
    b.footprint = t.rect(b.footprint);
    for (Rect& s : b.shafts) s = t.rect(s);
    for (Floor& f : b.floors) {
        for (Rect& r : f.outline) r = t.rect(r);
        for (Room& r : f.rooms) r.box = t.rect(r.box);
        std::vector<char> flipped(f.walls.size(), 0);
        for (size_t i = 0; i < f.walls.size(); ++i) {
            Wall& w = f.walls[i];
            const bool vertical = w.vertical();
            // A probe just on the low side tells which side it lands on.
            const auto [mx, my] = t.point(w.x0 + (w.x1 - w.x0) / 2 - (vertical ? 1 : 0), w.y0 + (w.y1 - w.y0) / 2 - (vertical ? 0 : 1));
            auto [ax, ay] = t.point(w.x0, w.y0);
            auto [bx, by] = t.point(w.x1, w.y1);
            flipped[i] = ax > bx || ay > by;
            if (flipped[i]) std::swap(ax, bx), std::swap(ay, by);
            w.x0 = ax, w.y0 = ay, w.x1 = bx, w.y1 = by;
            const bool lowStays = w.vertical() ? mx < w.x0 : my < w.y0;
            if (!lowStays) std::swap(w.low, w.high);
        }
        // Offsets run from the wall's first end, which may now be its last.
        for (Door& d : f.doors)
            if (flipped[size_t(d.wall)]) d.offset = f.walls[size_t(d.wall)].length() - d.offset - d.width;
        for (Window& w : f.windows)
            if (flipped[size_t(w.wall)]) w.offset = f.walls[size_t(w.wall)].length() - w.offset - w.width;
        for (Furniture& i : f.furniture) i.box = t.rect(i.box), i.facing = t.side(i.facing);
        for (Balcony& c : f.balconies) c.box = t.rect(c.box);
        for (Rect& c : f.columns) c = t.rect(c);
    }
}

} // namespace be::building
