#pragma once

#include "Modules/Building/Building.hpp"

#include <iosfwd>

// A line-per-element text form of the semantic model, for tools such as the
// floor plan atlas and for diffing two generator versions by eye.
namespace be::building {

const char* name(Kind);
void write(std::ostream&, const Building&);

} // namespace be::building
