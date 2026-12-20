#include "RHI/Vulkan/Swapchain.hpp"
#include <SDL3/SDL.h>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace be::vulkan {
namespace {

vk::SurfaceFormatKHR chooseFormat(const std::vector<vk::SurfaceFormatKHR>& formats,bool fg,bool requestHdr) {
    if(requestHdr) {
        // Match the actual format/color-space pair. Ten bits alone do not imply PQ.
        for(auto wanted : {vk::Format::eA2B10G10R10UnormPack32,vk::Format::eA2R10G10B10UnormPack32})
            for(const auto& f:formats)
                if(f.format==wanted && f.colorSpace==vk::ColorSpaceKHR::eHdr10St2084EXT)return f;
        for(const auto& f:formats)
            if(f.format==HdrFormat && f.colorSpace==vk::ColorSpaceKHR::eExtendedSrgbLinearEXT)return f;
    }
    constexpr auto space = vk::ColorSpaceKHR::eSrgbNonlinear;
    if (formats.size() == 1 && formats[0].format == vk::Format::eUndefined) {
        return {fg ? vk::Format::eB8G8R8A8Unorm : vk::Format::eB8G8R8A8Srgb, space};
    }
    for (const auto format : {vk::Format::eB8G8R8A8Srgb, vk::Format::eR8G8B8A8Srgb,
                              vk::Format::eB8G8R8A8Unorm, vk::Format::eR8G8B8A8Unorm}) {
        if (fg && (format==vk::Format::eB8G8R8A8Srgb || format==vk::Format::eR8G8B8A8Srgb)) continue;
        for (const auto& item : formats) {
            if (item.format == format && item.colorSpace == space) return item;
        }
    }
    throw std::runtime_error("No compatible SDR surface format");
}

} // namespace

