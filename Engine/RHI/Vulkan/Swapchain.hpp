#pragma once

#include "RHI/Vulkan/Memory.hpp"
#include <array>

namespace be::vulkan {

inline constexpr uint32_t FramesInFlight = 2;
inline constexpr auto HdrFormat = vk::Format::eR16G16B16A16Sfloat;
inline constexpr auto MotionFormat = vk::Format::eR16G16Sfloat;
#ifdef BENGINE_FLOAT_UI
inline constexpr auto UiFormat = vk::Format::eR16G16B16A16Sfloat;
#else
inline constexpr auto UiFormat = vk::Format::eR8G8B8A8Unorm;
#endif
inline constexpr auto ColorUse = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled |
                                 vk::ImageUsageFlagBits::eTransferSrc;
inline constexpr auto DepthUse = vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled |
                                 vk::ImageUsageFlagBits::eTransferSrc;
inline constexpr auto ScaleUse = vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled |
                                 vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc;

struct Swapchain final {
    struct Target {
        std::unique_ptr<ImageResource> depth;
        std::unique_ptr<ImageResource> color;
        std::unique_ptr<ImageResource> hdr, resolvedDepth, motion, upscaled, hudless, ui;
        const ImageResource& readableDepth() const { return resolvedDepth ? *resolvedDepth : *depth; }
    };
    struct Image {
        vk::Image handle;
        vk::UniqueImageView view;
        vk::UniqueSemaphore rendered;
    };

    Swapchain(Context&, Window&, Extent, bool hasScene);
    void setPeak(Context&,float nits);

    struct Chain {
        VkDevice device{};
        PFN_vkDestroySwapchainKHR destroy{};
        VkSwapchainKHR raw{};
        ~Chain() { if (raw) destroy(device,raw,nullptr); }
        vk::SwapchainKHR operator*() const {return raw;}
        explicit operator bool() const {return raw!=VK_NULL_HANDLE;}
    } chain;
    vk::Format format{};
    vk::Format sceneOutput{};
    DisplayOutput output{DisplayOutput::SDR};
    float metadataPeak{};
    vk::Extent2D size;
    vk::Extent2D renderSize;
    bool canRead{},external{};
    bool valid() const {return external || bool(chain); }
    std::vector<Image> images;
    std::array<Target, FramesInFlight> targets;
};

} // namespace be::vulkan
