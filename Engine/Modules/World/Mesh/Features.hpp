#pragma once

#include "Modules/World/Mesh/Clip.hpp"
#include "Modules/World/Mesh/Mesh.hpp"

// What the layout puts on the ground near a tile. Not part of the public
// interface.
namespace be::world::mesh {

// A stretch of road the ground is shaped to: level across, from height `ha`
// at one end to `hb` at the other. Decimetres and centimetres.
struct Corridor {
    int64_t ax, az, bx, bz;
    int32_t ha, hb;
    int32_t half;      // Half the width of the road.
    bool fills = true; // Raises the ground too; under a bridge it only cuts.
    // Where the road goes into a tunnel the cutting ends at once, and the
    // hill stands over the mouth.
    bool stopA = false, stopB = false;
};

// A convex piece of made ground, in metres east and north of the tile's
// corner. Earlier ones lie on top of later ones.
struct Area {
    Polygon ring;
    glm::dvec2 low{}, high{};
    Surface surface = Surface::Asphalt;
    double lift = 0; // Metres above the ground: pavements.
    bool pad = false; // Level at `level`, metres above sea, whatever the ground does.
    int portal = -1;  // The roof over the mouth of a tunnel, by its number.
    double level = 0;
    // For markings: a point on the centre line, its direction, and the
    // metres along the road there.
    bool road = false;
    glm::dvec2 origin{}, along{1, 0};
    double start = 0;
};

// A stretch of bridge, a slab from a to b with parapets.
struct Deck {
    glm::dvec2 a{}, b{};
    double half = 0;
    double ha = 0, hb = 0; // Metres above sea level.
    Surface surface = Surface::Asphalt;
    Polygon ring() const;
    double height(glm::dvec2 p) const;
};

// A stretch of river surface, falling from a to b.
struct Stream {
    Polygon ring;
    glm::dvec2 a{}, b{};
    double ha = 0, hb = 0; // Metres above sea level.
    double start = 0;      // Metres from the head of its segment.
    double height(glm::dvec2 p) const;
};

// The mouth of a tunnel: from `at` the road runs into the hill along `in`.
struct Portal {
    glm::dvec2 at{}, in{};
    double half = 0;             // Of the road.
    double height = 0, rise = 0; // Metres above sea level there, and per metre.
    Surface surface = Surface::Asphalt;
};

struct Features {
    // Grouped by road, so that each road shapes the ground once, by its
    // nearest stretch.
    std::vector<std::vector<Corridor>> corridors;
    std::vector<Area> areas;
    std::vector<Deck> decks;
    std::vector<Stream> streams; // At level 0; further off rivers are areas.
    std::vector<Portal> portals;
    std::vector<Pond> ponds;     // At level 0; further off they are areas.
    std::vector<Plot> plots;     // At level 0, those that reach into the rectangle.
};

// The rectangle of a plot, and the point outside its door where the street
// sets its height.
Polygon outline(const Plot&, int64_t ox, int64_t oz);
WorldPos doorstep(const Plot&);

// The features that matter to a rectangle of decimetres at a level of detail.
Features gather(Generator&, int64_t x0, int64_t z0, int64_t x1, int64_t z1, int level);

// How far from a road the ground is still shaped to it, decimetres.
inline constexpr int64_t Shoulder = 400;

} // namespace be::world::mesh
