#pragma once

#include <cstdint>
#include <vector>

// Procedural buildings: structure, floor plans and components generated from a
// seed, with a semantic model that navigation, AI, narrative and collapse
// share. Pure logic with integer decisions, so every machine generates the
// same building.
namespace be::building {

// Raised whenever the same seed would generate a different building. Saved
// worlds store changes against generated content and depend on it.
inline constexpr uint32_t GeneratorVersion = 38;
uint32_t generatorVersion();

// Lengths are integer millimetres in plot coordinates: x along the plot's
// width, y along its depth, y = 0 on the front edge. Plans snap to a 100 mm
// grid, the building module used by Chinese residential design.
inline constexpr int32_t Grid = 100;

// Half-open box [x0, x1) x [y0, y1).
struct Rect {
    int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int32_t width() const { return x1 - x0; }
    int32_t depth() const { return y1 - y0; }
    int64_t area() const { return int64_t(width()) * depth(); }
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    bool operator==(const Rect&) const = default;
};
Rect intersect(Rect a, Rect b);

enum class Side : uint8_t { Front, Right, Back, Left };
constexpr uint8_t bit(Side s) { return uint8_t(1u << uint8_t(s)); }

enum class Kind : uint8_t { WalkUp, SelfBuilt, Shophouse, Tower, Office };

// A plot in its own coordinates, sized in multiples of the grid.
struct Plot {
    int32_t width = 0, depth = 0;
    uint8_t streets = 0; // Bits from `bit(Side)` for edges on a street.
    // The `bit(Side)` of the edge facing most nearly south, or 0 when unknown.
    // Living rooms and balconies turn to it where the streets allow.
    uint8_t south = 0;
};

// The estate seed fixes the design every building of an estate shares; the
// building seed varies one building of it. Household seeds derive from the
// building seed, so renovations never move a neighbour's walls.
struct Request {
    Plot plot;
    Kind kind = Kind::WalkUp;
    uint64_t estate = 0, building = 0;
};

enum class RoomType : uint8_t { Stair, Living, Bedroom, Kitchen, Bath, Hall, Dining, Shop, Storage, Arcade, Courtyard, Yard, Lobby, Lift,
                                Office, Meeting, Restroom, Count };
// Spaces under the open sky. Walls towards them take windows like any facade.
constexpr bool openAir(RoomType t) { return t == RoomType::Courtyard || t == RoomType::Yard; }
inline constexpr int RoomTypes = int(RoomType::Count);
const char* name(RoomType);

inline constexpr int32_t Outside = -1;

struct Room {
    RoomType type = RoomType::Hall;
    int32_t household = -1; // Who holds it: a home, a shop, a firm. -1 for shared space such as the stair.
    Rect box;               // Along wall centre lines.
};

// A straight piece of wall between two spaces, split wherever a neighbour
// changes, so each piece is one component and one door or window host.
struct Wall {
    int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0; // Centre line, axis aligned, x0 <= x1 and y0 <= y1.
    int32_t thickness = 0;
    // Spaces on the low side (smaller x for a vertical wall, smaller y for a
    // horizontal one) and the high side; Outside past the facade.
    int32_t low = Outside, high = Outside;
    bool bearing = false; // Carries the floors above; never removed by a renovation.
    bool removed = false; // Knocked out by a renovation; kept so indices and saved changes still line up.
    // No wall at all, as along the street side of an arcade or between two
    // parts of one yard: where it bears, a beam on columns carries the floor above.
    bool open = false;
    bool party = false; // On the plot's edge against a neighbour: no windows, no doors.
    bool fence = false; // A garden wall round a yard, lower than a storey and carrying nothing.
    bool exterior() const { return low == Outside || high == Outside; }
    bool vertical() const { return x0 == x1; }
    int32_t length() const { return (x1 - x0) + (y1 - y0); }
};

// An opening in a wall. Doors without a leaf are plain openings.
struct Door {
    int32_t wall = -1;
    int32_t offset = 0, width = 0; // Start along the wall from (x0, y0).
    int32_t from = Outside, to = Outside; // Swings into `to`.
    bool leaf = true;
    bool slides = false; // Two panes, one behind the other, that take no floor.
};

// What a window is to someone who wants to climb through it. Open and Broken
// ones let them, once Shut ones are smashed they do, and bars must come off first.
enum class Pane : uint8_t { Shut, Open, Broken, Barred };

struct Window {
    int32_t wall = -1;
    int32_t offset = 0, width = 0;
    int32_t sill = 0, height = 0; // Above the floor. No height: whatever suits the room.
    Pane pane = Pane::Shut;
};

enum class FurnitureType : uint8_t {
    Bed, SingleBed, Wardrobe, Desk, Sofa, TvStand, Table, Stove, Sink, Fridge, Toilet, Basin, Shower, ShoeCabinet,
    Counter, Shelf, Workstation, MeetingTable, Stall, Urinal,
    Bicycle, Clutter, // Clutter is whatever found no other place: cartons, sacks, buckets.
    Count
};
inline constexpr int FurnitureTypes = int(FurnitureType::Count);
const char* name(FurnitureType);

// A furniture slot: a typed box, against a wall or, as desks in an office,
// free on the floor. People use it from the `facing` side, where a strip is
// kept clear.
struct Furniture {
    FurnitureType type = FurnitureType::Bed;
    int32_t room = -1;
    Rect box;
    Side facing = Side::Front; // Front is towards smaller y, Right towards larger x.
};

// A balcony cantilevered from a facade, outside the footprint. People step
// out through `door`, on the room's facade wall, which leads to Outside.
struct Balcony {
    int32_t room = -1, door = -1;
    Rect box;
};

struct Floor {
    int32_t level = 0;
    int32_t elevation = 0, height = 3300; // Finished floor level and floor-to-floor height, millimetres.
    // What the storey covers, as rectangles that do not overlap: the ground
    // floor with its yards, upper floors without the courtyards below them.
    std::vector<Rect> outline;
    std::vector<Room> rooms;
    std::vector<Wall> walls;
    std::vector<Door> doors;
    std::vector<Window> windows;
    std::vector<Furniture> furniture;
    std::vector<Balcony> balconies;
    // Columns of a framed building, in plan. Most stand in the line of a wall.
    std::vector<Rect> columns;
    // Past the outside walls, or in a courtyard or yard.
    bool outdoors(int32_t room) const { return room == Outside || openAir(rooms[size_t(room)].type); }
    // A wall of the building itself with the open air on one side.
    bool facade(const Wall& w) const { return outdoors(w.low) != outdoors(w.high); }
};

// Who lives in a household: a placeholder for the family record narrative
// will build from `seed`. The archetype fits the home's size.
enum class Archetype : uint8_t { Vacant, Single, YoungCouple, Family, ThreeGenerations, ElderlyCouple, Tenants, Staff, Count };
inline constexpr int Archetypes = int(Archetype::Count);
const char* name(Archetype);

struct Occupants {
    Archetype archetype = Archetype::Vacant;
    int32_t members = 0;
    uint64_t seed = 0;
};

struct RoomRef {
    int32_t floor = 0, room = -1;
};

// Whoever holds rooms behind a door of their own: mostly a home, but also the
// firms of an office building. It may span floors, as in a self-built house,
// with its own stair.
struct Household {
    int32_t floor = 0;
    int32_t entrance = -1; // Door index on that floor, from a shared space or the street.
    uint64_t seed = 0;
    std::vector<RoomRef> rooms;
    int32_t renovations = 0; // Partitions this household knocked out.
    Occupants occupants{};
};

// A stair flight from a room on `floor` to a room on the floor above, or the
// stretch of a lift shaft between them.
struct Flight {
    int32_t floor = 0;
    int32_t lower = -1, upper = -1;
    bool lift = false;
};

// How the outside of a public building is finished: painted, in white tiles,
// with piers from the street to the roof, with its windows in dark strips
// right round it, or all in brown or blue-green glass. Homes are painted.
enum class Cladding : uint8_t { Painted, Tiled, Piers, Strips, Bronze, Teal, Count };
constexpr bool curtain(Cladding c) { return c == Cladding::Bronze || c == Cladding::Teal; }
const char* name(Cladding);

// Why a plot was left empty.
enum class Refusal : uint8_t { None, OffGrid, Narrow, Shallow, UnknownKind, Count };
const char* name(Refusal);

struct Building {
    Kind kind = Kind::WalkUp;
    // Columns and the walls round its stairs and lifts carry it. The other
    // walls, even outside, only fill the frame.
    bool framed = false;
    Cladding cladding = Cladding::Painted;
    Request request; // What it was generated from.
    Refusal refusal = Refusal::None; // Set when the building is empty.
    Side front = Side::Front;        // The plot edge its main facade faces: living rooms, or the street door of a house.
    Rect plot;      // The plot itself, in its own coordinates.
    Rect footprint; // The box round the building's outside walls. Balconies stand out past it, yards lie around it.
    std::vector<Floor> floors;
    std::vector<Household> households;
    std::vector<Flight> flights;
    std::vector<int32_t> entrances; // Doors on the ground floor that lead in from outside.
    int32_t ground = 0;              // Index of the ground floor; basements, once there are any, come before it.
    std::vector<int32_t> roofStairs; // Stair rooms of the top storey that lead on to the roof.
    // Whether the last floor is not a storey but only the heads of those stairs, with doors onto the roof.
    bool attic = false;
    std::vector<Rect> shafts;       // Pipe shafts through every floor, boxed into room corners.
    bool empty() const { return floors.empty(); }
    int32_t top() const { return int32_t(floors.size()) - 1 - attic; } // The highest storey people live or work on.
};

// The smallest plot each kind can stand on, fronting a street on its front edge.
struct PlotSize {
    int32_t width = 0, depth = 0;
};
PlotSize leastPlot(Kind);

// Empty, with the reason in `refusal`, when the plot cannot hold the kind.
Building generate(const Request&);
// How it will be finished outside, without the work of generating it.
Cladding cladding(const Request&);

// Building parts for rendering and destruction: one entry per piece that can
// be drawn as an instance and replaced on its own, so one wall piece is one
// part. Derived from the semantic model on demand.
enum class Part : uint8_t {
    BearingWall, Partition, Slab, Roof, Parapet, Door, Opening, Shutter, Window, Stair, Railing, BalconySlab, Column, Beam,
    Fence, Gate, Paving, LiftDoor, FrameColumn, Count
};
inline constexpr int Parts = int(Part::Count);
const char* name(Part);

struct Component {
    Part part = Part::Slab;
    int32_t floor = 0;
    int32_t source = -1; // Index of the wall, door, window, room, flight, balcony or column it comes from.
    Rect box;            // Plan extent in millimetres.
    int32_t bottom = 0, top = 0; // Elevations in millimetres.
    Side facing = Side::Front;   // Doors: the side the leaf swings to; windows and railings: outwards; stairs: up.
};
std::vector<Component> components(const Building&);

// Splits the boundaries of a floor's rooms into wall pieces.
void buildWalls(Floor&, int32_t exterior, int32_t interior);

} // namespace be::building
