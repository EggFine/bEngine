#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <cmath>

namespace be::building::kit {
namespace {

enum Kind : int32_t { FlightPiece = 40, LandingPiece };

// Old walk-ups climb in steps of 175 mm. Going under 220 mm is a ladder.
inline constexpr int32_t Rise = 175, LeastTread = 220, MostTread = 280, LeastLanding = 1080, Gap = 60;
// The street door of a stair that doubles back opens this far below the
// ground floor, so its head clears the half landing over it: four steps.
inline constexpr int32_t Sunken = 600, SunkenSteps = 4, SunkenTread = 280;
inline constexpr int32_t HalfWall = 120;
inline constexpr float Waist = .16f, Beam = .35f, BeamWidth = .2f, RailHeight = .95f;

struct Well {
    Rect clear; // Inside the walls.
    bool alongY = false, highEnd = false; // The run's axis, and whether the flats' doors are at its high end.
    bool doubled = false, sunken = false;
    int32_t landing = LeastLanding;
};

// How far a door reaches from the end of the well its doors gather at.
struct Reach {
    int32_t near, far; // From the low end of the clear well.
};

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
    for (const Door& d : f.doors) {
        if (d.from != room && d.to != room) continue;
        const Wall& wall = f.walls[size_t(d.wall)];
        const bool across = wall.vertical() != w.alongY; // On an end wall.
        const int32_t line = w.alongY ? wall.y0 : wall.x0;
        const int32_t from = across ? line : line + d.offset, to = across ? line : from + d.width;
        (d.from == Outside || d.to == Outside ? street : homes).push_back({from - low, to - low});
    }
    const int32_t length = high - low;
    int64_t sum = 0;
    for (const Reach& h : homes) sum += h.near + h.far;
    w.highEnd = !homes.empty() ? sum > int64_t(homes.size()) * length : !street.empty() && street[0].near + street[0].far < length;
    for (const Reach& h : homes) {
        const int32_t reach = w.highEnd ? length - h.near : h.far;
        if (reach < length / 2) w.landing = std::max(w.landing, reach + 80);
    }
    w.sunken = w.doubled && floor == 0 && !street.empty() && (street[0].near + street[0].far > length) != w.highEnd;
    return w;
}

} // namespace

int32_t plinth(const Building& b) {
    for (const Flight& s : b.flights)
        if (!s.lift && s.floor == 0 && well(b, 0, s.lower).sunken) return Sunken;
    // A step up from the street keeps the rain out.
    return 150;
}

std::vector<StairPlan> stairs(const Building& b) {
    std::vector<StairPlan> out;
    for (int32_t i = 0; i < int32_t(b.flights.size()); ++i) {
        const Flight& s = b.flights[size_t(i)];
        if (s.lift) continue;
        // The landing serves the doors of both storeys.
        Well w = well(b, s.floor, s.lower);
        w.landing = std::max(w.landing, well(b, s.floor + 1, s.upper).landing);
        const Rect& c = w.clear;
        StairPlan p;
        p.flight = i;
        p.floor = s.floor;
        p.width = w.alongY ? c.width() : c.depth();
        p.length = w.alongY ? c.depth() : c.width();
        p.landing = std::min(w.landing, p.length / 2);
        p.storey = b.floors[size_t(s.floor)].height;
        p.sunken = w.sunken ? Sunken : 0;
        p.top = std::ranges::none_of(b.flights, [&](const Flight& o) { return o.floor == s.floor + 1 && o.lower == s.upper; });
        const int32_t risers = (p.storey + Rise / 2) / Rise;
        const int32_t run = p.length - p.landing;
        if (w.doubled) {
            // Over a street door the first run climbs higher, to clear its head.
            p.lane = (p.width - Gap) / 2;
            p.first = p.sunken ? risers / 2 + 2 : (risers + 1) / 2;
            p.second = risers - p.first;
            // The same going on every storey, with a metre left for the longest run's half landing.
            p.tread = std::clamp((run - 1000) / (risers / 2 + 1) / 5 * 5, LeastTread, MostTread);
        } else {
            p.lane = p.width;
            p.first = risers;
            p.tread = std::clamp((run - 800) / (risers - 1) / 5 * 5, 160, MostTread);
        }
        // From the plan's corner behind the floor landing: +X down the well, +Z to its right.
        const float low = metres(w.alongY ? c.y0 : c.x0), high = metres(w.alongY ? c.y1 : c.x1);
        const float y = metres(b.floors[size_t(s.floor)].elevation);
        if (w.alongY) {
            p.turn = w.highEnd ? glm::vec2(0, -1) : glm::vec2(0, 1);
            p.origin = {metres(w.highEnd ? c.x1 : c.x0), y, -(w.highEnd ? high : low)};
        } else {
            p.turn = w.highEnd ? glm::vec2(-1, 0) : glm::vec2(1, 0);
            p.origin = {w.highEnd ? high : low, y, -metres(w.highEnd ? c.y0 : c.y1)};
        }
        out.push_back(p);
    }
    return out;
}

