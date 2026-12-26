#pragma once

#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Textures.hpp"
#include <unordered_map>

namespace be::vulkan {

// What overlay sprites show besides the atlas. Each picture has a descriptor
// set of its own with the layout of the atlas, so one pipeline draws both.
// A worker thread makes them ready; frames copy them in and never wait.
class Pictures final {
public:
    explicit Pictures(Context&);
    uint32_t add(Texture);
    void remove(uint32_t id, uint64_t frame);
    [[nodiscard]] vk::DescriptorSet set(uint32_t id) const; // None until it is copied in.
    // Returns bytes copied so material textures can use the rest of the frame's budget.
    vk::DeviceSize flush(vk::CommandBuffer, vk::DeviceSize budget, uint64_t frame);
    void release(uint64_t frame); // Frees what no frame in flight reads.

private:
    static constexpr uint32_t Most=64;
    struct Picture {
        std::unique_ptr<ImageResource> image;
        vk::UniqueSampler sampler;
        vk::DescriptorSet set;
    };
    struct Old {
        uint64_t frame;
        Picture picture;
        std::unique_ptr<Buffer> staging;
    };
    Context& ctx_;
    vk::UniqueDescriptorSetLayout layout_;
    vk::UniqueDescriptorPool pool_;
    std::unordered_map<uint32_t,Picture> all_;
    std::optional<TextureUpload> copying_;
    std::vector<Old> retired_;
    uint32_t last_{};
    std::unique_ptr<TextureStreamer> worker_; // Last, so it stops first.
};

} // namespace be::vulkan
