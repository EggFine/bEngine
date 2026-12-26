#pragma once

#include "Modules/Building/Exterior.hpp"
#include "Modules/Building/Stairs.hpp"
#include "Scene/Mesh.hpp"

#include <array>
#include <climits>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <vector>

// Stands a generated building up in three dimensions. The component table
// becomes instances of shapes made in code, and equal pieces share one shape:
// every flat of an estate has the same walls, so a building needs a hundred
// or so shapes for a couple of thousand pieces. The same shapes serve
// drawing and collision. Nothing here touches the renderer or the physics;
// `batch` and `draw` produce what Renderer::addGeometry and addChunk take.
//
// The building frame is in metres: +X along the plot's width, -Z into its
// depth, +Y up, with the ground floor at zero.
namespace be::building::kit {

inline constexpr float metres(int32_t mm) { return float(double(mm) / 1000.0); }

// What a piece of a shape is made of. The game gives each one a material,
// whose texture mapping scales from metres.
enum class Surface : uint8_t {
    Facade, Plinth, Concrete, Plaster, Tile, StairWall, Ceiling, Roof,
    FloorMain, FloorWet, FloorStair,
    WindowFrame, Glass, DoorWood, DoorSteel, Shutter, Railing, Handrail,
    Pane, // An opaque window, for buildings seen from outside only.
    // What hangs outside and stands on roofs.
    Grille, Appliance, Awning, Pipe, Signboard, Steel, Collector,
    // Furniture brings its own colours, on wood grain or on plain white.
    Timber, Board, Cloth, Ceramic,
    Stain, // Soot and the like on a wall: blended, by the alpha of its vertices.
    CarPaint, CarGlass, Rubber, // Opaque finish, tinted glazing and tyres.
    Textile, // Woven furnishings, distinct from flat printed sheets.
    Creeper, // Leaf blades with the distance from their stem in UV1.y.
    Count
};
inline constexpr int Surfaces = int(Surface::Count);
const char* name(Surface);

// The triangles of a shape on one surface: one draw.
struct Range {
    Surface surface = Surface::Concrete;
    uint32_t firstIndex = 0, indexCount = 0; // Into the shape's own indices.
    glm::vec3 centre{};
    float radius = 0, height = 0;
    // Plainer triangles for further away, coarsest last: into lodIndices of
    // the shape. They cover as much of the view as the full ones, so a change
    // of level moves neither the outline nor the average colour.
    std::array<LodRange, 2> lods{};
};

// On rectangular boards, timber and metal panels uv1 is the position on
// the face, from (0,0) at the lower left to (1,1) at the upper right.
// For a sewn textile panel it follows the fabric from seam to seam.
// Unbounded faces of those materials carry (-1,-1) instead.
// Texture coordinates are metres along the surface, to the right and down,
// measured from the shape's origin; tangents point to the right. Placed at
// quarter turns, coplanar neighbours share a tangent, so a shader can map
// them by world position and hide the joints.
struct Shape {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices, lodIndices;
    std::vector<Range> ranges;
    // What people bump into: the drawn triangles, except where a plain sheet
    // stands in for thin bars.
    std::vector<glm::vec3> points;
    std::vector<uint32_t> solid;
    bool released = false; // Its vertices and indices have been given back.
};

class Builder;

// Shapes by specification, made the first time a building needs them and
// shared by every building assembled with the same library.
class Library {
public:
    using Key = std::vector<int32_t>;
    uint32_t shape(const Key&, const std::function<void(Builder&)>& make);
    [[nodiscard]] const std::vector<Shape>& shapes() const { return shapes_; }
    // Gives back the memory of the vertices and indices of the shapes from
    // `first` on, once `batch` has laid them out. Their ranges and what is
    // solid stay, and buildings go on sharing them.
    void release(size_t first = 0);

private:
    std::vector<Shape> shapes_;
    std::map<Key, uint32_t> index_;
};

// What a building drawn as a shell and the same one assembled whole share of a
// piece: all that is seen from outside; the same but for what fills it, opaque
// in a shell and otherwise glass; or nothing.
enum class Role : uint8_t { Both, Filled, Alone };

struct Instance {
    uint32_t shape = 0;
    int32_t floor = 0;      // The storey it comes and goes with.
    int32_t component = -1; // Index into components(building), or -1 for pieces the table does not list.
    glm::vec3 position{};   // Of the shape's origin, in the building frame.
    glm::vec2 turn{1, 0};   // Cosine and sine of the turn about +Y.
    float reach = 0;        // Metres it is worth drawing from.
    int32_t fitting = -1;   // Index into exterior(building), for what hangs outside.
    Role role = Role::Both;
    bool well = false;      // A flight of stairs or the floor of its well.
    // Of a door leaf: how far it turns about its hinge, the Y axis at its
    // position, from where it stands to shut, in radians and the same way as
    // `turn`. Zero for everything that stays put.
    float swing = 0;
    int32_t furniture = -1, part = 0; // Index into the floor's furniture, and which of its parts.
};

// Which part of a building to assemble. Storeys can be assembled apart, so a
// game may keep only those near the player.
struct Options {
    int32_t firstFloor = 0, lastFloor = INT_MAX;
    // Only what is seen from the street, in plainer pieces: nothing behind the
    // windows, which are opaque.
    bool shell = false;
    int32_t footing = 100; // How far foundations reach below the street, millimetres.
    // What hangs outside and stands on the roof, if not all of exterior(): a
    // game changes that list to show what became of a building. Give a shell
    // and its inside the same one. Only read during the call.
    const std::vector<Fitting>* fittings = nullptr;
};
std::vector<Instance> assemble(Library&, const Building&, const Options& = {});

// Opening a shell. A game that draws shells can let people into one storey by
// storey: it takes away what stands in for the inside there, and adds that
// storey's Interior in the same frame. Nothing outside moves or changes.
//
// Whether a range of a shell's piece only hides that there is nothing inside.
[[nodiscard]] inline bool standsIn(const Instance& i, const Range& r) {
    return i.role == Role::Alone || (i.role == Role::Filled && r.surface == Surface::Pane);
}
// What a shell lacks, as one mesh in the building frame without plainer levels.
// Each range is small enough to be culled and shadowed by itself, unless one
// piece alone is larger.
struct Interior {
    static constexpr float Span = 7;             // Between the middles of its pieces, in metres.
    static constexpr uint32_t Triangles = 2500;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<Range> ranges;
};
inline constexpr int32_t Wells = -1;
// Of a storey up to its ceiling, out of the pieces of the whole building; or of
// `Wells`, the stairwells of every storey, which people see up and down through
// however few storeys are open.
Interior interior(const Library&, const Building&, std::span<const Instance> whole, int32_t storey);
// What people bump into on a storey, the outside included, in the building frame.
struct Solid {
    std::vector<glm::vec3> points;
    std::vector<uint32_t> triangles;
};
Solid solid(const Library&, std::span<const Instance>, int32_t storey);

// A plain block with rows of windows, for plots no generator fills yet. It
// stands about the origin with its front towards +Z. Millimetres.
struct Mass {
    int32_t width = 0, depth = 0, storeys = 1, storey = 3000;
    int32_t bay = 3000, window = 1500, sill = 900, head = 2400; // Heights of the window from each floor.
    int32_t footing = 100;
    // A shut door in the middle of its front, which looks towards +Z: two steel
    // leaves, or a roller shutter from three metres on. None if 0.
    int32_t door = 0;
};
Instance mass(Library&, const Mass&);

// How far the ground floor stands above the street, in millimetres. A stair
// that doubles back over its street door needs the height to walk under its
// half landing, so there the door opens at street level, four steps down.
// Public buildings stand higher, with steps up to their doors.
int32_t plinth(const Building&);

// Where a flight of stairs runs. It climbs from the landing the flats open
// off, along one side of the well, to a half landing over the far end, and
// back along the other side; or straight on, in wells too narrow to turn.
// Millimetres, in the frame of the well: `x` from the clear face behind the
// floor landing towards the far end, `z` across from 0 to `width`.
struct StairPlan : Staircase {
    glm::vec3 origin{}; // Of the well's frame in the building frame, metres.
    glm::vec2 turn{1, 0};

