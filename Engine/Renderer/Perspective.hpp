#pragma once

#include "Renderer/SceneView.hpp"
#include "Platform/Extent.hpp"

namespace be {

// Right-handed, zero-to-one depth, vertical FOV in radians.
SceneView perspectiveView(Extent viewport, glm::vec3 eye, glm::vec3 target,
                          float verticalFov, float nearPlane, float farPlane, float seconds,
                          bool reverseDepth=false);

} // namespace be
