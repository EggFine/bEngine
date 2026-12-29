#include "Modules/BuildingKit/Pieces.hpp"

#include "Modules/Building/Space.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace be::building::kit {
namespace {

inline constexpr float HalfPi = 1.5707963f;
// How far away each kind of piece is worth drawing, in metres.
inline constexpr float ShellReach = 600, FacadeReach = 260, PipeReach = 160, InsideReach = 110, SmallReach = 60;

glm::vec3 local(int32_t x, int32_t y, int32_t height) { return {metres(x), metres(height), -metres(y)}; }

// Quarter turns about +Y: 0 leaves +X along the plan's x, 1 points it along y.
glm::vec2 quarter(int32_t q) {
    static constexpr glm::vec2 turns[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    return turns[q & 3];
}
// The quarter turn that points +Z out of a side, and the one that points +X out of it.
int32_t facingZ(Side s) {
    static constexpr int32_t turns[] = {0, 1, 2, 3}; // Front is -y, which is +Z.
    return turns[int(s)];
}
int32_t alongX(Side s) {
    static constexpr int32_t turns[] = {3, 0, 1, 2};
    return turns[int(s)];
}

Surface lining(const Floor& f, int32_t space) {
    if (space < 0) return Surface::Facade;
    switch (f.rooms[size_t(space)].type) {
    case RoomType::Kitchen:
    case RoomType::Restroom:
    case RoomType::Bath: return Surface::Tile;
    case RoomType::Lift: return Surface::Concrete;
    case RoomType::Lobby:
    case RoomType::Stair: return Surface::StairWall;
    case RoomType::Courtyard:
    case RoomType::Yard:
    case RoomType::Arcade: return Surface::Facade;
    default: return Surface::Plaster;
    }
}
Surface flooring(RoomType t) {
    switch (t) {
    case RoomType::Kitchen:
    case RoomType::Restroom:
    case RoomType::Bath: return Surface::FloorWet;
    case RoomType::Stair:
    case RoomType::Lobby:
    case RoomType::Lift:
    case RoomType::Courtyard:
    case RoomType::Yard:
    case RoomType::Arcade: return Surface::FloorStair;
    default: return Surface::FloorMain;
    }
}

// The walls that meet at one end of a wall.
struct Corner {
    int32_t low = 0, high = 0, on = 0; // Thickness of the walls to its low side, to its high side and straight on; zero for none.
    int32_t against = 0; // Of a house's wall that a garden wall ends at.
    // Where the face on one side ends short of the corner, or runs past it.
    int32_t stop(bool highSide) const {
        const int32_t mine = highSide ? high : low, other = highSide ? low : high;
        if (against) return against / 2;
        if (mine) return mine / 2;
        if (on) return 0;
        return -other / 2;
    }
    bool open(int32_t thickness) const { return (!low && !high && !on) || (on && on < thickness); }
};

struct Assembler {
    Library& library;
    const Building& building;
    const std::vector<Component> table;
    const std::vector<Fitting>& fittings;
    const std::vector<StairPlan> flights;
    const int32_t raised;
    const Options options;
    std::vector<Instance> out;
    int32_t floor = 0, component = -1, fitting = -1; // Of the piece being made.
    Role role = Role::Both;
    bool well = false;
    float shuts = 0; // Its swing, for a door leaf.
    std::vector<Hole> rows{}; // By storey: the sill and head of the windows most of its front is made of.

    void put(uint32_t shape, glm::vec3 position, glm::vec2 turn, float reach) {
        out.push_back({shape, floor, component, position, turn, reach, fitting, role, well, shuts});
    }

    // Only these three fixture types are queried by host. Keep the first
    // match in a caller-supplied list, without reordering any instances.
    struct Mounts {
        std::vector<const Fitting*> windows, doors, balconies;
    };
    std::vector<Mounts> mounts{};
    void indexFittings() {
        mounts.resize(building.floors.size());
        for (const auto& x : fittings) {
            if (size_t(x.floor) >= mounts.size()) continue;
            auto& m = mounts[size_t(x.floor)];
            const auto& f = building.floors[size_t(x.floor)];
            auto bind = [&](auto& slots, size_t count) {
                if (size_t(x.source) >= count) return;
                if (slots.empty()) slots.resize(count);
                if (!slots[size_t(x.source)]) slots[size_t(x.source)] = &x;
            };
            if (x.type == Fixture::Sash) bind(m.windows, f.windows.size());
            if (x.type == Fixture::Shutter) bind(m.doors, f.doors.size());
            if (x.type == Fixture::Apron) bind(m.balconies, f.balconies.size());
        }
    }
    const Fitting* on(Fixture type, int32_t storey, int32_t source) const {
        const auto& m = mounts[size_t(storey)];
        const auto& slots = type == Fixture::Sash ? m.windows : type == Fixture::Shutter ? m.doors : m.balconies;
        return size_t(source) < slots.size() ? slots[size_t(source)] : nullptr;
    }

    // The flight that leaves a stairwell, or reaches it.
    const StairPlan* from(int32_t storey, int32_t room) const {
        for (const StairPlan& p : flights)
            if (p.floor == storey && building.flights[size_t(p.flight)].lower == room) return &p;
        return nullptr;
    }
    const StairPlan* into(int32_t storey, int32_t room) const {
        for (const StairPlan& p : flights)
            if (p.floor + 1 == storey && building.flights[size_t(p.flight)].upper == room) return &p;
        return nullptr;
    }
    // How far below the storey's floor the ground of a stairwell lies.
    int32_t sunken(int32_t storey, int32_t room) const {
        const StairPlan* p = room >= 0 ? from(storey, room) : nullptr;
        return p ? p->sunken : 0;
    }

    // Whether a neighbour may build up to this edge of the plot. Walls stand
    // on it with half their thickness past it, so two houses would stand in
    // each other there: each shows and fills only the half on its own side.
    bool shared(Side s) const { return s != building.front && !(building.request.plot.streets & bit(s)); }
    bool onLine(bool vertical, int32_t at) const {
        const Rect& p = building.plot;
        return vertical ? (at == p.x0 && shared(Side::Left)) || (at == p.x1 && shared(Side::Right))
                        : (at == p.y0 && shared(Side::Front)) || (at == p.y1 && shared(Side::Back));
    }
    Rect within(Rect r) const {
        const Rect& p = building.plot;
        if (shared(Side::Left)) r.x0 = std::max(r.x0, p.x0);
        if (shared(Side::Right)) r.x1 = std::min(r.x1, p.x1);
        if (shared(Side::Front)) r.y0 = std::max(r.y0, p.y0);
        if (shared(Side::Back)) r.y1 = std::min(r.y1, p.y1);
        return r;
    }
    void keepWithin(const Wall& w, WallSpec& s) const {
        const int32_t at = w.vertical() ? w.x0 : w.y0;
        if (onLine(w.vertical(), at)) {
            const bool highSide = at != (w.vertical() ? building.plot.x0 : building.plot.y0); // Where the neighbour is.
            s.faces[w.vertical() == highSide ? 0 : 1].inset = w.thickness / 2;
        }
        if (onLine(!w.vertical(), w.vertical() ? w.y0 : w.x0)) {
            for (WallSpec::Face& face : s.faces) face.start = std::max(face.start, 0);
            s.copingStart = std::min(s.copingStart, 0);
        }
        if (onLine(!w.vertical(), w.vertical() ? w.y1 : w.x1)) {
            for (WallSpec::Face& face : s.faces) face.end = std::max(face.end, 0);
            s.copingEnd = std::min(s.copingEnd, 0);
        }
    }

    Corner corner(const Floor& f, int32_t self, bool end) const {
        const Wall& w = f.walls[size_t(self)];
        const int32_t x = end ? w.x1 : w.x0, y = end ? w.y1 : w.y0;
        Corner c;
        for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
            const Wall& o = f.walls[size_t(i)];
            if (i == self || o.removed || o.open) continue;
            const bool first = o.x0 == x && o.y0 == y, last = o.x1 == x && o.y1 == y;
            if (!first && !last) continue;
            // A garden wall is lower than a house, whose own walls close its corners.
            if (o.fence && !w.fence) continue;
            if (w.fence && !o.fence && o.vertical() != w.vertical()) c.against = std::max(c.against, o.thickness);
            // One that starts here reaches up the axis, one that ends here comes from below.
            if (o.vertical() == w.vertical()) c.on = o.thickness;
            else (first ? c.high : c.low) = o.thickness;
        }
        return c;
    }

    // The faces, ends and place of a wall piece. A wall along x is seen from
    // the front, its low side, along +Z; one along y from its high side.
    WallSpec shell(const Floor& f, int32_t i) const {
        const Wall& w = f.walls[size_t(i)];
        const Corner a = corner(f, i, false), b = corner(f, i, true);
        WallSpec s;
        s.length = w.length();
        s.thickness = w.thickness;
        for (int k = 0; k < 2; ++k) {
            const bool high = w.vertical() == (k == 0);
            WallSpec::Face& face = s.faces[size_t(k)];
            face.start = a.stop(high);
            face.end = b.stop(high);
            face.surface = face.low = lining(f, high ? w.high : w.low);
        }
        s.capStart = a.open(w.thickness);
        s.capEnd = b.open(w.thickness);
        s.stepStart = a.on > 0;
        s.stepEnd = b.on > 0;
        return s;
    }
    void stand(const Wall& w, WallSpec s, int32_t height, float reach) {
        keepWithin(w, s);
        const Placed p = wall(library, s);
        put(p.shape, local((w.x0 + w.x1) / 2, (w.y0 + w.y1) / 2, height), quarter((w.vertical() ? 1 : 0) + (p.flipped ? 2 : 0)), reach);
    }

    void wallPiece(const Floor& f, const Component& c, const std::vector<Hole>& holes) {
        const Wall& w = f.walls[size_t(c.source)];
        WallSpec s = shell(f, c.source);
        s.height = c.top - c.bottom;
        s.holes = holes;
        for (int k = 0; k < 2; ++k) {
            const bool high = w.vertical() == (k == 0);
            const int32_t space = high ? w.high : w.low;
            WallSpec::Face& face = s.faces[size_t(k)];
            if (space == Outside) {
                // The facade covers the slab's edge, and the plinth down to the street.
                face.base = -(floor == 0 ? raised + options.footing : SlabThickness);
                if (floor == 0) face.band = 0, face.low = Surface::Plinth;
                // Either all of it is glass, or a strip along the windows.
                const Hole& row = rows[size_t(floor)];
                if (curtain(building.cladding) && row.width) {
                    face.glassFrom = floor == 0 ? 0 : -SlabThickness, face.glassTo = s.height;
                    s.shade = building.cladding == Cladding::Bronze ? 2 : 3, s.railLow = row.bottom, s.railHigh = row.top;
                    // The same posts from the street to the roof, wherever the walls inside end.
                    const Rect& all = building.footprint;
                    const int32_t across = w.vertical() ? all.depth() : all.width(), start = w.vertical() ? w.y0 - all.y0 : w.x0 - all.x0;
                    const int32_t first = across % PostPitch / 2 / Grid * Grid;
                    s.post = ((first - start) % PostPitch + PostPitch) % PostPitch;
                } else if (building.cladding == Cladding::Strips && floor > building.ground && row.width) {
                    face.glassFrom = row.bottom, face.glassTo = row.top, s.shade = 1;
                }
            } else if (f.rooms[size_t(space)].type == RoomType::Stair) {
                // No slab hides the wall between storeys in a stairwell.
                face.base = floor == 0 ? -sunken(floor, space) : -SlabThickness;
            } else if (f.rooms[size_t(space)].type == RoomType::Lift) {
                face.base = floor == building.ground ? 0 : -SlabThickness;
            }
        }
        if (options.shell) {
            if (s.faces[0].surface != Surface::Facade && s.faces[1].surface != Surface::Facade) return;
            s.facadeOnly = true;
        } else role = Role::Alone;
        stand(w, s, f.elevation, f.facade(w) || w.exterior() ? ShellReach : InsideReach);
    }

    // A garden wall, down to the street outside and to the paving within.
    void fence(const Floor& f, const Component& c, const std::vector<Hole>& holes) {
        const Wall& w = f.walls[size_t(c.source)];
        WallSpec s = shell(f, c.source);
        s.height = c.top - c.bottom - CopingHeight;
        s.holes = holes;
        // Gates reach up to the coping.
        for (Hole& h : s.holes) h.top = std::min(h.top, s.height - 20);
        for (int k = 0; k < 2; ++k) {
            const bool high = w.vertical() == (k == 0);
            WallSpec::Face& face = s.faces[size_t(k)];
            face.surface = face.low = Surface::Facade;
            if ((high ? w.high : w.low) == Outside) face.base = -(raised + options.footing), face.band = 0, face.low = Surface::Plinth;
        }
        s.coping = true;
        stand(w, s, f.elevation, ShellReach);
    }

    void parapet(const Floor& f, const Component& c) {
        const Wall& w = f.walls[size_t(c.source)];
        WallSpec s = shell(f, c.source);
        s.height = c.top - c.bottom - CopingHeight;
        for (int k = 0; k < 2; ++k) {
            const bool high = w.vertical() == (k == 0);
            s.faces[size_t(k)].base = f.outdoors(high ? w.high : w.low) ? -SlabThickness : 0;
            s.faces[size_t(k)].surface = s.faces[size_t(k)].low = Surface::Facade;
        }
        // Only the walls round the roof carry it, so its corners are theirs.
        const auto turnsAt = [&](bool end) {
            const int32_t x = end ? w.x1 : w.x0, y = end ? w.y1 : w.y0;
            Corner k;
            for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
                const Wall& o = f.walls[size_t(i)];
                if (i == c.source || !f.facade(o)) continue;
                const bool first = o.x0 == x && o.y0 == y, last = o.x1 == x && o.y1 == y;
                if (!first && !last) continue;
                if (o.vertical() == w.vertical()) k.on = o.thickness;
                else (first ? k.high : k.low) = o.thickness;
            }
            return k;
        };
        const Corner a = turnsAt(false), b = turnsAt(true);
        for (int k = 0; k < 2; ++k) {
            const bool high = w.vertical() == (k == 0);
            s.faces[size_t(k)].start = a.stop(high);
            s.faces[size_t(k)].end = b.stop(high);
        }
        s.capStart = a.open(w.thickness);
        s.capEnd = b.open(w.thickness);
        s.coping = true;
        // Copings along x take the corners, those along y stop against them.
        const int32_t over = w.thickness / 2 + 30;
        s.copingStart = a.on ? 0 : w.vertical() ? -over : over;
        s.copingEnd = b.on ? 0 : w.vertical() ? -over : over;
        stand(w, s, c.bottom, ShellReach);
    }

