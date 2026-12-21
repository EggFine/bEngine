#pragma once

#include "Modules/Building/Validate.hpp"

// The validator's route checks: through doors on a floor and stair flights
// between floors. Not part of the public interface.
namespace be::building {

// Every room of a household can be reached from its entrance, walking only
// through rooms of that household, across floors by its own stairs.
void checkReach(const Building&, Report&);
// Every floor and every front door can be reached from the street, entering a
// household's rooms only through its front door.
void checkStoreys(const Building&, Report&);

} // namespace be::building
