#pragma once

#include "Renderer/Renderer.hpp"
#include "RHI/Presentation/PresentationSession.hpp"
#include <vulkan/vulkan.hpp>
#include <vk_mem_alloc.h>

namespace be::vulkan {

void check(VkResult result, const char* operation);

struct DebugMessenger {
    VkInstance instance{};
    VkDebugUtilsMessengerEXT messenger{};
    ~DebugMessenger();
};

class PipelineCache {
public:
    void open(vk::Device,const vk::PhysicalDeviceProperties&,const RendererOptions&,spdlog::logger&);
    ~PipelineCache();
    vk::UniquePipeline graphics(const vk::GraphicsPipelineCreateInfo&);
    vk::UniquePipeline compute(const vk::ComputePipelineCreateInfo&);
    uint32_t graphicsCount{},computeCount{};
    double graphicsMs{},computeMs{};
    size_t loaded() const {return loaded_;}
    // The returned view is backed by storage or the process-wide generator.
    std::span<const uint8_t> cloudField(std::string& storage) const;
private:
    vk::Device device_;
    vk::UniquePipelineCache cache_;
    spdlog::logger* log_{};
    std::filesystem::path path_;
    uint32_t driver_{},previous_{};
    size_t loaded_{};
};

struct Context final {
    Context(Window&, spdlog::logger&, ValidationLog&, const RendererOptions&);
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    // Destruction is in reverse dependency order, also on partial startup.
    spdlog::logger& log;
    ValidationLog& validation;
    vk::UniqueInstance instance;
    DebugMessenger debug;
    vk::UniqueSurfaceKHR surface;
    vk::PhysicalDevice gpu;
    std::string name;
    uint32_t graphicsFamily{};
    uint32_t presentFamily{};
    bool wireframe{};
    bool rayQueries{};
    bool reverseDepth{};
    // Scene materials index one texture array. Draws come from indirect buffers,
    // several per call where the device allows it.
    bool bindless{}, multiDraw{}, indirectFirstInstance{}, indirectCount{};
    bool pipelineStatistics{};
    // Buffers whose memory is bound in blocks as they grow, on the graphics queue.
    bool sparseBuffers{};
    void configureDisplay(const RendererOptions&);
    bool vsync{true};
    bool wideColor{}, hdrMetadata{}, hdrRequested{};
    float resolutionScale{1};
    float anisotropy{1};
    vk::Format depthFormat{};
    vk::SampleCountFlagBits samples{vk::SampleCountFlagBits::e1};
    vk::UniqueDevice device;
    PipelineCache cache;
    double blasMs{},tlasMs{},materialsMs{};
    uint64_t growthBytes{},sparseBytes{},deferredBytes{};
    vk::Queue graphics;
    vk::Queue present;
    std::unique_ptr<VmaAllocator_T, decltype(&vmaDestroyAllocator)> allocator{nullptr, vmaDestroyAllocator};
    PresentationSession presentation;

private:
    void selectGpu(const std::string& requested);
};

} // namespace be::vulkan
