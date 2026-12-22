#pragma once

#include "Modules/World/World.hpp"

#include <unordered_map>

// What stands along the streets, as places only: lamps, power poles and their
// wires, bus stops, bins, guard rails and the bays where cars were parked in
// ordinary times. Models are up to whoever draws them, and cars left behind
// on the run are not part of the layout.
//
// Everything here follows from the seed and from the layout, so a chunk comes
// out the same alone and with its neighbours.
namespace be::world {

enum class FixtureKind : uint8_t {
    StreetLamp, // In new towns, where the cables lie in the ground.
    PowerPole,  // Old quarters, towns, suburbs and villages. Some carry a lamp, see `lamp`.
    BusStop,    // Room for a shelter of 6 by 1.5 m in towns, for a sign alone in villages.
    Bin,
    GuardRail,  // `length` along `dir`, its middle at the place given: at kerbs in new towns, and where a highway runs high over the land.
};
inline constexpr int FixtureKindCount = 5;
std::string_view name(FixtureKind);

// A thing that stands by a street. As with a plot, `dir` runs along its front
// from left to right seen from the street, length `Unit`, and the front faces
// (dirZ, -dirX): towards the carriageway, over which a lamp holds its arm.
struct Fixture {
    FixtureKind kind = FixtureKind::StreetLamp;
    bool lamp = false;          // Of a power pole: a street lamp hangs on it.
    // Of a power pole: room for a transformer on a stand, 3 m along the street
    // and 1 m across with the pole in the middle, between two houses.
    bool wide = false;
    bool highway = false;       // Of a guard rail: beside a highway, not at a kerb.
    int64_t gx = 0, gz = 0;     // Its foot, decimetres.
    // Centimetres: the ground there without the kerb, for a rail of a highway
    // the road. `Mesher::height` has the finished surface.
    int32_t height = 0;
    int32_t dirX = Unit, dirZ = 0;
    int32_t length = 0;         // Decimetres, of a guard rail.
    uint64_t key = 0;           // Unique in the world, the same every time; never zero.
    uint64_t seed = 0;          // For the variant of its model.
    friend bool operator==(const Fixture&, const Fixture&) = default;
};

// A wire from a pole to the next one, or down to a house. Both ends are
// given, so whoever draws it needs no neighbouring chunk.
struct Wire {
    struct End { int64_t gx = 0, gz = 0; int32_t height = 0; friend bool operator==(const End&, const End&) = default; };
    uint64_t pole = 0; // Key of the pole it starts from.
    uint64_t next = 0; // Key of the pole it runs to; zero for a house.
    uint64_t plot = 0; // Seed of the plot it feeds; zero between poles.
    End from, to;      // The feet of the poles. At a house the middle of its front, on the ground.
    friend bool operator==(const Wire&, const Wire&) = default;
};

enum class BayKind : uint8_t {
    Kerb,   // Along the edge of a street.
    Estate, // On the ground between towers and flats.
    Lot,    // Rows by malls, offices, works and stations.
    Yard,   // On the threshing ground of a village.
};
inline constexpr int BayKindCount = 4;
std::string_view name(BayKind);

// Room for one parked car: a rectangle, with its nose towards `dir`.
struct Bay {
    BayKind kind = BayKind::Kerb;
    bool taken = false;         // A car stood here on the last ordinary day.
    int64_t gx = 0, gz = 0;     // Its middle, decimetres.
    int32_t height = 0;         // Centimetres, as for a fixture.
    int32_t dirX = Unit, dirZ = 0;
    int32_t length = 0, width = 0; // Decimetres.
    uint64_t key = 0, seed = 0;
    friend bool operator==(const Bay&, const Bay&) = default;
};

// Reads the generator it is given and caches what it has worked out. Like the
// generator it is not thread safe, and its answers do not depend on what was
// asked before.
class Streetscape {
public:
    explicit Streetscape(Generator& world) : world_(&world) {}

    // Fixtures whose foot, wires whose first pole and bays whose middle lies
    // in the chunk. What stands along a street keeps a metre clear of the
    // fronts of plots and out of junctions, and poles rather stand between two
    // houses than before the middle of one. Where doors are only the building
    // generator knows.
    std::vector<Fixture> fixtures(ChunkPos);
    std::vector<Wire> wires(ChunkPos);
    std::vector<Bay> bays(ChunkPos);

private:
    friend struct Furnisher;
    // All of one superblock or village.
    struct Set {
        std::vector<Fixture> fixtures;
        std::vector<Wire> wires;
        std::vector<Bay> bays;
        int stops = 0;
    };
    const Set& town(int64_t i, int64_t j);
    const Set& village(const Superblock&);
    std::vector<const Set*> sets(ChunkPos);
    void rails(ChunkPos, std::vector<Fixture>&);

    Generator* world_;
    std::unordered_map<uint64_t, Set> towns_, villages_;
};

} // namespace be::world
