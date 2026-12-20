#pragma once
#include "RHI/Vulkan/Pipeline.hpp"
#include "RHI/Vulkan/Swapchain.hpp"

namespace be::vulkan {

// Post-processing works at two resolutions. The scene and motion buffers
// are render-sized. The HUD never goes through temporal reconstruction.
class Compositor {
public:
    Compositor(Context&, const Swapchain&, const std::filesystem::path&);
    void finish(vk::CommandBuffer, uint32_t slot, const Swapchain&, vk::ImageView backBuffer,
                const SceneView&,const TemporalFrame&,const Pipeline&,const Atlas*) const;

private:
    Context& ctx_;
    vk::UniqueSampler linear_, point_;
    vk::UniqueDescriptorSetLayout descriptors_;
    vk::UniqueDescriptorPool pool_;
    std::vector<vk::DescriptorSet> sets_;
    vk::UniquePipelineLayout layout_;
    vk::UniquePipeline motion_, tone_, combine_;
};

} // namespace be::vulkan
