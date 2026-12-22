#include "Modules/Building/Facade.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

// The front of a public building: steps and a porch at its doors, ribs or
// ledges on its walls.
namespace be::building {
namespace {

// Steps up to a door, `deep` with whatever landing is left before them.
bool steps(Fitter& fitter, const Face& k, int32_t door, int32_t from, int32_t to, int32_t deep) {
    const int32_t level = fitter.building.floors[size_t(k.floor)].elevation;
    Fitting x;
    x.type = Fixture::Steps, x.host = Host::Door, x.floor = k.floor, x.source = door, x.facing = k.out;
    x.box = k.box(from, to, 0, deep), x.bottom = level - Raised, x.top = level;
    return fitter.put(x);
}

// The windows of a storey most of its front is made of: their sill and head.
std::pair<int32_t, int32_t> strip(const Fitter& fitter, int32_t floor) {
    const Component* widest = nullptr;
    for (const Component& c : fitter.windows(floor))
        if (!widest || std::max(c.box.width(), c.box.depth()) > std::max(widest->box.width(), widest->box.depth())) widest = &c;
    return widest ? std::pair{widest->bottom, widest->top} : std::pair{0, 0};
}

} // namespace

std::vector<Face> fronts(const Fitter& fitter, int32_t floor) {
    std::vector<Face> all(fitter.walls(floor).begin(), fitter.walls(floor).end()), out;
    std::ranges::sort(all, {}, [](const Face& k) { return std::tuple(k.out, k.at, k.from); });
    for (const Face& k : all) {
        if (!out.empty() && out.back().along(k) && out.back().to == k.from) out.back().to = k.to;
        else out.push_back(k);
    }
    return out;
}

// The main door's: a landing with steps before it, and a roof as wide on
// columns, or on rods where the front is all glass.
bool porch(Fitter& fitter, const Face& k, int32_t door) {
    const Building& b = fitter.building;
    const Floor& f = b.floors[size_t(k.floor)];
    const Door& d = f.doors[size_t(door)];
    const int32_t flight = raised(b) ? (Raised / 150 - 1) * Tread : 0, middle = k.from + d.offset + d.width / 2;
    Fitting x;
    x.type = Fixture::Porch, x.style = curtain(b.cladding) || b.cladding == Cladding::Strips ? style::Hung : style::Columns;
    x.host = Host::Door, x.floor = k.floor, x.source = door, x.facing = k.out;
    x.bottom = f.elevation, x.top = f.elevation + std::min(f.height - 200, 3900);
    for (const int32_t wide : {9000, 7600, 6400, 5200})
        for (const int32_t deep : {3600, 3000, 2400}) {
            const int32_t half = wide / 2;
            if (middle - half < k.from + 20 || middle + half > k.to - 20) continue;
            x.box = k.box(middle - half, middle + half, 0, deep);
            if (!fitter.fits(x)) continue;
            // The ground before it must have room for the steps too.
            if (flight && !steps(fitter, k, door, middle - half, middle + half, deep + flight)) continue;
            return fitter.put(x);
        }
    return false;
}

// To every door from the street that has none yet.
void climbs(Fitter& fitter) {
    const Building& b = fitter.building;
    if (!raised(b)) return;
    for (const Face& k : fitter.walls(b.ground))
        for (int32_t i = 0; i < int32_t(b.floors[size_t(b.ground)].doors.size()); ++i) {
            const Door& d = b.floors[size_t(b.ground)].doors[size_t(i)];
            if (d.wall != k.wall) continue;
            if (std::ranges::any_of(fitter.placed, [&](const Fitting& x) { return x.type == Fixture::Steps && x.source == i; })) continue;
            const int32_t from = k.from + d.offset, to = from + d.width;
            for (const int32_t past : {300, 100, 0})
                if (steps(fitter, k, i, std::max(from - past, k.from + 20), std::min(to + past, k.to - 20), (Raised / 150 - 1) * Tread)) break;
        }
}

// What makes a public building's front more than a wall with windows: ledges
// right round it under strips of glass, or ribs from the ground to over the
// roof, where its columns stand and half way between them.
void ribs(Fitter& fitter) {
    const Building& b = fitter.building;
    const int32_t last = b.top();
    Fitting x;
    x.host = Host::Wall;
    for (int32_t fi = b.ground + 1; b.cladding == Cladding::Strips && fi <= last; ++fi)
        for (const Face& k : fronts(fitter, fi)) {
            x.type = Fixture::Band, x.floor = fi, x.source = k.wall, x.facing = k.out;
            x.box = k.box(k.from, k.to, 0, 140);
            x.top = strip(fitter, fi).first, x.bottom = x.top - SlabThickness;
            fitter.put(x);
        }
    if (b.cladding != Cladding::Piers) return;
    x.type = Fixture::Pier;
    // One rib, of the same width all the way. Where the way in is below, it ends over it.
    const auto rise = [&](const Face& front, int32_t from, int32_t to, int32_t reach) {
        std::vector<Fitting> run;
        for (int32_t fi = last; fi >= b.ground; --fi) {
            const Face* here = nullptr;
            for (const Face& o : fitter.walls(fi)) // On the piece of wall that has its middle.
                if (o.along(front) && o.from <= (from + to) / 2 && (from + to) / 2 < o.to) here = &o;
            if (!here) return;
            const Floor& f = b.floors[size_t(fi)];
            x.floor = fi, x.source = here->wall, x.facing = front.out;
            x.box = here->box(from, to, 0, reach);
            x.bottom = f.elevation, x.top = f.elevation + f.height + (fi == last ? ParapetHeight + 300 : 0);
            if (!fitter.fits(x)) {
                if (fi == b.ground && front.out == b.front) break;
                return;
            }
            run.push_back(x);
        }
        for (const Fitting& r : run) fitter.put(r);
    };
    for (const Face& k : fronts(fitter, last)) {
        const bool across = k.out == Side::Front || k.out == Side::Back;
        std::vector<int32_t> lines;
        for (const Rect& c : b.floors[size_t(last)].columns) {
            const int32_t a = across ? c.x0 : c.y0, z = across ? c.x1 : c.y1;
            if (intersect(c, k.box(k.from, k.to, -300, 0)).empty()) continue;
            lines.push_back(std::clamp((a + z) / 2, k.from + 330, k.to - 330));
        }
        std::ranges::sort(lines);
        for (size_t i = 0; i < lines.size(); ++i) {
            rise(k, lines[i] - 300, lines[i] + 300, 350);
            if (i + 1 < lines.size() && lines[i + 1] - lines[i] >= 4800) rise(k, (lines[i] + lines[i + 1]) / 2 - 160, (lines[i] + lines[i + 1]) / 2 + 160, 250);
        }
    }
}

bool raised(const Building& b) {
    if (b.kind != Kind::Office || b.empty()) return false;
    const Floor& f = b.floors[size_t(b.ground)];
    const std::vector<Face> all = faces(b, b.ground);
    // Not with shops along the street, nor where a door has no room for its steps.
    for (const int32_t e : b.entrances) {
        const Door& d = f.doors[size_t(e)];
        const auto k = std::ranges::find(all, d.wall, &Face::wall);
        if (!d.leaf || k == all.end()) return false;
        const Rect need = k->box(k->from + d.offset, k->from + d.offset + d.width, 0, (Raised / 150 - 1) * Tread);
        if (intersect(need, b.plot) != need) return false;
    }
    return true;
}

} // namespace be::building
