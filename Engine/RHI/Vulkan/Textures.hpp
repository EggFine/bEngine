#pragma once

#include "RHI/Vulkan/Memory.hpp"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace be::vulkan {

// Throws std::invalid_argument unless the sizes match the format: every
// level for block formats, RGBA pixels otherwise.
void checkTexture(const Texture&);
vk::SamplerAddressMode address(Wrap);
vk::Format blockFormat(const Texture&);
// Generates levels 1 and up from level 0 by blits, leaving every level for sampling.
void generateMips(vk::CommandBuffer, vk::Image, uint32_t width, uint32_t height, uint32_t levels,
                  vk::ImageLayout from, vk::PipelineStageFlagBits2 writer, vk::AccessFlagBits2 access);
// A device without the block formats samples a decoded copy instead.
[[nodiscard]] bool sampleable(const Context&, const Texture&);
[[nodiscard]] Texture decoded(const Texture&);
// Mip levels of the image a texture gets: its cooked levels, or a full chain
// where the device can blit its RGBA format.
[[nodiscard]] uint32_t imageLevels(const Context&, const Texture&);
vk::UniqueSampler makeSampler(const Context&, const Texture&, uint32_t levels);

// A texture made ready off the render thread: its image, its sampler and a
// staging buffer with its data, for recordPiece to copy in.
struct TextureUpload {
    uint32_t slot{};
    uint64_t serial{};
    std::unique_ptr<ImageResource> image;
    vk::UniqueSampler sampler;
    std::unique_ptr<Buffer> staging;
    uint32_t width{}, height{}, levels{};
    bool blocks{};                        // Every level arrives; otherwise level 0, and blits make the rest.
    std::vector<vk::DeviceSize> levelBytes;
    vk::DeviceSize bytes{};
    std::string error;                   // Not empty when the texture could not be made.
    // Copy progress: the next level and row of data (a row of blocks, or of texels).
    uint32_t level{}, row{};
    vk::DeviceSize offset{};
    bool started{};
    [[nodiscard]] bool copied() const { return level==(blocks?levels:1u); }
};
// Copies the next rows of an upload: about `budget` bytes, but at least one
// row. Once the last is in, makes the remaining levels and leaves every level
// ready for shaders. Returns the bytes copied.
vk::DeviceSize recordPiece(vk::CommandBuffer, TextureUpload&, vk::DeviceSize budget);

// One worker thread that makes textures ready: decodes where the device
// lacks the format, creates the image and sampler and fills staging. The
// render thread takes finished ones and records their copies. The worker
// stays at most `ahead` bytes of finished textures ahead, or two budgets,
// so staging memory stays bounded however many are submitted. It also frees
// what frames no longer read: freeing device memory can take milliseconds.
class TextureStreamer final {
public:
    TextureStreamer(Context&, vk::DeviceSize ahead);
    ~TextureStreamer();
    TextureStreamer(const TextureStreamer&) = delete;
    TextureStreamer& operator=(const TextureStreamer&) = delete;
    void submit(uint32_t slot, uint64_t serial, Texture);
    // The oldest finished texture, if any. `budget` is what frames copy in.
    std::optional<TextureUpload> next(vk::DeviceSize budget);
    [[nodiscard]] size_t pending() const;
    struct Trash {
        std::unique_ptr<ImageResource> image;
        vk::UniqueSampler sampler;
        std::unique_ptr<Buffer> staging;
    };
    void dispose(Trash);

private:
    struct Job { uint32_t slot; uint64_t serial; Texture texture; };
    void run();
    Context& ctx_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::deque<TextureUpload> done_;
    std::vector<Trash> trash_;
    size_t working_{};
    vk::DeviceSize ahead_{}, doneBytes_{};
    bool stop_{};
    std::thread worker_;
};

} // namespace be::vulkan
