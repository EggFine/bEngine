#pragma once

#include "Scene/StaticScene.hpp"
#include "Renderer/SceneView.hpp"
#include "Platform/Extent.hpp"

namespace be {

struct Movement {
    float right{}, up{}, forward{};
    bool fast{};
};

struct CameraInput {
    bool resetView{};
    float dragX{}, dragY{}, wheel{};
};

class FreeCamera {
public:
    FreeCamera(const StaticScene& scene, Extent viewport);
    void update(const CameraInput&, Movement, float deltaSeconds);
    [[nodiscard]] SceneView view(Extent viewport, float time, bool wireframe) const;

private:
    void reset();
    [[nodiscard]] glm::vec3 forward() const;
    Viewpoint home_;
    glm::vec3 position_{};
    float yaw_{}, pitch_{}, fov_{};
    float radius_{}, speed_{};
};

} // namespace be
