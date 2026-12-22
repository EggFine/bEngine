#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

// Streets, blocks and plots inside cities and towns. A plot is the interface
// to the building generator: an oriented rectangle that knows which of its
// sides face a street, what the land is used for and what should stand on it.
namespace be::world {

// Arterial streets follow a jittered lattice shared by the whole world; each
// lattice cell inside a built-up area is a superblock that local streets and
// alleys divide into blocks.
inline constexpr int64_t SuperblockSize = 5120; // Decimetres: 512 m.
// How far the lanes and houses of a village reach beyond its radius.
inline constexpr int64_t VillageReach = 1200; // Decimetres.
// Steepest street vehicles can use, parts per thousand. Arterials never
// exceed it; steeper local streets and alleys are stairs.
inline constexpr int32_t StreetGrade = 80;

enum class StreetKind : uint8_t { Arterial, Local, Alley };
inline constexpr int StreetKindCount = 3;

struct Street {
    int64_t ax = 0, az = 0, bx = 0, bz = 0; // Centre line in decimetres.
    StreetKind kind = StreetKind::Local;
    int32_t width = 0;   // Decimetres, kerb to kerb plus pavements.
    int32_t grade = 0;   // Parts per thousand, end to end.
    bool bridge = false; // Crosses water that needs a bridge.
    bool stairs = false; // Too steep for vehicles: a stepped lane, as in hill towns.
    bool culvert = false; // Crosses only small streams, piped under the street.
    friend bool operator==(const Street&, const Street&) = default;
};

enum class LandUse : uint8_t { Residential, Commercial, Mixed, Industrial, Public, Green };
inline constexpr int LandUseCount = 6;
std::string_view name(LandUse);

// The tallest step the ground may make around a plot levelled with its
// street, centimetres. The mesh adds the pavement, and stays under 2.5 m.
inline constexpr int32_t WallLimit = 220;

// What the building generator should put on a plot.
enum class BuildingType : uint8_t {
    None, WalkUp, Shophouse, SelfBuilt, Tower, Office, Mall, Factory, Warehouse, School, Hospital, Police, GasStation, Temple
};
inline constexpr int BuildingTypeCount = 14;
std::string_view name(BuildingType);

// Fixed point unit vectors: Unit is length one.
inline constexpr int32_t Unit = 1 << 14;

// Sides of a plot, as bits of `Plot::frontage`. Seen from the street, Right
// is the end towards +dir and Left the end towards -dir.
enum PlotSide : uint8_t { Front = 1, Right = 2, Back = 4, Left = 8 };

// The side whose outward normal points furthest south (towards -Z). Ties go
// to the first of front, right, back, left.
constexpr PlotSide southSide(int32_t dirX, int32_t dirZ) {
    // Z of the outward normals: front (dirZ, -dirX), right (dirX, dirZ),
    // back (-dirZ, dirX), left (-dirX, -dirZ).
    const int32_t z[4] = {-dirX, dirZ, dirX, -dirZ};
    int best = 0;
    for (int k = 1; k < 4; ++k)
        if (z[k] < z[best]) best = k;
    return PlotSide(1 << best);
}
static_assert(southSide(Unit, 0) == Front && southSide(-Unit, 0) == Back && southSide(0, -Unit) == Right);

// Parts of a decimetre in which the centre of a plot is told exactly.
inline constexpr int64_t PlotParts = 2 * Unit;

// A rectangle in world decimetres. The front faces along `-normal`, where
// normal = (-dirZ, dirX); width runs along (dirX, dirZ) and depth inwards.
// The building with everything on it, balconies and the arcade of a
// shophouse included, stays inside the rectangle.
//
// Houses of a row stand wall to wall, but on a slant (gx, gz) is up to two
// decimetres off. Whatever is drawn or solid goes by `east` and `north`, and
// by `dir` as it is, not made a unit vector: then neighbours meet exactly.
struct Plot {
    int64_t gx = 0, gz = 0;         // Centre, in whole decimetres.
    int32_t partX = 0, partZ = 0;   // From there to the exact centre, `PlotParts` to the decimetre.
    int32_t dirX = Unit, dirZ = 0;  // Along the front, length `Unit`.
    int32_t width = 0, depth = 0;   // Decimetres.
    uint8_t frontage = 0;           // PlotSide bits of sides on a street, a lane or, at the back, a yard with room for a door.
    LandUse use = LandUse::Residential;
    BuildingType building = BuildingType::None;
    int32_t height = 0;             // Centimetres: ground at the centre.
    uint64_t seed = 0;              // For the building generator.
    // The side facing most nearly south, for living rooms and balconies in a
    // southern climate. One PlotSide bit.
    uint8_t south = Front;
    // The same for every plot of one block between streets, before alleys and
    // estate lanes divide it, and different elsewhere. Seeds what buildings
    // of an estate have in common. One value for a whole village.
    uint64_t block = 0;
    // Metres to the exact centre from a point in world decimetres.
    double east(int64_t x) const { return (double(gx - x) + double(partX) / double(PlotParts)) / 10; }
    double north(int64_t z) const { return (double(gz - z) + double(partZ) / double(PlotParts)) / 10; }
    friend bool operator==(const Plot&, const Plot&) = default;
};

// A block: the land between streets, as a convex quadrilateral counter-clockwise.
struct Block {
    std::array<int64_t, 4> x{}, z{};
    std::array<StreetKind, 4> edge{}; // Street along the side from corner i to i + 1.
    LandUse use = LandUse::Residential;
    friend bool operator==(const Block&, const Block&) = default;
};

enum class LandmarkKind : uint8_t { Plaza, Tower, Hospital, School, Temple, Chimney, WaterTower, Market };
inline constexpr int LandmarkKindCount = 8;
std::string_view name(LandmarkKind);

struct Landmark {
    int64_t gx = 0, gz = 0;
    LandmarkKind kind = LandmarkKind::Plaza;
    friend bool operator==(const Landmark&, const Landmark&) = default;
};

// A fish pond, dug into flat farmland: a quadrilateral, counter-clockwise,
// with its water at one level.
struct Pond {
    std::array<int64_t, 4> x{}, z{};
    int32_t level = 0; // Centimetres.
    friend bool operator==(const Pond&, const Pond&) = default;
};

// Open ground of a village, paved with concrete: a quadrilateral,
// counter-clockwise, that reaches to the middle of the lane beside it. The
// yard lies in front of the hall; on the threshing ground the harvest dried.
enum class CourtKind : uint8_t { Yard, Threshing };
struct Court {
    CourtKind kind = CourtKind::Yard;
    std::array<int64_t, 4> x{}, z{};
    friend bool operator==(const Court&, const Court&) = default;
};

// Paths between the fields, streets of kind Alley no wider than this, are
// bare earth. Decimetres.
inline constexpr int32_t PathWidth = 20;

struct Superblock {
    bool built = false;
    int64_t i = 0, j = 0;        // Lattice cell.
    uint8_t region = 0;          // be::world::Region of its centre.
    int32_t centrality = 0;      // Fixed point: One at the settlement centre, 0 at its edge.
    uint64_t settlement = 0;     // Key of the city or town it belongs to.
    std::array<int64_t, 4> x{}, z{}; // Corners, counter-clockwise from the south-west.
    std::vector<Street> streets; // Its own arterials and every local street and alley inside.
    std::vector<Block> blocks;
    std::vector<Plot> plots;
    std::vector<Landmark> landmarks;
    std::vector<Pond> ponds;   // Of a village: the one across from its hall.
    std::vector<Court> courts; // Of a village.
};

// What a village is laid out around, and what the country roads need to know
// of it: they join the main street at its ends.
struct VillageCore {
    std::vector<std::array<int64_t, 2>> street; // Centre line.
    std::vector<Plot> hall;                     // One, or none where the ground leaves no room.
    std::vector<Court> courts;                  // The yard before it.
    std::vector<Pond> ponds;
    std::vector<Plot> taken;                    // All of these, as rectangles.
};

} // namespace be::world
