#include "Core/Deterministic.hpp"
#include "Modules/Building/Exterior.hpp"
#include "Modules/Building/Routes.hpp"
#include "Modules/Building/Space.hpp"
#include "Modules/Building/View.hpp"
#include "Modules/BuildingKit/Furnishing.hpp"
#include "Modules/BuildingKit/Kit.hpp"
#include "Modules/BuildingKit/Storage.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <format>
#include <map>
#include <stdexcept>
#include <string>

// A shell with its storeys opened must be the same building as one assembled
// whole: nothing missing to look through, and nothing that was not there.
using namespace be::building;
namespace {

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}

// Triangles by their surface and corners, to the millimetre, whichever corner comes first.
using Key = std::array<int32_t, 10>;
using Census = std::map<Key, int>;

Key key(kit::Surface s, std::array<glm::vec3, 3> p) {
    std::array<std::array<int32_t, 3>, 3> q{};
    for (size_t k = 0; k < 3; ++k)
        for (int j = 0; j < 3; ++j) q[k][size_t(j)] = int32_t(std::lround(p[k][j] * 1000));
    std::ranges::rotate(q, std::ranges::min_element(q));
    return {int32_t(s), q[0][0], q[0][1], q[0][2], q[1][0], q[1][1], q[1][2], q[2][0], q[2][1], q[2][2]};
}

void add(Census& all, const std::vector<be::Vertex>& vertices, const std::vector<uint32_t>& indices, const kit::Range& r, glm::vec3 at, glm::vec2 turn) {
    for (uint32_t k = r.firstIndex; k < r.firstIndex + r.indexCount; k += 3) {
        std::array<glm::vec3, 3> p;
        for (uint32_t j = 0; j < 3; ++j) p[j] = at + kit::rotate(turn, vertices[indices[k + j]].position);
        ++all[key(r.surface, p)];
    }
}

struct Sizes {
    size_t storeys = 0, triangles = 0, most = 0, bytes = 0, mostBytes = 0, wells = 0, wellBytes = 0, ranges = 0, solid = 0, buildings = 0, largest = 0, leaves = 0;
    float widest = 0;
};

// Shops may be shut, but not the way upstairs.
void waysUp(const Building& b, const std::string& what) {
    std::vector<int32_t> shut;
    for (const Fitting& x : exterior(b))
        if (x.type == Fixture::Shutter && x.floor == 0 && x.style != style::Up) shut.push_back(x.source);
    check(waysIn(b, shut).empty(), what + ": a shutter keeps people from the stairs");
}

// Houses of a row stand wall to wall, so nothing may reach past the lines they
// share: it would stand in the neighbour, and the two fronts would flicker.
void lines(const Building& b, const std::string& what) {
    constexpr float lip = .035f; // The sheet round a balcony overlaps its slab by this much.
    kit::Library library;
    const Rect& p = b.plot;
    float past = 0;
    int32_t worst = -1;
    for (const kit::Instance& i : kit::assemble(library, b)) {
        const kit::Shape& shape = library.shapes()[i.shape];
        for (const be::Vertex& v : shape.vertices) {
            const glm::vec3 at = i.position + kit::rotate(i.turn, v.position);
            const auto over = [&](Side s, float by) {
                if (s != b.front && !(b.request.plot.streets & bit(s)) && by > past) past = by, worst = i.component;
            };
            over(Side::Left, kit::metres(p.x0) - at.x), over(Side::Right, at.x - kit::metres(p.x1));
            over(Side::Front, kit::metres(p.y0) + at.z), over(Side::Back, -at.z - kit::metres(p.y1));
        }
    }
    check(past <= lip, std::format("{}: part {} reaches {:.3f} m past a line shared with a neighbour", what, worst, past));
}

// A leaf turned by its swing closes its own doorway: it hangs from one jamb
// and reaches the other, or the middle if there are two.
void doors(const Building& b, const std::string& what, Sizes& sizes) {
    kit::Library library;
    const std::vector<Component> parts = components(b);
    for (const kit::Instance& i : kit::assemble(library, b)) {
        if (i.swing == 0) continue;
        ++sizes.leaves;
        const Component& c = parts[size_t(i.component)];
        const Door& d = b.floors[size_t(c.floor)].doors[size_t(c.source)];
        const Wall& w = b.floors[size_t(c.floor)].walls[size_t(d.wall)];
        float wide = 0;
        for (const be::Vertex& v : library.shapes()[i.shape].vertices) wide = std::max(wide, v.position.x);
        const glm::vec2 shut{std::cos(i.swing) * i.turn.x - std::sin(i.swing) * i.turn.y, std::cos(i.swing) * i.turn.y + std::sin(i.swing) * i.turn.x};
        const auto along = [&](glm::vec3 p) { return w.vertical() ? -p.z - kit::metres(w.y0) : p.x - kit::metres(w.x0); };
        const float a = along(i.position), e = along(i.position + kit::rotate(shut, {wide, 0, 0}));
        const float low = kit::metres(d.offset), high = kit::metres(d.offset + d.width);
        check(std::min(a, e) > low - .001f && std::max(a, e) < high + .001f, what + ": a leaf shuts beside its doorway");
        check(std::abs(e - a) > (high - low) * (d.width >= size::DoubleDoor ? .4f : .9f), what + ": a leaf shut leaves its doorway open");
    }
}

