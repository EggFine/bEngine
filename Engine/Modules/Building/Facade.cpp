#include "Modules/Building/Facade.hpp"

#include <algorithm>
#include <array>

namespace be::building {
namespace {

// Room a window needs before it for light and for its casements, and a door
// for people to come out of.
inline constexpr int32_t WindowClear = 700, DoorClear = 1200;

// Moves one side of a box outwards.
Rect stretched(Rect r, Side out, int32_t by) {
    switch (out) {
    case Side::Front: r.y0 -= by; break;
    case Side::Back: r.y1 += by; break;
    case Side::Left: r.x0 -= by; break;
    case Side::Right: r.x1 += by; break;
    }
    return r;
}

// How far a box reaches past an edge of the plot.
int32_t past(const Rect& r, const Rect& plot, Side edge) {
    switch (edge) {
    case Side::Front: return plot.y0 - r.y0;
    case Side::Back: return r.y1 - plot.y1;
    case Side::Left: return plot.x0 - r.x0;
    default: return r.x1 - plot.x1;
    }
}

// Light things that may hang over a street.
bool light(Fixture x) {
    return x == Fixture::Grille || x == Fixture::Canopy || x == Fixture::Awning || x == Fixture::AirConditioner || x == Fixture::DryingRack ||
           x == Fixture::Downpipe || x == Fixture::Signboard || x == Fixture::Band || x == Fixture::Crest;
}

// Whether a porch stands before that window of the hall it leads into.
bool looksInto(const Floor& f, const Fitting& porch, int32_t window) {
    const Door& d = f.doors[size_t(porch.source)];
    const Wall& w = f.walls[size_t(f.windows[size_t(window)].wall)];
    const int32_t room = d.to == Outside ? d.from : d.to;
    return w.low == room || w.high == room;
}

// Which way is out through a facade.
Side outwards(const Floor& f, const Wall& w) {
    const bool low = f.outdoors(w.low);
    return low ? (w.vertical() ? Side::Left : Side::Front) : (w.vertical() ? Side::Right : Side::Back);
}

// Where people walk under the sky or under an arcade.
bool passable(const Floor& f, int32_t room) { return f.outdoors(room) || f.rooms[size_t(room)].type == RoomType::Arcade; }

Face face(const Floor& f, int32_t floor, int32_t wall, Side out) {
    const Wall& w = f.walls[size_t(wall)];
    const bool low = out == Side::Front || out == Side::Left; // Out is towards the low side.
    Face k;
    k.floor = floor, k.wall = wall, k.out = out;
    k.room = low ? w.high : w.low;
    k.at = (w.vertical() ? w.x0 : w.y0) + (low ? -w.thickness / 2 : w.thickness / 2);
    k.from = w.vertical() ? w.y0 : w.x0, k.to = w.vertical() ? w.y1 : w.x1;
    return k;
}

} // namespace

Rect Face::box(int32_t a, int32_t b, int32_t near, int32_t far) const {
    switch (out) {
    case Side::Front: return {a, at - far, b, at - near};
    case Side::Back: return {a, at + near, b, at + far};
    case Side::Left: return {at - far, a, at - near, b};
    default: return {at + near, a, at + far, b};
    }
}

std::vector<Face> faces(const Building& b, int32_t floor) {
    const Floor& f = b.floors[size_t(floor)];
    std::vector<Face> out;
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (!f.facade(w) || w.party || w.fence || w.open || w.removed) continue;
        out.push_back(face(f, floor, i, outwards(f, w)));
    }
    return out;
}

Face shopfront(const Building& b, const Component& c) {
    const Floor& f = b.floors[size_t(c.floor)];
    return face(f, c.floor, f.doors[size_t(c.source)].wall, Side((int(c.facing) + 2) % 4)); // The shutter faces into the shop.
}

Side facing(const Building& b, const Balcony& c) {
    const Rect& r = c.box;
    const Rect& h = b.footprint;
    return r.y1 == h.y0 ? Side::Front : r.y0 == h.y1 ? Side::Back : r.x1 == h.x0 ? Side::Left : Side::Right;
}

