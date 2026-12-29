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

// A device-local buffer that grows and takes CPU updates in command order.
// Writes and fills are staged, then recorded by flush at the start of the
// next frame. Callers only update ranges no frame in flight reads, so
// updates never wait for the GPU.
//
// Given a `reach`, the most it may ever hold, and a device with sparse
// buffers, the table takes that much address space at once and binds
// memory to it in blocks as it grows: nothing is copied, the buffer stays
// the same and no memory is freed. Otherwise a grown table is a new buffer:
// flush first copies the old contents into it, and the old buffer lives
// until the frames that may read it have finished. Either way, descriptors
// that name the table are written again each frame.
class DeviceTable final {
public:
    DeviceTable(Context&, vk::BufferUsageFlags, vk::DeviceSize bytes, vk::DeviceSize reach = 0);
    ~DeviceTable();
    DeviceTable(const DeviceTable&) = delete;
    DeviceTable& operator=(const DeviceTable&) = delete;

    vk::Buffer handle() const { return sparse_ ? *sparse_ : buffer_->handle(); }
    vk::DeviceSize size() const { return size_; }
    // Grows to at least `bytes`, keeping the contents: in blocks of a sparse
    // buffer, else by at least half again.
    void reserve(vk::DeviceSize bytes);
    // Sparse tables: binds memory up to `bytes` ahead of need without
    // waiting, so a later reserve finds it ready. Others ignore it.
    void prebind(vk::DeviceSize bytes);
    [[nodiscard]] bool sparse() const { return bool(sparse_); }
    void write(vk::DeviceSize offset, const void* data, vk::DeviceSize bytes);
    void fill(vk::DeviceSize offset, vk::DeviceSize bytes, uint32_t value); // Multiples of four bytes.
    // Copies now and waits for the copy, for data loaded with the scene.
    void uploadNow(vk::DeviceSize offset, const void* data, vk::DeviceSize bytes);
    [[nodiscard]] vk::DeviceSize staged() const { return bytes_.size(); }
    [[nodiscard]] bool pending() const { return source_ || !ops_.empty(); }
    // Records the growth copy, a transfer barrier, then the staged updates,
    // whose bytes go into `staging` from `at`. The caller makes the transfer
    // writes visible to their readers.
    void flush(vk::CommandBuffer, Buffer& staging, vk::DeviceSize& at, uint64_t frame);
    void release(uint64_t frame); // Frees replaced buffers no frame in flight can read.

private:
    Context& ctx_;
    vk::BufferUsageFlags usage_;
    std::unique_ptr<Buffer> buffer_, source_; // `source_`: the previous buffer while its copy is pending.
    vk::DeviceSize size_{}, sourceSize_{};
    // Sparse tables: the buffer over the whole reach, and the blocks bound to it.
    vk::UniqueBuffer sparse_;
    vk::DeviceSize reach_{}, block_{}, alignment_{}, pending_{}; // `pending_`: bound when the fence signals.
    uint32_t memoryTypes_{};
    std::vector<VmaAllocation> blocks_;
    vk::UniqueFence bound_;
    void bind(vk::DeviceSize bytes, bool wait);
    void settle(bool poll);
    struct Op { vk::DeviceSize offset, bytes, from; uint32_t value; bool fill; };
    std::vector<Op> ops_;
    std::vector<std::byte> bytes_;
    struct Old { uint64_t frame,bytes; std::unique_ptr<Buffer> buffer; };
    std::vector<Old> retired_;
};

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
