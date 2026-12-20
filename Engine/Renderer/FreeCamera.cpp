#include "Renderer/FreeCamera.hpp"
#include "Renderer/Perspective.hpp"
#include <algorithm>
#include <cmath>

namespace be {

FreeCamera::FreeCamera(const StaticScene& scene, Extent viewport) {
    const auto& mesh = scene.mesh;
    const auto center = (mesh.maximum + mesh.minimum)*0.5f;
    radius_ = std::max(0.01f,glm::length(mesh.maximum - mesh.minimum)*0.5f);
    speed_ = radius_*0.16f;
    if (scene.camera) {
        home_ = *scene.camera;
    } else {
        // Fit the bounding sphere in the narrower field of view, also in portrait.
        const float aspect = float(viewport.width)/float(viewport.height);
        const float fov = glm::radians(55.f);
        const float angle = std::atan(std::tan(fov*0.5f)*std::min(aspect,1.f));
        const auto look = glm::normalize(glm::vec3(-0.32f,-0.15f,-1));
        home_ = {center-look*(1.04f*radius_/std::sin(angle)), look, fov};
    }
    reset();
}

void FreeCamera::reset() {
    position_ = home_.position;
    yaw_ = std::atan2(home_.forward.x,-home_.forward.z);
    pitch_ = std::asin(std::clamp(home_.forward.y,-0.99999f,0.99999f));
    fov_ = std::clamp(home_.verticalFov,0.12f,2.7f);
}

glm::vec3 FreeCamera::forward() const {
    return {std::sin(yaw_)*std::cos(pitch_),std::sin(pitch_),-std::cos(yaw_)*std::cos(pitch_)};
}

void FreeCamera::update(const CameraInput& input, Movement m, float deltaSeconds) {
    if (input.resetView) {
        reset();
        return;
    }
    yaw_ += input.dragX*0.0026f*fov_;
    pitch_ = std::clamp(pitch_-input.dragY*0.0026f*fov_,-1.565f,1.565f);
    fov_ = std::clamp(fov_*std::exp(-0.085f*input.wheel),0.12f,2.7f);
    const glm::vec3 right{std::cos(yaw_),0,std::sin(yaw_)};
    const auto direction = right*m.right + glm::vec3(0,m.up,0) + forward()*m.forward;
    const float length = glm::length(direction);
    if (length>0) position_ += direction*(deltaSeconds*speed_*(m.fast ? 3.5f : 1.f)/length);
}

SceneView FreeCamera::view(Extent viewport, float time, bool wireframe) const {
    const float nearZ = std::min(0.04f,radius_*0.002f);
    const float farZ = std::max(radius_*18.f,glm::distance(home_.position,position_)+radius_*4.f);
    auto frame = perspectiveView(viewport, position_, position_ + forward(), fov_, nearZ, farZ, time);
    frame.wireframe = wireframe;
    return frame;
}

} // namespace be
