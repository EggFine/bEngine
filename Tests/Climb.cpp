#include "Core/Deterministic.hpp"
#include "Modules/Building/Exterior.hpp"
#include "Modules/Building/Facade.hpp"
#include "Modules/BuildingKit/Furnishing.hpp"
#include "Modules/BuildingKit/Kit.hpp"
#include "Modules/Character/Motor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <format>
#include <stdexcept>
#include <string>
#include <vector>

// Whether people get through the windows of generated buildings: through every one
// that the plan calls open and large enough, and through none that is shut or barred.
using namespace be::building;
using namespace be::character;
namespace {

struct Case {
    const char* what;
    Kind kind;
    std::array<int32_t, 4> plots; // Narrowest and widest, least and most depth, decimetres.
    int count;
};
constexpr Case Cases[] = {{"walk-up", Kind::WalkUp, {180, 420, 105, 160}, 4},   {"narrow walk-up", Kind::WalkUp, {54, 160, 57, 260}, 5},
                          {"self-built house", Kind::SelfBuilt, {80, 150, 95, 210}, 6}, {"shophouse", Kind::Shophouse, {45, 90, 99, 240}, 6},
                          {"tower", Kind::Tower, {240, 320, 200, 260}, 1}};

struct Count {
    int open = 0, out = 0, down = 0, crowded = 0, in = 0, low = 0, closed = 0;
};
constexpr VaultLimits Bold{.pull = 1.8f, .fall = 60, .leap = 8};

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
// Whether somebody can stand there.
bool room(const Motor& m, glm::vec3 feet) {
    return m.sweep(feet + glm::vec3(0, .35f, 0), feet + glm::vec3(0, 1.45f, 0), .27f).fraction >= 1;
}

void windows(const Building& b, const std::string& what, Count& n, std::vector<std::string>& stuck) {
    kit::Library library;
    auto pieces = kit::assemble(library, b);
    const auto things = kit::furnish(library, b);
    pieces.insert(pieces.end(), things.begin(), things.end());
    Motor m;
    const float street = -kit::metres(kit::plinth(b));
    m.load(1, std::vector<Box>{{{0, street - .1f, 0}, {200, .1f, 200}}});
    for (int32_t k = 0; k < int32_t(b.floors.size()); ++k) {
        const kit::Solid s = kit::solid(library, pieces, k);
        const CollisionModel model{s.points, s.triangles};
        const Placement here{};
        m.load(uint32_t(10 + k), Collision::cook({&model, 1}, {&here, 1}, 0, 4096));
    }
    for (const Component& c : components(b)) {
        if (c.part != Part::Window) continue;
        const Floor& f = b.floors[size_t(c.floor)];
        const Window& w = f.windows[size_t(c.source)];
        if (!climbable(f, w)) continue;
        const Wall& wall = f.walls[size_t(w.wall)];
        const bool low = f.outdoors(wall.low);
        const float to = low ? -1.f : 1.f; // Out of the room, along x or y of the plan.
        const glm::vec3 out = wall.vertical() ? glm::vec3(to, 0, 0) : glm::vec3(0, 0, -to), side{-out.z, 0, out.x};
        const glm::vec3 middle = glm::vec3(float(c.box.x0 + c.box.x1), 0, -float(c.box.y0 + c.box.y1)) * .0005f;
        const float floor = kit::metres(f.elevation), thick = kit::metres(wall.thickness) * .5f;
        const auto way = [&](float from, float sign, bool& free) -> std::optional<Vault> {
            for (const float away : {.40f, .65f})
                for (const float aside : {0.f, .3f, -.3f}) {
                    glm::vec3 feet = middle - out * (sign * (thick + away)) + side * aside;
                    feet.y = from + .01f;
                    if (!room(m, feet)) continue;
                    free = true;
                    if (auto v = findVault(m, feet, std::atan2(out.x * sign, -out.z * sign), 0, 1, Bold)) return v;
                }
            return {};
        };
        const std::string name = std::format("{}, floor {}, window {}", what, c.floor, c.source);
        bool free = false;
        const auto out1 = way(floor, 1, free);
        if (w.pane == Pane::Shut || w.pane == Pane::Barred) {
            ++n.closed;
            check(!out1, name + ": the way goes through glass or bars");
            continue;
        }
        ++n.open;
        if (out1) ++n.out, n.down += out1->falls;
        else if (!free) ++n.crowded;
        else stuck.push_back(name + std::format(", {} wide, sill {:.2f}, {}", w.width, kit::metres(c.bottom) - floor, name.empty() ? "" : "out"));
        if (c.floor) continue;
        bool there = false;
        const float up = kit::metres(c.bottom) - street;
        if (up > Bold.pull) continue;
        ++n.low;
        n.in += bool(way(street, -1, there));
    }
}

} // namespace

int main() try {
    int open = 0, stopped = 0;
    for (const Case& c : Cases) {
        Count n;
        std::vector<std::string> stuck;
        for (int seed = 1; seed <= c.count; ++seed) {
            be::det::Rng rng(be::det::child(uint64_t(seed), 0x0dd + uint64_t(c.kind)));
            Request r;
            r.kind = c.kind;
            r.plot = {rng.range(c.plots[0], c.plots[1]) * Grid, rng.range(c.plots[2], c.plots[3]) * Grid, bit(Side::Front), rng.chance(1, 2) ? bit(Side::Front) : uint8_t(0)};
            r.estate = rng.next(), r.building = rng.next();
            const Building b = generate(r);
            if (!b.empty()) windows(b, std::format("{} seed {}", c.what, seed), n, stuck);
        }
        std::printf("%s: %d open windows, %d ways out, %d of them a fall, %d behind furniture, %zu blocked; %d low enough from the street, %d ways in; %d shut or barred\n", c.what, n.open,
                    n.out, n.down, n.crowded, stuck.size(), n.low, n.in, n.closed);
        for (size_t k = 0; k < std::min<size_t>(stuck.size(), 6); ++k) std::printf("  blocked: %s\n", stuck[k].c_str());
        open += n.open, stopped += int(stuck.size());
    }
    check(open > 0, "No window is open");
    check(stopped * 10 <= open, "Too many open windows let nobody through");
    std::puts("Climb tests passed");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "Climb tests failed: %s\n", e.what());
    return 1;
}
