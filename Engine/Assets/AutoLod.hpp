#pragma once

#include "Scene/Mesh.hpp"
#include <span>

namespace be {

// Levels refer to the original local vertices. Build once per glTF primitive,
// then remap indices for each flattened instance (including negative scales).
struct LodChain {
    struct Level {
        std::vector<uint32_t> indices;
        float error{};
    };
    std::array<Level, 3> levels;
};

inline constexpr uint32_t MinLodTriangles = 128;
LodChain simplifyLods(std::span<const Vertex> vertices, std::span<const uint32_t> indices,
                      std::span<const uint8_t> anchors = {});
void appendLods(Mesh& mesh, DrawRange& part, const LodChain& chain, uint32_t firstVertex,
                const glm::mat3& basis);
} // namespace be
