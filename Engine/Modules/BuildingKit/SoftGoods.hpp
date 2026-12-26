#pragma once
#include "Modules/BuildingKit/Kit.hpp"
#include <optional>

namespace be::building::kit {
// Furnishings without collision. Placement respects the finished plan and
// the surviving fittings rather than assigning new furniture indices.
std::optional<Instance> sideCurtains(Library&, const Building&, const Fitting&);
std::optional<Instance> floorCovering(Library&, const Building&, int floor, int room);
}