glm::vec3 StairPlan::at(float x, float y, float z) const { return origin + rotate(turn, {x, y, z}); }

std::vector<glm::vec3> StairPlan::path() const {
    const float w = metres(width), half = metres(lane) * .5f, t = metres(tread);
    const float up = firstHigh ? w - half : half, back = firstHigh ? half : w - half;
    const float foot = metres(landing), head = metres(turnAt());
    std::vector<glm::vec3> out{at(foot - .35f, 0, up), at(head + .1f, height(first), up)};
    if (second) {
        const float level = height(first), far = std::min(head + .5f, metres(length) - .4f);
        out.push_back(at(far, level, up));
        out.push_back(at(far, level, back));
        out.push_back(at(head, level, back));
        out.push_back(at(metres(backAt()) - t, metres(storey), back));
        out.push_back(at(foot - .35f, metres(storey), back));
    } else {
        out.push_back(at(std::min(head + .5f, metres(length) - .35f), metres(storey), up));
    }
    return out;
}

namespace {

const glm::vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};

// One run of steps from (x, y) towards `way` along X, between z0 and z1, with
// `steps` risers and the last of them against the landing it reaches. Its
// waist slopes below it, or it stands on masonry down to `floor`.
struct Run {
    float x, y, way, z0, z1, rise, tread;
    int32_t steps;
    bool masonry = false;
    float floor = 0;
    float at(float k) const { return x + way * tread * k; }
};

void steps(Builder& b, const Run& r) {
    const float width = r.z1 - r.z0;
    const glm::vec3 right = r.way > 0 ? -Z : Z; // Facing down the run.
    for (int32_t k = 0; k < r.steps; ++k) {
        const float y = r.y + float(k) * r.rise, x0 = r.at(float(k)), x1 = r.at(float(k + 1));
        // The riser looks back down the run.
        b.quad(Surface::FloorStair, {x0, y, r.way > 0 ? r.z0 : r.z1}, -right, Y, width, r.rise);
        if (k + 1 == r.steps) break;
        const float top = y + r.rise, lo = std::min(x0, x1), hi = std::max(x0, x1);
        b.quad(Surface::FloorStair, {lo, top, r.z1}, X, -Z, hi - lo, width);
        // Its sides, down to the waist or the ground.
        const auto below = [&](float x) { return r.masonry ? r.floor : r.y + std::abs(x - r.x) / r.tread * r.rise - Waist; };
        b.face(Surface::Concrete, {lo, below(lo), r.z1}, {hi, below(hi), r.z1}, {hi, top, r.z1}, {lo, top, r.z1}, X);
        b.face(Surface::Concrete, {hi, below(hi), r.z0}, {lo, below(lo), r.z0}, {lo, top, r.z0}, {hi, top, r.z0}, -X);
    }
    const float x0 = r.x, x1 = r.at(float(r.steps - 1)), end = r.y + float(r.steps - 1) * r.rise;
    if (r.masonry) {
        b.quad(Surface::StairWall, {x1, r.floor, r.way > 0 ? r.z1 : r.z0}, right, Y, width, end + r.rise - Beam - r.floor);
    } else {
        const glm::vec3 slope = glm::normalize(glm::vec3(x1 - x0, end - r.y, 0));
        const glm::vec3 a{x0, r.y - Waist, r.z0}, c{x1, end - Waist, r.z1};
        if (r.way > 0) b.face(Surface::Ceiling, a, {c.x, c.y, a.z}, c, {a.x, a.y, c.z}, slope);
        else b.face(Surface::Ceiling, a, {a.x, a.y, c.z}, c, {c.x, c.y, a.z}, -slope);
        b.quad(Surface::Concrete, {x1, end - Waist, r.way > 0 ? r.z1 : r.z0}, right, Y, width, Waist + r.rise - metres(SlabThickness));
    }
}

