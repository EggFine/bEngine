#pragma once

#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Atmosphere.hpp"

namespace be::vulkan {

// Immutable descriptor sets are shared by both in-flight frames.
struct Materials final {
    Materials(Context&, const Mesh&, vk::AccelerationStructureKHR);
    void update(uint32_t frame, const SceneView&,const TemporalFrame&,bool shadowRays,bool reflectionRays);
    Atmosphere atmosphere;
    static constexpr uint32_t mirrorWidth=1536,mirrorHeight=864;
    uint32_t mirrorLevels=1;
    std::unique_ptr<ImageResource> mirrorColor,mirrorDepth;
    vk::UniqueImageView mirrorAttachment;
    void filterMirrors(vk::CommandBuffer cmd,uint32_t layers) const;
    vk::UniqueSampler mirrorSampler;
    std::vector<bool> reflectable;
    glm::vec3 center{};
    float radius{};
    bool panorama{};
    static constexpr uint32_t shadowSize = 4096;
    uint32_t dynamicSize=2048;
    float nearRadius{};
    glm::mat4 lightMatrix{1},closeMatrix{1};
    float farHour{};
    std::unique_ptr<ImageResource> shadow, movingShadow;
    vk::UniqueSampler shadowSampler;
    std::unique_ptr<Buffer> parameters;
    std::vector<std::unique_ptr<ImageResource>> images;
    std::vector<vk::UniqueSampler> samplers;
    vk::UniqueDescriptorSetLayout layout;
    vk::UniqueDescriptorPool pool;
    std::vector<vk::DescriptorSet> sets;
    std::vector<AlphaMode> alpha;
    std::vector<bool> unlit, animated;
    std::array<std::unique_ptr<Buffer>,FramesInFlight> skyBuffers;
    vk::UniqueDescriptorSetLayout skyLayout;
    vk::UniqueDescriptorPool skyPool;
    std::vector<vk::DescriptorSet> skySets;
};

} // namespace be::vulkan
