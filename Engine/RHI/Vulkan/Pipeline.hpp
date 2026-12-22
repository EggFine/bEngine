#pragma once

#include "RHI/Vulkan/Context.hpp"

namespace be::vulkan {

struct Push {
    glm::mat4 viewProjection;
    glm::vec4 rotation;
    glm::vec4 eyeTime;
    glm::vec4 screen;
    glm::vec4 originHeight{};
};
static_assert(sizeof(Push) == 128 && offsetof(Push, originHeight) == 112);

inline constexpr auto ShaderStages = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;
vk::UniqueShaderModule loadShader(vk::Device, const std::filesystem::path&);

struct Pipeline final {
    Pipeline(Context&, vk::Format, const std::filesystem::path& shaders, vk::DescriptorSetLayout atlas,
             vk::DescriptorSetLayout materials, vk::DescriptorSetLayout lighting);

    vk::Format format;
    bool writesMotion{};
    vk::UniquePipelineLayout layout;
    vk::UniquePipeline solid;
    // Depth prepass, without colour attachments, biased slightly away from the camera. The main pass then
    // tests and writes depth as before, so a vertex shader compiled differently
    // for the two pipelines can never hide the surface the prepass came from.
    vk::UniquePipeline depth;
    vk::UniquePipeline coverage;
    vk::UniquePipeline lines;
    vk::UniquePipeline transparent;
    vk::UniquePipeline shadow, rollingShadow; // They differ in the depth format.
    vk::UniquePipeline mirror;
    vk::UniquePipeline atmosphere;
    vk::UniquePipeline rain;
    vk::UniquePipeline overlay;
};

} // namespace be::vulkan
