#include "Core/Deterministic.hpp"
#include "Modules/Building/Stairs.hpp"
#include "Modules/BuildingKit/Kit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>

// Walks the player's body up and down every stair of generated buildings,
// against the triangles the game collides with. The validator reckons with
// the measures of a stair; this finds out whether what is built agrees.
using namespace be::building;
namespace {

// The capsule of be::character::Motor. It climbs a step by rising in front of
// it, so for that moment its head is one riser higher.
inline constexpr float Radius = .285f, Height = 1.78f, StepUp = .325f, StepDown = .345f, Riser = .195f, Hair = 1e-4f;

struct Triangle {
    glm::vec3 a, b, c, low, high;
};

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}

float toSegment(glm::vec3 p, glm::vec3 a, glm::vec3 b) {
    const glm::vec3 d = b - a;
    const float n = glm::dot(d, d);
    return glm::length(p - a - d * (n > 0 ? glm::clamp(glm::dot(p - a, d) / n, 0.f, 1.f) : 0.f));
}

float between(glm::vec3 p, glm::vec3 q, glm::vec3 a, glm::vec3 b) {
    // Closest points of two segments, by settling one and then the other.
    const glm::vec3 d = q - p, e = b - a, r = p - a;
    const float dd = glm::dot(d, d), ee = glm::dot(e, e), de = glm::dot(d, e), dr = glm::dot(d, r), er = glm::dot(e, r);
    if (ee < 1e-12f) return toSegment(a, p, q);
    const float n = dd * ee - de * de;
    float s = n > 1e-12f ? glm::clamp((de * er - dr * ee) / n, 0.f, 1.f) : 0.f;
    const float t = glm::clamp((de * s + er) / ee, 0.f, 1.f);
    s = glm::clamp((de * t - dr) / dd, 0.f, 1.f);
    return glm::length(p + d * s - a - e * t);
}

// Whether the point is over the triangle seen along its own normal.
bool covers(const Triangle& t, glm::vec3 n, glm::vec3 p) {
    return glm::dot(glm::cross(t.b - t.a, p - t.a), n) >= 0 && glm::dot(glm::cross(t.c - t.b, p - t.b), n) >= 0 && glm::dot(glm::cross(t.a - t.c, p - t.c), n) >= 0;
}

float distance(glm::vec3 p, glm::vec3 q, const Triangle& t) {
    float least = std::min({between(p, q, t.a, t.b), between(p, q, t.b, t.c), between(p, q, t.c, t.a)});
    const glm::vec3 cross = glm::cross(t.b - t.a, t.c - t.a);
    if (glm::length(cross) < 1e-9f) return least;
    const glm::vec3 n = glm::normalize(cross);
    const float dp = glm::dot(p - t.a, n), dq = glm::dot(q - t.a, n);
    if (dp * dq < 0 && covers(t, n, p + (q - p) * (dp / (dp - dq)))) return 0;
    if (covers(t, n, p - n * dp)) least = std::min(least, std::abs(dp));
    if (covers(t, n, q - n * dq)) least = std::min(least, std::abs(dq));
    return least;
}

class Walker {
public:
    Walker(const kit::Library& library, const std::vector<kit::Instance>& placed) : library_(library), placed_(placed) {}

    // Only what is within the box, and at most a storey off, counts from here on.
    void look(int32_t storey, glm::vec3 low, glm::vec3 high) {
        near_.clear();
        for (const kit::Instance& i : placed_) {
            if (i.floor < storey - 1 || i.floor > storey + 2) continue;
            const kit::Shape& s = library_.shapes()[i.shape];
            for (size_t k = 0; k + 2 < s.solid.size(); k += 3) {
                Triangle t;
                t.a = i.position + kit::rotate(i.turn, s.points[s.solid[k]]);
                t.b = i.position + kit::rotate(i.turn, s.points[s.solid[k + 1]]);
                t.c = i.position + kit::rotate(i.turn, s.points[s.solid[k + 2]]);
                t.low = glm::min(t.a, glm::min(t.b, t.c)), t.high = glm::max(t.a, glm::max(t.b, t.c));
                if (glm::all(glm::lessThanEqual(t.low, high)) && glm::all(glm::greaterThanEqual(t.high, low))) near_.push_back(t);
            }
        }
    }

