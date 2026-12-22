#pragma once

#include "Modules/Building/Building.hpp"
#include "Modules/Building/Sizes.hpp"

#include <span>

// How a flight of the plan is built inside its stairwell. The generator, the
// validator and whatever draws the stairs take the same measures from here.
namespace be::building {

inline constexpr int32_t HalfWall = 120; // Half the walls round a well.
// A run hangs on a sloping slab, its ends and those of the landings on beams.
inline constexpr int32_t StairWaist = 160, StairBeam = 250, StairBeamWidth = 200, StairSlab = 120;
// The street door of a stair that doubles back opens this far below the
// ground floor, so its head clears the half landing over it: five steps.
inline constexpr int32_t SunkenSteps = 5, SunkenTread = 280, SunkenDepth = 750;
// People are up to 1.8 m tall and lifted by a step before they stand on it.
inline constexpr int32_t StairHeadroom = 2000, Shoulder = 300;

// Lengths are measured down the clear well from its end at the floor landing.
struct Staircase {
    int32_t flight = -1, floor = 0; // Index into Building::flights, and the storey it starts from.
    Rect well;                      // What the rooms of both storeys share, clear of the walls.
    bool alongY = false, highEnd = false; // The axis it runs along, and whether the floor landing is at the high end.
    int32_t width = 0, length = 0;
    int32_t landing = 0, end = 0;  // Depth of the floor landing, and of the least one at the far end of a straight flight.
    int32_t lane = 0, tread = 0;   // Width of a run, and going of a step.
    int32_t first = 0, second = 0; // Risers in the runs. No second run: straight.
    int32_t storey = 0;            // Height climbed.
    bool firstHigh = false;        // The first run is on the far side of the well.
    bool top = false;              // No flight above it.
    int32_t sunken = 0;            // Depth of the street door's floor below the landing.

    int32_t risers() const { return first + second; }
    int32_t turnAt() const { return landing + (first - 1) * tread; } // Where the half landing begins.
    int32_t backAt() const { return second ? turnAt() - (second - 1) * tread : turnAt(); } // Where the flight reaches the storey above.
    int32_t level(int32_t riser) const { return int32_t(int64_t(storey) * riser / risers()); }
};
// Every flight but the lifts, in the order of Building::flights.
std::vector<Staircase> staircases(const Building&);
// The flight that starts where `s` arrives, or null.
const Staircase* above(const Building&, std::span<const Staircase>, const Staircase& s);

// The least height over the head of someone who takes the flight, or walks
// in from a sunken street door, under its own parts and those of the `next`
// flight up.
int32_t headroom(const Staircase&, const Staircase* next);
// Whether a door leads to where the flight begins, or where it arrives with
// `up`, and none opens onto its steps.
bool open(const Building&, const Staircase&, bool up);

} // namespace be::building
