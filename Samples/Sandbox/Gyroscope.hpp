#pragma once

#include "Renderer/FreeCamera.hpp"
#include <array>

class Gyroscope {
public:
    static be::Mesh buildMesh();
    void input(const be::CameraInput& events);
    be::SceneView view(be::Extent size, float seconds, bool wireframe);

private:
    float yaw_ = 0.0f;
    float pitch_ = 0.0f;
    float zoom_ = 1.0f;
    std::array<glm::quat, 6> rotations_{};
};
