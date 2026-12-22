#pragma once

#include "Modules/Building/Building.hpp"

#include <span>

// What hangs on a building's outside and stands on its roof: window frames,
// burglar bars, air conditioners, awnings, enclosed balconies, pipes, water
// tanks. An estate shares its design; every household changes its own part of
// it. Houses and shophouses each go their own way.
namespace be::building {

enum class Fixture : uint8_t {
    Sash,           // The frame and lights of a window. Every window has one.
    Grille,         // Burglar bars over a window.
    Enclosure,      // What closes a balcony between its rail and the ceiling.
    Apron,          // A solid front in place of a balcony's bars.
    Canopy,         // A concrete slab over a door or over the top balcony.
    Awning,         // A light sheet over a window or a door.
    AirConditioner, // The outdoor unit.
    DryingRack,     // Poles held out from a window or a balcony.
    Downpipe,       // One length of it for every storey it passes.
    Signboard,      // Blank so far, painted in one of a few colours.
    StairHead,      // The little house a stair or a lift ends in on the roof.
    WaterTank,
    SolarHeater,
    Shutter,        // The roller shutter of a shop. Every shop front has one.
    Band,           // A ledge across the front at the level of a floor.
    Crest,          // The raised middle of a front's parapet.
    CoolingTower,   // Of an office building's air conditioning.
    Wreck,          // An outdoor unit that fell, under where it hung. Only weathered() makes them.
    Pier,           // A rib up the front, one length of it for every storey.
    Steps,          // Up to a door, from the ground to the floor inside.
    Porch,          // A roof on columns over the steps, or one hung from the wall.
    Count
};
inline constexpr int Fixtures = int(Fixture::Count);
const char* name(Fixture);

// Variants, held in Fitting::style.
namespace style {
// Old steel casements under small lights, sliding panes, a household's new
// ones, the large fixed panes of a glass front, sliding panes under a dark
// film, and fixed ones of brown and of blue-green glass.
enum Sash : uint8_t { Casement, Sliding, Replaced, Curtain, Film, Bronze, Teal };
// The panes of a glass front do not open.
constexpr bool fixed(uint8_t sash) { return sash == Curtain || sash == Bronze || sash == Teal; }
enum Grille : uint8_t { Flat, Cage };                // Against the wall, or standing out with room for flower pots.
enum Enclosure : uint8_t { Glazed, Barred };
enum Apron : uint8_t { Masonry, Panel, Glass };
enum Awning : uint8_t { Pitched, Arched };
enum AirConditioner : uint8_t { Bracket, Louvre };   // On angle irons, or on a ledge behind a screen.
enum Signboard : uint8_t { Red, Blue, Green, Cream, Yellow, Brown, Boards }; // Boards: how many.
enum WaterTank : uint8_t { Concrete, Upright, Lying }; // A box, or a steel drum on a frame.
enum Shutter : uint8_t { Down, Stuck, Up };          // Stuck halfway: people can duck under it.
enum Crest : uint8_t { Gable, Round, Stepped };
enum StairHead : uint8_t { Stair, Plant };           // Plant: over the lifts, with the tank room on top where it is large.
enum Porch : uint8_t { Columns, Hung };
} // namespace style

// What has become of it, held in Fitting::wear. Zero is whole.
namespace wear {
// Whether a window is open or broken is up to Window::pane; this is how it
// looks besides. Curtains drawn, a bed sheet hung out over the sill, broken
// behind its bars, and burnt out with soot up the wall.
enum Sash : uint8_t { Plain, Drawn, Sheeted, Smashed, Burnt };
enum Grille : uint8_t { Bars, Planks }; // Planks: nailed across the window in place of the bars.
// Added to the make of a burnt window without a bare wall above it.
inline constexpr uint8_t InTheWay = 128;
// One arm of its bracket snapped, without its sheets, without its guard, and
// carried off or fallen, which leaves the bracket and the cut pipes.
enum AirConditioner : uint8_t { Hung, Sagging, Stripped, Unguarded, Taken };
enum SolarHeater : uint8_t { Standing, Cracked, Toppled, Drained }; // Without some tubes, off its legs, without its drum.
enum Awning : uint8_t { Taut, Torn, Fallen, Bare }; // With holes, down at one end, nothing left but its irons.
} // namespace wear

inline constexpr int32_t ParapetHeight = 900; // Round every flat roof.
// How far a building with steps to its doors stands above the street.
inline constexpr int32_t Raised = 450, Tread = 300;
bool raised(const Building&);

// What carries a fitting, and takes it along when it falls.
enum class Host : uint8_t { Window, Door, Balcony, Wall, Roof };

struct Fitting {
    Fixture type = Fixture::Sash;
    uint8_t style = 0;
    Host host = Host::Wall;
    int32_t floor = 0;      // The storey it belongs to. Roof pieces: the storey under them.
    int32_t source = -1;    // Index of the host on that storey: a window, door, balcony or wall; on a roof, the room under it.
    int32_t household = -1; // Whose it is; -1 for the building's own.
    Rect box;               // Plan extent in millimetres.
    int32_t bottom = 0, top = 0; // Elevations in millimetres.
    Side facing = Side::Front;   // Away from the wall; on a roof, where its door or its collector looks.
    // Units and heaters: who made it, in the two low bits, and how old it looks,
    // in the next two. Awnings: the colour, and in the third which way it came
    // apart. Windows: the cloth, or which way they broke. Planks: which way they lie.
    uint8_t make = 0;
    uint8_t wear = 0;
};

// Derived from the model and its seeds on demand, like components().
std::vector<Fitting> exterior(const Building&);

} // namespace be::building
