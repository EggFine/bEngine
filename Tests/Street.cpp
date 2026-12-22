#include "Core/Deterministic.hpp"
#include "Modules/Building/Building.hpp"
#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Text.hpp"
#include "Modules/Building/Validate.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

// Street assembly: the plots the world generator lays out, handed to the
// building generator. Every walk-up and self-built plot of a few real towns
// and old city quarters must come out as a building that passes the hard rules.
namespace {
namespace bb = be::building;
namespace bw = be::world;

constexpr uint64_t Seed = 20261221; // The world the world tests use.

void check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

std::vector<const bw::Settlement*> placesOf(bw::Generator& g, bw::Region region, bw::SettlementKind kind, size_t count) {
    std::vector<const bw::Settlement*> out;
    for (int64_t r = 0; r < 40 && out.size() < count; ++r)
        for (int64_t z = -r; z <= r; ++z)
            for (int64_t x = -r; x <= r; ++x)
                if (std::max(std::abs(x), std::abs(z)) == r)
                    for (const bw::Settlement& s : g.settlements(x, z))
                        if (s.kind == kind && g.sample(s.gx, s.gz).region == region && out.size() < count)
                            out.push_back(&s);
    return out;
}

bb::Side sideOf(uint8_t bit) {
    for (int k = 0; k < 4; ++k)
        if (bit == bb::bit(bb::Side(k))) return bb::Side(k);
    return bb::Side::Front;
}

// Plots of the kinds the building generator knows.
bool ours(const bw::Plot& p) {
    return p.building == bw::BuildingType::WalkUp || p.building == bw::BuildingType::SelfBuilt ||
           p.building == bw::BuildingType::Shophouse || p.building == bw::BuildingType::Tower ||
           p.building == bw::BuildingType::Office;
}

// A world plot as a building request. The world measures in decimetres with
// the front along -normal; the building generator in millimetres with the
// front at y = 0, x along the front from the plot's left. Plots of one block
// share an estate seed, so a block of walk-ups shares one design.
bb::Request request(const bw::Plot& p) {
    bb::Request r;
    r.kind = p.building == bw::BuildingType::WalkUp      ? bb::Kind::WalkUp
             : p.building == bw::BuildingType::Shophouse ? bb::Kind::Shophouse
             : p.building == bw::BuildingType::Tower     ? bb::Kind::Tower
             : p.building == bw::BuildingType::Office    ? bb::Kind::Office
                                                         : bb::Kind::SelfBuilt;
    r.plot.width = p.width * 100;
    r.plot.depth = p.depth * 100;
    const std::pair<uint8_t, bb::Side> sides[] = {
        {bw::Front, bb::Side::Front}, {bw::Right, bb::Side::Right}, {bw::Back, bb::Side::Back}, {bw::Left, bb::Side::Left}};
    for (const auto& [world, local] : sides) {
        if (p.frontage & world) r.plot.streets |= bb::bit(local);
        if (p.south & world) r.plot.south = bb::bit(local);
    }
    r.estate = p.block;
    r.building = p.seed;
    return r;
}

struct Tally {
    int64_t plots = 0, built = 0, households = 0, violations = 0;
    int64_t sunny = 0, sunnyCould = 0; // Buildings fronting south, and those whose plot and streets allowed it.
    std::array<int64_t, size_t(bb::Refusal::Count)> refused{};
    std::vector<std::pair<int32_t, int32_t>> refusedSizes; // Width and depth in decimetres.
    double ms = 0;
    std::vector<int32_t> depthUsed; // The house's share of the plot's depth, percent.
    std::string firstViolation;
};

void street() {
    bw::Generator g(Seed);
    Tally tally[5];
    const struct {
        bw::Region region;
        bw::SettlementKind kind;
        size_t count;
        int64_t reach; // Superblocks either side of the centre.
    } places[] = {{bw::Region::OldCity, bw::SettlementKind::City, 2, 2},
                  {bw::Region::Town, bw::SettlementKind::Town, 2, 2},
                  {bw::Region::NewCity, bw::SettlementKind::City, 1, 3}};
    int superblocks = 0;
    for (const auto& k : places)
        for (const bw::Settlement* place : placesOf(g, k.region, k.kind, k.count)) {
            const int64_t ci = bw::floorDiv(place->gx, bw::SuperblockSize), cj = bw::floorDiv(place->gz, bw::SuperblockSize);
            for (int64_t j = cj - k.reach; j <= cj + k.reach; ++j)
                for (int64_t i = ci - k.reach; i <= ci + k.reach; ++i) {
                    const bw::Superblock& sb = g.superblock(i, j);
                    if (!sb.built) continue;
                    ++superblocks;
                    for (const bw::Plot& p : sb.plots) {
                        if (!ours(p)) continue;
                        const bb::Request req = request(p);
                        Tally& t = tally[int(req.kind)];
                        // A tower holds a hundred flats; a hundred towers say enough.
                        if ((req.kind == bb::Kind::Tower || req.kind == bb::Kind::Office) && t.plots >= 100) continue;
                        ++t.plots;
                        const auto start = std::chrono::steady_clock::now();
                        const bb::Building b = bb::generate(req);
                        t.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                        if (b.empty()) {
                            ++t.refused[size_t(b.refusal)];
                            t.refusedSizes.push_back({p.width, p.depth});
                            continue;
                        }
                        ++t.built;
                        t.households += int64_t(b.households.size());
                        const bool turned = b.front == bb::Side::Left || b.front == bb::Side::Right;
                        t.depthUsed.push_back(turned ? b.footprint.width() * 100 / b.plot.width() : b.footprint.depth() * 100 / b.plot.depth());
                        // A front can face south when a stair unit fits with its living rooms
                        // that way, or a house or narrow walk-up has a street on the south edge.
                        const bb::Side sun = sideOf(req.plot.south);
                        const bool across = sun == bb::Side::Left || sun == bb::Side::Right;
                        const int32_t w = across ? req.plot.depth : req.plot.width, d = across ? req.plot.width : req.plot.depth;
                        // A stair unit wins over a narrow walk-up whichever way it has to face.
                        const auto holds = [](int32_t width, int32_t depth) { return width >= bb::StairUnitWidth && depth >= bb::StairUnitDepth; };
                        const bool anyUnit = req.kind == bb::Kind::WalkUp &&
                                             (holds(req.plot.width, req.plot.depth) || holds(req.plot.depth, req.plot.width));
                        // A shophouse keeps its arcade on the main street, the plot's front.
                        const bb::PlotSize least = bb::leastPlot(req.kind);
                        const bool stands = w >= least.width && d >= least.depth;
                        const bool could = req.kind == bb::Kind::Office      ? false // Its entrance goes to the main street.
                                           : req.kind == bb::Kind::Shophouse ? stands && req.plot.south == bb::bit(bb::Side::Front)
                                           : req.kind == bb::Kind::Tower    ? stands
                                           : anyUnit                        ? holds(w, d)
                                                                            : stands && (req.plot.streets & req.plot.south);
                        if (could) {
                            ++t.sunnyCould;
                            t.sunny += b.front == sideOf(req.plot.south);
                        }
                        const bb::Report rep = bb::validate(b);
                        t.violations += rep.total();
                        if (t.firstViolation.empty() && rep.total()) {
                            t.firstViolation = std::format("plot at ({}, {}): {}", p.gx, p.gz, rep.first);
                            // Kept for Tools/BuildingPlans.py, to see what went wrong.
                            std::filesystem::create_directories("out/street/failed");
                            std::ofstream out(std::format("out/street/failed/{}.txt", bb::name(req.kind)));
                            bb::write(out, b);
                        }
                    }
                }
        }
    std::printf("Street assembly over %d superblocks\n", superblocks);
    const char* kinds[] = {"walk-up", "self-built", "shophouse", "tower", "office"};
    for (int k = 0; k < 5; ++k) {
        const Tally& t = tally[k];
        std::string why;
        for (int r = 1; r < int(bb::Refusal::Count); ++r)
            if (t.refused[size_t(r)]) why += std::format(" {} {}", bb::name(bb::Refusal(r)), t.refused[size_t(r)]);
        std::printf("  %s plots: %lld, built %lld (%lld households), refused %lld%s; %lld violations; %.1f ms, %.2f ms each\n",
                    kinds[k], (long long)t.plots, (long long)t.built, (long long)t.households,
                    (long long)(t.plots - t.built), why.c_str(), (long long)t.violations, t.ms,
                    t.plots ? t.ms / double(t.plots) : 0.0);
        std::vector<int32_t> used = t.depthUsed;
        std::ranges::sort(used);
        if (!used.empty())
            std::printf("    depth used by the house: 10%% %d%%, median %d%%, 90%% %d%%\n", used[used.size() / 10], used[used.size() / 2],
                        used[used.size() * 9 / 10]);
        std::printf("    front faces south: %lld of %lld that could\n", (long long)t.sunny, (long long)t.sunnyCould);
        // Refused plots by width in 4 m classes and depth in metres.
        std::array<std::array<int, 10>, 10> grid{};
        for (const auto& [w, d] : t.refusedSizes) ++grid[size_t(std::min(w / 40, 9))][size_t(std::min(d / 10, 9))];
        for (int w = 0; w < 10; ++w) {
            std::string row;
            for (int d = 0; d < 10; ++d) row += std::format("{:6}", grid[size_t(w)][size_t(d)]);
            if (row.find_first_not_of(" 0") != std::string::npos)
                std::printf("    refused width %2d-%2d m by depth in metres 0..9+:%s\n", w * 4, w * 4 + 4, row.c_str());
        }
        if (!t.firstViolation.empty()) std::printf("    first violation: %s\n", t.firstViolation.c_str());
    }
    for (int k = 0; k < 5; ++k) {
        const Tally& t = tally[k];
        check(t.plots > 0, "No plots of a kind in the sample");
        check(t.violations == 0, "A building on a real plot breaks a hard rule");
        // Shophouse plots under 9.9 m deep hold no arcade and stair; the world should not lay them out.
        const int64_t allowed = k == int(bb::Kind::Shophouse) ? t.refused[size_t(bb::Refusal::Shallow)] : 0;
        check(t.built + allowed == t.plots, "A real plot was refused");
        check(t.sunny == t.sunnyCould, "A building that could face south does not");
    }
}

// Writes a square of a town or old city quarter, `size` decimetres across
// around its centre, for Tools/StreetPlan.py: streets, blocks, every plot,
// and the ground floor of each building generated on it, in plot millimetres.
void map(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    bw::Generator g(Seed);
    const struct {
        const char* name;
        bw::Region region;
        bw::SettlementKind kind;
    } places[] = {{"old_city", bw::Region::OldCity, bw::SettlementKind::City}, {"town", bw::Region::Town, bw::SettlementKind::Town},
                  {"new_city", bw::Region::NewCity, bw::SettlementKind::City}};
    constexpr int64_t size = 2600;
    for (const auto& k : places) {
        // Centred on the walk-up or town house plot nearest the town centre:
        // a centre is often a square or a market with no homes on it.
        const bw::Settlement* place = placesOf(g, k.region, k.kind, 1).front();
        int64_t cx = place->gx, cz = place->gz, best = INT64_MAX;
        const int64_t ci = bw::floorDiv(place->gx, bw::SuperblockSize), cj = bw::floorDiv(place->gz, bw::SuperblockSize);
        for (int64_t j = cj - 2; j <= cj + 2; ++j)
            for (int64_t i = ci - 2; i <= ci + 2; ++i)
                for (const bw::Plot& p : g.superblock(i, j).plots) {
                    const int64_t dx = p.gx - place->gx, dz = p.gz - place->gz;
                    if (ours(p) && p.building != bw::BuildingType::Shophouse && dx * dx + dz * dz < best) best = dx * dx + dz * dz, cx = p.gx, cz = p.gz;
                }
        const int64_t x0 = cx - size / 2, z0 = cz - size / 2, x1 = x0 + size, z1 = z0 + size;
        std::ofstream out(dir / std::format("{}.txt", k.name));
        out << "window " << x0 << ' ' << z0 << ' ' << x1 << ' ' << z1 << '\n';
        const int64_t i0 = bw::floorDiv(x0, bw::SuperblockSize), i1 = bw::floorDiv(x1, bw::SuperblockSize);
        const int64_t j0 = bw::floorDiv(z0, bw::SuperblockSize), j1 = bw::floorDiv(z1, bw::SuperblockSize);
        int plots = 0, built = 0;
        for (int64_t j = j0 - 1; j <= j1 + 1; ++j)
            for (int64_t i = i0 - 1; i <= i1 + 1; ++i) {
                const bw::Superblock& sb = g.superblock(i, j);
                if (!sb.built) continue;
                for (const bw::Street& st : sb.streets)
                    out << "street " << st.ax << ' ' << st.az << ' ' << st.bx << ' ' << st.bz << ' '
                        << (st.kind == bw::StreetKind::Arterial ? "arterial" : st.kind == bw::StreetKind::Local ? "local" : "alley")
                        << ' ' << st.width << '\n';
                for (const bw::Block& bl : sb.blocks) {
                    out << "block " << bw::name(bl.use);
                    for (int e = 0; e < 4; ++e) out << ' ' << bl.x[size_t(e)] << ' ' << bl.z[size_t(e)];
                    out << '\n';
                }
                for (const bw::Plot& p : sb.plots) {
                    if (p.gx < x0 - 400 || p.gx > x1 + 400 || p.gz < z0 - 400 || p.gz > z1 + 400) continue;
                    bb::Building b;
                    if (ours(p)) b = bb::generate(request(p));
                    ++plots, built += !b.empty();
                    out << "plot " << p.gx << ' ' << p.gz << ' ' << p.dirX << ' ' << p.dirZ << ' ' << p.width << ' ' << p.depth << ' '
                        << int(p.frontage) << ' ' << bw::name(p.building) << ' ' << int(!b.empty()) << '\n';
                    if (b.empty()) continue;
                    const bb::Floor& f = b.floors[0];
                    for (const bb::Room& r : f.rooms)
                        out << "room " << bb::name(r.type) << ' ' << r.box.x0 << ' ' << r.box.y0 << ' ' << r.box.x1 << ' ' << r.box.y1 << '\n';
                    for (const bb::Wall& w : f.walls)
                        if (!w.removed)
                            out << "wall " << w.x0 << ' ' << w.y0 << ' ' << w.x1 << ' ' << w.y1 << ' ' << int(w.bearing) << ' '
                                << int(w.open) << ' ' << int(w.fence) << '\n';
                    // Doors as their span on the wall line; street doors marked apart.
                    for (const bb::Door& d : f.doors) {
                        const bb::Wall& w = f.walls[size_t(d.wall)];
                        const int32_t a = d.offset, c = d.offset + d.width;
                        const bool v = w.vertical();
                        out << "door " << (v ? w.x0 : w.x0 + a) << ' ' << (v ? w.y0 + a : w.y0) << ' ' << (v ? w.x0 : w.x0 + c) << ' '
                            << (v ? w.y0 + c : w.y0) << ' ' << int(d.from == bb::Outside || d.to == bb::Outside) << '\n';
                    }
                    if (b.floors.size() > 1)
                        for (const bb::Balcony& c : b.floors[1].balconies)
                            out << "balcony " << c.box.x0 << ' ' << c.box.y0 << ' ' << c.box.x1 << ' ' << c.box.y1 << '\n';
                    out << "storeys " << b.floors.size() << '\n';
                }
            }
        std::printf("Wrote %s: %d plots, %d buildings\n", k.name, plots, built);
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--map") {
        map(argv[2]);
        return 0;
    }
    try {
        check(bb::generatorVersion() == bb::GeneratorVersion && bw::generatorVersion() == bw::GeneratorVersion, "Versions");
        street();
    } catch (const std::exception& e) {
        std::printf("Street tests failed: %s\n", e.what());
        return 1;
    }
    std::puts("Street tests passed");
    return 0;
}