void views(const Building& b, const std::string& what) {
    const auto all = viewHints(b);
    check(all.size() == b.floors.size(), what + ": views for other floors");
    for (size_t k = 0; k < all.size(); ++k) {
        const Floor& f = b.floors[k];
        check(all[k].size() == f.rooms.size(), what + ": views for other rooms");
        std::map<int32_t, ViewHint> holders;
        for (size_t n = 0; n < f.rooms.size(); ++n) {
            const Room& r = f.rooms[n];
            const bool open = openAir(r.type) || r.type == RoomType::Arcade;
            check(open == (all[k][n].distance == 0), what + ": a view for the open, or none for a room");
            if (!open) check(holders.emplace(r.household, all[k][n]).first->second == all[k][n], what + ": the view changes inside one home");
        }
    }
}

void compare(const Building& b, const std::string& what, Sizes& sizes) {
    kit::Library shells, all;
    kit::Options street;
    street.shell = true;
    const auto shell = kit::assemble(shells, b, street), whole = kit::assemble(all, b);
    Census there, opened;
    for (const kit::Instance& i : whole)
        for (const kit::Range& r : all.shapes()[i.shape].ranges) add(there, all.shapes()[i.shape].vertices, all.shapes()[i.shape].indices, r, i.position, i.turn);
    for (const kit::Instance& i : shell)
        for (const kit::Range& r : shells.shapes()[i.shape].ranges)
            if (!kit::standsIn(i, r)) add(opened, shells.shapes()[i.shape].vertices, shells.shapes()[i.shape].indices, r, i.position, i.turn);
    ++sizes.buildings;
    for (int32_t storey = kit::Wells; storey < int32_t(b.floors.size()); ++storey) {
        const kit::Interior in = kit::interior(all, b, whole, storey);
        uint32_t next = 0;
        for (const kit::Range& r : in.ranges) {
            add(opened, in.vertices, in.indices, r, {}, {1, 0});
            check(r.firstIndex == next && r.indexCount > 0, what + ": the ranges of a storey leave gaps");
            next += r.indexCount;
            sizes.largest = std::max(sizes.largest, size_t(r.indexCount / 3)), sizes.widest = std::max(sizes.widest, r.radius * 2);
            for (uint32_t k = r.firstIndex; k < next; ++k)
                check(glm::length(in.vertices[in.indices[k]].position - r.centre) <= r.radius + .001f, what + ": a range reaches past its bounds");
        }
        check(next == in.indices.size(), what + ": triangles of a storey in no range");
        const size_t n = in.indices.size() / 3, bytes = in.vertices.size() * sizeof(be::Vertex) + in.indices.size() * sizeof(uint32_t);
        if (storey == kit::Wells) {
            sizes.wells = std::max(sizes.wells, n), sizes.wellBytes = std::max(sizes.wellBytes, bytes);
            continue;
        }
        ++sizes.storeys, sizes.triangles += n, sizes.bytes += bytes, sizes.ranges = std::max(sizes.ranges, in.ranges.size());
        sizes.most = std::max(sizes.most, n), sizes.mostBytes = std::max(sizes.mostBytes, bytes);
        sizes.solid = std::max(sizes.solid, kit::solid(all, whole, storey).triangles.size() / 3);
    }
    const auto say = [&](const Key& k) {
        return std::format("{} at ({}, {}, {}) ({}, {}, {}) ({}, {}, {})", kit::name(kit::Surface(k[0])), k[1], k[2], k[3], k[4], k[5], k[6], k[7], k[8], k[9]);
    };
    for (const auto& [k, n] : there) check(opened.contains(k), what + ": once opened it lacks " + say(k));
    for (const auto& [k, n] : opened) check(there.contains(k), what + ": once opened it has too much: " + say(k));
}

