#pragma once
#include "RHI/Vulkan/Pictures.hpp"
#include "RHI/Vulkan/PassTimer.hpp"
#include "RHI/Vulkan/Pipeline.hpp"
#include "RHI/Vulkan/Swapchain.hpp"

namespace be::vulkan {

// The scene of one frame in standard range, on its way to the CPU.
struct Shot {
    Shot(Context&, vk::Extent2D);
    vk::Extent2D size;
    ImageResource image;
    Buffer pixels;
    uint32_t slot{}; // The frame in flight that draws it.
    bool done{};     // That frame has finished.
};

// Post-processing works at two resolutions. The scene and motion buffers
// are render-sized. The HUD never goes through temporal reconstruction.
class Compositor {
public:
    Compositor(Context&, const Swapchain&, const std::filesystem::path&);
    void finish(vk::CommandBuffer, uint32_t slot, const Swapchain&, vk::ImageView backBuffer,
                const SceneView&,const TemporalFrame&,const Pipeline&,const Atlas*,const Pictures&,const Shot*,PassTimer&) const;

private:
    Context& ctx_;
    vk::UniqueSampler linear_, point_;
    vk::UniqueDescriptorSetLayout descriptors_;
    vk::UniqueDescriptorPool pool_;
    std::vector<vk::DescriptorSet> sets_;
    vk::UniquePipelineLayout layout_;
    vk::UniquePipeline motion_, tone_, combine_, plain_;
    mutable std::array<bool,FramesInFlight> clearUi_{};
};

} // namespace be::vulkan
