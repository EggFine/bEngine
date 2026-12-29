#pragma once

#include "Platform/Extent.hpp"
#include "Scene/Mesh.hpp"
#include <span>

namespace be {

// Small independent 3D views on a 2D canvas. Positions and light directions
// are in world space. Linear RGB, opaque triangles, zero-to-one clip depth.
// Negative roughness preserves the original vertex shader. With mapped=true,
// UV1 packs roughness and an emissive mask. Emission scales the base colour.
struct Surface3D {
    float roughness = -1;
    float specular = .24f;
    float emission{};
    bool mapped{};
};
struct Model3D {
    const Mesh* mesh{};
    glm::mat4 transform{1};
    glm::vec3 tint{1};
    Surface3D surface{};
};

struct Layer3D {
    std::span<const Model3D> models;
    glm::mat4 viewProjection{1};
    glm::vec3 eye{0,0,5};
    glm::vec3 toLight{-0.45f,0.85f,0.65f};
    glm::vec3 ambient{.36f,.39f,.48f};
    glm::vec3 light{.88f,.84f,.78f};
    float gloss = .32f;
    bool preferGpu = false; // Same-device depth pass where supported; otherwise portable rasterization.
    // Optional directional shadow map on the D3D11 canvas. Zero disables it.
    float shadowRadius{};
    glm::vec3 shadowCenter{};
    bool antialias{}; // Optional four-sample coverage on D3D11.
};

// Reuses scratch storage across renders. No device or window is required.
// The returned straight-alpha RGBA8 view is valid until the next render.
class LayerBuffer {
public:
    std::span<const uint8_t> render(Extent pixels, const Layer3D&);

private:
    std::vector<float> depth_;
    std::vector<uint8_t> color_;
};
} // namespace be
