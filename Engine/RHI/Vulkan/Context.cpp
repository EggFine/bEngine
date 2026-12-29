#include "RHI/Vulkan/Context.hpp"
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <cstring>
#include <optional>
#include <stdexcept>

namespace be::vulkan {

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(operation) + ": " + vk::to_string(vk::Result(result)));
    }
}

namespace {

VKAPI_ATTR VkBool32 VKAPI_CALL report(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                      VkDebugUtilsMessageTypeFlagsEXT,
                                      const VkDebugUtilsMessengerCallbackDataEXT* message,
                                      void* user) noexcept {
    auto& ctx = *static_cast<Context*>(user);
    const bool error = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
    ++(error ? ctx.validation.errors : ctx.validation.warnings);
    try {
        ctx.log.log(error ? spdlog::level::err : spdlog::level::warn, "Vulkan: {}", message->pMessage);
    } catch (...) {
        // Exceptions must never cross the Vulkan callback ABI.
    }
    return VK_FALSE;
}

bool hasExtension(const std::vector<vk::ExtensionProperties>& list, const char* name) {
    return std::ranges::any_of(list, [name](const auto& ext) {
        return std::strcmp(ext.extensionName.data(), name) == 0;
    });
}

} // namespace

DebugMessenger::~DebugMessenger() {
    if (messenger) {
        auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroy) {
            destroy(instance, messenger, nullptr);
        }
    }
}

