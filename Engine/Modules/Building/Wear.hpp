#pragma once

#include "Modules/Building/Exterior.hpp"

#include <functional>

// What years without anyone to mend it have done to a building's outside.
// generate() and exterior() give it as people left it; these two go over that.
namespace be::building {

// What a household went through, as far as the street can tell.
struct Trace {
    bool hurried = false;  // Left in a hurry.
    bool searched = false; // Broken into, and stripped of what someone could use.
    bool burnt = false;
    bool shut = false;     // Nobody came out: everything is still in its place.
};
using Traces = std::function<Trace(int32_t household)>;

// What the whole building went through.
struct Ordeal {
    bool burnt = false;
    uint8_t battered = 0; // The bit(Side) of every side that storms blew against.
};

// Breaks and opens some of the windows that are shut, and touches no others: the
// way in stays a way in, and bars stay bars. Call it right after generate(),
// before anything looks at the windows. The same building always comes out the same.
void weather(Building&, const Ordeal& = {}, const Traces& = {});

// The same fittings in the same order, aged and damaged, and what fell off
// them at the end, under where it hung. Most stay whole: damage gathers in some
// buildings, and there in some homes. The same building always comes out the
// same. Without the last two only time has passed. It changes nothing a
// building is made of, so GeneratorVersion does not count it.
std::vector<Fitting> weathered(const Building&, std::vector<Fitting>, const Ordeal& = {}, const Traces& = {});

} // namespace be::building