    void slabPiece(const Rect& r, int32_t top, const SlabSpec& spec, float reach) {
        put(slab(library, spec), local((r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, top), {1, 0}, reach);
    }

    bool overArcade(const Rect& r) const {
        if (floor != 1) return false;
        return std::ranges::any_of(building.floors[0].rooms,
                                   [&](const Room& o) { return o.type == RoomType::Arcade && !intersect(o.box, r).empty(); });
    }
    void floorPiece(const Floor& f, const Component& c) {
        const Room& room = f.rooms[size_t(c.source)];
        // From the street only arcades and yards show their floor, and arcades the one above.
        if (room.type != RoomType::Arcade && !openAir(room.type) && !overArcade(c.box)) {
            if (options.shell) return;
            role = Role::Alone;
        }
        if (room.type == RoomType::Stair) {
            well = true;
            const StairPlan* below = into(floor, c.source);
            const StairPlan* p = below ? below : from(floor, c.source);
            if (p) {
                put(landing(library, *p, below != nullptr), p->at(0, below ? metres(p->storey) : 0.f, 0), p->turn, InsideReach);
                // The rest of the room is a passage, at either end of the well.
                const Rect w{p->well.x0 - HalfWall, p->well.y0 - HalfWall, p->well.x1 + HalfWall, p->well.y1 + HalfWall};
                const Rect ends[] = {p->alongY ? Rect{c.box.x0, c.box.y0, c.box.x1, w.y0} : Rect{c.box.x0, c.box.y0, w.x0, c.box.y1},
                                     p->alongY ? Rect{c.box.x0, w.y1, c.box.x1, c.box.y1} : Rect{w.x1, c.box.y0, c.box.x1, c.box.y1}};
                for (const Rect& r : ends)
                    if (!r.empty()) slabPiece(r, c.top, {r.width(), r.depth(), Surface::FloorStair, Surface::Ceiling, floor == 0, 0}, InsideReach);
                return;
            }
        }
        const bool open = room.type == RoomType::Arcade || openAir(room.type);
        slabPiece(c.box, c.top, {c.box.width(), c.box.depth(), flooring(room.type), Surface::Ceiling, floor == 0,
                                 open && floor == 0 ? raised + options.footing : 0}, ShellReach);
    }

    // Whether a door or a gate leads from a building's inside to the open. The
    // others show nothing from the street, and garden gates stand open.
    bool leadsOut(const Floor& f, const Door& d) const {
        const Wall& w = f.walls[size_t(d.wall)];
        return openTo(f, w.low) != openTo(f, w.high) && !w.fence;
    }
    static bool openTo(const Floor& f, int32_t room) { return f.outdoors(room) || f.rooms[size_t(room)].type == RoomType::Arcade; }

    void doorPiece(const Floor& f, const Component& c) {
        const Door& d = f.doors[size_t(c.source)];
        const Wall& w = f.walls[size_t(d.wall)];
        const bool outside = d.from == Outside || d.to == Outside;
        const int32_t inner = d.to >= 0 ? d.to : d.from;
        const bool shared = d.from >= 0 && f.rooms[size_t(d.from)].household < 0 && f.rooms[size_t(d.to)].household >= 0;
        const bool balcony = std::ranges::any_of(f.balconies, [&](const Balcony& k) { return k.door == c.source; });
        const bool glazed = balcony || (building.framed && d.width >= 1500 && (outside || shared));
        const Leaf kind = glazed ? Leaf::Glazed : outside || shared ? Leaf::Steel : Leaf::Wood;
        const int32_t drop = outside ? sunken(floor, inner) : 0;
        const int32_t height = c.top - c.bottom, bottom = c.bottom - drop;
        const Surface surface = kind == Leaf::Wood ? Surface::DoorWood : kind == Leaf::Steel ? Surface::DoorSteel : Surface::WindowFrame;
        const int32_t x = (c.box.x0 + c.box.x1) / 2, y = (c.box.y0 + c.box.y1) / 2;
        const float reach = outside || f.facade(w) ? FacadeReach : SmallReach;
        // From the street a door that leads outside shows its frame and what
        // stands before the wall. It is dark behind.
        const bool street = leadsOut(f, d);
        const bool low = openTo(f, w.low);
        const Side outer = low ? (w.vertical() ? Side::Left : Side::Front) : (w.vertical() ? Side::Right : Side::Back);
        if (options.shell) {
            if (!street) return;
            role = Role::Filled;
            put(panel(library, d.width, height, Surface::Pane, w.thickness), local(x, y, bottom), quarter(facingZ(outer)), ShellReach);
        }
        role = street ? Role::Both : Role::Alone;
        put(doorway(library, d.width, height, w.thickness, surface), local(x, y, bottom), quarter(w.vertical() ? 1 : 0), reach);
        if (d.slides) {
            // Its panes slide together at the end nearer the wall's own.
            const glm::vec2 turn = quarter(facingZ(outer));
            const bool along = glm::dot(rotate(turn, {1, 0, 0}), w.vertical() ? glm::vec3(0, 0, -1) : glm::vec3(1, 0, 0)) > 0;
            role = Role::Filled;
            put(slider(library, d.width, height, w.thickness, along == (d.offset <= w.length() - d.offset - d.width), options.shell), local(x, y, bottom), turn, reach);
            return;
        }
        // It swings to its facing side. A street door under a half landing has
        // no room inside, so it opens outwards.
        Side swing = c.facing;
        if (drop) swing = Side((int(swing) + 2) % 4);
        // Leaves stand open. A single one hangs from the jamb nearer the end
        // of the wall, so it stands beside the wall there.
        const bool two = d.width >= size::DoubleDoor;
        const int32_t clear = d.width - 2 * Lining, wide = two ? clear / 2 : clear;
        bool nearStart = d.offset <= w.length() - d.offset - d.width;
        // In a stairwell it hangs from the jamb away from the steps, or it
        // would stand across the end of a run.
        const int32_t room = swing == Side::Right || swing == Side::Back ? w.high : w.low;
        const StairPlan *up = room < 0 ? nullptr : from(floor, room), *stairs = room < 0 || up ? up : into(floor, room);
        if (stairs && w.vertical() == stairs->alongY) nearStart = stairs->highEnd == (!up && !stairs->second); // A straight one arrives at its far end.
        if (!two && !stairs && room >= 0) nearStart = hungFromStart(f, c.source, room);
        if (options.shell && !openTo(f, room)) return;
        role = Role::Alone;
        for (const bool start : {true, false}) {
            if (!two && start != nearStart) continue;
            const int32_t at = d.offset + (start ? Lining : d.width - Lining);
            // The hinge is at the face of the wall it swings from.
            const int32_t half = w.thickness / 2;
            const int32_t sx = swing == Side::Right ? half : swing == Side::Left ? -half : 0;
            const int32_t sy = swing == Side::Back ? half : swing == Side::Front ? -half : 0;
            const int32_t px = w.x0 + (w.vertical() ? 0 : at) + sx, py = w.y0 + (w.vertical() ? at : 0) + sy;
            // Its thickness lies towards the opening: on the side of +Z once
            // turned, or of -Z.
            const glm::vec2 turn = quarter(alongX(swing));
            const glm::vec3 z = rotate(turn, {0, 0, 1});
            const glm::vec3 into = (start ? 1.f : -1.f) * (w.vertical() ? glm::vec3(0, 0, -1) : glm::vec3(1, 0, 0));
            shuts = glm::dot(rotate(turned(turn, {0, 1}), {1, 0, 0}), into) > 0 ? HalfPi : -HalfPi;
            put(leaf(library, wide, height - Lining, kind, glm::dot(z, into) > 0), local(px, py, bottom), turn, reach);
        }
        shuts = 0;
    }

    void windowPiece(const Floor& f, const Component& c) {
        const Window& v = f.windows[size_t(c.source)];
        const Fitting* x = on(Fixture::Sash, c.floor, c.source);
        fitting = x ? int32_t(x - fittings.data()) : -1;
        role = Role::Filled;
        const int32_t height = c.top - c.bottom, wall = f.walls[size_t(v.wall)].thickness;
        const uint8_t make = x ? x->make : uint8_t(0), worn = x ? x->wear : uint8_t(wear::Plain);
        const glm::vec3 at = local((c.box.x0 + c.box.x1) / 2, (c.box.y0 + c.box.y1) / 2, c.bottom);
        const glm::vec2 turn = quarter(facingZ(c.facing));
        put(sash(library, x ? x->style : uint8_t(style::Sliding), v.pane, make, worn, v.width, height, wall, options.shell), at, turn, ShellReach);
        role = Role::Both;
        if (worn == wear::Burnt && !(make & wear::InTheWay)) put(soot(library, make, v.width, height, wall), at, turn, ShellReach);
        if (worn == wear::Sheeted) put(sheet(library, make, v.width, wall), at, turn, ShellReach);
        role = Role::Alone;
        if (worn == wear::Drawn && !options.shell) put(curtain(library, make, v.width, height, wall), at, turn, FacadeReach);
        fitting = -1;
    }

    // Whether a neighbour's line is close by on the right of something on the
    // wall, as seen from the street, where an outdoor unit has its pipes.
    bool tight(const Fitting& x) const {
        constexpr int32_t room = 350;
        const Rect& p = building.plot;
        switch (x.facing) {
        case Side::Front: return shared(Side::Right) && x.box.x1 + room > p.x1;
        case Side::Back: return shared(Side::Left) && x.box.x0 - room < p.x0;
        case Side::Right: return shared(Side::Back) && x.box.y1 + room > p.y1;
        default: return shared(Side::Front) && x.box.y0 - room < p.y0;
        }
    }

    // What hangs outside and stands on the roof, but for the sashes.
    void hang(const Fitting& x) {
        const bool along = x.facing == Side::Front || x.facing == Side::Back;
        const int32_t width = along ? x.box.width() : x.box.depth(), depth = along ? x.box.depth() : x.box.width(), height = x.top - x.bottom;
        // The middle of the box, or of its edge at the wall.
        glm::ivec2 at{(x.box.x0 + x.box.x1) / 2, (x.box.y0 + x.box.y1) / 2};
        if (x.host != Host::Roof) {
            if (x.facing == Side::Front) at.y = x.box.y1;
            if (x.facing == Side::Back) at.y = x.box.y0;
            if (x.facing == Side::Left) at.x = x.box.x1;
            if (x.facing == Side::Right) at.x = x.box.x0;
        }
        const auto stand = [&](uint32_t shape, float reach, int32_t lower = 0) {
            put(shape, local(at.x, at.y, x.bottom - lower), quarter(facingZ(x.facing)), reach);
        };
        role = x.type == Fixture::Enclosure || x.type == Fixture::Apron ? Role::Filled : Role::Both;
        switch (x.type) {
        case Fixture::Grille:
            stand(x.wear == wear::Planks ? planks(library, x.make, width, height) : grille(library, x.style, width, height, depth), ShellReach);
            break;
        case Fixture::Enclosure: stand(enclosure(library, x.style, width, depth, height, options.shell), ShellReach); break;
        case Fixture::Apron: stand(apron(library, x.style, width, depth, height, options.shell), ShellReach); break;
        case Fixture::Canopy: stand(canopy(library, width, depth), ShellReach); break;
        case Fixture::Band: stand(canopy(library, width, depth), ShellReach); break;
        case Fixture::Crest: stand(crest(library, x.style, width, height, depth), ShellReach); break;
        case Fixture::Awning: stand(awning(library, x.style, x.make, x.wear, width, depth, height), ShellReach); break;
        case Fixture::AirConditioner:
            stand(x.style == style::Bracket ? hung(library, x.make, x.wear, width, height, depth, tight(x)) : unit(library, width, height, depth), FacadeReach);
            break;
        case Fixture::Wreck: stand(wreck(library, x.make, x.wear, width, depth, height), FacadeReach, x.source < 0 ? raised : 0); break;
        case Fixture::DryingRack: stand(rack(library, width, depth, height), InsideReach); break;
        case Fixture::Downpipe: {
            // The lowest length runs on down to the street. The box begins where the pipe does.
            const int32_t lower = x.floor == building.ground ? raised : 0;
            const glm::ivec2 wall = at;
            if (x.facing == Side::Front) at.y = wall.y + PipeGap;
            if (x.facing == Side::Back) at.y = wall.y - PipeGap;
            if (x.facing == Side::Left) at.x = wall.x + PipeGap;
            if (x.facing == Side::Right) at.x = wall.x - PipeGap;
            stand(pipe(library, width, height + lower), PipeReach, lower);
            break;
        }
        case Fixture::Signboard: stand(sign(library, x.style, width, height, depth), ShellReach); break;
        case Fixture::StairHead: stand(head(library, x.style, width, depth, height), ShellReach); break;
        case Fixture::WaterTank: stand(tank(library, x.style, width, depth, height), ShellReach); break;
        case Fixture::CoolingTower: stand(coolingTower(library, width, depth, height), ShellReach); break;
        case Fixture::SolarHeater: stand(heater(library, x.make, x.wear, width, depth, height), ShellReach); break;
        case Fixture::Pier: {
            const int32_t lower = x.floor == building.ground ? raised + options.footing : 0;
            stand(pier(library, width, depth, height + lower), ShellReach, lower);
            break;
        }
        case Fixture::Steps: stand(steps(library, width, depth, height, options.footing), ShellReach, -height); break;
        case Fixture::Porch: stand(porch(library, x.style, width, depth, height), ShellReach); break;
        default: break;
        }
    }

    void balconySlab(const Component& c) {
        // From the face of the wall, not its middle.
        Rect r = c.box;
        const Rect& fp = building.footprint;
        const int32_t half = 120;
        if (r.y0 == fp.y1) r.y0 += half;
        if (r.y1 == fp.y0) r.y1 -= half;
        if (r.x0 == fp.x1) r.x0 += half;
        if (r.x1 == fp.x0) r.x1 -= half;
        slabPiece(r, c.top, {r.width(), r.depth(), Surface::Concrete, Surface::Concrete, false, SlabThickness, on(Fixture::Apron, c.floor, c.source) != nullptr}, ShellReach);
    }
    void balconyRail(const Component& c) {
        Rect r = c.box;
        const Rect& fp = building.footprint;
        const int32_t half = 120;
        if (r.y0 == fp.y1) r.y0 += half;
        if (r.y1 == fp.y0) r.y1 -= half;
        if (r.x0 == fp.x1) r.x0 += half;
        if (r.x1 == fp.x0) r.x1 -= half;
        const bool alongY = r.depth() > r.width();
        const int32_t length = alongY ? r.depth() : r.width(), height = c.top - c.bottom;
        role = Role::Alone;
        put(options.shell ? rails(library, length, height) : railing(library, length, height), local((r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, c.bottom),
            quarter(alongY ? 1 : 0), FacadeReach);
    }

    void run() {
        indexFittings();
        // The openings of every wall, from the table's own doors and windows.
        std::map<std::pair<int32_t, int32_t>, std::vector<Hole>> holes;
        rows.resize(building.floors.size());
        for (size_t i = 0; i < table.size(); ++i) {
            const Component& c = table[i];
            const Floor& f = building.floors[size_t(c.floor)];
            if (c.part == Part::Window) {
                const Window& v = f.windows[size_t(c.source)];
                const Hole hole{v.offset, v.width, c.bottom - f.elevation, c.top - f.elevation, true, curtain(building.cladding)};
                holes[{c.floor, v.wall}].push_back(hole);
                if (hole.width > rows[size_t(c.floor)].width) rows[size_t(c.floor)] = hole;
            } else if (c.part == Part::Door || c.part == Part::Gate || c.part == Part::LiftDoor || c.part == Part::Opening || c.part == Part::Shutter) {
                const Door& d = f.doors[size_t(c.source)];
                const int32_t drop = d.from == Outside || d.to == Outside ? sunken(c.floor, d.to >= 0 ? d.to : d.from) : 0;
                const bool closed = options.shell && (c.part == Part::Shutter || ((c.part == Part::Door || c.part == Part::Gate) && leadsOut(f, d)));
                holes[{c.floor, d.wall}].push_back({d.offset, d.width, c.bottom - f.elevation - drop, c.top - f.elevation - drop, closed});
            }
        }
        for (auto& [where, list] : holes) std::ranges::sort(list, {}, &Hole::offset);

        for (size_t i = 0; i < table.size(); ++i) {
            const Component& c = table[i];
            if (c.floor < options.firstFloor || c.floor > options.lastFloor) continue;
            const Floor& f = building.floors[size_t(c.floor)];
            floor = c.floor;
            component = int32_t(i);
            role = Role::Both, well = false;
            const int32_t x = (c.box.x0 + c.box.x1) / 2, y = (c.box.y0 + c.box.y1) / 2;
            switch (c.part) {
            case Part::BearingWall:
            case Part::Partition: {
                const auto it = holes.find({c.floor, c.source});
                wallPiece(f, c, it == holes.end() ? std::vector<Hole>{} : it->second);
                break;
            }
            case Part::Fence: {
                const auto it = holes.find({c.floor, c.source});
                fence(f, c, it == holes.end() ? std::vector<Hole>{} : it->second);
                break;
            }
            case Part::Paving:
            case Part::Slab: floorPiece(f, c); break;
            case Part::Roof:
                slabPiece(c.box, c.top, {c.box.width(), c.box.depth(), Surface::Roof, Surface::Ceiling}, ShellReach);
                break;
            case Part::Parapet: parapet(f, c); break;
            case Part::Gate:
            case Part::Door: doorPiece(f, c); break;
            case Part::Opening: break; // Only a hole in its wall.
            case Part::LiftDoor: {
                // Shut, a leaf towards the lobby and one towards the shaft.
                if (options.shell) break;
                role = Role::Alone;
                const Door& d = f.doors[size_t(c.source)];
                for (const int32_t turned : {0, 2})
                    put(panel(library, d.width, c.top - c.bottom, Surface::DoorSteel), local(x, y, c.bottom),
                        quarter((f.walls[size_t(d.wall)].vertical() ? 1 : 0) + turned), SmallReach);
                break;
            }
            case Part::Shutter: {
                const Fitting* s = on(Fixture::Shutter, c.floor, c.source);
                const int32_t width = std::max(c.box.width(), c.box.depth()), wall = std::min(c.box.width(), c.box.depth()), turn = facingZ(c.facing) + 2;
                role = Role::Filled;
                put(shutter(library, s ? s->style : uint8_t(style::Up), width, c.top - c.bottom, wall, options.shell), local(x, y, c.bottom), quarter(turn), ShellReach);
                if (options.shell) break;
                role = Role::Alone;
                put(housing(library, width, c.top - c.bottom, wall), local(x, y, c.bottom), quarter(turn), InsideReach);
                break;
            }
            case Part::Window: windowPiece(f, c); break;
            case Part::Stair: {
                if (options.shell) break;
                role = Role::Alone, well = true;
                const StairPlan& p = *std::ranges::find(flights, c.source, &StairPlan::flight);
                put(flight(library, p), p.origin, p.turn, InsideReach);
                break;
            }
            case Part::Railing:
                // A flight's railing is part of its shape.
                if (c.source < int32_t(f.balconies.size()) && c.top - c.bottom < f.height && !on(Fixture::Apron, c.floor, c.source)) balconyRail(c);
                break;
            case Part::BalconySlab: balconySlab(c); break;
            case Part::Column:
            case Part::Beam: {
                const Rect r = within(c.box);
                put(block(library, r.width(), c.top - c.bottom, r.depth(), Surface::Facade), local((r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, c.bottom), {1, 0}, ShellReach);
                break;
            }
            case Part::FrameColumn:
                // Its faces lie just inside those of the walls it stands in.
                if (options.shell) break;
                role = Role::Alone;
                put(block(library, c.box.width() - 20, c.top - c.bottom, c.box.depth() - 20, Surface::Plaster), local(x, y, c.bottom), {1, 0}, InsideReach);
                break;
            default: break;
            }
        }
        component = -1;
        role = Role::Both, well = false;
        for (size_t i = 0; i < fittings.size(); ++i) {
            const Fitting& x = fittings[i];
            if (x.type == Fixture::Sash || x.type == Fixture::Shutter || x.floor < options.firstFloor || x.floor > options.lastFloor) continue;
            floor = x.floor;
            fitting = int32_t(i);
            hang(x);
        }
        fitting = -1;
        // Pipe shafts run through every storey. The table does not list them.
        if (options.shell) return;
        role = Role::Alone;
        for (floor = std::max(0, options.firstFloor); floor < int32_t(building.floors.size()) && floor <= options.lastFloor; ++floor) {
            const Floor& f = building.floors[size_t(floor)];
            for (const Rect& s : building.shafts)
                put(block(library, s.width(), f.height - SlabThickness, s.depth(), Surface::Tile),
                    local((s.x0 + s.x1) / 2, (s.y0 + s.y1) / 2, f.elevation), {1, 0}, InsideReach);
            hangings(library, building, floor, out);
        }
    }
};

} // namespace

std::vector<Instance> assemble(Library& library, const Building& building, const Options& options) {
    if (building.empty()) return {};
    const auto generated = options.fittings ? std::vector<Fitting>{} : exterior(building);
    const auto& fittings = options.fittings ? *options.fittings : generated;
    Assembler a{library, building, components(building), fittings, stairs(building), plinth(building), options, {}};
    a.run();
    return std::move(a.out);
}

} // namespace be::building::kit