    // Goes straight on to a point, up and down whatever steps are in between.
    // Says what stopped it, if anything did.
    std::string walk(glm::vec3 to) {
        const glm::vec2 from{feet.x, feet.z}, way = glm::vec2(to.x, to.z) - from;
        const int steps = std::max(1, int(std::ceil(glm::length(way) / .02f)));
        for (int k = 1; k <= steps; ++k) {
            const glm::vec2 p = from + way * (float(k) / float(steps));
            const std::optional<float> y = ground(p);
            if (!y) return std::format("no floor at ({:.2f}, {:.2f}, {:.2f})", p.x, feet.y, p.y);
            feet = {p.x, *y, p.y};
            // Its lower part goes over steps, and its feet follow the ground.
            const glm::vec3 low = feet + glm::vec3(0, 2 * Riser + Radius, 0), high = feet + glm::vec3(0, Height + Riser - Radius, 0);
            for (const Triangle& t : near_) {
                if (glm::any(glm::greaterThan(t.low, high + Radius)) || glm::any(glm::lessThan(t.high, low - Radius))) continue;
                if (distance(low, high, t) < Radius - .002f) return std::format("stuck at ({:.2f}, {:.2f}, {:.2f})", feet.x, feet.y, feet.z);
            }
        }
        // A point of the way may lie on the very edge of a step.
        if (std::abs(feet.y - to.y) > Riser) return std::format("arrived {:.2f} m off in height", feet.y - to.y);
        return {};
    }

    glm::vec3 feet{};

private:
    std::optional<float> ground(glm::vec2 p) const {
        std::optional<float> best;
        for (const Triangle& t : near_) {
            // Pieces that meet may round a hair apart.
            if (p.x < t.low.x - Hair || p.x > t.high.x + Hair || p.y < t.low.z - Hair || p.y > t.high.z + Hair) continue;
            const glm::vec3 n = glm::cross(t.b - t.a, t.c - t.a);
            if (std::abs(n.y) < .7f * glm::length(n)) continue;
            const glm::vec3 up = n.y > 0 ? n : -n, over{p.x, 0, p.y};
            const float y = t.a.y - (n.x * (p.x - t.a.x) + n.z * (p.y - t.a.z)) / n.y;
            const float turn = n.y > 0 ? 1.f : -1.f;
            const auto inside = [&](glm::vec3 a, glm::vec3 b) { return turn * ((b.z - a.z) * (over.x - a.x) - (b.x - a.x) * (over.z - a.z)) >= -Hair; };
            if (up.y <= 0 || !inside(t.a, t.b) || !inside(t.b, t.c) || !inside(t.c, t.a)) continue;
            if (y > feet.y + StepUp || y < feet.y - StepDown) continue;
            if (!best || y > *best) best = y;
        }
        return best;
    }

    const kit::Library& library_;
    const std::vector<kit::Instance>& placed_;
    std::vector<Triangle> near_;
};

// Where a straight flight arrives, out through the opening there, back along
// the passage beside the well and in again to the foot of the next flight.
std::vector<glm::vec3> across(const Building& b, const kit::StairPlan& p, const kit::StairPlan& next) {
    const Floor& f = b.floors[size_t(next.floor)];
    const int32_t room = b.flights[size_t(next.flight)].lower;
    const glm::vec3 arrival = p.path().back(), foot = next.path().front();
    // The opening nearest to a place in the well: a point inside, one in it and one beyond.
    const auto opening = [&](glm::vec3 at) {
        std::array<glm::vec3, 3> best{};
        float least = 1e9f;
        for (const Door& d : f.doors) {
            const Wall& w = f.walls[size_t(d.wall)];
            if ((d.from != room && d.to != room) || w.vertical() != p.alongY) continue;
            const float along = kit::metres(d.offset + d.width / 2);
            const glm::vec3 in = w.vertical() ? glm::vec3(kit::metres(w.x0), at.y, -kit::metres(w.y0) - along) : glm::vec3(kit::metres(w.x0) + along, at.y, -kit::metres(w.y0));
            const glm::vec3 inside = w.vertical() ? glm::vec3(at.x, at.y, in.z) : glm::vec3(in.x, at.y, at.z);
            if (const float far = glm::length(inside - at); far < least) least = far, best = {inside, in, in + (in - inside) * (.75f / glm::length(in - inside))};
        }
        check(least < 1e9f, "No opening into a straight stair");
        return best;
    };
    const auto out = opening(arrival), in = opening(foot);
    return {arrival, out[0], out[1], out[2], in[2], in[1], in[0], foot};
}