// The railing of a run at `z`: a bar on every step under a sloping handrail,
// with a post at each end.
void rail(Builder& b, const Run& r, float z) {
    const auto line = [&](float x) { return r.y + r.rise + (std::abs(x - r.x) / r.tread) * r.rise; };
    b.solid = false;
    const uint32_t sides = Builder::Left | Builder::Right | Builder::Front | Builder::Back;
    const float last = float(r.steps - 1);
    for (int32_t k = 0; k + 1 < r.steps; ++k)
        for (const float part : {.25f, .75f}) {
            const float x = r.at(float(k) + part), h = line(x) + RailHeight - .06f, d = .007f;
            b.box(Surface::Railing, {x - d, r.y + float(k + 1) * r.rise, z - d}, {x + d, h, z + d}, sides);
        }
    const float a = r.at(0), c = r.at(last), p = .02f;
    b.box(Surface::Railing, {a - p, r.y, z - p}, {a + p, line(a) + RailHeight, z + p}, sides);
    b.box(Surface::Railing, {c - p, line(c) - r.rise, z - p}, {c + p, line(c) + RailHeight, z + p}, sides);
    b.bar(Surface::Handrail, {a, line(a) + RailHeight - .03f, z}, {c, line(c) + RailHeight - .03f, z}, .055f, .06f);
    b.solid = true;
    // People meet a plain sheet.
    b.drawn = false;
    const glm::vec3 way = X * r.way;
    b.face(Surface::Railing, {a, r.y, z}, {c, line(c) - r.rise, z}, {c, line(c) + RailHeight, z}, {a, line(a) + RailHeight, z}, way);
    b.drawn = true;
}

// A level guard from (x0, z0) to (x1, z1), which share x or z.
void guard(Builder& b, float x0, float z0, float x1, float z1, float y) {
    const bool along = std::abs(x1 - x0) > std::abs(z1 - z0);
    const float length = along ? std::abs(x1 - x0) : std::abs(z1 - z0), h = 1.05f;
    if (length < .1f) return;
    const glm::vec3 a{std::min(x0, x1), y, std::min(z0, z1)}, way = along ? X : Z, thin = along ? Z : X;
    const auto bar = [&](float s0, float s1, float low, float high, float d) {
        const glm::vec3 p = a + way * s0 - thin * d + Y * low, q = a + way * s1 + thin * d + Y * high;
        b.box(Surface::Railing, glm::min(p, q), glm::max(p, q));
    };
    b.solid = false;
    const int bars = std::max(2, int(std::ceil(length / .12f)));
    for (int k = 0; k <= bars; ++k) {
        const float s = float(k) * length / float(bars), d = k == 0 || k == bars ? .018f : .007f;
        bar(std::max(0.f, s - d), std::min(length, s + d), 0, h - .05f, d);
    }
    const glm::vec3 low = a + Y * (h - .05f) - thin * .0275f, high = a + way * length + Y * h + thin * .0275f;
    b.box(Surface::Handrail, low, high);
    b.solid = true;
    b.drawn = false;
    bar(0, length, 0, h, .02f);
    b.drawn = true;
}

struct Lanes {
    float up0, up1, back0, back1; // Across the well.
    float upRail, backRail, middle;
};
Lanes lanes(const StairPlan& p) {
    const float w = metres(p.width), l = metres(p.lane), in = .03f;
    Lanes s{};
    if (p.firstHigh) s = {w - l, w, 0, l, w - l + in, l - in, w * .5f};
    else s = {0, l, w - l, w, l - in, w - l + in, w * .5f};
    return s;
}

} // namespace

uint32_t flight(Library& library, const StairPlan& p) {
    const Library::Key key{FlightPiece, p.width, p.length, p.landing, p.lane, p.tread, p.first, p.second,
                           p.storey, p.firstHigh, p.sunken};
    return library.shape(key, [&](Builder& b) {
        const Lanes s = lanes(p);
        const float rise = p.height(1), tread = metres(p.tread), foot = metres(p.landing), head = metres(p.turnAt());
        const float far = metres(p.length), wide = metres(p.width), level = p.height(p.first);
        const Run up{foot, 0, 1, s.up0, s.up1, rise, tread, p.first, p.sunken > 0, -metres(p.sunken)};
        steps(b, up);
        rail(b, up, p.second ? s.upRail : (p.firstHigh ? s.up0 + .03f : s.up1 - .03f));
        if (!p.second) return; // The far landing comes with the storey above.
        // The half landing, on a beam under its edge.
        b.quad(Surface::FloorStair, {head, level, wide}, X, -Z, far - head, wide);
        b.quad(Surface::Ceiling, {head, level - metres(SlabThickness), 0}, X, Z, far - head, wide);
        b.quad(Surface::Concrete, {head, level - Beam, 0}, Z, Y, wide, Beam - rise);
        // The last riser of the first run closes the rest on its side.
        if (p.firstHigh) b.quad(Surface::Concrete, {head, level - rise, 0}, Z, Y, s.up0, rise);
        else b.quad(Surface::Concrete, {head, level - rise, s.up1}, Z, Y, wide - s.up1, rise);
        b.quad(Surface::Concrete, {head + BeamWidth, level - Beam, wide}, -Z, Y, wide, Beam - metres(SlabThickness));
        b.quad(Surface::Concrete, {head, level - Beam, 0}, X, Z, BeamWidth, wide);
        const Run back{head, level, -1, s.back0, s.back1, rise, tread, p.second};
        steps(b, back);
        rail(b, back, s.backRail);
    });
}

