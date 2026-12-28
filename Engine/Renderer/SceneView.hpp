#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <array>
#include <optional>
#include <span>
#include "Environment/Weather.hpp"

namespace be {
// Corrections to skinned surfaces. Kept separate from joints and rigid props.
using DeformationPalette = std::array<glm::vec4,192>;

struct Sprite {
    glm::vec4 rect; // Normalized top-left position and size in the viewport.
    glm::vec4 uv;   // Normalized top-left position and size in the atlas.
    glm::vec4 tint{1};
    glm::vec4 effect{}; // W = -1 draws a solid tint in the default overlay.
    glm::vec4 params{};
    uint32_t picture{}; // From Renderer::addPicture, to show that instead of the atlas. Zero: the atlas.
};

struct PointLight {
    glm::vec4 positionRadius;
    glm::vec4 colorIntensity;
    // A spot light: the unit direction it faces and the cosine of the outer half
    // angle of its cone. Zero W, the default, lights in every direction.
    glm::vec4 spot{};
};

struct SceneView {
    glm::mat4 viewProjection;
    glm::vec3 eye;
    float seconds;
    std::span<const glm::quat> rotations;
    bool wireframe = false;
    std::span<const Sprite> overlay{};
    glm::mat4 cameraView{1}, projection{1};
    float nearPlane{}, farPlane{}, fov{};
    float solarHour = 16.0f;
    float exposureEV{};
    bool cameraCut{};
    bool showMotion{};
    std::span<const PointLight> lights{};
    glm::vec4 surfaceParams{};
    // Surface parameters for the distant shadow map, which takes about half a
    // second to draw. Plants that sway belong at rest there. Unset: the same.
    std::optional<glm::vec4> distantParams{};
    glm::vec4 postParams{};
    glm::vec4 previewRect{},previewSource{}; // Normalized destination and source for a live scene detail.
    float lodPixelError = 1.f; // Zero forces original geometry. Measured at output resolution.
    float hdrPeakNits=1000, uiWhiteNits=200;
    float hdrPaperWhite=320;
    bool interpolateScene=true; // False for full-screen UI, loading and paused frames.
    std::span<const glm::mat4> pose{}; // Optional object palette for articulated meshes.
    glm::vec2 reflectionPlanes{}; // World-space Y. Equal heights request only one capture.
    Environment environment{};
    float hazeBase = 0; // World-space Y above which haze thins out.
    uint32_t variant{};
    std::span<const glm::mat4> previousPose{};
    uint32_t diagnostic{}; // Application-defined debug visualization, zero for normal rendering.
    bool occlusionCulling = true; // GPU occlusion culling of placed parts. Off for diagnostics and A/B timing.
    // Per-part culling, level of detail and draw commands on the GPU, where the
    // device allows it. Off records them on the CPU, for diagnostics and A/B timing.
    bool gpuDriven = true;
    // False only when no surface in this view samples the planar reflection
    // atlas. The first frame still initializes the bound images.
    bool captureReflections = true;
    // Further skinned characters. Each holds ActorJoints transforms, current and
    // previous frame, read by materials whose `palette` names it.
    static constexpr size_t ActorJoints=64,MaxActors=8;
    std::span<const glm::mat4> actorPoses{},previousActorPoses{};
    const DeformationPalette* deformation{};
    const DeformationPalette* previousDeformation{};
};

} // namespace be