Rect outside(const Building& b, const Balcony& c, const Floor& f) {
    const int32_t half = f.walls[size_t(f.doors[size_t(c.door)].wall)].thickness / 2;
    return stretched(c.box, Side((int(facing(b, c)) + 2) % 4), -half);
}

Keeps keeps(const Building& b, std::span<const Component> parts) {
    Keeps out(b.floors.size());
    for (const Component& c : parts) {
        const Floor& f = b.floors[size_t(c.floor)];
        const int32_t ceiling = f.elevation + f.height - SlabThickness;
        auto& list = out[size_t(c.floor)];
        const auto wall = [&](int32_t i) -> const Wall& { return f.walls[size_t(i)]; };
        switch (c.part) {
        case Part::BearingWall:
        case Part::Partition:
            if (f.facade(wall(c.source)) || passable(f, wall(c.source).low) != passable(f, wall(c.source).high)) list.push_back({{c.box, c.bottom, c.top + SlabThickness}, Host::Wall, -1});
            break;
        case Part::Fence:
        case Part::Beam:
        case Part::Column: list.push_back({{c.box, c.bottom, c.top}, Host::Wall, -1}); break;
        case Part::Roof: list.push_back({{c.box, c.bottom, c.top}, Host::Roof, -1}); break;
        case Part::Parapet: list.push_back({{c.box, c.bottom, c.top}, Host::Wall, -1, true}); break;
        case Part::Window: list.push_back({{stretched(c.box, c.facing, WindowClear), c.bottom, c.top}, Host::Window, c.source}); break;
        case Part::Door:
        case Part::Gate:
        case Part::Shutter: {
            const Wall& w = wall(f.doors[size_t(c.source)].wall);
            if (!passable(f, w.low) && !passable(f, w.high)) break;
            Rect r = c.box;
            // Both sides of a gate, the outer side of a door.
            for (const Side s : w.vertical() ? std::array{Side::Left, Side::Right} : std::array{Side::Front, Side::Back})
                if (passable(f, s == Side::Left || s == Side::Front ? w.low : w.high)) r = stretched(r, s, DoorClear);
            list.push_back({{r, c.bottom, c.top}, Host::Door, c.source});
            break;
        }
        case Part::BalconySlab: {
            const Balcony& k = f.balconies[size_t(c.source)];
            list.push_back({{outside(b, k, f), c.bottom, ceiling}, Host::Balcony, c.source});
            break;
        }
        default: break;
        }
    }
    return out;
}

std::vector<Rect> minus(Rect r, std::span<const Rect> cover) {
    std::vector<Rect> left{r};
    for (const Rect& c : cover) {
        std::vector<Rect> next;
        for (const Rect& a : left) {
            const Rect in = intersect(a, c);
            if (in.empty()) {
                next.push_back(a);
                continue;
            }
            for (const Rect& part : {Rect{a.x0, a.y0, a.x1, in.y0}, Rect{a.x0, in.y1, a.x1, a.y1}, Rect{a.x0, in.y0, in.x0, in.y1},
                                     Rect{in.x1, in.y0, a.x1, in.y1}})
                if (!part.empty()) next.push_back(part);
        }
        left = std::move(next);
    }
    return left;
}

std::vector<Rect> roofs(const Building& b, int32_t floor) {
    const Floor& f = b.floors[size_t(floor)];
    const bool last = size_t(floor) + 1 == b.floors.size();
    std::vector<Rect> out;
    for (const Room& r : f.rooms) {
        if (openAir(r.type)) continue;
        const auto left = last ? std::vector{r.box} : minus(r.box, b.floors[size_t(floor) + 1].outline);
        out.insert(out.end(), left.begin(), left.end());
    }
    return out;
}

