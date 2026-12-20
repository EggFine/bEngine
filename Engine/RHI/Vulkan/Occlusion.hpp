#pragma once

#include "RHI/Vulkan/Swapchain.hpp"
#include <glm/glm.hpp>
#include <array>
#include <filesystem>
#include <span>

namespace be::vulkan {

// Two-phase GPU occlusion culling for the main view. The renderer first draws
// the depth of what was visible last frame, builds a hierarchical depth pyramid
// from it, tests the rest and the main pass against that pyramid, and draws
// what became visible. Culling only sets the instance count of indirect
// commands the CPU has already written, so order, pipelines and LOD choices
// stay as recorded. A command is a whole part or one cluster of its triangles;
// `clusterOf` says which. Parts whose records hold no reliable bounds are
// always drawn. Other views, such as reflections, use the frustum test alone.
// Single-sample depth only.
class Occlusion final {
public:
    enum Mode : uint32_t { LastVisible, Disoccluded, Final, Frustum };
    Occlusion(Context&, const Swapchain&, const std::filesystem::path& shaders,
              std::span<const vk::Buffer,FramesInFlight> commands, std::span<const vk::Buffer,FramesInFlight> clusterOf,
              vk::Buffer records, vk::Buffer clusters, size_t parts);
    Occlusion(const Occlusion&) = delete;
    Occlusion& operator=(const Occlusion&) = delete;
    // Outside a render pass, after depth writes. Leaves the depth target in the
    // depth attachment layout, ready to be loaded again.
    void build(vk::CommandBuffer, uint32_t frame) const;
    // Sets instanceCount of commands [first, first+count) of this frame's buffer.
    // Outside a render pass. The commands are ready for indirect draws afterwards.
    void cull(vk::CommandBuffer, uint32_t frame, uint32_t first, uint32_t count, Mode,
              const glm::mat4& viewProjection) const;

private:
    Context& ctx_;
    const Swapchain& swap_;
    vk::Extent2D size_;
    uint32_t levels_{};
    std::unique_ptr<ImageResource> pyramid_;
    std::vector<vk::UniqueImageView> levelViews_;
    std::unique_ptr<Buffer> visible_;
    vk::UniqueDescriptorSetLayout reduceLayout_, cullLayout_;
    vk::UniquePipelineLayout reducePipelineLayout_, cullPipelineLayout_;
    vk::UniquePipeline reduce_, cull_;
    vk::UniqueDescriptorPool pool_;
    std::vector<vk::DescriptorSet> reduceSets_; // Level 0 for each frame in flight, then one per further level.
    std::array<vk::DescriptorSet,FramesInFlight> cullSets_{};
};

} // namespace be::vulkan
