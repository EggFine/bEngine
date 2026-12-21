#include "Core/Deterministic.hpp"
#include "Modules/Building/Building.hpp"
#include "Modules/Building/Text.hpp"
#include "Modules/Building/Validate.hpp"

#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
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
        for (int r = 0; r < Rules; ++r) {
            all.violations[size_t(r)] += rep.violations[size_t(r)];
            if (all.example[size_t(r)].empty() && !rep.example[size_t(r)].empty())
                all.example[size_t(r)] = std::format("seed {}: {}", seed, rep.example[size_t(r)]);
        }
        if (all.first.empty() && !rep.first.empty()) all.first = std::format("seed {}: {}", seed, rep.first);
        households += int32_t(b.households.size());
        ++buildings;
    }
    std::printf("Walk-ups: %d buildings, %d households, %d plots too small\n", buildings, households, skipped);
    for (int r = 0; r < Rules; ++r)
        std::printf("  %-9s %d  %s\n", name(Rule(r)), all.violations[size_t(r)], all.example[size_t(r)].c_str());
    check(all.total() == 0, "Hard rule broken, " + all.first);
}

// The validator must catch each kind of broken plan, or a zero count means nothing.
void breakages() {
    const Building good = generate({{300 * Grid, 140 * Grid, 0}, Kind::WalkUp, 5, 6});
    check(!good.empty() && good.floors.size() >= 5, "Sample walk-up");
    check(validate(good).total() == 0, "Sample walk-up is valid, " + validate(good).first);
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
    broken(Rule::Bearing, [](Building& b) {
        for (Wall& w : b.floors[0].walls) w.bearing = w.bearing && w.exterior();
    });
    broken(Rule::Bearing, [](Building& b) { b.floors[0].walls[0].bearing = false; });
    broken(Rule::Wet, [](Building& b) { b.shafts.pop_back(); });
    broken(Rule::Size, [](Building& b) { b.floors[0].rooms[3].box.x1 = b.floors[0].rooms[3].box.x0 + 1000; });
    broken(Rule::Furniture, [](Building& b) { b.floors[1].furniture[1].box = b.floors[1].furniture[0].box; });
    broken(Rule::Passage, [](Building& b) {
        // A wardrobe across the doorway side of the room, inside its walls.
        Floor& f = b.floors[2];
        const Furniture first = f.furniture[0];
        const Rect c = f.rooms[size_t(first.room)].box;
        f.furniture.clear();
        f.furniture.push_back({FurnitureType::Wardrobe, first.room, {c.x0 + 200, c.y0 + 700, c.x1 - 200, c.y1 - 700},
                               Side::Front});
    });
    broken(Rule::Fitted, [](Building& b) { b.floors[3].furniture.clear(); });
}

// Writes sample buildings as text for Tools/BuildingPlans.py to draw.
int plans(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    const Plot plots[] = {{300 * Grid, 140 * Grid, 0}, {420 * Grid, 160 * Grid, 0}, {560 * Grid, 150 * Grid, 0}};
    int written = 0;
    for (uint64_t seed = 1; seed <= 6; ++seed) {
        const Request req{plots[seed % 3], Kind::WalkUp, be::det::child(seed, 1), be::det::child(seed, 2)};
        const Building b = generate(req);
        if (b.empty()) continue;
        std::ofstream out(dir / std::format("{}_{:02}.txt", name(req.kind), seed));
        write(out, b);
        ++written;
    }
    std::printf("Wrote %d plans to %s\n", written, dir.string().c_str());
    return written > 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--plans") return plans(argv[2]);
    try {
        check(generatorVersion() == GeneratorVersion, "Version");
        check(generate({{150 * Grid, 80 * Grid, 0}, Kind::WalkUp, 1, 1}).empty(), "Too shallow a plot stays empty");
        check(generate({{20005, 15000, 0}, Kind::WalkUp, 1, 1}).empty(), "Off-grid plot stays empty");
        sweep(1000);
        breakages();
    } catch (const std::exception& e) {
        std::printf("Building tests failed: %s\n", e.what());
        return 1;
    }
    std::puts("Building tests passed");
    return 0;
}
