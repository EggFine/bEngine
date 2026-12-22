#pragma once

#include "Modules/Building/Validate.hpp"

#include <span>
#include <vector>

// Routes through a building, by the doors on a floor and the stair flights
// between floors, and the validator's checks of them. Not part of the public
// interface.
namespace be::building {

// Every room of a household can be reached from its entrance, walking only
// through rooms of that household, across floors by its own stairs.
void checkReach(const Building&, Report&);
// Every floor and every front door can be reached from the street, entering a
// household's rooms only through its front door.
void checkStoreys(const Building&, Report&);
// From every front door, a stair or the way outside is at most 15 m off
// through shared space. Above 18 storeys there are two stairs to choose from,
// and from 12 storeys two lifts.
void checkEgress(const Building&, Report&);
// People fit under and between the parts of every stair.
void checkStairs(const Building&, Report&);

// Of these doors of the ground floor, those that people from the street need
// to get upstairs when the others are shut. At least one, if there is no other
// way in from there.
std::vector<int32_t> waysIn(const Building&, std::span<const int32_t> shut);

} // namespace be::building
