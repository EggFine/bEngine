#include "Modules/Building/Space.hpp"

namespace be::building {

const char* name(Part p) {
    static constexpr const char* names[Parts] = {"bearing_wall", "partition", "slab",   "roof",    "parapet",
                                                  "door",         "opening",   "shutter", "window", "stair",
                                                  "railing",      "balcony_slab", "column",   "beam"};
    return int(p) < Parts ? names[int(p)] : "?";
}

namespace {

inline constexpr int32_t BeamDepth = 500, ColumnSize = 400;
inline constexpr int32_t BrickWallHalf = 120, SlabThickness = 120, DoorHeight = 2100, OpeningHeight = 2400, ParapetHeight = 900,
                         RailingHeight = 1100, RailingThickness = 60;

// A piece of wall as a box: thickness across the centre line, and half a
// thickness past each end of horizontal pieces so corners close.
Rect wallBox(const Wall& w) {
    const int32_t h = w.thickness / 2;
    return w.vertical() ? Rect{w.x0 - h, w.y0, w.x0 + h, w.y1} : Rect{w.x0 - h, w.y0 - h, w.x1 + h, w.y0 + h};
}

// A stretch of a wall, such as a door's or window's span, across its thickness.
Rect span(const Wall& w, int32_t offset, int32_t width) {
    const int32_t h = w.thickness / 2;
    if (w.vertical()) return {w.x0 - h, w.y0 + offset, w.x0 + h, w.y0 + offset + width};
    return {w.x0 + offset, w.y0 - h, w.x0 + offset + width, w.y0 + h};
}

// The side of the wall where `room` lies.
Side towards(const Wall& w, int32_t room) {
    if (w.vertical()) return w.high == room ? Side::Right : Side::Left;
    return w.high == room ? Side::Back : Side::Front;
}

struct Sill {
    int32_t sill, height;
};
Sill sill(RoomType t) {
    switch (t) {
    case RoomType::Bath: return {1500, 600};
    case RoomType::Kitchen: return {1000, 1200};
    case RoomType::Stair: return {1500, 1200}; // At the half landing.
    default: return {900, 1500};
    }
}

} // namespace

std::vector<Component> components(const Building& b) {
    std::vector<Component> out;
    for (int32_t fi = 0; fi < int32_t(b.floors.size()); ++fi) {
        const Floor& f = b.floors[size_t(fi)];
        const int32_t floor = f.elevation, ceiling = f.elevation + f.height - SlabThickness;
        for (int32_t i = 0; i < int32_t(f.rooms.size()); ++i)
            out.push_back({Part::Slab, fi, i, f.rooms[size_t(i)].box, floor - SlabThickness, floor, Side::Front});
        for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
            const Wall& w = f.walls[size_t(i)];
            if (w.removed) continue;
            const Side out_ = w.low == Outside ? (w.vertical() ? Side::Left : Side::Front)
                                               : (w.vertical() ? Side::Right : Side::Back);
            if (w.open) {
                // A beam under the floor above, on a column at each end.
                out.push_back({Part::Beam, fi, i, wallBox(w), ceiling - BeamDepth, ceiling, out_});
                const Rect box = wallBox(w);
                const int32_t side = ColumnSize;
                for (const Rect c : {Rect{box.x0, box.y0, box.x0 + side, box.y0 + side}, Rect{box.x1 - side, box.y0, box.x1, box.y0 + side}})
                    out.push_back({Part::Column, fi, i, c, floor, ceiling - BeamDepth, out_});
                continue;
            }
            out.push_back({w.bearing ? Part::BearingWall : Part::Partition, fi, i, wallBox(w), floor, ceiling,
                           w.exterior() ? out_ : Side::Front});
        }
        for (int32_t i = 0; i < int32_t(f.doors.size()); ++i) {
            const Door& d = f.doors[size_t(i)];
            const Wall& w = f.walls[size_t(d.wall)];
            if (w.removed) continue;
            if (w.open) continue; // The arcade's open front is no part of its own.
            const bool arcade = f.rooms[size_t(d.to >= 0 ? d.to : d.from)].type == RoomType::Arcade;
            const Part part = d.leaf ? Part::Door : (w.exterior() && !arcade ? Part::Shutter : Part::Opening);
            const int32_t top = floor + (d.leaf ? DoorHeight : part == Part::Shutter ? ceiling - floor - 300 : OpeningHeight);
            out.push_back({part, fi, i, span(w, d.offset, d.width), floor, top, d.to >= 0 ? towards(w, d.to) : Side::Front});
        }
        for (int32_t i = 0; i < int32_t(f.windows.size()); ++i) {
            const Window& win = f.windows[size_t(i)];
            const Wall& w = f.walls[size_t(win.wall)];
            const int32_t room = w.low == Outside ? w.high : w.low;
            const Sill s = sill(f.rooms[size_t(room)].type);
            const Side outward = w.low == Outside ? (w.vertical() ? Side::Left : Side::Front)
                                                  : (w.vertical() ? Side::Right : Side::Back);
            out.push_back({Part::Window, fi, i, span(w, win.offset, win.width), floor + s.sill, floor + s.sill + s.height,
                           outward});
        }
        for (int32_t i = 0; i < int32_t(f.balconies.size()); ++i) {
            const Balcony& c = f.balconies[size_t(i)];
            out.push_back({Part::BalconySlab, fi, i, c.box, floor - SlabThickness, floor, Side::Front});
            // Railings on the three free edges; the fourth is the facade.
            const Rect& r = c.box;
            const Rect edges[] = {{r.x0, r.y0, r.x1, r.y0 + RailingThickness}, {r.x0, r.y1 - RailingThickness, r.x1, r.y1},
                                  {r.x0, r.y0, r.x0 + RailingThickness, r.y1}, {r.x1 - RailingThickness, r.y0, r.x1, r.y1}};
            const Side sides[] = {Side::Front, Side::Back, Side::Left, Side::Right};
            const Rect& fp = b.footprint;
            const bool facade[] = {r.y0 == fp.y1, r.y1 == fp.y0, r.x0 == fp.x1, r.x1 == fp.x0};
            for (int k = 0; k < 4; ++k)
                if (!facade[k]) out.push_back({Part::Railing, fi, i, edges[k], floor, floor + RailingHeight, sides[k]});
        }
    }
    // Stairs: one part per flight, rising over the lower floor's stair room,
    // with a railing down the middle of the well.
    for (int32_t i = 0; i < int32_t(b.flights.size()); ++i) {
        const Flight& s = b.flights[size_t(i)];
        const Floor& f = b.floors[size_t(s.floor)];
        const Rect r = f.rooms[size_t(s.lower)].box;
        const int32_t top = f.elevation + f.height;
        const bool alongY = r.depth() >= r.width();
        out.push_back({Part::Stair, s.floor, i, grow(r, -BrickWallHalf), f.elevation, top, alongY ? Side::Back : Side::Right});
        const Rect well = alongY ? Rect{(r.x0 + r.x1) / 2 - RailingThickness / 2, r.y0 + BrickWallHalf,
                                        (r.x0 + r.x1) / 2 + RailingThickness / 2, r.y1 - BrickWallHalf}
                                 : Rect{r.x0 + BrickWallHalf, (r.y0 + r.y1) / 2 - RailingThickness / 2,
                                        r.x1 - BrickWallHalf, (r.y0 + r.y1) / 2 + RailingThickness / 2};
        out.push_back({Part::Railing, s.floor, i, well, f.elevation, top + RailingHeight, Side::Front});
    }
    // The roof over the top floor's rooms, and a parapet on its outside walls.
    if (!b.floors.empty()) {
        const Floor& f = b.floors.back();
        const int32_t fi = int32_t(b.floors.size()) - 1, roof = f.elevation + f.height;
        for (int32_t i = 0; i < int32_t(f.rooms.size()); ++i)
            out.push_back({Part::Roof, fi, i, f.rooms[size_t(i)].box, roof - SlabThickness, roof, Side::Front});
        for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
            const Wall& w = f.walls[size_t(i)];
            if (w.exterior()) out.push_back({Part::Parapet, fi, i, wallBox(w), roof, roof + ParapetHeight, Side::Front});
        }
    }
    return out;
}

} // namespace be::building
