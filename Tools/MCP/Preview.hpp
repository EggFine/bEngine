#pragma once
#include "Runtime/Prefab.hpp"

namespace be::mcp {
std::string renderBoxes(const play::Prefab& prefab, const std::vector<glm::mat4>& transforms);
} // namespace be::mcp
