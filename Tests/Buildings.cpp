#include "Core/Deterministic.hpp"
#include "Modules/Building/Building.hpp"
#include "Modules/Building/Validate.hpp"

#include <cstdio>
#include <format>
#include <stdexcept>
#include <string>

namespace {
using namespace be::building;

void check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

// Generates walk-ups on plots of many sizes until `target` households are
// checked, and fails on the first hard-rule violation.
void sweep(int32_t target) {
    be::det::Rng sizes(be::det::child(7, 11));
    int32_t households = 0, buildings = 0, skipped = 0;
    Report all;
    for (uint64_t seed = 1; households < target; ++seed) {
        Request req;
        req.kind = Kind::WalkUp;
        req.plot = {sizes.range(160, 800) * Grid, sizes.range(110, 200) * Grid, 0};
        req.estate = be::det::child(seed, 1);
        req.building = be::det::child(seed, 2);
        const Building b = generate(req);
        if (b.empty()) {
            ++skipped;
            continue;
        }
        const Report rep = validate(b);
        for (int r = 0; r < Rules; ++r) all.violations[size_t(r)] += rep.violations[size_t(r)];
        if (all.first.empty() && !rep.first.empty()) all.first = std::format("seed {}: {}", seed, rep.first);
        households += int32_t(b.households.size());
        ++buildings;
    }
    std::printf("Walk-ups: %d buildings, %d households, %d plots too small\n", buildings, households, skipped);
    for (int r = 0; r < Rules; ++r) std::printf("  %-8s %d\n", name(Rule(r)), all.violations[size_t(r)]);
    check(all.total() == 0, "Hard rule broken, " + all.first);
}

// The validator must catch each kind of broken plan, or a zero count means nothing.
void breakages() {
    const Building good = generate({{300 * Grid, 140 * Grid, 0}, Kind::WalkUp, 5, 6});
    check(!good.empty() && good.floors.size() >= 5 && validate(good).total() == 0, "Sample walk-up is valid");
    auto broken = [&](Rule rule, auto&& edit) {
        Building b = good;
        edit(b);
        check(validate(b).violations[size_t(rule)] > 0, std::string("Validator misses ") + name(rule));
    };
    broken(Rule::Reach, [](Building& b) {
        Floor& f = b.floors[1];
        for (Door& d : f.doors)
            if (f.rooms[size_t(d.to)].type == RoomType::Bedroom) d.to = d.from; // A door into its own room.
    });
    broken(Rule::Window, [](Building& b) { b.floors[2].windows.clear(); });
    broken(Rule::Overlap, [](Building& b) { b.floors[0].rooms[3].box.x1 += Grid; });
    broken(Rule::Tiling, [](Building& b) { b.floors[0].rooms.pop_back(); });
    broken(Rule::Door, [](Building& b) { b.floors[0].doors[0].offset += 100 * Grid; });
    broken(Rule::Storey, [](Building& b) { b.flights.pop_back(); });
    broken(Rule::Storey, [](Building& b) { b.entrances.clear(); });
}

} // namespace

int main() {
    try {
        check(generatorVersion() == GeneratorVersion, "Version");
        check(generate({{150 * Grid, 80 * Grid, 0}, Kind::WalkUp, 1, 1}).empty(), "Too shallow a plot stays empty");
        check(generate({{20005, 15000, 0}, Kind::WalkUp, 1, 1}).empty(), "Off-grid plot stays empty");
        breakages();
        sweep(1000);
    } catch (const std::exception& e) {
        std::printf("Building tests failed: %s\n", e.what());
        return 1;
    }
    std::puts("Building tests passed");
    return 0;
}