Swapchain::Swapchain(Context& ctx, Window& window, Extent requested, bool hdr) {
    const auto caps = ctx.gpu.getSurfaceCapabilitiesKHR(*ctx.surface);
    const auto display=SDL_GetDisplayForWindow(window.handle());
    const auto props=SDL_GetDisplayProperties(display);
    const bool hdrDesktop=SDL_GetBooleanProperty(props,SDL_PROP_DISPLAY_HDR_ENABLED_BOOLEAN,false);
    const auto formats=ctx.gpu.getSurfaceFormatsKHR(*ctx.surface);
    const auto selected=chooseFormat(formats,ctx.presentation.generationRequested(),
        hdr && ctx.hdrRequested && ctx.wideColor && hdrDesktop);
    format = selected.format;
    if(selected.colorSpace==vk::ColorSpaceKHR::eHdr10St2084EXT)output=DisplayOutput::HDR10;
    if(selected.colorSpace==vk::ColorSpaceKHR::eExtendedSrgbLinearEXT)output=DisplayOutput::ScRGB;
    if(ctx.presentation.generationRequested()){
        if(hdrDesktop && ctx.hdrRequested){output=DisplayOutput::HDR10;format=vk::Format::eA2B10G10R10UnormPack32;}
        else{output=DisplayOutput::SDR;format=vk::Format::eR8G8B8A8Unorm;}
    }
    sceneOutput=output==DisplayOutput::SDR ? format : HdrFormat;
    ctx.log.info("Display {} | OS HDR {} | request {} | {} ({})",display,hdrDesktop,
        ctx.hdrRequested,vk::to_string(selected.colorSpace),vk::to_string(format));
    size = caps.currentExtent;
    if (size.width == std::numeric_limits<uint32_t>::max()) {
        size.width = std::clamp(static_cast<uint32_t>(requested.width),
                                caps.minImageExtent.width, caps.maxImageExtent.width);
        size.height = std::clamp(static_cast<uint32_t>(requested.height),
                                 caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (!size.width || !size.height) return;
    renderSize = hdr ? ctx.presentation.configure(size) : size;
    if (hdr && !ctx.presentation.active() && ctx.resolutionScale < 1.f) {
        renderSize.width = std::max(1u,uint32_t(float(size.width)*ctx.resolutionScale));
        renderSize.height = std::max(1u,uint32_t(float(size.height)*ctx.resolutionScale));
    }

    uint32_t actual=3;
    if(ctx.presentation.generationRequested()){
        ctx.presentation.createPresenter(size,renderSize,output);
        external=true;
    }else{
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount) count = std::min(count, caps.maxImageCount);
    canRead = bool(caps.supportedUsageFlags & vk::ImageUsageFlagBits::eTransferSrc);
    vk::SwapchainCreateInfoKHR info;
    info.surface = *ctx.surface;
    info.minImageCount = count;
    info.imageFormat = format;
    info.imageColorSpace = selected.colorSpace;
    info.imageExtent = size;
    info.imageArrayLayers = 1;
    info.imageUsage = vk::ImageUsageFlagBits::eColorAttachment;
    if (canRead) info.imageUsage |= vk::ImageUsageFlagBits::eTransferSrc;
    const std::array families{ctx.graphicsFamily, ctx.presentFamily};
    if (families[0] != families[1]) {
        info.imageSharingMode = vk::SharingMode::eConcurrent;
        info.setQueueFamilyIndices(families);
    }
    info.preTransform = caps.currentTransform;
    for (auto alpha : {vk::CompositeAlphaFlagBitsKHR::eOpaque, vk::CompositeAlphaFlagBitsKHR::ePreMultiplied,
                       vk::CompositeAlphaFlagBitsKHR::ePostMultiplied, vk::CompositeAlphaFlagBitsKHR::eInherit}) {
        if (caps.supportedCompositeAlpha & alpha) {
            info.compositeAlpha = alpha;
            break;
        }
    }
    info.presentMode = vk::PresentModeKHR::eFifo;
    if (!ctx.vsync) {
        const auto modes = ctx.gpu.getSurfacePresentModesKHR(*ctx.surface);
        for (auto mode : {vk::PresentModeKHR::eImmediate,vk::PresentModeKHR::eMailbox}) {
            if (std::ranges::find(modes,mode)!=modes.end()) {info.presentMode=mode;break;}
        }
    }
    info.clipped = VK_TRUE;
    const auto& wsi = ctx.presentation.wsi;
    chain.device = *ctx.device;
    chain.destroy = wsi.destroy;
    check(wsi.create(chain.device,&static_cast<const VkSwapchainCreateInfoKHR&>(info),nullptr,&chain.raw),
          "Create swapchain");
    actual=0;
    check(wsi.images(chain.device,chain.raw,&actual,nullptr),"Count swapchain images");
    std::vector<VkImage> handles(actual);
    check(wsi.images(chain.device,chain.raw,&actual,handles.data()),"Get swapchain images");
    for (auto image : handles) {
        // Reacquiring this specific image guarantees presentation consumed its semaphore.
        images.push_back({image, makeView(*ctx.device, image, format, vk::ImageAspectFlagBits::eColor),
                          ctx.device->createSemaphoreUnique({})});
    }
    }
    for (auto& target : targets) {
        constexpr auto one = vk::SampleCountFlagBits::e1;
        target.depth = std::make_unique<ImageResource>(ctx,renderSize,ctx.depthFormat,
            hdr && ctx.samples==one ? DepthUse : vk::ImageUsageFlagBits::eDepthStencilAttachment,ctx.samples);
        if (ctx.samples != vk::SampleCountFlagBits::e1) {
            target.color = std::make_unique<ImageResource>(ctx,renderSize,hdr ? HdrFormat : format,
                vk::ImageUsageFlagBits::eColorAttachment, ctx.samples);
            if (hdr) target.resolvedDepth = std::make_unique<ImageResource>(ctx,renderSize,ctx.depthFormat,DepthUse,one);
        }
        if (hdr) {
            target.hdr = std::make_unique<ImageResource>(ctx,renderSize,HdrFormat,ColorUse,one);
            target.motion = std::make_unique<ImageResource>(ctx,renderSize,MotionFormat,ColorUse,one);
            target.hudless = std::make_unique<ImageResource>(ctx,size,sceneOutput,ColorUse,one);
            target.ui = std::make_unique<ImageResource>(ctx,size,UiFormat,ColorUse,one);
            if (!external && ctx.presentation.active())
                target.upscaled = std::make_unique<ImageResource>(ctx,size,HdrFormat,ScaleUse,one);
        }
    }
    ctx.log.info("Swapchain {}x{} | {} images | {} | {}x MSAA | depth {} | {}",
        size.width, size.height, actual, vk::to_string(format), static_cast<uint32_t>(ctx.samples),
        vk::to_string(ctx.depthFormat),external?"DXGI flip":ctx.vsync?"VSync":"Low latency");
}

void Swapchain::setPeak(Context& ctx,float nits) {
    if(external || output!=DisplayOutput::HDR10 || !ctx.hdrMetadata || nits==metadataPeak)return;
    auto set=reinterpret_cast<PFN_vkSetHdrMetadataEXT>(ctx.device->getProcAddr("vkSetHdrMetadataEXT"));
    if(!set)return;
    VkHdrMetadataEXT info{};
    info.sType=VK_STRUCTURE_TYPE_HDR_METADATA_EXT;
    info.displayPrimaryRed={.708f,.292f};
    info.displayPrimaryGreen={.170f,.797f};
    info.displayPrimaryBlue={.131f,.046f};
    info.whitePoint={.3127f,.3290f};
    info.maxLuminance=info.maxContentLightLevel=nits;
    info.minLuminance=.001f;
    const VkSwapchainKHR raw=*chain;
    set(*ctx.device,1,&raw,&info);
    metadataPeak=nits;
    ctx.log.info("HDR10 mastering peak {} nits",nits);
}

} // namespace be::vulkan
