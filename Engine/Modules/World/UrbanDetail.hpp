#pragma once

#include "Core/Deterministic.hpp"
#include "Modules/World/World.hpp"

// Shared by the street and plot layers of the urban generator. Geometry here
// is in decimetres relative to the superblock's lattice anchor, so products of
// two coordinates stay far inside 64 bits wherever the superblock lies.
namespace be::world::urban {

// How a kind of place is laid out.
struct Style {
    int64_t jitter;       // How far lattice corners stray, decimetres.
    int64_t block;        // Local streets divide until blocks are at most this long.
    int64_t alley;        // Alleys divide blocks that have them down to this.
    int64_t row;          // Clear of the streets, a cut leaves this much on either side: a row of houses.
    int32_t width[StreetKindCount];
    int32_t skew;         // Split points wander this far from the middle, fixed point.
};
const Style& style(Region);

// What a building asks of its plot, decimetres. `least` is the shallowest plot
// that still takes it, `gap` what lies between two in a row and `between`
// what lies between two rows back to back; `whole` takes the whole block.
struct Size { int32_t minWidth, maxWidth, minDepth, maxDepth, least, gap, between; bool whole; };
Size sizeOf(BuildingType);
// The least depth at a width, and the least width at a depth.
int32_t shallowest(BuildingType, int64_t width);
int32_t narrowest(BuildingType, int64_t depth);

// A village grows along its lanes; there are no blocks to fill. Decimetres.
struct Range {
    int32_t least, most;
    int32_t pick(det::Rng& rng) const { return rng.range(least, most); }
};
struct VillageStyle {
    int32_t mainWidth, laneWidth;
    Range houseWidth, houseDepth, shallowDepth; // One plot in four is a shallow one.
    int32_t leastWidth, leastDepth;             // At the end of a lane, or where something stands behind.
    int32_t passage;                            // Between two houses: wide enough to walk through.
    int32_t giveUp;                             // Depth a plot loses to fit in after all.
    Range hallWidth, hallDepth, yardWidth, yardDepth;
    Range floorWidth, floorDepth;               // The threshing ground.
    Range pondLength, pondDepth;
    // Between two lanes: room for the houses of one.
    int64_t apart() const { return houseDepth.most + 10; }
};
const VillageStyle& villageStyle();

struct Quad {
    int64_t x[4], z[4];
    StreetKind edge[4];
    int64_t length(int side) const;
};

// Lays plots along the inside of a block whose sides are streets of the
// given widths. `use` and `building` say what the block holds, and `anchor`
// what stands at a corner before the rest fills up around it, such as a
// filling station or a mall: the best of the eight ends of its sides, or the
// next best ones for a higher `corner`. It comes first of the plots, or is
// missing where it has no room. Plots come back in local decimetres.
inline constexpr int Corners = 8;
void placePlots(const Quad& inner, LandUse use, BuildingType building, BuildingType anchor, int corner, uint64_t seed, std::vector<Plot>& out);

constexpr int64_t lerp64(int64_t a, int64_t b, int32_t t) { return a + (b - a) * t / (1 << 16); }

std::array<int64_t, 4> cutAcross(const Quad&, StreetKind cut, int32_t ta, int32_t tb, Quad& a, Quad& b);
void subdivide(const Quad&, const Style&, det::Rng&, std::vector<Quad>& leaves, std::vector<std::array<int64_t, 4>>& cuts, int depth = 0);
void gridCut(uint64_t seed, const Quad& whole, int64_t ox, int64_t oz, int64_t spacing, int64_t wobble, std::vector<Quad>& leaves,
             std::vector<std::array<int64_t, 4>>& cuts);
// How far the lines local streets follow bend, decimetres.
int64_t wobble(Region);
// The line a local street follows: its number in its family, those that run
// north and south or the others, and how far off it the street lies.
struct Line { bool upright; int64_t number, off; };
Line nearestLine(uint64_t seed, Region, const Street&);
int64_t area(const Quad&);
// Whether two plots come closer than `gap` decimetres.
bool touches(const Plot& a, const Plot& b, int64_t gap);
bool inside(const Quad&, int64_t x, int64_t z);

// Shrinks a convex quadrilateral by a distance per side. False when it vanishes.
bool inset(const Quad& q, const int64_t (&by)[4], Quad& out);

} // namespace be::world::urban
