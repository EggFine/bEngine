#include "Modules/Building/Stairs.hpp"

#include <algorithm>
#include <climits>

namespace be::building {
namespace {

// Old walk-ups climb in steps of 175 mm. Going under 220 mm is a ladder.
inline constexpr int32_t Rise = 175, OwnRise = 190, LeastTread = 220, MostTread = 280, Gap = size::RunGap;
inline constexpr int32_t BehindLeaf = 650; // Between an open door and the first step.
inline constexpr int32_t Doubled = 2 * size::Run + Gap; // Wide enough to turn back beside itself.

// How far a door reaches from the low end of the clear well.
struct Reach {
    int32_t near, far;
    int32_t leaf; // How far its open leaf stands into the well from an end wall.
};

// The doors of a well on one storey: of rooms off it, and to the open air.
void doors(const Floor& f, int32_t room, const Staircase& s, std::vector<Reach>& homes, std::vector<Reach>& street) {
    const int32_t low = s.alongY ? s.well.y0 : s.well.x0;
    for (const Door& d : f.doors) {
        if (d.from != room && d.to != room) continue;
        const Wall& wall = f.walls[size_t(d.wall)];
        const bool across = wall.vertical() != s.alongY; // On an end wall.
        const int32_t line = s.alongY ? wall.y0 : wall.x0;
        const int32_t from = across ? line : line + d.offset, to = across ? line : from + d.width;
        const int32_t leaf = !across || !d.leaf || d.to != room ? 0 : d.width < size::DoubleDoor ? d.width : d.width / 2;
        (d.from == Outside || d.to == Outside ? street : homes).push_back({from - low, to - low, leaf});
    }
}

// Something underfoot or overhead along a stretch of the well, in the lane of
// the first run, the second one's, or both.
struct Stretch {
    int32_t from, to;
    uint8_t lanes;
    int32_t at; // Height over the storey the flight starts from.
};
inline constexpr uint8_t Up = 1, Back = 2, Both = 3;

// Where people walk, from the floor landing to the one above.
std::vector<Stretch> surface(const Staircase& s) {
    std::vector<Stretch> out{{0, s.landing, Both, 0}};
    for (int32_t k = 0; k + 1 < s.first; ++k) out.push_back({s.landing + k * s.tread, s.landing + (k + 1) * s.tread, Up, s.level(k + 1)});
    out.push_back({s.turnAt(), s.length, Both, s.level(s.first)});
    for (int32_t k = 0; k + 1 < s.second; ++k) out.push_back({s.turnAt() - (k + 1) * s.tread, s.turnAt() - k * s.tread, Back, s.level(s.first + k + 1)});
    if (s.second) out.push_back({0, s.backAt(), Back, s.storey});
    if (s.sunken) {
        const int32_t foot = s.landing + (SunkenSteps - 1) * SunkenTread;
        for (int32_t k = 0; k + 1 < SunkenSteps; ++k) out.push_back({s.landing + k * SunkenTread, s.landing + (k + 1) * SunkenTread, Back, -SunkenDepth * (k + 1) / SunkenSteps});
        out.push_back({foot, s.turnAt(), Back, -SunkenDepth});
        out.push_back({s.turnAt(), s.length, Both, -SunkenDepth});
    }
    return out;
}

// What they walk under.
std::vector<Stretch> underside(const Staircase& s) {
    std::vector<Stretch> out;
    const auto landing = [&](int32_t from, int32_t to, uint8_t lanes, int32_t level) { out.push_back({from, to, lanes, level - StairSlab}); };
    const auto beam = [&](int32_t from, uint8_t lanes, int32_t level) { out.push_back({from, from + StairBeamWidth, lanes, level - StairBeam}); };
    for (int32_t k = 0; k + 1 < s.first && !s.sunken; ++k) out.push_back({s.landing + k * s.tread, s.landing + (k + 1) * s.tread, Up, s.level(k) - StairWaist});
    landing(0, s.landing, Both, s.storey), beam(s.landing - StairBeamWidth, Both, s.storey);
    if (!s.second) {
        landing(s.turnAt(), s.length, Both, s.storey);
        return out;
    }
    const int32_t half = s.level(s.first);
    landing(s.turnAt(), s.length, Both, half), beam(s.turnAt(), Both, half);
    for (int32_t k = 0; k + 1 < s.second; ++k) out.push_back({s.turnAt() - (k + 1) * s.tread, s.turnAt() - k * s.tread, Back, s.level(s.first + k) - StairWaist});
    if (s.backAt() > s.landing) landing(s.landing, s.backAt(), Back, s.storey), beam(s.backAt() - StairBeamWidth, Back, s.storey);
    return out;
}

} // namespace

int32_t headroom(const Staircase& s, const Staircase* next) {
    int32_t least = INT_MAX;
    const std::vector<Stretch> ways = surface(s);
    const auto under = [&](const std::vector<Stretch>& over, int32_t lift, int32_t reach) {
        for (const Stretch& a : ways)
            for (const Stretch& o : over)
                if (a.lanes & o.lanes && a.from < o.to + reach && o.from < a.to + reach && o.at + lift > a.at) least = std::min(least, o.at + lift - a.at);
    };
    // People take up room before and behind them. In their own flight that is
    // where the steps they come to are.
    under(underside(s), 0, 0);
    if (next) under(underside(*next), s.storey, Shoulder);
    return least;
}

const Staircase* above(const Building& b, std::span<const Staircase> all, const Staircase& s) {
    const Flight& f = b.flights[size_t(s.flight)];
    const auto it = std::ranges::find_if(all, [&](const Staircase& o) {
        const Flight& n = b.flights[size_t(o.flight)];
        return n.floor == f.floor + 1 && n.lower == f.upper;
    });
    return it == all.end() ? nullptr : &*it;
}

bool open(const Building& b, const Staircase& s, bool up) {
    const Flight& f = b.flights[size_t(s.flight)];
    std::vector<Reach> homes, street;
    doors(b.floors[size_t(f.floor + up)], up ? f.upper : f.lower, s, homes, street);
    // A straight flight arrives at the far end, one that doubles back where it began.
    const bool far = up && !s.second;
    const auto on = [&](const Reach& d, bool end) {
        const int32_t near = s.highEnd ? s.length - d.far : d.near, reach = s.highEnd ? s.length - d.near : d.far;
        return end ? near >= s.turnAt() : reach <= s.landing;
    };
    homes.insert(homes.end(), street.begin(), street.end());
    bool reached = false;
    for (const Reach& d : homes) {
        reached = reached || on(d, far);
        // Any other door leads to a landing too, not onto the steps.
        if (!on(d, false) && !(on(d, true) && (!s.second || (!up && s.sunken)))) return false;
    }
    return reached;
}

std::vector<Staircase> staircases(const Building& b) {
    std::vector<Staircase> out;
    for (int32_t i = 0; i < int32_t(b.flights.size()); ++i) {
        const Flight& f = b.flights[size_t(i)];
        if (f.lift) continue;
        const Floor &here = b.floors[size_t(f.floor)], &next = b.floors[size_t(f.floor) + 1];
        // Downstairs the well may go on as a passage to the street.
        const Rect r = intersect(here.rooms[size_t(f.lower)].box, next.rooms[size_t(f.upper)].box);
        Staircase& s = out.emplace_back();
        s.flight = i, s.floor = f.floor;
        s.well = {r.x0 + HalfWall, r.y0 + HalfWall, r.x1 - HalfWall, r.y1 - HalfWall};
        s.alongY = r.depth() >= r.width();
        s.width = s.alongY ? s.well.width() : s.well.depth();
        s.length = s.alongY ? s.well.depth() : s.well.width();
        s.storey = here.height;
        s.top = std::ranges::none_of(b.flights, [&](const Flight& o) { return !o.lift && o.floor == f.floor + 1 && o.lower == f.upper; });
        // Doors to homes gather at the floor landing, which serves those of
        // both storeys; the way in from the street is at the other end when
        // the stair doubles back.
        std::vector<Reach> homes, street, above;
        doors(here, f.lower, s, homes, street);
        doors(next, f.upper, s, homes, above);
        int64_t sum = 0;
        for (const Reach& h : homes) sum += h.near + h.far;
        s.highEnd = !homes.empty() ? sum > int64_t(homes.size()) * s.length : !street.empty() && street[0].near + street[0].far < s.length;
        if (s.width < Doubled) {
            // A straight flight has doors at both ends upstairs. On the ground
            // they are where it begins, and the ones above begin there too.
            const auto under = std::ranges::find_if(out, [&](const Staircase& o) {
                const Flight& p = b.flights[size_t(o.flight)];
                return p.floor + 1 == f.floor && p.upper == f.lower;
            });
            std::vector<Reach> foot;
            doors(here, f.lower, s, foot, foot);
            if (under != out.end()) s.highEnd = under->highEnd;
            else if (!foot.empty()) s.highEnd = foot[0].near + foot[0].far > s.length;
        }
        s.landing = std::min(s.width, size::Landing), s.end = s.landing;
        std::vector<Reach> all = homes;
        all.insert(all.end(), street.begin(), street.end());
        for (const Reach& h : all) {
            const int32_t near = s.highEnd ? s.length - h.far : h.near, far = s.highEnd ? s.length - h.near : h.far;
            if (far < -HalfWall) continue; // At the street end of a passage to the well.
            if (far < s.length / 2) s.landing = std::max(s.landing, h.leaf ? h.leaf + BehindLeaf : far + 80);
            else if (near > s.length / 2) s.end = std::max(s.end, s.length - near + 80);
        }
        s.landing = std::min(s.landing, s.length / 2);
        const bool behind = !street.empty() && (street[0].near + street[0].far > s.length) != s.highEnd;
        s.sunken = f.floor == 0 && s.width >= Doubled && behind ? SunkenDepth : 0;
    }
    // One depth of landing from the ground to the roof, or a flight would
    // begin where the floor is still open.
    const auto level = [&](Staircase& s) {
        if (const Staircase* n = above(b, out, s)) s.landing = out[size_t(n - out.data())].landing = std::max(s.landing, n->landing);
    };
    for (Staircase& s : out) level(s);
    for (size_t i = out.size(); i-- > 0;) level(out[i]);
    // The flights over a sunken street door climb as steeply as the first.
    std::vector<uint8_t> over(out.size(), 0);
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i].sunken) over[i] = 1;
        if (const Staircase* n = above(b, out, out[i]); n && over[i]) over[size_t(n - out.data())] = 1;
    }
    for (Staircase& s : out) {
        // A family's own straight stair is a little steeper.
        const int32_t rise = s.width >= Doubled ? Rise : OwnRise;
        const int32_t risers = (s.storey + rise / 2) / rise;
        const int32_t run = s.length - s.landing;
        if (s.width >= Doubled) {
            // Over a street door the first run climbs higher, to clear its head.
            s.lane = (s.width - Gap) / 2;
            s.first = s.sunken ? risers / 2 + 2 : (risers + 1) / 2;
            s.second = risers - s.first;
            // The same going on every storey, with a landing left for the longest run to turn on.
            const int32_t goes = over[size_t(&s - out.data())] ? risers / 2 + 1 : (risers + 1) / 2 - 1;
            s.tread = std::clamp((run - size::Landing) / goes / 5 * 5, LeastTread, MostTread);
        } else {
            s.lane = s.width;
            s.first = risers;
            s.tread = std::clamp((run - s.end) / (risers - 1) / 5 * 5, LeastTread, MostTread);
        }
    }
    // A half landing higher than usual would bring people's heads up against
    // the next one, so that one keeps its distance, and from storey to storey
    // they come back down to the middle.
    for (const Staircase& s : out) {
        const Staircase* n = above(b, out, s);
        if (!n || !n->second) continue;
        Staircase& next = out[size_t(n - out.data())];
        while (headroom(s, &next) < StairHeadroom && next.second > 2) ++next.first, --next.second;
    }
    return out;
}

} // namespace be::building
