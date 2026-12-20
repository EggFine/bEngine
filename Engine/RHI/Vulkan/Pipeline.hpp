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
    vk::UniquePipeline coverage;
    vk::UniquePipeline lines;
    vk::UniquePipeline transparent;
    vk::UniquePipeline shadow;
    vk::UniquePipeline mirror;
    vk::UniquePipeline atmosphere;
    vk::UniquePipeline rain;
    vk::UniquePipeline overlay;
};

} // namespace be::vulkan