    float height(int32_t riser) const { return metres(storey) * float(riser) / float(risers()); } // Metres.
    // From the frame of the well to the building frame.
    glm::vec3 at(float x, float y, float z) const;
    // The line people walk, from the floor landing to the one above. Metres, building frame.
    std::vector<glm::vec3> path() const;
};
std::vector<StairPlan> stairs(const Building&); // Every flight but the lifts.

// Shapes from `first` on, laid out for one upload; shape first + k begins at
// `firstIndex[k]`. Throws for shapes that have been released.
struct Batch {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices, firstIndex;
    std::vector<uint32_t> lodIndices, firstLodIndex; // The same for the plainer levels.
    void append(const Shape&); // A shape and all of its levels stay in the same upload.
    size_t bytes() const { return vertices.size()*sizeof(Vertex) + (indices.size()+lodIndices.size())*sizeof(uint32_t); }
};
Batch batch(const Library&, size_t first = 0);

// Where a building stands in the world.
struct Frame {
    glm::vec3 origin{};
    glm::vec2 turn{1, 0};
};
glm::vec2 turned(glm::vec2 a, glm::vec2 b); // One turn after another.
glm::vec3 rotate(glm::vec2 turn, glm::vec3);
glm::vec3 place(const Frame&, glm::vec3 local);
// The part that draws one range of an instance, `firstIndex` being where the
// range begins in the index buffer it was uploaded to.
DrawRange draw(const Frame&, const Instance&, const Range&, uint32_t firstIndex, uint32_t material);
// The same with its plainer levels, which begin at `firstLodIndex` in the LOD
// indices they were uploaded with.
DrawRange draw(const Frame&, const Instance&, const Range&, uint32_t firstIndex, uint32_t firstLodIndex, uint32_t material);

} // namespace be::building::kit
