#include "Renderer/Perspective.hpp"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <stdexcept>

namespace be {
SceneView perspectiveView(Extent viewport, glm::vec3 eye, glm::vec3 target,
                          float verticalFov, float nearPlane, float farPlane, float seconds, bool reverseDepth) {
    if (viewport.width <= 0 || viewport.height <= 0 || !(nearPlane > 0 && farPlane > nearPlane))
        throw std::invalid_argument("Invalid perspective viewport or clip range");
    const auto aspect = float(viewport.width) / float(viewport.height);
    // Build reversed Z directly. Subtracting an already rounded depth from 1
    // would discard the precision needed to separate distant surfaces.
    auto projection=reverseDepth ? glm::perspectiveRH_ZO(verticalFov,aspect,farPlane,nearPlane)
                                 : glm::perspectiveRH_ZO(verticalFov,aspect,nearPlane,farPlane);
    projection[1][1] *= -1;
    const auto view = glm::lookAtRH(eye, target, glm::vec3(0, 1, 0));
    SceneView frame{projection * view, eye, seconds, {}};
    frame.cameraView = view;
    frame.projection = projection;
    frame.nearPlane = nearPlane;
    frame.farPlane = farPlane;
    frame.fov = verticalFov;
    return frame;
}
} // namespace be
