#pragma once

#include "Modules/World/World.hpp"
#include "Scene/Mesh.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

// Turns the world layout into geometry, one square tile at a time: ground
// shaped by roads and building plots, streets with pavements, bridges and
// water. Produces what Renderer::addChunk takes; touches neither the renderer
// nor the physics.
//
// Frame: metres, +X east, +Y up, +Z south, right-handed. The layout counts
// north, so Z here is minus the layout's. X and Z are measured from the
// south-west corner of the tile's first chunk, which puts a tile at x from 0
// to its span and z from minus its span to 0. Y is the height above sea
// level and does not depend on the tile.
//
// Threads: a Generator, and so a Mesher over it, belongs to one thread at a
// time. What they return holds no pointer into the generator and may go to
// another thread; a finished tile may be read by several at once. The first tile of an area
// takes a second or so, because its roads need the settlements far around.
namespace be::world::mesh {

// What the ground is made of. The game gives each one a material. New ones
// are only added before Count.
enum class Surface : uint8_t {
    Grass,     // Rough grass and scrub: wasteland, parks, verges.
    Jungle,    // Forest floor.
    Paddy,     // Overgrown paddy field.
    Field,     // Dry field gone to weeds.
    Orchard,   // Ground under fruit trees.
    Dirt,      // Bare earth: cuttings, embankments, river banks.
    Rock,      // Steep mountain side.
    Sand,      // Beaches.
    Asphalt,   // Carriageway of highways and town streets.
    Lane,      // Concrete of alleys, village and country roads.
    Pavement,  // Pavements along streets.
    Yard,      // Paved ground of town blocks around the buildings.
    Pad,       // Level ground of a building plot, under and around the house.
    Concrete,  // Kerbs, retaining walls, bridge decks' sides and piers.
    Ballast,   // Railway bed.
    Water,     // Water surface: rivers, lakes, sea, fish ponds.
    Count
};
inline constexpr int Surfaces = int(Surface::Count);
const char* name(Surface);

// Levels of detail. Level 0 is one chunk with every street and plot; each
// further level covers four times the ground along a side with cells four
// times as large. Level 1 keeps the streets, level 2 only roads between
// settlements and the ground of towns. Tiles of a level meet exactly; skirts
// along the rim hide the cracks between levels.
inline constexpr int Levels = 3;
inline constexpr int32_t Span[Levels] = {1, 4, 16};    // Chunks along a side: 64, 256 and 1024 m.
inline constexpr int32_t Spacing[Levels] = {2, 8, 32}; // Metres between grid points.

struct Patch;

struct Tile {
    int32_t level = 0;
    int32_t x = 0, z = 0; // In spans of the level, east and north.
    friend bool operator==(const Tile&, const Tile&) = default;
    // The chunk at the south-west corner, whose corner is the tile's origin.
    [[nodiscard]] ChunkPos origin() const { return {x * Span[level], z * Span[level]}; }
    [[nodiscard]] float size() const { return float(Span[level] * ChunkMetres); }
};
// The tile of a level that covers a chunk.
constexpr Tile tileAt(ChunkPos c, int level) {
    return {level, int32_t(floorDiv(c.x, Span[level])), int32_t(floorDiv(c.z, Span[level]))};
}

// The triangles of one surface: one draw.
struct Range {
    Surface surface = Surface::Grass;
    uint32_t firstIndex = 0, indexCount = 0;
    // Part of the ground people stand on. Water and skirts are not solid;
    // draw them, but leave them out of collision.
    bool solid = true;
    glm::vec3 centre{};
    float radius = 0;
};

// A building plot as it lies in a chunk. Every plot belongs to exactly one:
// the chunk its centre lies in.
struct Placement {
    Plot plot;
    glm::vec3 centre{}; // On the ground, relative to the chunk's south-west corner.
    // The frame a building stands in: x runs along the front from the left
    // end, -z into the plot. `corner` is where it begins, the left end of the
    // front, and `turn` the cosine and sine of `yaw`, a turn about +Y, as in
    // BuildingKit's Frame and DrawRange::placement.
    glm::vec3 corner{};
    float yaw = 0;
    glm::vec2 turn{1, 0};
    // Height of the levelled plot, the same as centre.y: that of the street
    // at the front door.
    float ground = 0;
};

// Texture coordinates are metres from the tile's origin, `uv` = (x, z), so a
// texture runs on across tiles when its repeat divides 64 m. On Asphalt, Lane
// and Ballast `uv1` holds metres to the right of the centre line and metres
// along the road, for lane markings and tracks; on rivers the same downstream,
// and zero on lakes and the sea. Tangents point east. Vertex colour is white.
struct TileMesh {
    Tile tile;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<Range> ranges;
    glm::vec3 minimum{}, maximum{};
    std::vector<Placement> plots; // At level 0, the plots of the chunk.

    // Height of the ground under a point of the tile, as its solid triangles
    // lie, and of a bridge deck over it. They read only what the tile keeps,
    // so any thread may ask, without the generator and while it works. Points
    // outside the tile read as its nearest edge.
    [[nodiscard]] float height(float x, float z) const;
    bool deck(float x, float z, float& height) const;

    std::shared_ptr<const Patch> ground; // Never changes once a tile has it.
};

class Mesher {
public:
    explicit Mesher(Generator& world) : world_(&world) {}

    TileMesh build(Tile);
    TileMesh build(ChunkPos c, int level = 0) { return build(tileAt(c, level)); }

    // Height of the ground at a point, in metres above sea level: after roads
    // are cut and filled and plots levelled, exactly as the solid triangles of
    // a level 0 tile have it. Bridge decks are not ground; `deck` finds them.
    float height(const WorldPos&);
    float height(int64_t gx, int64_t gz) { return height(WorldPos::at(gx, gz)); }
    // The top of a bridge over a point. False when there is none.
    bool deck(const WorldPos&, float& height);

    // The plots of a chunk, in the layout's order.
    std::vector<Placement> plots(ChunkPos);

private:
    // The ground of a chunk, with its roads and then with its plots too.
    std::shared_ptr<Patch> bare(ChunkPos);
    std::shared_ptr<const Patch> ground(ChunkPos);
    double plotLevel(const Plot&);
    // Sides of a pond where the ground outside is too low to hold the water,
    // one bit each: a road in a cutting took the bank away.
    unsigned leaks(const Pond&);
    void trim();

    Generator* world_;
    std::unordered_map<uint64_t, std::shared_ptr<Patch>> patches_; // Lately asked about.
};

} // namespace be::world::mesh
