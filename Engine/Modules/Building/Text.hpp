#pragma once

#include "Modules/Building/Building.hpp"

#include <iosfwd>

// A line-per-element text form of the semantic model, for tools such as the
// floor plan atlas and for diffing two generator versions by eye.
namespace be::building {

const char* name(Kind);
void write(std::ostream&, const Building&);
// A hash of every generated value, for checking that two machines or two
// runs built the same building.
uint64_t digest(const Building&);

} // namespace be::building