uint32_t landing(Library& library, const StairPlan& p, bool above) {
    const Library::Key key{LandingPiece, p.width, p.length, p.landing, p.lane, p.tread, p.first, p.second,
                           p.firstHigh, p.sunken, above, above && p.top, p.storey};
    return library.shape(key, [&](Builder& b) {
        const Lanes s = lanes(p);
        const float foot = metres(p.landing), wide = metres(p.width), far = metres(p.length), in = metres(HalfWall);
        const float thick = metres(SlabThickness);
        // Floors run on under the walls to their middle, where a doorway shows them.
        const auto floor = [&](float x0, float x1, float z0, float z1, float y) {
            b.quad(Surface::FloorStair, {x0, y, z1}, X, -Z, x1 - x0, z1 - z0);
        };
        floor(-in, foot, -in, wide + in, 0);
        if (!above) {
            if (!p.sunken) {
                floor(foot, far + in, -in, wide + in, 0);
                return;
            }
            // Down beside the first run to the street door under the half landing.
            const float rise = metres(p.sunken) / float(SunkenSteps), tread = metres(SunkenTread), pit = -metres(p.sunken);
            const float inner = p.firstHigh ? s.up0 : s.up1, z0 = p.firstHigh ? 0.f : inner, z1 = p.firstHigh ? inner : wide;
            for (int32_t k = 0; k < SunkenSteps; ++k) {
                const float x = foot + float(k) * tread, y = -rise * float(k + 1);
                b.quad(Surface::FloorStair, {x, y, z1}, -Z, Y, z1 - z0, rise);
                if (k + 1 < SunkenSteps) floor(x, x + tread, z0, z1, y);
            }
            const float bottom = foot + float(SunkenSteps - 1) * tread, head = metres(p.turnAt());
            floor(bottom, head, z0, z1, pit);
            floor(head, far + in, -in, wide + in, pit);
            return;
        }
        // A landing between flights: its underside, its beam, and where the
        // run that reaches it ends short of the next one's foot, a tongue out to it.
        const auto edge = [&](float x, float z0, float z1, float top) {
            b.quad(Surface::Concrete, {x, -Beam, z1}, -Z, Y, z1 - z0, Beam + top);
            b.quad(Surface::Concrete, {x - BeamWidth, -Beam, z0}, Z, Y, z1 - z0, Beam - thick);
            b.quad(Surface::Concrete, {x - BeamWidth, -Beam, z0}, X, Z, BeamWidth, z1 - z0);
        };
        b.quad(Surface::Ceiling, {0, -thick, 0}, X, Z, foot, wide);
        if (!p.second) {
            // A straight flight comes up through the floor and lands at the far end.
            const float end = metres(p.turnAt());
            floor(end, far + in, -in, wide + in, 0);
            b.quad(Surface::Ceiling, {end, -thick, 0}, X, Z, far - end, wide);
            edge(foot, 0, wide, 0);
            if (p.top) guard(b, foot - .03f, 0, foot - .03f, wide, 0);
            return;
        }
        // The last riser of the run that arrives covers the top of its beam.
        const float back = metres(p.backAt()), rise = p.height(1);
        const bool tongue = back > foot + .01f;
        edge(foot, s.up0, s.up1, 0);
        edge(foot, std::min(s.up1, s.back1), std::max(s.up0, s.back0), 0);
        edge(foot, s.back0, s.back1, tongue ? -thick : -rise);
        if (tongue) {
            floor(foot, back, s.back0, s.back1, 0);
            b.quad(Surface::Ceiling, {foot, -thick, s.back0}, X, Z, back - foot, s.back1 - s.back0);
            const bool high = s.back0 > s.up0;
            if (high) b.quad(Surface::Concrete, {back, -thick, s.back0}, -X, Y, back - foot, thick);
            else b.quad(Surface::Concrete, {foot, -thick, s.back1}, X, Y, back - foot, thick);
            edge(back, s.back0, s.back1, -rise);
        }
        if (p.top) {
            // Nothing climbs on from here: close the edge over the first run.
            guard(b, foot - .03f, s.up0, foot - .03f, s.up1, 0);
            const float z = s.back0 > s.up0 ? s.back0 + .03f : s.back1 - .03f;
            guard(b, foot, z, back, z, 0);
        }
    });
}

} // namespace be::building::kit
