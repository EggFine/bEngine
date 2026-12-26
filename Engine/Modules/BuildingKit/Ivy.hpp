#pragma once
#include "Modules/BuildingKit/Kit.hpp"

namespace be::building::kit {
// Add climbing plants to exposed arcade columns in an assembled shell or
// standalone building. Never attach to shop doors, beams or internal walls.
void arcadeIvy(Library&, const Building&, std::vector<Instance>&);
// Root at the origin. Each variant covers a small strip of wall or trails
// down from a ledge. The wall faces +Z. Leaves never enter collision.
enum class Growth : uint8_t { Climbing, Trailing, Tuft };
uint32_t creeper(Library&,Growth,int variant);
uint32_t runner(Library&,int variant); // A vine spreading along a ledge.
}
