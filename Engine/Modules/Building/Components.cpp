#include "Modules/Building/Facade.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>

namespace be::building {

const char* name(Part p) {
    static constexpr const char* names[Parts] = {"bearing_wall", "partition", "slab",   "roof",    "parapet",
                                                  "door",         "opening",   "shutter", "window", "stair",
                                                  "railing",      "balcony_slab", "column",   "beam",      "fence",
                                                  "gate",         "paving",   "lift_door", "frame_column"};
    return int(p) < Parts ? names[int(p)] : "?";
}

namespace {

inline constexpr int32_t BeamDepth = 500, ColumnSize = 400;
inline constexpr int32_t BrickWallHalf = 120, RailingThickness = 60, FenceHeight = 2200,
                         PavingThickness = 60;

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

// The way out through a facade or garden wall.
Side outwards(const Floor& f, const Wall& w) {
    const bool low = w.low == Outside || (w.high != Outside && f.outdoors(w.low));
    return low ? (w.vertical() ? Side::Left : Side::Front) : (w.vertical() ? Side::Right : Side::Back);
}

struct Sill {
    int32_t sill, height;
};
Sill sill(RoomType t) {
    switch (t) {
    case RoomType::Bath: return {1600, 800};
    case RoomType::Kitchen: return {1000, size::KitchenWindow};
    case RoomType::Stair: return {2100, 1000}; // Over the half landing, which may stand a riser or two above the middle.
    default: return {900, size::Window};
    }
}

} // namespace

bool climbable(const Floor& f, const Window& w) {
    const Wall& k = f.walls[size_t(w.wall)];
    const int32_t room = k.low != Outside && !f.outdoors(k.low) ? k.low : k.high;
    const Sill s = w.height ? Sill{w.sill, w.height} : sill(f.rooms[size_t(room)].type);
    return w.width >= size::ClimbWidth && s.height >= size::ClimbHeight && s.sill <= size::ClimbSill;
}

std::vector<Component> components(const Building& b) {
    std::vector<Component> out;
    for (int32_t fi = 0; fi < int32_t(b.floors.size()); ++fi) {
        const Floor& f = b.floors[size_t(fi)];
        const int32_t floor = f.elevation, ceiling = f.elevation + f.height - SlabThickness;
        for (int32_t i = 0; i < int32_t(f.rooms.size()); ++i) {
            const Room& room = f.rooms[size_t(i)];
            if (openAir(room.type)) out.push_back({Part::Paving, fi, i, room.box, floor - PavingThickness, floor, Side::Front});
            // A lift shaft is open from its pit to the roof.
            else if (room.type != RoomType::Lift || fi == b.ground) out.push_back({Part::Slab, fi, i, room.box, floor - SlabThickness, floor, Side::Front});
        }
        for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
            const Wall& w = f.walls[size_t(i)];
            if (w.removed) continue;
            const Side out_ = outwards(f, w);
            if (w.fence) {
                out.push_back({Part::Fence, fi, i, wallBox(w), floor, floor + FenceHeight, out_});
                continue;
            }
            if (w.open && !w.bearing) continue; // Open ground between two yards.
            if (w.open) {
                // A beam under the floor above, on a column at each end.
                out.push_back({Part::Beam, fi, i, wallBox(w), ceiling - BeamDepth, ceiling, out_});
                if (!w.exterior()) continue; // A passage's beam rests on the walls beside it.
                const Rect box = wallBox(w);
                const int32_t side = ColumnSize;
                for (const Rect c : {Rect{box.x0, box.y0, box.x0 + side, box.y0 + side}, Rect{box.x1 - side, box.y0, box.x1, box.y0 + side}})
                    out.push_back({Part::Column, fi, i, c, floor, ceiling - BeamDepth, out_});
                continue;
            }
            out.push_back({w.bearing ? Part::BearingWall : Part::Partition, fi, i, wallBox(w), floor, ceiling,
                           f.facade(w) ? out_ : Side::Front});
        }
        for (int32_t i = 0; i < int32_t(f.doors.size()); ++i) {
            const Door& d = f.doors[size_t(i)];
            const Wall& w = f.walls[size_t(d.wall)];
            if (w.removed) continue;
            if (w.open) continue; // The arcade's open front is no part of its own.
            const bool arcade = f.rooms[size_t(d.to >= 0 ? d.to : d.from)].type == RoomType::Arcade;
            const bool shopfront = d.from >= 0 && f.rooms[size_t(d.from)].type == RoomType::Arcade;
            const bool lift = d.to >= 0 && f.rooms[size_t(d.to)].type == RoomType::Lift;
            const Part part = lift      ? Part::LiftDoor
                              : w.fence ? Part::Gate
                              : d.leaf ? Part::Door
                                       : (f.facade(w) ? !arcade : shopfront) ? Part::Shutter
                                                                             : Part::Opening;
            // Doors inside a home are lower than those that lead into it.
            const bool inside = d.from >= 0 && d.to >= 0 && f.rooms[size_t(d.from)].household >= 0 && f.rooms[size_t(d.from)].household == f.rooms[size_t(d.to)].household;
            const int32_t top = floor + (d.leaf || lift ? inside || lift ? size::RoomDoorHeight : size::HomeDoorHeight : part == Part::Shutter ? ceiling - floor - 300 : size::ArchHeight);
            out.push_back({part, fi, i, span(w, d.offset, d.width), floor, top, d.to >= 0 ? towards(w, d.to) : Side::Front});
        }
        for (int32_t i = 0; i < int32_t(f.windows.size()); ++i) {
            const Window& win = f.windows[size_t(i)];
            const Wall& w = f.walls[size_t(win.wall)];
            const int32_t room = f.outdoors(w.low) ? w.high : w.low;
            const Sill s = win.height ? Sill{win.sill, win.height} : sill(f.rooms[size_t(room)].type);
            // Some wall stays over the window even where it sits high, as beside a half landing.
            out.push_back({Part::Window, fi, i, span(w, win.offset, win.width), floor + s.sill, std::min(floor + s.sill + s.height, ceiling - 100),
                           outwards(f, w)});
        }
        for (int32_t i = 0; i < int32_t(f.columns.size()); ++i)
            out.push_back({Part::FrameColumn, fi, i, f.columns[size_t(i)], floor, ceiling, Side::Front});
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
        if (s.lift) continue;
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
    // Roofs over whatever no storey stands on, the top floor and any lower
    // wing, and a parapet along the outside walls round them.
    for (int32_t fi = 0; fi < int32_t(b.floors.size()); ++fi) {
        const Floor& f = b.floors[size_t(fi)];
        const std::vector<Rect> above = size_t(fi) + 1 < b.floors.size() ? b.floors[size_t(fi) + 1].outline : std::vector<Rect>{};
        const int32_t roof = f.elevation + f.height;
        for (int32_t i = 0; i < int32_t(f.rooms.size()); ++i)
            if (!openAir(f.rooms[size_t(i)].type))
                for (const Rect& r : minus(f.rooms[size_t(i)].box, above))
                    out.push_back({Part::Roof, fi, i, r, roof - SlabThickness, roof, Side::Front});
        for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
            const Wall& w = f.walls[size_t(i)];
            if (!f.facade(w)) continue;
            // The strip of floor just inside the wall tells which stretches the next storey stands on.
            const Side o = outwards(f, w);
            const Rect strip = w.vertical() ? Rect{o == Side::Left ? w.x0 : w.x0 - Grid, w.y0, o == Side::Left ? w.x0 + Grid : w.x0, w.y1}
                                            : Rect{w.x0, o == Side::Front ? w.y0 : w.y0 - Grid, w.x1, o == Side::Front ? w.y0 + Grid : w.y0};
            for (const Rect& r : minus(strip, above)) {
                Wall piece = w;
                (w.vertical() ? piece.y0 : piece.x0) = w.vertical() ? r.y0 : r.x0;
                (w.vertical() ? piece.y1 : piece.x1) = w.vertical() ? r.y1 : r.x1;
                out.push_back({Part::Parapet, fi, i, wallBox(piece), roof, roof + ParapetHeight, o});
            }
        }
    }
    return out;
}

} // namespace be::building
