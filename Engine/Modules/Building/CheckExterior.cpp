#include "Modules/Building/Facade.hpp"
#include "Modules/Building/Space.hpp"
#include "Modules/Building/Validate.hpp"

#include <algorithm>
#include <format>
#include <string_view>

namespace be::building {
namespace {

// The reach of a bracket: how far from its carrier a fitting may begin.
inline constexpr int32_t Reach = 40;

bool meets(const Rect& a, const Rect& b) { return !intersect(grow(a, Reach), b).empty(); }

// Whether a fitting touches what carries it.
bool held(const Building& b, const Fitting& x) {
    const Floor& f = b.floors[size_t(x.floor)];
    const auto within = [&](size_t n) { return x.source >= 0 && size_t(x.source) < n; };
    // A stretch of wall, across its thickness.
    const auto stretch = [&](const Wall& w, int32_t offset, int32_t width) {
        const int32_t h = w.thickness / 2;
        return w.vertical() ? Rect{w.x0 - h, w.y0 + offset, w.x0 + h, w.y0 + offset + width}
                            : Rect{w.x0 + offset, w.y0 - h, w.x0 + offset + width, w.y0 + h};
    };
    const bool storey = x.bottom < f.elevation + f.height + Reach && x.top > f.elevation - SlabThickness;
    switch (x.host) {
    case Host::Wall: {
        if (!within(f.walls.size())) return false;
        const Wall& w = f.walls[size_t(x.source)];
        // Its whole width on the wall, not past an end. A crest, a ledge and
        // a rib take the whole front, however many rooms that has behind it.
        Rect r = stretch(w, 0, w.length());
        for (size_t k = 0; (x.type == Fixture::Crest || x.type == Fixture::Band || x.type == Fixture::Pier) && k < f.walls.size(); ++k) {
            const Wall& o = f.walls[k];
            if (o.removed || !o.exterior() || o.vertical() != w.vertical()) continue;
            const Rect s = stretch(o, 0, o.length());
            const bool on = w.vertical() ? o.x0 == w.x0 && s.y0 <= r.y1 && s.y1 >= r.y0 : o.y0 == w.y0 && s.x0 <= r.x1 && s.x1 >= r.x0;
            if (!on) continue;
            const Rect longer{std::min(r.x0, s.x0), std::min(r.y0, s.y0), std::max(r.x1, s.x1), std::max(r.y1, s.y1)};
            if (longer != r) r = longer, k = size_t(-1); // Once more round: it may touch others now.
        }
        const bool along = w.vertical() ? r.y0 <= x.box.y0 && x.box.y1 <= r.y1 : r.x0 <= x.box.x0 && x.box.x1 <= r.x1;
        return storey && !w.removed && along && meets(r, x.box);
    }
    case Host::Window: {
        if (!within(f.windows.size())) return false;
        const Window& v = f.windows[size_t(x.source)];
        return storey && meets(stretch(f.walls[size_t(v.wall)], v.offset, v.width), x.box);
    }
    case Host::Door: {
        if (!within(f.doors.size())) return false;
        const Door& d = f.doors[size_t(x.source)];
        return storey && meets(stretch(f.walls[size_t(d.wall)], d.offset, d.width), x.box);
    }
    case Host::Balcony: return within(f.balconies.size()) && storey && meets(outside(b, f.balconies[size_t(x.source)], f), x.box);
    case Host::Roof: return within(f.rooms.size()) && x.bottom == f.elevation + f.height && minus(x.box, roofs(b, x.floor)).empty();
    }
    return false;
}

} // namespace

void checkExterior(const Building& b, std::span<const Fitting> list, Report& rep) {
    const std::vector<Component> parts = components(b);
    const Keeps space = keeps(b, parts);
    std::vector<std::vector<const Fitting*>> storeys(b.floors.size());
    std::vector<std::vector<int32_t>> sashes(b.floors.size());
    for (size_t i = 0; i < b.floors.size(); ++i) sashes[i].resize(b.floors[i].windows.size());
    for (const Fitting& x : list) {
        const auto what = [&](std::string_view why) {
            return std::format("floor {} {} at ({},{}) height {} {}", x.floor, name(x.type), x.box.x0, x.box.y0, x.bottom, why);
        };
        if (const char* why = trouble(b, space, x)) {
            const bool plot = std::string_view(why).find("plot") != std::string_view::npos;
            rep.add(plot ? Rule::Bounds : Rule::Clear, what(why));
            if (std::string_view(why) == "is nothing") continue;
        }
        if (!held(b, x)) rep.add(Rule::Held, what("hangs on nothing"));
        if (inset(x.type)) {
            if (x.type == Fixture::Sash && x.host == Host::Window && x.source >= 0 && size_t(x.source) < sashes[size_t(x.floor)].size()) ++sashes[size_t(x.floor)][size_t(x.source)];
            continue;
        }
        for (int32_t k = std::max(0, x.floor - 1); k <= std::min(int32_t(storeys.size()) - 1, x.floor + 1); ++k)
            for (const Fitting* o : storeys[size_t(k)])
                if (clash({x.box, x.bottom, x.top}, {o->box, o->bottom, o->top})) rep.add(Rule::Clear, what(std::format("runs into a {}", name(o->type))));
        storeys[size_t(x.floor)].push_back(&x);
    }
    for (size_t i = 0; i < sashes.size(); ++i)
        for (size_t k = 0; k < sashes[i].size(); ++k)
            if (sashes[i][k] != 1) rep.add(Rule::Held, std::format("floor {} window {} has {} sashes", i, k, sashes[i][k]));
}

} // namespace be::building
