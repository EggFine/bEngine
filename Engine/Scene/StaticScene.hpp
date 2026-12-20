#pragma once

#include "Scene/Mesh.hpp"
#include <optional>

namespace be {

struct Viewpoint {
    glm::vec3 position;
    glm::vec3 forward;
    float verticalFov;
};

struct StaticScene {
    Mesh mesh;
    std::optional<Viewpoint> camera;
};

} // namespace be
