#include "Modules/Building/Text.hpp"

#include "Core/Deterministic.hpp"
#include "Modules/Building/Exterior.hpp"

#include <iterator>
#include <ostream>

namespace be::building {

const char* name(Kind k) {
    static constexpr const char* names[] = {"walkup", "selfbuilt", "shophouse", "tower", "office"};
    return size_t(k) < std::size(names) ? names[size_t(k)] : "?";
}

const char* name(Cladding c) {
    static constexpr const char* names[] = {"painted", "tiled", "piers", "strips", "bronze", "teal"};
    return size_t(c) < std::size(names) ? names[size_t(c)] : "?";
}

void write(std::ostream& out, const Building& b) {
    const Rect& r = b.footprint;
    out << "building " << name(b.kind) << ' ' << name(b.cladding) << ' ' << r.x0 << ' ' << r.y0 << ' ' << r.x1 << ' ' << r.y1 << '\n';
    for (const Household& h : b.households)
        out << "household " << h.floor << ' ' << h.entrance << ' ' << h.seed << ' ' << name(h.occupants.archetype) << ' '
            << h.occupants.members << ' ' << h.renovations << '\n';
    for (const Rect& s : b.shafts) out << "shaft " << s.x0 << ' ' << s.y0 << ' ' << s.x1 << ' ' << s.y1 << '\n';
    for (const Flight& s : b.flights) out << "flight " << s.floor << ' ' << s.lower << ' ' << s.upper << ' ' << int(s.lift) << '\n';
    for (const Floor& f : b.floors) {
        out << "floor " << f.level << ' ' << f.elevation << ' ' << f.height << '\n';
        for (const Rect& o : f.outline)
            out << "outline " << o.x0 << ' ' << o.y0 << ' ' << o.x1 << ' ' << o.y1 << '\n';
        for (const Room& m : f.rooms)
            out << "room " << name(m.type) << ' ' << m.household << ' ' << m.box.x0 << ' ' << m.box.y0 << ' '
                << m.box.x1 << ' ' << m.box.y1 << '\n';
        for (const Wall& w : f.walls)
            out << "wall " << w.x0 << ' ' << w.y0 << ' ' << w.x1 << ' ' << w.y1 << ' ' << w.thickness << ' ' << w.low
                << ' ' << w.high << ' ' << int(w.bearing) << ' ' << int(w.removed) << ' ' << int(w.open) << ' ' << int(w.party) << ' ' << int(w.fence) << '\n';
        for (const Door& d : f.doors)
            out << "door " << d.wall << ' ' << d.offset << ' ' << d.width << ' ' << d.from << ' ' << d.to << ' '
                << int(d.leaf) << ' ' << int(d.slides) << '\n';
        for (const Window& w : f.windows) out << "window " << w.wall << ' ' << w.offset << ' ' << w.width << ' ' << int(w.pane) << '\n';
        for (const Rect& c : f.columns) out << "column " << c.x0 << ' ' << c.y0 << ' ' << c.x1 << ' ' << c.y1 << '\n';
        for (const Balcony& c : f.balconies)
            out << "balcony " << c.room << ' ' << c.door << ' ' << c.box.x0 << ' ' << c.box.y0 << ' ' << c.box.x1 << ' '
                << c.box.y1 << '\n';
        for (const Furniture& i : f.furniture)
            out << "item " << name(i.type) << ' ' << i.room << ' ' << i.box.x0 << ' ' << i.box.y0 << ' ' << i.box.x1
                << ' ' << i.box.y1 << ' ' << int(i.facing) << '\n';
    }
    for (const Fitting& x : exterior(b))
        out << "fitting " << name(x.type) << ' ' << int(x.style) << ' ' << int(x.host) << ' ' << x.floor << ' ' << x.source << ' ' << x.household << ' '
            << x.box.x0 << ' ' << x.box.y0 << ' ' << x.box.x1 << ' ' << x.box.y1 << ' ' << x.bottom << ' ' << x.top << ' ' << int(x.facing) << '\n';
}

uint64_t digest(const Building& b) {
    uint64_t h = det::hash(GeneratorVersion);
    auto add = [&](int64_t v) { h = det::hash(h ^ uint64_t(v)); };
    auto rect = [&](const Rect& r) {
        for (int32_t v : {r.x0, r.y0, r.x1, r.y1}) add(v);
    };
    add(int64_t(b.kind)), add(int64_t(b.cladding));
    rect(b.footprint);
    for (const Household& x : b.households) {
        for (int64_t v : {int64_t(x.floor), int64_t(x.entrance), int64_t(x.seed), int64_t(x.renovations)}) add(v);
        for (int64_t v : {int64_t(x.occupants.archetype), int64_t(x.occupants.members), int64_t(x.occupants.seed)}) add(v);
    }
    for (const Flight& s : b.flights) add(s.floor), add(s.lower), add(s.upper), add(s.lift);
    for (int32_t e : b.entrances) add(e);
    for (const Rect& s : b.shafts) rect(s);
    for (const Floor& f : b.floors) {
        add(f.level), add(f.elevation), add(f.height);
        for (const Rect& r : f.outline) rect(r);
        for (const Room& m : f.rooms) add(int64_t(m.type)), add(m.household), rect(m.box);
        for (const Wall& w : f.walls)
            for (int64_t v : {w.x0, w.y0, w.x1, w.y1, w.thickness, w.low, w.high, int32_t(w.bearing), int32_t(w.removed),
                               int32_t(w.open), int32_t(w.party), int32_t(w.fence)})
                add(v);
        for (const Door& d : f.doors)
            for (int64_t v : {d.wall, d.offset, d.width, d.from, d.to, int32_t(d.leaf), int32_t(d.slides)}) add(v);
        for (const Window& w : f.windows) add(w.wall), add(w.offset), add(w.width), add(w.sill), add(w.height), add(int64_t(w.pane));
        for (const Rect& c : f.columns) rect(c);
        for (const Furniture& i : f.furniture) add(int64_t(i.type)), add(i.room), rect(i.box), add(int64_t(i.facing));
        for (const Balcony& c : f.balconies) add(c.room), add(c.door), rect(c.box);
    }
    for (const Fitting& x : exterior(b)) {
        for (int64_t v : {int64_t(x.type), int64_t(x.style), int64_t(x.host), int64_t(x.floor), int64_t(x.source), int64_t(x.household)}) add(v);
        rect(x.box), add(x.bottom), add(x.top), add(int64_t(x.facing));
    }
    return h;
}

} // namespace be::building
