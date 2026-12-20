#pragma once

#include "Scene/StaticScene.hpp"
#include <filesystem>
#include <functional>

namespace be {

// Load one glTF 2.0 default scene, flattening static node transforms into world space.
using TextureProgress = std::function<void(size_t decoded,size_t total)>;
[[nodiscard]] StaticScene loadGltf(const std::filesystem::path& path,TextureProgress progress={});

// Single-skeleton characters use the object palette with up to four influences.
// In this opt-in path, UV1 holds exact integer codes for 4x6-bit joint indices
// and three 8-bit weights. The last weight is the residual to 255.
struct SkinJoint {
    std::string name;
    glm::mat4 inverseBind;
    int parent=-1;
};
using SkinBinding=std::vector<SkinJoint>;
// Optional per-primitive morph displacements in the bind mesh. The caller can
// pack the required expressions without changing the layout of static vertices.
struct SkinTarget {
    std::string name;
    size_t first{};
    std::vector<glm::vec3> positions,normals;
};
[[nodiscard]] StaticScene loadSkinnedGltf(const std::filesystem::path& path,SkinBinding& joints,
                                          TextureProgress progress={},std::vector<SkinTarget>* targets=nullptr);

} // namespace be
