#include "Core/Deterministic.hpp"
#include "Modules/Building/Building.hpp"
#include "Modules/Building/Text.hpp"
#include "Modules/Building/Validate.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <array>
#include <chrono>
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

// The block of a superblock that holds a point, or -1. Blocks are convex and
// counter-clockwise.
int32_t blockOf(const bw::Superblock& sb, int64_t x, int64_t z) {
    for (size_t b = 0; b < sb.blocks.size(); ++b) {
        const bw::Block& k = sb.blocks[b];
        bool inside = true;
        for (int e = 0; e < 4 && inside; ++e) {
            const int64_t ax = k.x[size_t(e)], az = k.z[size_t(e)];
            const int64_t bx = k.x[size_t((e + 1) % 4)], bz = k.z[size_t((e + 1) % 4)];
            inside = (bx - ax) * (z - az) - (bz - az) * (x - ax) >= 0;
        }
        if (inside) return int32_t(b);
    }
    return -1;
}

// A world plot as a building request. The world measures in decimetres with
// the front along -normal; the building generator in millimetres with the
// front at y = 0, x along the front from the plot's left. Plots of one block
// share an estate seed, so a block of walk-ups shares one design.
bb::Request request(const bw::Superblock& sb, const bw::Plot& p) {
    bb::Request r;
    r.kind = p.building == bw::BuildingType::WalkUp ? bb::Kind::WalkUp : bb::Kind::SelfBuilt;
    r.plot.width = p.width * 100;
    r.plot.depth = p.depth * 100;
    const std::pair<uint8_t, bb::Side> sides[] = {
        {bw::Front, bb::Side::Front}, {bw::Right, bb::Side::Right}, {bw::Back, bb::Side::Back}, {bw::Left, bb::Side::Left}};
    for (const auto& [world, local] : sides)
        if (p.frontage & world) r.plot.streets |= bb::bit(local);
    const int32_t block = blockOf(sb, p.gx, p.gz);
    r.estate = be::det::child(be::det::child(sb.settlement, uint64_t(sb.i), uint64_t(sb.j)), uint64_t(block + 1));
    r.building = p.seed;
    return r;
}

struct Tally {
    int64_t plots = 0, built = 0, households = 0, violations = 0;
    std::array<int64_t, size_t(bb::Refusal::Count)> refused{};
    std::vector<std::pair<int32_t, int32_t>> refusedSizes; // Width and depth in decimetres.
    double ms = 0;
    std::string firstViolation;
};

void street() {
    bw::Generator g(Seed);
    Tally tally[2];
    const struct {
        bw::Region region;
        bw::SettlementKind kind;
    } places[] = {{bw::Region::OldCity, bw::SettlementKind::City}, {bw::Region::Town, bw::SettlementKind::Town}};
    int superblocks = 0;
    for (const auto& k : places)
        for (const bw::Settlement* place : placesOf(g, k.region, k.kind, 2)) {
            const int64_t ci = bw::floorDiv(place->gx, bw::SuperblockSize), cj = bw::floorDiv(place->gz, bw::SuperblockSize);
            for (int64_t j = cj - 2; j <= cj + 2; ++j)
                for (int64_t i = ci - 2; i <= ci + 2; ++i) {
                    const bw::Superblock& sb = g.superblock(i, j);
                    if (!sb.built) continue;
                    ++superblocks;
                    for (const bw::Plot& p : sb.plots) {
                        if (p.building != bw::BuildingType::WalkUp && p.building != bw::BuildingType::SelfBuilt) continue;
                        const bb::Request req = request(sb, p);
                        Tally& t = tally[req.kind == bb::Kind::WalkUp ? 0 : 1];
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
                        const bb::Report rep = bb::validate(b);
                        t.violations += rep.total();
                        if (t.firstViolation.empty() && rep.total()) {
                            t.firstViolation = std::format("plot at ({}, {}): {}", p.gx, p.gz, rep.first);
                            // Kept for Tools/BuildingPlans.py, to see what went wrong.
                            std::filesystem::create_directories("out/street/failed");
                            std::ofstream out(std::format("out/street/failed/{}.txt", req.kind == bb::Kind::WalkUp ? "walkup" : "house"));
                            bb::write(out, b);
                        }
                    }
                }
        }
    std::printf("Street assembly over %d superblocks\n", superblocks);
    const char* kinds[] = {"walk-up", "self-built"};
    for (int k = 0; k < 2; ++k) {
        const Tally& t = tally[k];
        std::string why;
        for (int r = 1; r < int(bb::Refusal::Count); ++r)
            if (t.refused[size_t(r)]) why += std::format(" {} {}", bb::name(bb::Refusal(r)), t.refused[size_t(r)]);
        std::printf("  %s plots: %lld, built %lld (%lld households), refused %lld%s; %lld violations; %.1f ms, %.2f ms each\n",
                    kinds[k], (long long)t.plots, (long long)t.built, (long long)t.households,
                    (long long)(t.plots - t.built), why.c_str(), (long long)t.violations, t.ms,
                    t.plots ? t.ms / double(t.plots) : 0.0);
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
    for (const Tally& t : tally) {
        check(t.plots > 0, "No plots of a kind in the sample");
        check(t.violations == 0, "A building on a real plot breaks a hard rule");
        check(t.built == t.plots, "A real plot was refused");
    }
}

} // namespace

int main() {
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
