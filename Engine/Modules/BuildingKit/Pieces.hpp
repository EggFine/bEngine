#pragma once

#include "Modules/Building/Exterior.hpp"
#include "Modules/BuildingKit/Builder.hpp"

// The kit's pieces by specification, in millimetres. Each call returns the
// index of a shape in the library. Not part of the public interface.
namespace be::building::kit {

inline constexpr int32_t SlabThickness = 120, CopingHeight = 60;

// The differences, in metres, at which the plainer levels take over: they stop
// showing at about 60 and 150 metres. From the second on a wall has no holes,
// and what fills them lies on its face instead. So a wall changes last, and
// what stands before a window first.
inline constexpr float NearError = .045f, BarError = .10f, FarError = .11f, WallError = .13f;
inline constexpr int32_t PostPitch = 1500;
inline constexpr float Lifted = .02f; // How far off the face it lies.

// The colours of glass: as it comes, under a dark film, brown and blue-green.
// `pane` is for windows nobody can see through.
struct Shade {
    glm::vec4 pane{1}, glass{1};
};
const Shade& shade(uint8_t);
uint8_t shadeOf(uint8_t sash); // By style::Sash.

// An opening through a wall. `offset` runs along +X from the wall's -X end;
// heights are from the storey's floor.
struct Hole {
    int32_t offset = 0, width = 0, bottom = 0, top = 0;
    bool closed = false; // What fills it hides it from far away.
    bool pane = false;   // All of it is glass, and the grid of a glass front runs on across it.
};

// A piece of wall, standing along X with its middle at the origin.
struct WallSpec {
    struct Face {
        int32_t base = 0;           // Lowest edge, from the storey's floor.
        int32_t start = 0, end = 0; // How far it stops short of the wall's -X and +X ends; negative runs past them.
        int32_t band = INT32_MIN;   // Below this height it is made of `low`.
        Surface surface = Surface::Plaster, low = Surface::Plaster;
        int32_t glassFrom = 0, glassTo = 0; // Between these heights it is dark glass, windows or not.
        int32_t inset = 0; // How far it stands back towards the middle of the wall, where the other half is a neighbour's.
    };
    int32_t length = 0, thickness = 0, height = 0;
    std::array<Face, 2> faces; // Seen from +Z and from -Z.
    bool capStart = false, capEnd = false; // Closed at the ends, where no other wall covers them.
    bool stepStart = false, stepEnd = false; // A thinner wall goes on there, so either half shows on its own side.
    // A parapet's coping, and how far it runs past the ends.
    bool coping = false;
    int32_t copingStart = 0, copingEnd = 0;
    std::vector<Hole> holes;
    bool facadeOnly = false; // Leaves out the faces inside the building.
    uint8_t shade = 0;       // Of its glass.
    // The metal grid of a front that is all glass: rails at two heights, and
    // posts from the first, this far from the wall's -X end, on.
    int32_t railLow = 0, railHigh = 0, post = -1;
};
struct Placed {
    uint32_t shape = 0;
    bool flipped = false; // Turned by half a turn: a wall and its reverse share a shape.
};
Placed wall(Library&, const WallSpec&);

// A slab about the origin with its top at zero, `depth` along Z. Without a
// `bottom` it is the ground floor. `edge` is how far down its sides show.
struct SlabSpec {
    int32_t width = 0, depth = 0;
    Surface top = Surface::Concrete, bottom = Surface::Ceiling;
    bool ground = false;
    int32_t edge = 0;
    bool fronted = false; // Something hides its sides.
};
uint32_t slab(Library&, const SlabSpec&);

// A plain block standing on the origin.
uint32_t block(Library&, int32_t width, int32_t height, int32_t depth, Surface);

enum class Leaf : uint8_t { Wood, Steel, Glazed };
// The lining and casing of a doorway: X along the wall, standing on the origin.
uint32_t doorway(Library&, int32_t width, int32_t height, int32_t wall, Surface);
// A door leaf that hangs from the Y axis and reaches along +X, its thickness
// on the side of +Z, or of -Z for the other `hand`.
uint32_t leaf(Library&, int32_t width, int32_t height, Leaf, bool hand);
// A sliding door of two panes in a doorway, +Z outside: one stands behind the
// other, towards +X, or -X for the other `hand`, and leaves half of it open.
uint32_t slider(Library&, int32_t width, int32_t height, int32_t wall, bool hand, bool opaque);
inline constexpr int32_t Lining = 15; // Of the opening's width, each side.
// A railing along X. Its bars are drawn; a sheet stands in for them when solid.
uint32_t railing(Library&, int32_t length, int32_t height);
// A railing for shells, flat where nothing shows from the street, and a flat
// sheet in the middle of a wall of that thickness, or of none.
uint32_t rails(Library&, int32_t length, int32_t height);
uint32_t panel(Library&, int32_t width, int32_t height, Surface, int32_t wall = 0);
// A roller shutter in a shop front, +Z towards the street, and the housing it
// winds up into inside. `opaque` hides a shop nobody can enter.
uint32_t shutter(Library&, uint8_t style, int32_t width, int32_t height, int32_t wall, bool opaque);
uint32_t housing(Library&, int32_t width, int32_t height, int32_t wall);

// What exterior() lists, one function a kind, with its `style`. Each stands on
// the bottom of its box: X along the wall, +Z away from it, the origin in the
// middle of the edge at the wall; roof pieces have it in the middle of the box
// and look towards +Z. `opaque` panes hide a building nobody can enter.
// A sash fills a hole in a wall of that thickness, about the wall's middle.
uint32_t sash(Library&, uint8_t style, Pane, uint8_t make, uint8_t wear, int32_t width, int32_t height, int32_t wall, bool opaque);
// What goes with a window's wear, in the frame of its sash: soot above it, a
// sheet out over the sill, and curtains inside. Planks stand like a grille.
uint32_t soot(Library&, uint8_t make, int32_t width, int32_t height, int32_t wall);
uint32_t sheet(Library&, uint8_t make, int32_t width, int32_t wall);
uint32_t curtain(Library&, uint8_t make, int32_t width, int32_t height, int32_t wall);
uint32_t planks(Library&, uint8_t make, int32_t width, int32_t height);
uint32_t grille(Library&, uint8_t style, int32_t width, int32_t height, int32_t depth);
uint32_t enclosure(Library&, uint8_t style, int32_t width, int32_t depth, int32_t height, bool opaque);
uint32_t apron(Library&, uint8_t style, int32_t width, int32_t depth, int32_t height, bool opaque);
uint32_t awning(Library&, uint8_t style, uint8_t make, uint8_t wear, int32_t width, int32_t depth, int32_t height);
uint32_t canopy(Library&, int32_t width, int32_t depth);
uint32_t unit(Library&, int32_t width, int32_t height, int32_t depth); // On a ledge, behind a screen.
// One on a bracket, and a solar heater, by who made it, its age and
// what became of it; and a unit lying where it fell.
uint32_t hung(Library&, uint8_t make, uint8_t wear, int32_t width, int32_t height, int32_t depth, bool left = false); // Its pipes on the right, or on the left.
uint32_t heater(Library&, uint8_t make, uint8_t wear, int32_t width, int32_t depth, int32_t height);
uint32_t wreck(Library&, uint8_t make, uint8_t wear, int32_t width, int32_t depth, int32_t height);
uint32_t rack(Library&, int32_t width, int32_t depth, int32_t height);
inline constexpr int32_t PipeGap = 20; // Between a pipe and its wall.
uint32_t pipe(Library&, int32_t width, int32_t height);
uint32_t sign(Library&, uint8_t style, int32_t width, int32_t height, int32_t depth);
uint32_t head(Library&, uint8_t style, int32_t width, int32_t depth, int32_t height);
uint32_t tank(Library&, uint8_t style, int32_t width, int32_t depth, int32_t height);
uint32_t crest(Library&, uint8_t style, int32_t width, int32_t height, int32_t depth);
uint32_t coolingTower(Library&, int32_t width, int32_t depth, int32_t height);
uint32_t pier(Library&, int32_t width, int32_t depth, int32_t height);
// Treads down from a landing level with the origin to `height` below it, and
// foundations further down to `footing`.
uint32_t steps(Library&, int32_t width, int32_t depth, int32_t height, int32_t footing);
uint32_t porch(Library&, uint8_t style, int32_t width, int32_t depth, int32_t height);

// A flight with its railings, and the floor of the well: the landing of the
// storey the flight starts from, or of the one above the last flight. In the
// frame of the StairPlan.
uint32_t flight(Library&, const StairPlan&);
uint32_t landing(Library&, const StairPlan&, bool above);

// What people hung on the walls of a storey's rooms: calendars, pictures,
// clocks, certificates; boards for notices where they work. Only where the wall
// is bare and nothing tall stands before it.
void hangings(Library&, const Building&, int32_t storey, std::vector<Instance>& out);

} // namespace be::building::kit
