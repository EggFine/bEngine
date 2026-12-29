#pragma once
#include "Runtime/WallTrial.hpp"
#include "Platform/Extent.hpp"
#include "Scene/Mesh.hpp"

namespace be::play {
// A CPU view of the recorded rigid bodies, shared by the sample and MCP.
// Pick a cell in the default front view. Coordinates are fractions of the viewport.
std::optional<uint16_t> pickCell(const physics::WallSpec&, glm::vec2 uv);
// Rigid geometry of the same trace for Vulkan upload. The receiver and
// shadows are supplied by the renderer, so no CPU shadow grid is included.
void wallGeometry(const WallTrace&,unsigned step,Mesh&,uint32_t material);
std::vector<uint8_t> drawWall(const WallTrace&,unsigned step,Extent);
}
