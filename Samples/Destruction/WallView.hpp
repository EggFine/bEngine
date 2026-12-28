#pragma once
#include "Runtime/WallTrial.hpp"
#include "Platform/Extent.hpp"

namespace be::play {
// A CPU view of the recorded rigid bodies, shared by the sample and MCP.
// Pick a cell in the default front view. Coordinates are fractions of the viewport.
std::optional<uint16_t> pickCell(const physics::WallSpec&, glm::vec2 uv);
std::vector<uint8_t> drawWall(const WallTrace&,unsigned step,Extent);
}