struct Case {
    const char* what;
    Kind kind;
    std::array<int32_t, 4> plots; // Narrowest and widest, least and most depth, decimetres.
    int count;
};
constexpr Case Cases[] = {
    {"walk-up", Kind::WalkUp, {180, 420, 105, 160}, 12}, {"narrow walk-up", Kind::WalkUp, {54, 160, 57, 260}, 20},
    {"self-built house", Kind::SelfBuilt, {80, 150, 95, 210}, 30}, {"shophouse", Kind::Shophouse, {45, 90, 99, 240}, 30},
    {"tower", Kind::Tower, {240, 320, 200, 260}, 4}, {"office", Kind::Office, {300, 500, 200, 400}, 6}};

// A shell has no furniture, so all of it comes with the rooms.
void furniture(const Building& b, const std::string& what) {
    kit::Library library;
    const auto things = kit::furnish(library, b);
    for (int32_t storey = 0; storey < int32_t(b.floors.size()); ++storey) {
        size_t want = 0;
        for (const kit::Instance& i : things)
            if (i.floor == storey)
                for (const kit::Range& r : library.shapes()[i.shape].ranges) want += r.indexCount;
        check(kit::interior(library, b, things, storey).indices.size() == want, std::format("{}: floor {} lacks some of its furniture", what, storey));
    }
}

// Whatever holds things has room for some where they are seen once it stands
// open, however its boards are laid out.
void stored() {
    constexpr glm::vec2 Tin(.033f, .033f);
    constexpr float Tall = .12f;
    double worst = 0;
    int least = 99;
    for (int k = 0; k < FurnitureTypes; ++k)
        for (uint64_t seed = 1; seed <= 24; ++seed) {
            const auto type = FurnitureType(k);
            const auto size = spec(type);
            const kit::FurnitureMake make{type, size.width, size.depth, RoomType::Living, seed, false};
            kit::Library library;
            const kit::FurnitureModel model = kit::furniture(library, make);
            if (!model.holds) continue;
            const std::string what = std::format("{} seed {}", name(type), seed);
            const auto fill = [&] {
                const std::vector<float> all = kit::allOpen(model);
                const auto start = std::chrono::steady_clock::now();
                kit::Storage storage(library, model, all);
                std::vector<glm::vec3> spots;
                while (spots.size() < 8)
                    if (const auto at = storage.put(Tin, Tall)) spots.push_back(*at);
                    else break;
                worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
                for (size_t a = 0; a < spots.size(); ++a)
                    for (size_t b = 0; b < a; ++b)
                        check(std::abs(spots[a].y - spots[b].y) > Tall - .01f || std::max(std::abs(spots[a].x - spots[b].x), std::abs(spots[a].z - spots[b].z)) > 2 * Tin.x - .021f,
                              what + ": two things in one place");
                return int(spots.size());
            };
            const int n = fill();
            least = std::min(least, n);
            check(n >= 4, std::format("{}: room for {} things only", what, n));
        }
    std::printf("Storage: room for at least %d tins, %.1f ms at worst to find it\n", least, worst);
}

} // namespace

int main() try {
    stored();
    for (const Case& c : Cases) {
        Sizes sizes;
        for (int seed = 1; seed <= c.count; ++seed) {
            be::det::Rng rng(be::det::child(uint64_t(seed), 0x0dd + uint64_t(c.kind)));
            Request r;
            r.kind = c.kind;
            r.plot = {rng.range(c.plots[0], c.plots[1]) * Grid, rng.range(c.plots[2], c.plots[3]) * Grid, bit(Side::Front), rng.chance(1, 2) ? bit(Side::Front) : uint8_t(0)};
            r.estate = rng.next(), r.building = rng.next();
            const Building b = generate(r);
            if (b.empty()) continue;
            const std::string what = std::format("{} seed {} on {} x {}", c.what, seed, r.plot.width, r.plot.depth);
            waysUp(b, what);
            doors(b, what, sizes);
            if (c.kind == Kind::Shophouse || c.kind == Kind::SelfBuilt) lines(b, what); // The others stand free.
            views(b, what);
            compare(b, what, sizes);
            if (seed <= 4) furniture(b, what);
        }
        check(sizes.buildings > 0, std::string("No ") + c.what);
        std::printf("%s: %zu buildings; a storey %zu triangles, at most %zu, %zu KB, at most %zu KB, %zu ranges, %zu solid; the stairwells at most %zu, %zu KB; a range at most %zu, %.1f m; %zu leaves\n", c.what,
                    sizes.buildings, sizes.triangles / sizes.storeys, sizes.most, sizes.bytes / sizes.storeys / 1024, sizes.mostBytes / 1024, sizes.ranges, sizes.solid,
                    sizes.wells, sizes.wellBytes / 1024, sizes.largest, double(sizes.widest), sizes.leaves);
    }
    std::puts("Enter tests passed");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "Enter tests failed: %s\n", e.what());
    return 1;
}