const char* trouble(const Building& b, const Keeps& keeps, const Fitting& x) {
    if (x.floor < 0 || x.floor >= int32_t(b.floors.size()) || x.box.empty() || x.top <= x.bottom) return "is nothing";
    const Floor& f = b.floors[size_t(x.floor)];
    if (inset(x.type)) return nullptr;
    const int32_t above = x.bottom - b.floors[size_t(b.ground)].elevation;
    for (const Side s : {Side::Front, Side::Right, Side::Back, Side::Left}) {
        const bool street = (b.request.plot.streets & bit(s)) && light(x.type);
        const int32_t reach = !street || above < OverStreet ? 0 : above < WellOverStreet ? StreetReach : WideStreetReach;
        if (past(x.box, b.plot, s) > reach) return "stands out of the plot";
    }
    const Solid mine{x.box, x.bottom, x.top};
    for (int32_t k = std::max(0, x.floor - 1); k <= std::min(int32_t(b.floors.size()) - 1, x.floor + 1); ++k)
        for (const Keep& o : keeps[size_t(k)]) {
            if (!clash(mine, o.space)) continue;
            if (k == x.floor && o.source >= 0 && o.host == x.host && o.source == x.source) continue;
            // On a balcony everything of that balcony is its own.
            if (k == x.floor && x.host == Host::Balcony && o.source >= 0 &&
                (o.host == Host::Window || o.host == Host::Door) && !intersect(o.space.box, outside(b, f.balconies[size_t(x.source)], f)).empty())
                continue;
            if (k == x.floor && x.type == Fixture::Porch && o.host == Host::Window && o.source >= 0 && looksInto(f, x, o.source)) continue;
            // The parapet ends against the one and disappears in the other.
            if (o.parapet && (x.type == Fixture::StairHead || x.type == Fixture::Crest)) continue;
            return o.host == Host::Window ? "blocks a window" : o.host == Host::Door ? "blocks a door"
                   : o.host == Host::Balcony ? "runs into a balcony" : "runs into a wall";
        }
    // Along the ground people walk round the house, and over its steps.
    if (x.floor == b.ground && x.top > f.elevation && x.host != Host::Roof && x.bottom < f.elevation + Headroom && std::min(x.box.width(), x.box.depth()) > 160) {
        const Rect way = stretched(x.box, x.facing, Footway);
        if (intersect(way, b.plot) != way) return "narrows the way round the house";
        const Solid walk{way, f.elevation, f.elevation + Headroom};
        for (const Keep& o : keeps[size_t(x.floor)])
            if (o.source < 0 && clash(walk, o.space)) return "narrows the way round the house";
    }
    return nullptr;
}

Fitter::Fitter(const Building& b) : building(b), windows_(b.floors.size()), byFloor_(b.floors.size()) {
    const std::vector<Component> parts = components(b);
    keeps_ = keeps(b, parts);
    for (const Component& c : parts)
        if (c.part == Part::Window) windows_[size_t(c.floor)].push_back(c);
        else if (c.part == Part::Shutter) shutters_.push_back(c);
    for (int32_t k = 0; k < int32_t(b.floors.size()); ++k) faces_.push_back(faces(b, k));
}

bool Fitter::fits(const Fitting& x) const {
    if (trouble(building, keeps_, x)) return false;
    if (inset(x.type)) return true;
    const Solid mine{x.box, x.bottom, x.top};
    for (int32_t k = std::max(0, x.floor - 1); k <= std::min(int32_t(byFloor_.size()) - 1, x.floor + 1); ++k)
        for (const int32_t i : byFloor_[size_t(k)]) {
            const Fitting& o = placed[size_t(i)];
            if (!inset(o.type) && clash(mine, {o.box, o.bottom, o.top})) return false;
        }
    return true;
}

bool Fitter::put(const Fitting& x) {
    if (!fits(x)) return false;
    byFloor_[size_t(x.floor)].push_back(int32_t(placed.size()));
    placed.push_back(x);
    return true;
}

void Fitter::withdraw(std::span<const int32_t> which) {
    for (size_t k = which.size(); k-- > 0;) placed.erase(placed.begin() + which[k]);
    for (auto& list : byFloor_) list.clear();
    for (size_t i = 0; i < placed.size(); ++i) byFloor_[size_t(placed[i].floor)].push_back(int32_t(i));
}

} // namespace be::building
