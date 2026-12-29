#pragma once
#include "Scene/Mesh.hpp"
#include <map>
#include <filesystem>
#include <string_view>

namespace be {
// Static, embedded glTF 2.0 triangle scenes for vertex-colour canvas layers.
// The full renderer's loadGltf remains the path for textures and animation.
Mesh decodeModel(std::string_view bytes);
// A named node can contain multiple primitives. Keep each authored pivot at
// its local origin. UV1 stores glTF roughness and the peak emissive factor.
using ModelParts = std::map<std::string, Mesh, std::less<>>;
ModelParts decodeModelParts(std::string_view bytes);
class ModelCache {
  public:
    // References remain valid until clear() or destruction.
    const Mesh& load(const std::filesystem::path&);
    void clear() { models_.clear(); }
    size_t size() const { return models_.size(); }

  private:
    std::map<std::filesystem::path, Mesh> models_;
};
} // namespace be