Context::Context(Window& window, spdlog::logger& logger, ValidationLog& stats, const RendererOptions& options)
    : log(logger), validation(stats) {
    presentation.initialize(options,logger);
    if (vk::enumerateInstanceVersion() < VK_API_VERSION_1_3) {
        throw std::runtime_error("Vulkan 1.3 loader required");
    }
    uint32_t count{};
    const auto names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!names) {
        throw std::runtime_error(SDL_GetError());
    }
    std::vector<const char*> extensions(names, names + count);
    wideColor=hasExtension(vk::enumerateInstanceExtensionProperties(),VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    if(wideColor && std::ranges::none_of(extensions,[](const char* ext){
        return std::strcmp(ext,VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)==0;
    }))extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    presentation.instanceExtensions(extensions);
    constexpr const char* layer = "VK_LAYER_KHRONOS_validation";
    vk::ApplicationInfo app(options.applicationName.c_str(), 1, "bEngine", 1, VK_API_VERSION_1_3);
    vk::InstanceCreateInfo info({}, &app);
    VkDebugUtilsMessengerCreateInfoEXT debugInfo{};
    if (options.validation) {
        const auto layers = vk::enumerateInstanceLayerProperties();
        if (std::ranges::none_of(layers, [=](const auto& l) {
                return std::strcmp(l.layerName.data(), layer) == 0;
            }) || !hasExtension(vk::enumerateInstanceExtensionProperties(), VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            throw std::runtime_error("Vulkan validation requested. Install the Vulkan SDK and validation layer.");
        }
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        info.enabledLayerCount = 1;
        info.ppEnabledLayerNames = &layer;
        debugInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        debugInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                                    VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
        debugInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debugInfo.pfnUserCallback = report;
        debugInfo.pUserData = this;
        info.pNext = &debugInfo;
    }
    info.setPEnabledExtensionNames(extensions);
    instance = vk::createInstanceUnique(info);
    if (options.validation) {
        debug.instance = *instance;
        const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(debug.instance, "vkCreateDebugUtilsMessengerEXT"));
        if (!create) {
            throw std::runtime_error("Missing Vulkan debug messenger");
        }
        check(create(debug.instance, &debugInfo, nullptr, &debug.messenger), "Create debug messenger");
        log.info("Khronos validation enabled");
    }
    VkSurfaceKHR rawSurface{};
    if (!SDL_Vulkan_CreateSurface(window.handle(), *instance, nullptr, &rawSurface)) {
        throw std::runtime_error(SDL_GetError());
    }
    surface = vk::UniqueSurfaceKHR(rawSurface, {*instance});
    selectGpu(options.gpuName);
    configureDisplay(options);

    const float priority = 1.0f;
    std::vector<vk::DeviceQueueCreateInfo> queues;
    queues.emplace_back(vk::DeviceQueueCreateFlags{}, graphicsFamily, 1, &priority);
    if (presentFamily != graphicsFamily) {
        queues.emplace_back(vk::DeviceQueueCreateFlags{}, presentFamily, 1, &priority);
    }
    std::vector<const char*> required{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    const bool useSL = presentation.select(gpu,required);
    const auto supported = gpu.enumerateDeviceExtensionProperties();
    hdrMetadata=wideColor && hasExtension(supported,VK_EXT_HDR_METADATA_EXTENSION_NAME);
    if(hdrMetadata && std::ranges::none_of(required,[](const char* ext){
        return std::strcmp(ext,VK_EXT_HDR_METADATA_EXTENSION_NAME)==0;
    }))required.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
    log.info("Display extensions | colorspace {} | HDR metadata {}",wideColor,hdrMetadata);
    const bool as = hasExtension(supported,VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) &&
                    hasExtension(supported,VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    const bool query = as && hasExtension(supported,VK_KHR_RAY_QUERY_EXTENSION_NAME);
    const bool rtPipeline = as && hasExtension(supported,VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
    const auto featuresAvailable = gpu.getFeatures2<vk::PhysicalDeviceFeatures2,
        vk::PhysicalDeviceVulkan12Features,vk::PhysicalDeviceAccelerationStructureFeaturesKHR,
        vk::PhysicalDeviceRayQueryFeaturesKHR,vk::PhysicalDeviceRayTracingPipelineFeaturesKHR>();
    const auto& available12 = featuresAvailable.get<vk::PhysicalDeviceVulkan12Features>();
    const bool canBuild = as && available12.bufferDeviceAddress &&
        featuresAvailable.get<vk::PhysicalDeviceAccelerationStructureFeaturesKHR>().accelerationStructure;
    const bool canQuery = canBuild && query && featuresAvailable.get<vk::PhysicalDeviceRayQueryFeaturesKHR>().rayQuery;
    log.info("Vulkan RT device features | AS {} | ray query {} | trace pipeline {} | optical flow extension {}",
        canBuild, canQuery, canBuild && rtPipeline &&
        bool(featuresAvailable.get<vk::PhysicalDeviceRayTracingPipelineFeaturesKHR>().rayTracingPipeline),
        hasExtension(supported,VK_NV_OPTICAL_FLOW_EXTENSION_NAME));
    rayQueries = (options.rayShadows || options.rayReflections || options.allowRayToggle) && canQuery;
    if ((options.rayShadows||options.rayReflections) && !canQuery) log.warn("Ray queries unsupported, using raster lighting");
    vk::PhysicalDeviceAccelerationStructureFeaturesKHR acceleration;
    vk::PhysicalDeviceRayQueryFeaturesKHR rays;
    vk::PhysicalDeviceVulkan12Features features12;
    features12.bufferDeviceAddress = rayQueries || useSL;
    features12.timelineSemaphore = useSL;
    bindless = available12.runtimeDescriptorArray && available12.shaderSampledImageArrayNonUniformIndexing &&
               available12.descriptorBindingPartiallyBound && available12.descriptorBindingVariableDescriptorCount;
    features12.descriptorIndexing = useSL || (bindless && available12.descriptorIndexing);
    features12.runtimeDescriptorArray = bindless;
    features12.shaderSampledImageArrayNonUniformIndexing = bindless;
    features12.descriptorBindingPartiallyBound = bindless;
    features12.descriptorBindingVariableDescriptorCount = bindless;
    indirectCount = available12.drawIndirectCount;
    features12.drawIndirectCount = indirectCount;
    if (rayQueries) {
        required.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        required.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
        required.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
        features12.pNext = &acceleration;
        acceleration.accelerationStructure = true;
        acceleration.pNext = &rays;
        rays.rayQuery = true;
    }
    vk::PhysicalDeviceVulkan13Features features13;
    features13.pNext = &features12;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;
    features13.privateData = useSL;
    vk::PhysicalDeviceFeatures features;
    features.fillModeNonSolid = wireframe;
    features.samplerAnisotropy = anisotropy > 1;
    const auto& core = featuresAvailable.get<vk::PhysicalDeviceFeatures2>().features;
    multiDraw = core.multiDrawIndirect;
    indirectFirstInstance = core.drawIndirectFirstInstance;
    pipelineStatistics = core.pipelineStatisticsQuery;
    features.pipelineStatisticsQuery = pipelineStatistics;
    features.multiDrawIndirect = multiDraw;
    features.drawIndirectFirstInstance = indirectFirstInstance;
    const bool sparseQueue = bool(gpu.getQueueFamilyProperties()[graphicsFamily].queueFlags & vk::QueueFlagBits::eSparseBinding);
    sparseBuffers = core.sparseBinding && core.sparseResidencyBuffer && sparseQueue;
    features.sparseBinding = sparseBuffers;
    features.sparseResidencyBuffer = sparseBuffers;
    vk::DeviceCreateInfo deviceInfo;
    deviceInfo.setQueueCreateInfos(queues);
    deviceInfo.pEnabledFeatures = &features;
    deviceInfo.setPEnabledExtensionNames(required);
    deviceInfo.pNext = &features13;
    device = gpu.createDeviceUnique(deviceInfo);
    cache.open(*device,gpu.getProperties(),options,logger);
    graphics = device->getQueue(graphicsFamily, 0);
    present = device->getQueue(presentFamily, 0);
    if (useSL) presentation.attach(*this,window);

    VmaAllocatorCreateInfo vma{};
    vma.instance = *instance;
    vma.physicalDevice = gpu;
    vma.device = *device;
    vma.vulkanApiVersion = VK_API_VERSION_1_3;
    if (features12.bufferDeviceAddress) vma.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    VmaAllocator raw{};
    check(vmaCreateAllocator(&vma, &raw), "Create VMA allocator");
    allocator.reset(raw);
    log.info("Selected {} | graphics queue {}, present queue {} | wireframe {}",
             name, graphicsFamily, presentFamily, wireframe);
    log.info("Scene submission | bindless textures {} | multi-draw indirect {} | indirect first instance {} | indirect count {} | sparse buffers {}",
             bindless, multiDraw, indirectFirstInstance, indirectCount, sparseBuffers);
}

void Context::configureDisplay(const RendererOptions& options) {
    reverseDepth=options.reverseDepth;
    hdrRequested=options.hdrOutput;
    vsync = options.vsync;
    resolutionScale = std::clamp(options.resolutionScale,0.5f,1.f);
    const auto limits = gpu.getProperties().limits;
    const auto supported = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
    const auto maxSamples = options.upscaling==DlssMode::Native && options.fsr==FsrMode::Off &&
                            !options.fsrGeneration && options.multiplier==1 ? options.maxSamples : 1u;
    samples = maxSamples>=4 && (supported & vk::SampleCountFlagBits::e4) ? vk::SampleCountFlagBits::e4 :
              maxSamples>=2 && (supported & vk::SampleCountFlagBits::e2) ? vk::SampleCountFlagBits::e2 :
                                                                        vk::SampleCountFlagBits::e1;
}

void Context::selectGpu(const std::string& requested) {
    int best = -1;
    for (const auto candidate : instance->enumeratePhysicalDevices()) {
        const auto props = candidate.getProperties();
        const std::string label = props.deviceName.data();
        log.info("Adapter: {} (Vulkan {}.{}.{})", label, VK_API_VERSION_MAJOR(props.apiVersion),
                 VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion));
        if (label.find(requested) == std::string::npos || props.apiVersion < VK_API_VERSION_1_3 ||
            !hasExtension(candidate.enumerateDeviceExtensionProperties(), VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            continue;
        }
        vk::PhysicalDeviceVulkan13Features f13;
        vk::PhysicalDeviceFeatures2 features;
        features.pNext = &f13;
        candidate.getFeatures2(&features);
        if (!f13.dynamicRendering || !f13.synchronization2 ||
            candidate.getSurfaceFormatsKHR(*surface).empty() || candidate.getSurfacePresentModesKHR(*surface).empty()) {
            continue;
        }

        const auto families = candidate.getQueueFamilyProperties();
        std::optional<uint32_t> draw, display;
        for (uint32_t i = 0; i < families.size(); ++i) {
            const bool canDraw = bool(families[i].queueFlags & vk::QueueFlagBits::eGraphics);
            const bool canDisplay = candidate.getSurfaceSupportKHR(i, *surface);
            if (canDraw) draw = i;
            if (canDisplay) display = i;
            if (canDraw && canDisplay) break;
        }
        if (!draw || !display) continue;
        vk::Format depth = vk::Format::eUndefined;
        for (const auto format : {vk::Format::eD32Sfloat, vk::Format::eD16Unorm}) {
            const auto needed = vk::FormatFeatureFlagBits::eDepthStencilAttachment |
                                vk::FormatFeatureFlagBits::eSampledImage;
            if ((candidate.getFormatProperties(format).optimalTilingFeatures & needed) == needed) {
                depth = format;
                break;
            }
        }
        if (depth == vk::Format::eUndefined) continue;
        int score = props.deviceType == vk::PhysicalDeviceType::eDiscreteGpu ? 100 :
                    props.deviceType == vk::PhysicalDeviceType::eIntegratedGpu ? 50 : 0;
        if (*draw == *display) score += 5;
        if (score <= best) continue;
        best = score;
        gpu = candidate;
        name = label;
        graphicsFamily = *draw;
        presentFamily = *display;
        depthFormat = depth;
        wireframe = features.features.fillModeNonSolid == VK_TRUE;
        anisotropy = features.features.samplerAnisotropy ? std::min(8.f, props.limits.maxSamplerAnisotropy) : 1.f;
    }
    if (!gpu) {
        throw std::runtime_error("No Vulkan 1.3 GPU with dynamic rendering, synchronization2 and presentation: " +
                                 (requested.empty() ? std::string("any adapter") : requested));
    }
}

} // namespace be::vulkan
