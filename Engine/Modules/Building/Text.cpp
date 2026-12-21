#include "Modules/Building/Text.hpp"

#include <ostream>

namespace be::building {

const char* name(Kind k) { return k == Kind::WalkUp ? "walkup" : "selfbuilt"; }

void write(std::ostream& out, const Building& b) {
    const Rect& r = b.footprint;
    out << "building " << name(b.kind) << ' ' << r.x0 << ' ' << r.y0 << ' ' << r.x1 << ' ' << r.y1 << '\n';
    for (const Household& h : b.households) out << "household " << h.floor << ' ' << h.entrance << ' ' << h.seed << '\n';
    for (const Rect& s : b.shafts) out << "shaft " << s.x0 << ' ' << s.y0 << ' ' << s.x1 << ' ' << s.y1 << '\n';
    for (const Flight& s : b.flights) out << "flight " << s.floor << ' ' << s.lower << ' ' << s.upper << '\n';
    for (const Floor& f : b.floors) {
        out << "floor " << f.level << '\n';
        for (const Room& m : f.rooms)
            out << "room " << name(m.type) << ' ' << m.household << ' ' << m.box.x0 << ' ' << m.box.y0 << ' '
                << m.box.x1 << ' ' << m.box.y1 << '\n';
        for (const Wall& w : f.walls)
            out << "wall " << w.x0 << ' ' << w.y0 << ' ' << w.x1 << ' ' << w.y1 << ' ' << w.thickness << ' ' << w.low
                << ' ' << w.high << ' ' << int(w.bearing) << '\n';
        for (const Door& d : f.doors)
            out << "door " << d.wall << ' ' << d.offset << ' ' << d.width << ' ' << d.from << ' ' << d.to << ' '
                << int(d.leaf) << '\n';
        for (const Window& w : f.windows) out << "window " << w.wall << ' ' << w.offset << ' ' << w.width << '\n';
        for (const Furniture& i : f.furniture)
            out << "item " << name(i.type) << ' ' << i.room << ' ' << i.box.x0 << ' ' << i.box.y0 << ' ' << i.box.x1
                << ' ' << i.box.y1 << ' ' << int(i.facing) << '\n';
    }
}

} // namespace be::building
