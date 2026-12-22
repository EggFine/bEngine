#include "Modules/Building/Stairs.hpp"

#include <algorithm>
#include <climits>

namespace be::building {
namespace {

// Old walk-ups climb in steps of 175 mm. Going under 220 mm is a ladder.
inline constexpr int32_t Rise = 175, LeastTread = 220, MostTread = 280, LeastLanding = 1080, Gap = 60;
inline constexpr int32_t BehindLeaf = 650; // Between an open door and the first step.

struct Well {
    Rect clear; // Inside the walls.
    bool alongY = false, highEnd = false; // The run's axis, and whether the flats' doors are at its high end.
    bool doubled = false, sunken = false;
    int32_t landing = LeastLanding;
};

// How far a door reaches from the low end of the clear well.
struct Reach {
    int32_t near, far;
    int32_t leaf; // How far its open leaf stands into the well from an end wall.
};

// The doors of a well on one storey: of rooms off it, and to the open air.
void doors(const Floor& f, int32_t room, const Rect& clear, bool alongY, std::vector<Reach>& homes, std::vector<Reach>& street) {
    const int32_t low = alongY ? clear.y0 : clear.x0;
    for (const Door& d : f.doors) {
        if (d.from != room && d.to != room) continue;
        const Wall& wall = f.walls[size_t(d.wall)];
        const bool across = wall.vertical() != alongY; // On an end wall.
        const int32_t line = alongY ? wall.y0 : wall.x0;
        const int32_t from = across ? line : line + d.offset, to = across ? line : from + d.width;
        // Doors from 1.2 m on have two leaves.
        const int32_t leaf = !across || !d.leaf || d.to != room ? 0 : d.width < 1200 ? d.width : d.width / 2;
        (d.from == Outside || d.to == Outside ? street : homes).push_back({from - low, to - low, leaf});
    }
}

Well well(const Building& b, int32_t floor, int32_t room) {
    const Floor& f = b.floors[size_t(floor)];
    const Rect r = f.rooms[size_t(room)].box;
    Well w;
    w.clear = {r.x0 + HalfWall, r.y0 + HalfWall, r.x1 - HalfWall, r.y1 - HalfWall};
    w.alongY = r.depth() >= r.width();
    const int32_t low = w.alongY ? w.clear.y0 : w.clear.x0, high = w.alongY ? w.clear.y1 : w.clear.x1;
    w.doubled = (w.alongY ? w.clear.width() : w.clear.depth()) >= 1900;
    // Doors to homes gather at the floor landing; the way in from the street
    // is at the other end when the stair doubles back.
    std::vector<Reach> homes, street;
    doors(f, room, w.clear, w.alongY, homes, street);
    const int32_t length = high - low;
    int64_t sum = 0;
    for (const Reach& h : homes) sum += h.near + h.far;
    w.highEnd = !homes.empty() ? sum > int64_t(homes.size()) * length : !street.empty() && street[0].near + street[0].far < length;
    for (const Reach& h : homes) {
        const int32_t reach = w.highEnd ? length - h.near : h.far;
        if (reach < length / 2) w.landing = std::max(w.landing, h.leaf ? h.leaf + BehindLeaf : reach + 80);
    }
    w.sunken = w.doubled && floor == 0 && !street.empty() && (street[0].near + street[0].far > length) != w.highEnd;
    return w;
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
    doors(b.floors[size_t(f.floor + up)], up ? f.upper : f.lower, s.well, s.alongY, homes, street);
    homes.insert(homes.end(), street.begin(), street.end());
    bool reached = false;
    for (const Reach& d : homes) {
        const int32_t near = s.highEnd ? s.length - d.far : d.near, far = s.highEnd ? s.length - d.near : d.far;
        reached = reached || far <= s.landing;
        if (far > s.landing && !(!up && s.sunken && near >= s.turnAt())) return false;
    }
    return reached;
}

std::vector<Staircase> staircases(const Building& b) {
    std::vector<Staircase> out;
    for (int32_t i = 0; i < int32_t(b.flights.size()); ++i) {
        const Flight& f = b.flights[size_t(i)];
        if (f.lift) continue;
        // The landing serves the doors of both storeys.
        Well w = well(b, f.floor, f.lower);
        w.landing = std::max(w.landing, well(b, f.floor + 1, f.upper).landing);
        const Rect& c = w.clear;
        Staircase s;
        s.flight = i, s.floor = f.floor;
        s.well = c, s.alongY = w.alongY, s.highEnd = w.highEnd;
        s.width = w.alongY ? c.width() : c.depth();
        s.length = w.alongY ? c.depth() : c.width();
        s.landing = std::min(w.landing, s.length / 2);
        s.storey = b.floors[size_t(f.floor)].height;
        s.sunken = w.sunken ? SunkenDepth : 0;
        s.top = std::ranges::none_of(b.flights, [&](const Flight& o) { return o.floor == f.floor + 1 && o.lower == f.upper; });
        const int32_t risers = (s.storey + Rise / 2) / Rise;
        const int32_t run = s.length - s.landing;
        if (w.doubled) {
            // Over a street door the first run climbs higher, to clear its head.
            s.lane = (s.width - Gap) / 2;
            s.first = s.sunken ? risers / 2 + 2 : (risers + 1) / 2;
            s.second = risers - s.first;
            // The same going on every storey, with a metre left for the longest run's half landing.
            s.tread = std::clamp((run - 1000) / (risers / 2 + 1) / 5 * 5, LeastTread, MostTread);
        } else {
            s.lane = s.width;
            s.first = risers;
            s.tread = std::clamp((run - 800) / (risers - 1) / 5 * 5, 160, MostTread);
        }
        out.push_back(s);
    }
    // A half landing higher than usual would bring people's heads up against
    // the next one, so that one keeps its distance. From storey to storey they
    // come back down to the middle as far as heads allow.
    for (const Staircase& s : out) {
        const Staircase* n = above(b, out, s);
        if (!n || !n->second) continue;
        Staircase& next = out[size_t(n - out.data())];
        while (headroom(s, &next) < StairHeadroom && next.second > 2) ++next.first, --next.second;
    }
    return out;
}

} // namespace be::building
