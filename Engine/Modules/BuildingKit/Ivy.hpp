#pragma once
#include "Modules/BuildingKit/Kit.hpp"

namespace be::building::kit {
// Add climbing plants to exposed arcade columns in an assembled shell or
// standalone building. Never attach to shop doors, beams or internal walls.
void arcadeIvy(Library&, const Building&, std::vector<Instance>&);
}
