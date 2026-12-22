#pragma once

#include "Scene/Mesh.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <glm/ext/vector_uint4_sized.hpp>

namespace be {

// What a texture holds decides how it is compressed and filtered.
// Color: BC7, filtered in linear light when sRGB. Data: BC7, filtered as stored.
// Normal: tangent-space XY in BC5, renormalized per mip; shaders rebuild Z.
enum class TextureUse : uint8_t { Color, Data, Normal };

// Replaces `rgba` with a full mip chain in a block format. The source must be
// RGBA8 with width*height*4 bytes. Returns the worst PSNR of level 0, in dB.
float cookTexture(Texture& texture, TextureUse use);

// One RGBA8 4x4 block, row-major. Modes, partitions and rotations can be forced
// for tests; -1 lets the encoder choose. The encoder emits BC7 modes 1, 3, 5 and 6.
struct Bc7Choice {
    int mode = -1, partition = -1, rotation = -1;
};
using Block = std::array<uint8_t, 64>;
[[nodiscard]] std::array<uint8_t, 16> encodeBc7(const Block& rgba, Bc7Choice force = {});
// Red and green of the block go into the two BC4 halves.
[[nodiscard]] std::array<uint8_t, 16> encodeBc5(const Block& rgba);
// Decodes BC7 modes 1, 3, 5 and 6 bit-exactly, and BC5. Other BC7 modes throw.
[[nodiscard]] Block decodeBlock(TextureFormat format, std::span<const uint8_t, 16> block);

// RGBA8 pixels of one level, decoded where needed.
[[nodiscard]] std::vector<uint8_t> texturePixels(const Texture&, size_t level = 0);
// One texel of level 0, cheap for sparse sampling such as average colors.
[[nodiscard]] glm::u8vec4 texel(const Texture&, uint32_t x, uint32_t y);
[[nodiscard]] size_t textureBytes(const Texture&);

// Runs `work(i)` for i in [0, count) across the hardware threads.
void parallelFor(size_t count, const std::function<void(size_t)>& work);

// Cooked textures are cached on disk by a hash of their encoded source bytes and
// use, so a later load skips image decoding as well as compression. An empty
// directory turns cooking off: glTF textures then stay RGBA8.
void setTextureCache(const std::filesystem::path& directory);
[[nodiscard]] std::filesystem::path textureCache();
[[nodiscard]] uint64_t hashBytes(std::span<const uint8_t>, uint64_t seed = 0);
[[nodiscard]] std::optional<Texture> loadCooked(uint64_t key);
// True once the entry is on the disk with that texture's header and full size.
bool storeCooked(uint64_t key, const Texture&);

// Once uploaded, a cooked texture can leave memory and come back from the cache.
// Whoever holds the mesh releases it, and restores it before giving it to a
// renderer again; nothing reads a released texture from the disk by itself.
// Releases it if its cache entry is there to read back. Returns the bytes freed.
size_t releaseTexture(Texture&);
size_t releaseTextures(Mesh&);
// Reads every released texture back, each once and whole. If any is lost, throws
// with their names and leaves the mesh as it was.
void restoreTextures(Mesh&);
// Whether both sample the same. Released textures are told apart by their entries.
[[nodiscard]] bool sameTexture(const Texture&, const Texture&);

// Totals across every load since the last reset, for logs and tests.
struct CookStats {
    size_t cached{}, cooked{};
    double cookSeconds{};
    float worstPsnr = 99.f; // dB over textures cooked, not those read from the cache.
};
[[nodiscard]] CookStats cookStats();
void resetCookStats();
void noteCooked(bool fromCache, double seconds, float psnr);

} // namespace be
