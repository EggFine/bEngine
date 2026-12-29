#include "Core/Deterministic.hpp"
#include "Modules/Building/Building.hpp"
#include "Modules/Building/Exterior.hpp"
#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Text.hpp"
#include "Modules/Building/Validate.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
#include <set>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
using namespace be::building;

void check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

// Diversity and size statistics for the households of one kind.
struct Stats {
    std::set<uint64_t> topologies, plans;
    std::vector<int32_t> areas; // Square metres per household.
    std::vector<int32_t> halls; // Square decimetres of the largest hall of each household that has one.

    // A Weisfeiler-Lehman style key of the room graph: rooms labelled by type,
    // refined twice by their neighbours through doors and stairs, then the
    // sorted labels hashed. Plans that differ only in sizes share a key.
    void add(const Building& b) {
        for (size_t h = 0; h < b.households.size(); ++h) {
            const Household& hh = b.households[h];
            std::vector<RoomRef> rooms = hh.rooms;
            auto index = [&](int32_t floor, int32_t room) {
                for (size_t i = 0; i < rooms.size(); ++i)
                    if (rooms[i].floor == floor && rooms[i].room == room) return int32_t(i);
                return -1;
            };
            std::vector<std::vector<int32_t>> next(rooms.size());
            std::vector<uint64_t> label(rooms.size());
            int64_t area = 0, hall = 0;
            uint64_t plan = 0;
            for (size_t i = 0; i < rooms.size(); ++i) {
                const Floor& f = b.floors[size_t(rooms[i].floor)];
                const Room& room = f.rooms[size_t(rooms[i].room)];
                label[i] = uint64_t(room.type) + 1;
                area += room.box.area();
                if (room.type == RoomType::Hall) hall = std::max<int64_t>(hall, room.box.area() / 10'000);
                plan = be::det::hash(plan ^ be::det::hash(uint64_t(room.type) << 40 | uint64_t(room.box.width()) << 20 |
                                                          uint64_t(room.box.depth())));
                for (const Door& d : f.doors) {
                    const int32_t other = d.from == rooms[i].room ? d.to : d.to == rooms[i].room ? d.from : -2;
                    if (other == -2) continue;
                    const int32_t j = other < 0 ? -1 : index(rooms[i].floor, other);
                    next[i].push_back(j); // -1 stands for the way in from outside or the stair.
                }
            }
            for (const Flight& s : b.flights) {
                const int32_t a = index(s.floor, s.lower), c = index(s.floor + 1, s.upper);
                if (a >= 0 && c >= 0) next[size_t(a)].push_back(c), next[size_t(c)].push_back(a);
            }
            for (int round = 0; round < 2; ++round) {
                std::vector<uint64_t> refined(rooms.size());
                for (size_t i = 0; i < rooms.size(); ++i) {
                    std::vector<uint64_t> around;
                    for (int32_t j : next[i]) around.push_back(j < 0 ? 0 : label[size_t(j)]);
                    std::ranges::sort(around);
                    uint64_t k = be::det::hash(label[i]);
                    for (uint64_t a : around) k = be::det::hash(k ^ a);
                    refined[i] = k;
                }
                label = refined;
            }
            std::ranges::sort(label);
            uint64_t key = 0;
            for (uint64_t l : label) key = be::det::hash(key ^ l);
            topologies.insert(key);
            plans.insert(plan ^ key);
            areas.push_back(int32_t(area / 1'000'000));
            if (hall) halls.push_back(int32_t(hall));
        }
    }

    void print() {
        std::ranges::sort(areas);
        const auto at = [&](size_t percent) { return areas[std::min(areas.size() - 1, areas.size() * percent / 100)]; };
        std::printf("  %zu topologies, %zu distinct plans; area m2: min %d, 10%% %d, median %d, 90%% %d, max %d\n",
                    topologies.size(), plans.size(), areas.front(), at(10), at(50), at(90), areas.back());
        std::ranges::sort(halls);
        if (!halls.empty())
            std::printf("  largest hall m2: median %.1f, 90%% %.1f, max %.1f\n", halls[halls.size() / 2] / 100.0,
                        halls[halls.size() * 9 / 10] / 100.0, halls.back() / 100.0);
        std::string bars = "  area histogram:";
        for (int32_t from = areas.front() / 20 * 20; from <= areas.back(); from += 20) {
            int32_t n = 0;
            for (int32_t a : areas) n += a >= from && a < from + 20;
            bars += std::format(" {}-{}:{}", from, from + 20, n);
        }
        std::puts(bars.c_str());
    }
};

// Adds one building's report to a tally, keeping the first example of each
// rule and the first broken building for Tools/BuildingPlans.py.
void collect(Report& all, const Report& rep, const std::string& where, const Building& b) {
    for (size_t r = 0; r < size_t(Rules); ++r) {
        all.violations[r] += rep.violations[r];
        if (all.example[r].empty() && !rep.example[r].empty()) all.example[r] = std::format("{}: {}", where, rep.example[r]);
    }
    if (!all.first.empty() || rep.first.empty()) return;
    all.first = std::format("{}: {}", where, rep.first);
    std::filesystem::create_directories("out/buildings/failed");
    std::ofstream out(std::format("out/buildings/failed/{}.txt", name(b.kind)));
    write(out, b);
}

// Any plot at all: every size from too small to far too large, streets on any
// edges and south on any side. A plot is refused only below the least size of
// its kind, and whatever is built passes every rule.
Report anywhere(Kind kind, int32_t plots) {
    be::det::Rng rng(be::det::child(23, uint64_t(kind)));
    Report all;
    std::array<int32_t, size_t(Refusal::Count)> refused{};
    int32_t built = 0;
    for (int32_t i = 0; i < plots; ++i) {
        // Half the plots close to the least sizes, where layouts are tightest.
        const bool small = rng.chance(1, 2);
        Plot plot{rng.range(30, small ? 120 : 700) * Grid, rng.range(40, small ? 160 : 500) * Grid, uint8_t(rng.below(16)),
                  rng.chance(1, 5) ? uint8_t(0) : bit(Side(rng.below(4)))};
        const Building b = generate({plot, kind, rng.next(), rng.next()});
        if (b.empty()) {
            ++refused[size_t(b.refusal)];
            const PlotSize least = leastPlot(kind);
            check(plot.width < least.width || plot.depth < least.depth || !(plot.streets & bit(Side::Front)),
                  std::format("{} refuses a {}x{} plot", name(kind), plot.width, plot.depth));
            continue;
        }
        ++built;
        collect(all, validate(b), std::format("plot {}x{} streets {} south {}", plot.width, plot.depth, plot.streets, plot.south), b);
    }
    std::string why;
    for (int r = 1; r < int(Refusal::Count); ++r)
        if (refused[size_t(r)]) why += std::format(" {} {}", name(Refusal(r)), refused[size_t(r)]);
    std::printf("Any plot, %s: %d plots, %d built, refused%s; %d violations\n", name(kind), plots, built, why.c_str(), all.total());
    for (int r = 0; r < Rules; ++r)
        if (all.violations[size_t(r)]) std::printf("  %-9s %d  %s\n", name(Rule(r)), all.violations[size_t(r)], all.example[size_t(r)].c_str());
    return all;
}

// Shophouses of every width on plots about as deep as the deep plan needs,
// where one plan gives way to another.
Report edges() {
    Report all;
    int32_t built = 0;
    for (int32_t width = ShophouseWidth; width <= HouseWidth; width += Grid)
        for (int32_t depth = DeepShophouse - 2 * Grid; depth <= DeepShophouse + 12 * Grid; depth += 2 * Grid) {
            const Plot plot{width, depth, bit(Side::Front)};
            const Building b = generate({plot, Kind::Shophouse, uint64_t(depth), uint64_t(width) * 31 + uint64_t(depth)});
            check(b.empty() != holdsShophouse(width, depth), std::format("A shophouse on a {}x{} plot", width, depth));
            if (b.empty()) continue;
            ++built;
            collect(all, validate(b), std::format("plot {}x{}", width, depth), b);
        }
    std::printf("Shophouses where the plans change: %d built; %d violations\n", built, all.total());
    return all;
}

// Generates buildings of a kind on plots of many sizes until `target`
// households are checked, and fails on any hard-rule violation.
void sweep(Kind kind, int32_t target) {
    be::det::Rng sizes(be::det::child(7, 11 + uint64_t(kind)));
    int32_t households = 0, buildings = 0, skipped = 0, renovated = 0;
    std::array<int32_t, Archetypes> archetypes{};
    Report all;
    Stats stats;
    for (uint64_t seed = 1; households < target; ++seed) {
        Request req;
        req.kind = kind;
        req.plot = kind == Kind::WalkUp      ? Plot{sizes.range(160, 800) * Grid, sizes.range(110, 200) * Grid, 0}
                   : kind == Kind::Tower     ? Plot{sizes.range(230, 380) * Grid, sizes.range(180, 300) * Grid, bit(Side::Front), bit(Side(sizes.below(4)))}
                   : kind == Kind::Office    ? Plot{sizes.range(228, 620) * Grid, sizes.range(150, 420) * Grid, bit(Side::Front), bit(Side(sizes.below(4)))}
                   : kind == Kind::Shophouse ? Plot{sizes.range(45, 80) * Grid, sizes.range(80, 240) * Grid, bit(Side::Front)}
                                             : Plot{sizes.range(50, 200) * Grid, sizes.range(50, 200) * Grid,
                                                    uint8_t(sizes.chance(9, 10) ? bit(Side(sizes.below(4))) : 0)};
        if (kind == Kind::WalkUp && sizes.chance(1, 2)) req.plot.streets = bit(Side(sizes.below(4)));
        req.estate = be::det::child(seed, 1);
        req.building = be::det::child(seed, 2);
        const Building b = generate(req);
        if (b.empty()) {
            ++skipped;
            continue;
        }
        collect(all, validate(b), std::format("seed {}", seed), b);
        households += int32_t(b.households.size());
        stats.add(b);
        for (const Household& h : b.households) {
            renovated += h.renovations > 0;
            ++archetypes[size_t(h.occupants.archetype)];
            check(h.occupants.seed != 0 && (h.occupants.members > 0) == (h.occupants.archetype != Archetype::Vacant),
                  "Occupants fit their archetype");
        }
        ++buildings;
    }
    std::printf("%s: %d buildings, %d households (%d renovated), %d plots too small\n", name(kind), buildings, households,
                renovated, skipped);
    stats.print();
    std::string mix = "  occupants:";
    for (int a = 0; a < Archetypes; ++a) mix += std::format(" {} {}", name(Archetype(a)), archetypes[size_t(a)]);
    std::puts(mix.c_str());
    for (int r = 0; r < Rules; ++r)
        std::printf("  %-9s %d  %s\n", name(Rule(r)), all.violations[size_t(r)], all.example[size_t(r)].c_str());
    check(all.total() == 0, "Hard rule broken, " + all.first);
}

// Fixed requests must build exactly the same buildings on every machine and
// in every run. The expected value changes only with GeneratorVersion.
void determinism() {
    uint64_t all = 0;
    for (uint64_t seed = 1; seed <= 36; ++seed) {
        const Kind kind = seed <= 16 ? Kind::WalkUp : seed <= 24 ? Kind::SelfBuilt : seed <= 28 ? Kind::Shophouse : seed <= 32 ? Kind::Tower : Kind::Office;
        const Plot plot = kind == Kind::WalkUp ? Plot{int32_t(200 + seed * 37 % 500) * Grid, int32_t(120 + seed * 13 % 80) * Grid, 0}
                          : kind == Kind::Office ? Plot{int32_t(230 + seed * 71 % 270) * Grid, int32_t(160 + seed * 53 % 220) * Grid, bit(Side::Front), bit(Side::Front)}
                          : kind == Kind::Tower ? Plot{int32_t(230 + seed * 31 % 110) * Grid, int32_t(200 + seed * 17 % 80) * Grid, bit(Side::Front), bit(Side::Front)}
                          : kind == Kind::SelfBuilt ? Plot{int32_t(60 + seed * 7 % 60) * Grid, int32_t(95 + seed * 11 % 60) * Grid,
                                                           uint8_t(seed % 3 ? bit(Side::Front) : 0)}
                                                    : Plot{int32_t(45 + seed * 7 % 35) * Grid, int32_t(90 + seed * 23 % 150) * Grid,
                                                           bit(Side::Front)};
        const Request req{plot, kind, be::det::child(seed, 1), be::det::child(seed, 2)};
        const uint64_t once = digest(generate(req)), twice = digest(generate(req));
        check(once == twice, std::format("Seed {} builds two different buildings", seed));
        all = be::det::hash(all ^ once);
    }
    constexpr uint64_t expected = 0x0c024ae97077e85b;
    std::printf("Digest of 16 walk-ups, 8 self-built houses, 4 shophouses, 4 towers and 4 offices: %016llx\n", static_cast<unsigned long long>(all));
    check(all == expected, std::format("Generated buildings changed: digest {:016x}, raise GeneratorVersion and the "
                                       "expected value",
                                       all));
}

// Time to generate one six-storey walk-up with every floor laid out and furnished.
void timing() {
    Request req{{420 * Grid, 160 * Grid, 0}, Kind::WalkUp, 0, 0};
    Building sample;
    for (uint64_t seed = 1; sample.floors.size() != 6; ++seed) {
        req.estate = be::det::child(seed, 1);
        req.building = be::det::child(seed, 2);
        sample = generate(req);
    }
    // Other work on the machine only ever slows a run down, so the fastest of
    // many runs is the steadiest figure; the median shows the spread.
    constexpr int runs = 40;
    uint64_t sink = 0;
    auto time = [&](auto&& work) {
        std::vector<double> ms;
        for (int i = 0; i < runs; ++i) {
            const auto start = std::chrono::steady_clock::now();
            sink ^= work();
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        std::ranges::sort(ms);
        return std::pair{ms.front(), ms[ms.size() / 2]};
    };
    const auto [fast, median] = time([&] { return generate(req).floors.size(); });
    const auto [partFast, partMedian] = time([&] { return components(sample).size(); });
    const auto [outFast, outMedian] = time([&] { return exterior(sample).size(); });
    std::printf("Its exterior: %.3f ms for %zu fittings (median %.3f)\n", outFast, exterior(sample).size(), outMedian);
    std::printf("Six-storey walk-up with %zu households: %.2f ms to generate (median %.2f), %.3f ms for its %zu parts "
                "(median %.3f) (%llu)\n",
                sample.households.size(), fast, median, partFast, components(sample).size(), partMedian,
                static_cast<unsigned long long>(sink));
}

// Front doors face the street whichever plot edge it runs along.
void orientation() {
    auto onEdge = [](const Building& b, int32_t door, Side side) {
        const Floor& f = b.floors[0];
        const Wall& w = f.walls[size_t(f.doors[size_t(door)].wall)];
        const Rect& r = b.footprint;
        return side == Side::Front ? !w.vertical() && w.y0 == r.y0 : side == Side::Back ? !w.vertical() && w.y0 == r.y1
               : side == Side::Left ? w.vertical() && w.x0 == r.x0 : w.vertical() && w.x0 == r.x1;
    };
    for (int s = 0; s < 4; ++s) {
        const Side side = Side(s);
        for (uint64_t seed = 1; seed <= 20; ++seed) {
            const Building house = generate({{140 * Grid, 140 * Grid, bit(side)}, Kind::SelfBuilt, seed, seed * 7});
            check(validate(house).total() == 0, "Turned house is valid, " + validate(house).first);
            for (const Household& h : house.households)
                if (h.floor == 0) check(onEdge(house, h.entrance, side), std::format("House door faces the street {}", s));
        }
    }
    // With a south edge known, a walk-up turns its living rooms and balconies
    // to it where it fits, and a house fronts its sunniest street.
    for (int s = 0; s < 4; ++s) {
        const Side sun = Side(s);
        Plot plot{300 * Grid, 300 * Grid, bit(Side::Front), bit(sun)};
        const Building flats = generate({plot, Kind::WalkUp, 5, uint64_t(s)});
        check(validate(flats).total() == 0 && flats.front == sun, std::format("Walk-up living rooms face south {}", s));
        for (const Floor& f : flats.floors)
            for (const Balcony& c : f.balconies) {
                const Rect& r = flats.footprint;
                const bool on = sun == Side::Front ? c.box.y1 == r.y0 : sun == Side::Back ? c.box.y0 == r.y1
                                : sun == Side::Left ? c.box.x1 == r.x0 : c.box.x0 == r.x1;
                check(on, "Balconies on the south facade");
            }
        plot.streets = uint8_t(bit(Side::Front) | bit(sun));
        plot.width = plot.depth = 140 * Grid;
        const Building house = generate({plot, Kind::SelfBuilt, 5, uint64_t(s)});
        check(validate(house).total() == 0 && house.front == sun, std::format("House fronts its south street {}", s));
    }
    const Building block = generate({{420 * Grid, 160 * Grid, bit(Side::Front)}, Kind::WalkUp, 3, 4});
    check(validate(block).total() == 0, "Turned walk-up is valid");
    for (int32_t door : block.entrances) check(onEdge(block, door, Side::Front), "Stair doors face the street");
}

// Parts cover the model one to one: a part per standing wall piece, door,
// window and flight, every box solid and every wall on the grid.
void parts() {
    for (const Kind kind : {Kind::WalkUp, Kind::SelfBuilt, Kind::Shophouse, Kind::Tower, Kind::Office}) {
        const Plot plot = kind == Kind::Tower ? Plot{300 * Grid, 250 * Grid, bit(Side::Front)}
                          : kind == Kind::Office ? Plot{420 * Grid, 300 * Grid, bit(Side::Front)}
                          : kind == Kind::WalkUp      ? Plot{420 * Grid, 160 * Grid, 0}
                          : kind == Kind::SelfBuilt ? Plot{90 * Grid, 140 * Grid, bit(Side::Front)}
                                                    : Plot{60 * Grid, 200 * Grid, bit(Side::Front)};
        const Building b = generate({plot, kind, 3, 4});
        const std::vector<Component> list = components(b);
        std::array<int32_t, Parts> count{};
        for (const Component& c : list) {
            ++count[size_t(c.part)];
            check(!c.box.empty() && c.bottom < c.top, std::format("Solid {} part", name(c.part)));
        }
        int32_t walls = 0, doors = 0, windows = 0, beams = 0, arcades = 0, fences = 0;
        int64_t roofed = 0, topped = 0; // Area of roofs, and of storeys with nothing built on them.
        for (const Floor& f : b.floors) {
            for (const Wall& w : f.walls) {
                walls += !w.removed && !w.open && !w.fence;
                fences += w.fence;
                beams += w.open && w.bearing;
                arcades += w.open && w.bearing && w.exterior();
                check(w.x0 % Grid == 0 && w.y0 % Grid == 0 && w.x1 % Grid == 0 && w.y1 % Grid == 0, "Walls on the grid");
            }
            for (const Door& d : f.doors) doors += !f.walls[size_t(d.wall)].removed && !f.walls[size_t(d.wall)].open;
            windows += int32_t(f.windows.size());
        }
        // Upper storeys stand on lower ones, so roofs cover the ground floor's rooms once over.
        for (const Component& c : list)
            if (c.part == Part::Roof) roofed += c.box.area();
        for (const Room& r : b.floors[0].rooms)
            if (!openAir(r.type)) topped += r.box.area();
        check(roofed == topped, "Roofs cover every room below the sky once");
        const auto n = [&](Part p) { return count[size_t(p)]; };
        check(n(Part::Fence) == fences, "A part per garden wall");
        check(n(Part::BearingWall) + n(Part::Partition) == walls, "A part per wall piece");
        check(n(Part::Door) + n(Part::Opening) + n(Part::Shutter) + n(Part::Gate) + n(Part::LiftDoor) == doors, "A part per door");
        check(n(Part::Window) == windows && n(Part::Stair) == int32_t(std::ranges::count(b.flights, false, &Flight::lift)), "A part per window and flight");
        check(n(Part::Beam) == beams && n(Part::Column) == 2 * arcades, "A beam per open wall, on two columns along an arcade");
        check(kind != Kind::Shophouse || arcades == 1, "A shophouse's arcade front is a beam");
        int32_t balconies = 0, columns = 0;
        for (const Floor& f : b.floors) balconies += int32_t(f.balconies.size()), columns += int32_t(f.columns.size());
        check(n(Part::FrameColumn) == columns && (columns > 0) == b.framed, "A part per column of a frame");
        check(n(Part::Railing) == n(Part::Stair) + 3 * balconies, "Railings on three sides of each balcony");
        std::string line = std::format("{} parts for a {}-storey {}:", list.size(), b.floors.size(), name(kind));
        for (int p = 0; p < Parts; ++p)
            if (count[size_t(p)]) line += std::format(" {} {}", name(Part(p)), count[size_t(p)]);
        std::puts(line.c_str());
    }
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
    broken(Rule::Reach, [](Building& b) {
        // A previous household's traversal must not make its rooms reachable.
        b.households.at(1).rooms.push_back(b.households.at(0).rooms.at(0));
    });
    broken(Rule::Window, [](Building& b) { b.floors[2].windows.clear(); });
    broken(Rule::Overlap, [](Building& b) { b.floors[0].rooms[3].box.x1 += Grid; });
    broken(Rule::Tiling, [](Building& b) { b.floors[0].rooms.pop_back(); });
    broken(Rule::Door, [](Building& b) { b.floors[0].doors[0].offset += 100 * Grid; });
    broken(Rule::Door, [](Building& b) {
        const Door d = b.floors[1].doors[0];
        b.floors[1].windows.push_back({d.wall, d.offset, d.width}); // A window over a door.
    });
    broken(Rule::Storey, [](Building& b) { b.flights.pop_back(); });
    broken(Rule::Storey, [](Building& b) { b.entrances.clear(); });
    broken(Rule::Bearing, [](Building& b) {
        for (Wall& w : b.floors[0].walls) w.bearing = w.bearing && w.exterior();
    });
    broken(Rule::Bearing, [](Building& b) { b.floors[0].walls[0].bearing = false; });
    broken(Rule::Wet, [](Building& b) { b.shafts.pop_back(); });
    broken(Rule::Size, [](Building& b) { b.floors[0].rooms[3].box.x1 = b.floors[0].rooms[3].box.x0 + 1000; });
    broken(Rule::Furniture, [](Building& b) { b.floors[1].furniture[1].box = b.floors[1].furniture[0].box; });
    broken(Rule::Furniture, [](Building& b) {
        auto& items = b.floors[1].furniture;
        items.push_back(items.front());
    });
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
    // A storey too low to walk under the stair of the next, and a well too short to turn round in.
    broken(Rule::Stairs, [](Building& b) { b.floors[1].height = 2000; });
    broken(Rule::Stairs, [](Building& b) {
        for (Room& r : b.floors[1].rooms)
            if (r.type == RoomType::Stair) r.box.y1 -= 1500;
    });
    // A door half way up.
    broken(Rule::Stairs, [](Building& b) {
        Floor& f = b.floors[2];
        for (Door& d : f.doors)
            if (d.from >= 0 && f.rooms[size_t(d.from)].type == RoomType::Stair) d.offset += 1500;
    });
    broken(Rule::Balcony, [](Building& b) { b.floors[1].balconies[0].box = b.floors[1].rooms[2].box; });
    broken(Rule::Window, [](Building& b) { b.floors[1].walls[size_t(b.floors[1].windows[0].wall)].party = true; });
    broken(Rule::Tiling, [](Building& b) { b.floors[1].outline[0].x1 += Grid; });
    broken(Rule::Removal, [](Building& b) {
        for (Wall& w : b.floors[1].walls) w.removed = w.removed || (w.bearing && !w.exterior());
    });
    const Building tower = generate({{300 * Grid, 250 * Grid, bit(Side::Front)}, Kind::Tower, 5, 6});
    check(tower.floors.size() > 18 && validate(tower).total() == 0, "Sample tower is valid, " + validate(tower).first);
    auto fallen = [&](Rule rule, auto&& edit) {
        Building b = tower;
        edit(b);
        check(validate(b).violations[size_t(rule)] > 0, std::string("Validator misses in a tower ") + name(rule));
    };
    // One stair out of two walled up, then both.
    const auto wallUp = [](Building& b, int32_t stairs) {
        Floor& f = b.floors[9];
        for (Door& d : f.doors)
            if (d.to >= 0 && f.rooms[size_t(d.to)].type == RoomType::Stair && stairs-- > 0) d.to = d.from;
    };
    fallen(Rule::Egress, [&](Building& b) { wallUp(b, 1); });
    fallen(Rule::Egress, [&](Building& b) { wallUp(b, 2); });
    // Lifts alone do not make a floor reachable.
    fallen(Rule::Storey, [](Building& b) { std::erase_if(b.flights, [](const Flight& s) { return !s.lift; }); });
    for (const uint64_t seed : {5, 6, 7, 8}) {
        const Building office = generate({{420 * Grid, 300 * Grid, bit(Side::Front)}, Kind::Office, 5, seed});
        check(!office.empty() && validate(office).total() == 0, "Sample office is valid, " + validate(office).first);
        const auto wrong = [&](Rule rule, const char* what, auto&& edit) {
            Building b = office;
            edit(b);
            check(validate(b).violations[size_t(rule)] > 0, std::string("Validator misses in an office ") + what);
        };
        wrong(Rule::Bearing, "a column in the air", [](Building& b) { b.floors[1].columns.erase(b.floors[1].columns.begin()); });
        wrong(Rule::Bearing, "a facade nothing carries", [](Building& b) { for (Floor& f : b.floors) f.columns.clear(); });
        wrong(Rule::Bearing, "a frame that is none", [](Building& b) { b.framed = false; });
        wrong(Rule::Egress, "a single stair", [](Building& b) {
            Floor& f = b.floors[3];
            for (Door& d : f.doors)
                if (d.to >= 0 && f.rooms[size_t(d.to)].type == RoomType::Stair) {
                    d.to = d.from;
                    break;
                }
        });
        wrong(Rule::Wet, "restrooms without pipes", [](Building& b) { b.shafts.clear(); });
        wrong(Rule::Furniture, "a desk in a column", [](Building& b) {
            Floor& f = b.floors[1];
            for (Furniture& i : f.furniture)
                if (i.type == FurnitureType::Workstation) f.columns.push_back(i.box);
        });
        wrong(Rule::Window, "a dark office", [](Building& b) { b.floors[2].windows.clear(); });
    }
}

// The validator must catch fittings out of place too.
void misfits() {
    const Building b = generate({{420 * Grid, 160 * Grid, 0}, Kind::WalkUp, 5, 6});
    const std::vector<Fitting> good = exterior(b);
    const auto find = [&](Fixture type) {
        for (size_t i = 0; i < good.size(); ++i)
            if (good[i].type == type) return i;
        throw std::runtime_error(std::string("The sample has no ") + name(type));
    };
    const auto broken = [&](Rule rule, const char* what, auto&& edit) {
        std::vector<Fitting> list = good;
        edit(list);
        Report rep;
        checkExterior(b, list, rep);
        check(rep.violations[size_t(rule)] > 0, std::string("Validator misses ") + what);
    };
    Report rep;
    checkExterior(b, good, rep);
    check(rep.total() == 0, "Sample exterior is valid, " + rep.first);
    const size_t unit = find(Fixture::AirConditioner), pipe = find(Fixture::Downpipe), sash = find(Fixture::Sash);
    broken(Rule::Bounds, "a unit out of the plot", [&](auto& l) { l[unit].box.y0 = -300; });
    broken(Rule::Clear, "a pipe across a window", [&](auto& l) {
        l[pipe].box = l[sash].box, l[pipe].floor = l[sash].floor, l[pipe].bottom = l[sash].bottom, l[pipe].top = l[sash].top;
    });
    broken(Rule::Clear, "two units in one place", [&](auto& l) { l.push_back(l[unit]); });
    broken(Rule::Held, "a unit in the air", [&](auto& l) { l[unit].box.x0 += 100000, l[unit].box.x1 += 100000; });
    broken(Rule::Held, "a window without a sash", [&](auto& l) { l.erase(l.begin() + std::ptrdiff_t(sash)); });
}

// An estate shares its design, its households differ, and houses go their own way.
void exteriors() {
    const auto count = [](const Building& b) {
        std::array<int32_t, Fixtures> n{};
        for (const Fitting& x : exterior(b)) ++n[size_t(x.type)];
        return n;
    };
    // Style of the shared parts: the stair windows, the balcony fronts and the roof.
    const auto design = [](const Building& b) {
        std::set<std::pair<int, int>> out;
        for (const Fitting& x : exterior(b))
            if ((x.type == Fixture::Sash && x.household < 0) || x.type == Fixture::WaterTank || (x.type == Fixture::Apron && x.style != style::Panel))
                out.insert({int(x.type), int(x.style)});
        return out;
    };
    for (const Kind kind : {Kind::WalkUp, Kind::Tower}) {
        const Plot plot = kind == Kind::Tower ? Plot{300 * Grid, 250 * Grid, bit(Side::Front)} : Plot{420 * Grid, 160 * Grid, 0};
        for (uint64_t estate = 1; estate <= 12; ++estate) {
            const Building a = generate({plot, kind, estate, 1}), c = generate({plot, kind, estate, 2});
            check(design(a) == design(c), std::format("Estate {} shares its design", estate));
            std::set<std::vector<int32_t>> ways; // How many of what each household has put up.
            std::vector<std::vector<int32_t>> homes(a.households.size(), std::vector<int32_t>(size_t(Fixtures)));
            for (const Fitting& x : exterior(a))
                if (x.household >= 0) ++homes[size_t(x.household)][size_t(x.type)];
            ways.insert(homes.begin(), homes.end());
            check(ways.size() * 5 >= std::min<size_t>(a.households.size(), 40), std::format("Homes of estate {} differ: {} ways", estate, ways.size()));
        }
    }
    for (const Kind kind : {Kind::WalkUp, Kind::SelfBuilt, Kind::Shophouse, Kind::Tower, Kind::Office}) {
        const Plot plot = kind == Kind::Office      ? Plot{420 * Grid, 300 * Grid, bit(Side::Front)}
                          : kind == Kind::Tower     ? Plot{300 * Grid, 250 * Grid, bit(Side::Front)}
                          : kind == Kind::WalkUp    ? Plot{420 * Grid, 160 * Grid, 0}
                          : kind == Kind::SelfBuilt ? Plot{90 * Grid, 140 * Grid, bit(Side::Front)}
                                                    : Plot{60 * Grid, 200 * Grid, bit(Side::Front)};
        std::array<int32_t, Fixtures> total{};
        int32_t accessibleHeads = 0;
        constexpr int32_t Samples = 40;
        for (uint64_t seed = 1; seed <= Samples; ++seed) {
            const Building b = generate({plot, kind, seed, seed * 3});
            const auto n = count(b);
            // Stairs that reach a real roof room no longer get a duplicate
            // exterior fitting. Count only heads with a door onto the roof.
            if (b.attic) {
                const auto& attic = b.floors.back();
                for (size_t i = 0; i < b.roofStairs.size(); ++i) {
                    check(attic.rooms.at(i).type == RoomType::Stair &&
                          std::ranges::any_of(attic.doors, [i](const Door& d) { return d.from == Outside && d.to == int32_t(i); }),
                          std::format("{} seed {}: missing roof access", name(kind), seed));
                    ++accessibleHeads;
                }
            }
            check(n[size_t(Fixture::Shutter)] == int32_t(std::ranges::count(components(b), Part::Shutter, &Component::part)), "A shutter for every shop front");
            check(n[size_t(Fixture::Crest)] <= 1, "One crest at most, over the street");
            for (size_t i = 0; i < n.size(); ++i) total[i] += n[i];
        }
        std::string line = std::format("Fittings on a {}, mean of {}:", name(kind), Samples);
        for (int i = 0; i < Fixtures; ++i)
            if (total[size_t(i)]) line += std::format(" {} {:.1f}", name(Fixture(i)), double(total[size_t(i)]) / Samples);
        std::puts(line.c_str());
        check(accessibleHeads + total[size_t(Fixture::StairHead)] > 0, std::format("No {} has a stair head", name(kind)));
        for (const Fixture x : {Fixture::Sash, Fixture::Grille, Fixture::AirConditioner, Fixture::Downpipe, Fixture::WaterTank})
            check(total[size_t(x)] > 0, std::format("No {} has a {}", name(kind), name(x)));
    }
}

// Offices of all heights and facades, each with what belongs to it.
void offices() {
    std::array<int32_t, size_t(Cladding::Count)> clad{};
    int32_t low = 0, high = 0;
    for (uint64_t seed = 1; seed <= 80; ++seed) {
        const Building b = generate({{420 * Grid, 320 * Grid, bit(Side::Front)}, Kind::Office, seed, seed * 7});
        const std::vector<Fitting> all = exterior(b);
        const auto count = [&](Fixture type) { return std::ranges::count(all, type, &Fitting::type); };
        const std::string which = std::format("office {}, {}, {} storeys", seed, name(b.cladding), size_t(b.top() + 1));
        check(b.cladding == cladding(b.request), "Known beforehand: " + which);
        ++clad[size_t(b.cladding)], low += size_t(b.top() + 1) <= 5, high += size_t(b.top() + 1) >= 13;
        check(count(Fixture::StairHead) > 0, "Machine room on " + which);
        check(count(Fixture::Porch) == 1, "Porch of " + which);
        check(b.cladding != Cladding::Piers || count(Fixture::Pier) >= (b.top() + 1) * 4, "Piers of " + which);
        check(b.cladding != Cladding::Strips || count(Fixture::Band) >= (b.top() + 1) - 1, "Ledges of " + which);
        check(curtain(b.cladding) == (count(Fixture::AirConditioner) == 0) || size_t(b.top() + 1) > 12, "Air conditioning of " + which);
        if (!raised(b)) continue;
        for (const int32_t e : b.entrances) check(std::ranges::any_of(all, [&](const Fitting& x) { return x.type == Fixture::Steps && x.source == e; }), "Steps to every door of " + which);
    }
    for (size_t k = 0; k < clad.size(); ++k) check(clad[k] > 0, std::format("No office is {}", name(Cladding(k))));
    check(low >= 8 && high >= 8, std::format("Low and high offices: {} and {} of 80", low, high));
}

int32_t flatsPerLanding(const Building& b) {
    int32_t stairs = 0, flats = 0;
    for (const Room& r : b.floors[0].rooms) stairs += r.type == RoomType::Stair;
    for (const Household& h : b.households) flats += h.floor == 0;
    return stairs ? flats / stairs : 0;
}

bool hasShop(const Building& b) {
    for (const Room& r : b.floors[0].rooms)
        if (r.type == RoomType::Shop) return true;
    return false;
}

// Writes sample buildings as text for Tools/BuildingPlans.py to draw: the
// first seed of each kind of plan worth looking at, so the atlas covers them all.
int plans(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    struct Sample {
        const char* label;
        Kind kind;
        Plot plot;
        bool (*wanted)(const Building&);
    };
    const Sample samples[] = {
        {"walkup_two_flats", Kind::WalkUp, {420 * Grid, 150 * Grid, 0}, [](const Building& b) { return flatsPerLanding(b) == 2; }},
        {"walkup_three_flats", Kind::WalkUp, {560 * Grid, 160 * Grid, 0}, [](const Building& b) { return flatsPerLanding(b) == 3; }},
        {"walkup_street_front", Kind::WalkUp, {300 * Grid, 140 * Grid, bit(Side::Front)}, [](const Building&) { return true; }},
        {"walkup_renovated", Kind::WalkUp, {300 * Grid, 150 * Grid, 0},
         [](const Building& b) {
             int32_t n = 0;
             for (const Household& h : b.households) n += h.renovations;
             return n >= 4;
         }},
        {"house_shop", Kind::SelfBuilt, {80 * Grid, 140 * Grid, bit(Side::Front)}, [](const Building& b) { return hasShop(b); }},
        {"house_split", Kind::SelfBuilt, {96 * Grid, 130 * Grid, bit(Side::Front)},
         [](const Building& b) { return b.households.size() == 2 && !hasShop(b); }},
        {"house_whole", Kind::SelfBuilt, {110 * Grid, 150 * Grid, 0}, [](const Building& b) { return b.households.size() == 1; }},
        {"house_street_left", Kind::SelfBuilt, {140 * Grid, 80 * Grid, bit(Side::Left)}, [](const Building&) { return true; }},
        {"house_street_back", Kind::SelfBuilt, {90 * Grid, 140 * Grid, bit(Side::Back)}, [](const Building& b) { return hasShop(b); }},
        {"house_narrow", Kind::SelfBuilt, {60 * Grid, 120 * Grid, bit(Side::Front)}, [](const Building&) { return true; }},
        {"walkup_narrow", Kind::WalkUp, {60 * Grid, 200 * Grid, bit(Side::Front)}, [](const Building&) { return true; }},
        {"walkup_shallow", Kind::WalkUp, {70 * Grid, 75 * Grid, bit(Side::Front)}, [](const Building&) { return true; }},
        {"shophouse", Kind::Shophouse, {60 * Grid, 200 * Grid, bit(Side::Front)}, [](const Building& b) { return b.households.size() == 1; }},
        {"shophouse_split", Kind::Shophouse, {75 * Grid, 180 * Grid, bit(Side::Front)},
         [](const Building& b) { return b.households.size() == 2; }},
        {"tower_four_flats", Kind::Tower, {300 * Grid, 250 * Grid, bit(Side::Front)}, [](const Building& b) { return b.floors.size() > 18; }},
        {"tower_three_flats", Kind::Tower, {240 * Grid, 250 * Grid, bit(Side::Front)}, [](const Building& b) { return b.floors.size() <= 18; }},
        {"office_slab", Kind::Office, {420 * Grid, 200 * Grid, bit(Side::Front)}, [](const Building& b) { return !hasShop(b); }},
        {"office_slab_shops", Kind::Office, {520 * Grid, 190 * Grid, bit(Side::Front)}, [](const Building& b) { return hasShop(b); }},
        {"office_block", Kind::Office, {400 * Grid, 330 * Grid, bit(Side::Front)}, [](const Building& b) { return b.top() >= 12; }},
        {"office_small", Kind::Office, {420 * Grid, 300 * Grid, bit(Side::Front)}, [](const Building& b) { return b.top() < 4; }},
        {"shophouse_three_rows", Kind::Shophouse, {70 * Grid, 125 * Grid, bit(Side::Front)}, [](const Building&) { return true; }},
        {"shophouse_shallow", Kind::Shophouse, {55 * Grid, 100 * Grid, bit(Side::Front)}, [](const Building&) { return true; }},
    };
    int written = 0;
    for (const Sample& sample : samples)
        for (uint64_t seed = 1; seed < 200; ++seed) {
            const Building b = generate({sample.plot, sample.kind, be::det::child(seed, 1), be::det::child(seed, 2)});
            if (b.empty() || !sample.wanted(b)) continue;
            std::ofstream out(dir / std::format("{:02}_{}.txt", written + 1, sample.label));
            write(out, b);
            ++written;
            break;
        }
    std::printf("Wrote %d plans to %s\n", written, dir.string().c_str());
    return written > 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--plans") return plans(argv[2]);
    try {
        check(generatorVersion() == GeneratorVersion, "Version");
        check(generate({{150 * Grid, 50 * Grid, 0}, Kind::WalkUp, 1, 1}).refusal == Refusal::Shallow,
              "Too shallow a plot stays empty");
        check(generate({{40 * Grid, 120 * Grid, bit(Side::Front)}, Kind::WalkUp, 1, 1}).refusal == Refusal::Narrow,
              "Too narrow a plot stays empty");
        check(generate({{20005, 15000, 0}, Kind::WalkUp, 1, 1}).refusal == Refusal::OffGrid, "Off-grid plot stays empty");
        if (argc == 2 && std::string(argv[1]) == "--quick") { // A look before going on; the rest takes some ten minutes.
            for (const Kind kind : {Kind::WalkUp, Kind::SelfBuilt, Kind::Shophouse, Kind::Tower, Kind::Office})
                if (const Report rep = anywhere(kind, 150); rep.total()) check(false, "Hard rule broken on an arbitrary plot, " + rep.first);
            if (const Report rep = edges(); rep.total()) check(false, "Hard rule broken where the plans change, " + rep.first);
            determinism();
            orientation();
            offices();
            std::puts("The quick building tests passed");
            return 0;
        }
        sweep(Kind::WalkUp, 10000);
        sweep(Kind::SelfBuilt, 4000);
        sweep(Kind::Shophouse, 4000);
        sweep(Kind::Tower, 6000);
        sweep(Kind::Office, 12000);
        std::string broken;
        for (const Kind kind : {Kind::WalkUp, Kind::SelfBuilt, Kind::Shophouse})
            if (const Report rep = anywhere(kind, 10000); rep.total()) broken = rep.first;
        if (const Report rep = anywhere(Kind::Tower, 1500); rep.total()) broken = rep.first;
        if (const Report rep = anywhere(Kind::Office, 1500); rep.total()) broken = rep.first;
        if (const Report rep = edges(); rep.total()) broken = rep.first;
        check(broken.empty(), "Hard rule broken on an arbitrary plot, " + broken);
        breakages();
        misfits();
        exteriors();
        offices();
        determinism();
        orientation();
        parts();
        timing();
    } catch (const std::exception& e) {
        std::printf("Building tests failed: %s\n", e.what());
        return 1;
    }
    std::puts("Building tests passed");
    return 0;
}