// From the street door, or the landing of the ground floor, to the top and
// down again, along the middle of every run.
int32_t climb(const Building& b, const std::string& which) {
    kit::Library library;
    const std::vector<kit::Instance> placed = kit::assemble(library, b);
    const std::vector<kit::StairPlan> plans = kit::stairs(b);
    Walker walker(library, placed);
    const auto walk = [&](std::vector<glm::vec3> way, int32_t floor, const char* what) {
        glm::vec3 low = way[0], high = way[0];
        for (const glm::vec3& at : way) low = glm::min(low, at), high = glm::max(high, at);
        walker.look(floor, low - glm::vec3(.6f, .6f, .6f), high + glm::vec3(.6f, 2.6f, .6f));
        for (const bool down : {false, true}) {
            if (down) std::ranges::reverse(way);
            walker.feet = way[0];
            for (size_t k = 1; k < way.size(); ++k) {
                const std::string trouble = walker.walk(way[k]);
                check(trouble.empty(), std::format("{}: {} {} from floor {}: {}", which, down ? "down" : "up", what, floor, trouble));
            }
            check(std::abs(walker.feet.y - way.back().y) < .01f, std::format("{}: ends {:.2f} m off the floor", which, walker.feet.y - way.back().y));
        }
    };
    for (const kit::StairPlan& p : plans) {
        std::vector<glm::vec3> way = p.path();
        if (p.sunken) {
            // In at the street door, under the half landing and up beside the first run.
            const float back = kit::metres(p.firstHigh ? p.lane / 2 : p.width - p.lane / 2), pit = -kit::metres(p.sunken);
            const float steps = kit::metres(p.landing + (SunkenSteps - 1) * SunkenTread);
            const glm::vec3 in[] = {p.at(kit::metres(p.length) - .4f, pit, back), p.at(steps + .3f, pit, back), p.at(kit::metres(p.landing) - .35f, 0, back)};
            way.insert(way.begin(), std::begin(in), std::end(in));
        }
        walk(way, p.floor, "the stair");
        if (p.second || p.top) continue;
        for (const kit::StairPlan& next : plans)
            if (next.floor == p.floor + 1 && b.flights[size_t(next.flight)].lower == b.flights[size_t(p.flight)].upper) walk(across(b, p, next), next.floor, "the passage");
    }
    return int32_t(plans.size());
}

} // namespace

int main() {
    struct Case {
        const char* name;
        Kind kind;
        Plot least, most;
        int32_t count;
    };
    const uint8_t street = bit(Side::Front);
    const Case cases[] = {
        {"walk-up", Kind::WalkUp, {200 * Grid, 120 * Grid, street}, {600 * Grid, 180 * Grid, street}, 60},
        {"narrow walk-up", Kind::WalkUp, {54 * Grid, 57 * Grid, street}, {160 * Grid, 260 * Grid, street}, 60},
        {"self-built house", Kind::SelfBuilt, {54 * Grid, 90 * Grid, street}, {140 * Grid, 160 * Grid, street}, 80},
        {"shophouse", Kind::Shophouse, {45 * Grid, 99 * Grid, street}, {90 * Grid, 260 * Grid, street}, 80},
        {"tower", Kind::Tower, {230 * Grid, 200 * Grid, street}, {360 * Grid, 300 * Grid, street}, 12},
        {"office", Kind::Office, {228 * Grid, 150 * Grid, street}, {620 * Grid, 420 * Grid, street}, 30},
    };
    try {
        // The building the game's own tests climb.
        climb(generate({{42000, 16000, street}, Kind::WalkUp, be::det::child(1, 1), be::det::child(1, 2)}), "walk-up of the game, seed 1");
        for (const Case& c : cases) {
            be::det::Rng rng(be::det::child(31, uint64_t(c.kind)));
            int32_t buildings = 0, flights = 0;
            for (uint64_t seed = 1; buildings < c.count; ++seed) {
                Plot p = c.least;
                p.width = rng.range(c.least.width / Grid, c.most.width / Grid) * Grid;
                p.depth = rng.range(c.least.depth / Grid, c.most.depth / Grid) * Grid;
                const Building b = generate({p, c.kind, seed, seed * 3});
                if (b.empty()) continue;
                flights += climb(b, std::format("{} seed {} on {} x {}", c.name, seed, p.width, p.depth));
                ++buildings;
            }
            std::printf("%s: up and down %d flights of %d buildings\n", c.name, flights, buildings);
        }
    } catch (const std::exception& e) {
        std::printf("Stair tests failed: %s\n", e.what());
        return 1;
    }
    std::puts("Stair tests passed");
    return 0;
}
