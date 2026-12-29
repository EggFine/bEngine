#pragma once
#include "RHI/Vulkan/Memory.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "Renderer/TemporalHistory.hpp"

namespace be::vulkan {
struct PassTimer;
struct AtmosphereUniform {
    glm::vec4 climate,flow,layer,control,skyTint,hazeTint,eye,gridMin,gridSize;
};

// Shared by all shadow, mirror, and main views of the same material scene.
class Atmosphere {
public:
    Atmosphere(Context&,const Mesh&);
    AtmosphereUniform constants(const SceneView&,glm::vec3 sun) const;
    // The last is a stand-in for the view's own clouds, until a CloudView takes its place.
    std::array<vk::DescriptorImageInfo,4> descriptors() const;
    void record(vk::CommandBuffer,const SceneView&,vk::Pipeline,bool refresh);
    bool direct{}; // This frame has a CloudView. Otherwise the hemisphere is the background too.
private:
    static constexpr uint32_t extent=576;
    std::unique_ptr<ImageResource> noise,sky,probes;
    vk::UniqueSampler repeat,clamp;
    glm::vec4 gridMin{},gridSize{};
    glm::vec3 bakedSun{};
    bool initialized{};
    unsigned phase{};
    bool interleaved{};
    Environment previous{};
    glm::vec3 eye{};
    float hour{};
};

// The clouds the camera sees, one for each swapchain. The hemisphere is too
// coarse for a screen: near the horizon a texel covers several pixels. So the
// view marches its own rays, half its width by half its height of them each
// frame, never twice at the same places, and gathers them over many frames
// into a full size picture that follows the wind and the camera.
class CloudView {
public:
    // Allocate only when a view first requests screen-space clouds.
    CloudView(Context&,const Swapchain&,const std::filesystem::path& shaders,const Atmosphere&,
              vk::DescriptorSetLayout materials,vk::DescriptorSetLayout environment);
    void prepare(vk::Device,vk::CommandBuffer,uint32_t frame,vk::DescriptorSet);
    // After the depth prepass. Leaves its depth in the attachment layout.
    void record(vk::CommandBuffer,uint32_t frame,const SceneView&,const TemporalFrame&,vk::DescriptorSet environment, PassTimer&);
private:
    struct Picture {std::unique_ptr<ImageResource> sky,range;};
    const Swapchain& swap;
    vk::Extent2D size;
    Picture marched;
    std::array<Picture,FramesInFlight> resolved; // Each frame's picture is the next one's history.
    bool depthReadable{};
    std::array<bool,FramesInFlight> bound_{};
    bool initialized_{};
    uint32_t last{};      // Number of the frame that wrote the newest picture.
    bool any{};
    glm::vec2 displacement{};
    vk::UniqueSampler clamp,point;
    vk::UniqueDescriptorSetLayout inputs;
    vk::UniqueDescriptorPool pool;
    std::vector<vk::DescriptorSet> sets_;
    vk::UniquePipelineLayout layout;
    vk::UniquePipeline march,resolve;
};
}
