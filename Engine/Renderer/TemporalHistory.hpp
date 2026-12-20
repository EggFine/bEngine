#pragma once
#include "Renderer/SceneView.hpp"
#include "Platform/Extent.hpp"
#include <cstdint>

namespace be {

// Pixel displacements are current -> previous, top-left origin, no projection jitter.
struct TemporalFrame {
    glm::mat4 clipToPrevious{1};
    glm::mat4 jitteredViewProjection{1};
    glm::vec2 jitterPixels{};
    bool reset = true;
    uint32_t number = 0;
    glm::mat4 previousViewProjection{1};
    glm::vec4 previousSurface{};
    float previousSeconds{};
};

class TemporalHistory {
public:
    TemporalFrame begin(const SceneView&, Extent render, Extent output, bool jitter) const;
    void presented(const SceneView&);
    void invalidate() { valid_ = false; }

private:
    glm::mat4 previous_{1};
    glm::vec3 eye_{};
    glm::vec4 surface_{};
    float seconds_{};
    bool wire_{}, valid_{};
    uint32_t frame_{};
};

} // namespace be
