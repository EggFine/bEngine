#pragma once

#include "RHI/Vulkan/Context.hpp"
#include <functional>

namespace be::vulkan {

// Stream: written by the CPU every frame and read heavily by the GPU, so it
// prefers device-local memory the CPU can map, and falls back to host memory.
enum class Access { Device, Upload, Readback, Stream };
float saveFramePng(void* pixels,vk::Extent2D size,vk::Format format,const char* path);

class Buffer final {
public:
    Buffer(Context&, vk::DeviceSize, vk::BufferUsageFlags, Access);
    ~Buffer();
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    vk::Buffer handle() const { return buffer_; }
    void write(const Mesh& mesh);
    void write(const void* data, size_t bytes, size_t offset = 0);
    void read(void* out, size_t bytes) const; // Readback buffers, after the GPU has finished.
    float savePng(vk::Extent2D size, vk::Format format, const char* path) const;

private:
    VmaAllocator allocator_;
    VkBuffer buffer_{};
    VmaAllocation memory_{};
    void* mapped_{};
    vk::DeviceSize capacity_{};
};

std::unique_ptr<Buffer> uploadMesh(Context&, const Mesh&, bool rayCapable);
void upload(Context&, const std::function<void(vk::CommandBuffer)>&);
// Device-local copy of immutable data, read by shaders after the upload returns.
std::unique_ptr<Buffer> uploadBuffer(Context&, const void* data, vk::DeviceSize bytes, vk::BufferUsageFlags);
vk::UniqueImageView makeView(vk::Device, vk::Image, vk::Format, vk::ImageAspectFlags, uint32_t levels = 1);

class ImageResource final {
public:
    ImageResource(Context&, vk::Extent2D, vk::Format, vk::ImageUsageFlags, vk::SampleCountFlagBits,
                  uint32_t levels = 1, uint32_t volumeDepth = 0);
    ~ImageResource();
    ImageResource(const ImageResource&) = delete;
    ImageResource& operator=(const ImageResource&) = delete;

    vk::Image image() const { return image_; }
    VkDeviceMemory memory() const;
    vk::ImageView view() const { return *view_; }

private:
    VmaAllocator allocator_;
    VkImage image_{};
    VmaAllocation memory_{};
    vk::UniqueImageView view_;
};

struct Atlas {
    Atlas(Context&, const std::filesystem::path&);
    std::unique_ptr<ImageResource> image;
    vk::UniqueSampler sampler;
    vk::UniqueDescriptorSetLayout layout;
    vk::UniqueDescriptorPool pool;
    vk::DescriptorSet set;
};

} // namespace be::vulkan
