#pragma once
#include "Renderer/TemporalHistory.hpp"
#include "Renderer/Renderer.hpp"
#include <vulkan/vulkan.hpp>

namespace be::vulkan {

struct Context;
class ImageResource;

// Native by default. SR sends presentation notifications to sl.common.
// Only explicit FG sessions replace the swapchain implementation.
struct Presentation {
    PFN_vkCreateSwapchainKHR create = vkCreateSwapchainKHR;
    PFN_vkDestroySwapchainKHR destroy = vkDestroySwapchainKHR;
    PFN_vkGetSwapchainImagesKHR images = vkGetSwapchainImagesKHR;
    PFN_vkAcquireNextImageKHR acquire = vkAcquireNextImageKHR;
    PFN_vkQueuePresentKHR present = vkQueuePresentKHR;
    PFN_vkDeviceWaitIdle idle = vkDeviceWaitIdle;
};

struct SdkImage {
    const ImageResource* image{};
    vk::Format format{};
    vk::ImageLayout layout{};
    vk::Extent2D size{};
    vk::ImageUsageFlags usage{};
};

// A complete static-geometry frame before the HUD is composed. Present-time
// consumers must keep these per-frame images alive until presentation retires.
struct FrameResources {
    SdkImage hdr, depth, motion, upscaled, hudless, ui;
    const SceneView& view;
    const TemporalFrame& temporal;
};

// Coordinates native, Streamline and FidelityFX presentation for Vulkan frames.
class PresentationSession {
public:
    PresentationSession();
    ~PresentationSession();
    void initialize(const RendererOptions&, spdlog::logger&);
    void instanceExtensions(std::vector<const char*>&);
    bool select(vk::PhysicalDevice,std::vector<const char*>&);

    void attach(Context&,Window&);
    vk::Extent2D configure(vk::Extent2D output);
    bool active() const;
    bool supportsSR() const;
    void mode(DlssMode);
    bool compatible(const RendererOptions&) const;
    void updateOptions(const RendererOptions&);
    bool fsrActive() const;
    bool generationRequested() const;
    void createPresenter(vk::Extent2D size,vk::Extent2D render,DisplayOutput);
    void submit(uint32_t,vk::CommandBuffer,vk::Fence,const char* capture);
    void reload(const std::filesystem::path&);
    uint64_t presentedFrames() const;
    uint64_t renderedFrames() const;
    void stopGeneration();
    void beginInput();
    void beginRendering(bool interpolateScene);
    void beginPresent();
    void endPresent();
    void evaluate(vk::CommandBuffer,const FrameResources&);
    void tagPresentation(vk::CommandBuffer,uint32_t,const FrameResources&);
    void release();
    Presentation wsi;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be::vulkan
