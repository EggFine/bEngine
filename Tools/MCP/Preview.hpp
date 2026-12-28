#pragma once
#include "Runtime/Prefab.hpp"

namespace be::mcp {
std::string encodePng(std::vector<uint32_t>& pixels, int width, int height);
std::string renderBoxes(const play::Prefab& prefab, const std::vector<glm::mat4>& transforms);
} // namespace be::mcp
