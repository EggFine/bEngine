#pragma once

#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace be {
struct IrradianceVolume;

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec4 color; // Linear RGBA. The P1 test shader uses W as its procedural material ID.
    glm::vec2 uv{};
    glm::vec4 tangent{};
    glm::vec2 uv1{};
};

enum class Wrap { Repeat, Mirror, Clamp };
// RGBA8 holds `rgba` and gets its mipmaps on the GPU. The block formats hold a
// cooked mip chain in `levels` instead, from Assets/TextureCook.hpp.
enum class TextureFormat : uint8_t { RGBA8, BC7, BC5 };
struct Texture {
    uint32_t width{}, height{};
    bool srgb{};
    Wrap u = Wrap::Repeat, v = Wrap::Repeat;
    bool nearest{};
    std::vector<uint8_t> rgba;
    TextureFormat format = TextureFormat::RGBA8;
    std::vector<std::vector<uint8_t>> levels; // Level 0 first, 16 bytes per 4x4 block.
    std::string name; // As in the source file, for messages.
    // Its entry in the texture cache, which holds the same levels, or zero.
    // Clear it when changing the pixels. See releaseTexture in TextureCook.hpp.
    uint64_t cooked{};
    // Its pixels are only in the cache. Restore it before anything reads them.
    [[nodiscard]] bool released() const { return cooked && levels.empty() && rgba.empty(); }
};

// Coverage shaders output fractional cutout coverage. They still write depth.
enum class AlphaMode { Opaque, Mask, Blend, Coverage };
struct Material {
    std::string name;
    glm::vec4 base{1};
    glm::vec3 emissive{};
    float metallic = 1, roughness = 1, normalScale = 1, occlusion = 1;
    AlphaMode alpha = AlphaMode::Opaque;
    float cutoff = 0.5f;
    bool doubleSided{}, unlit{}, environment{};
    float surfaceId{};
    bool animatedCaster{}; // Render deforming geometry separately from the static shadow cache.
    bool waterSurface{}; // Exclude the reflector from mirror captures and opaque acceleration structures.
    // Opaque and mask surfaces write depth in a prepass first, so the main pass
    // shades about one surface per pixel. The project's depthMain must discard
    // every pixel its main shader discards. Clear this for surfaces it cannot predict.
    bool depthPrepass = true;
    // Base color, metallic-roughness, normal, occlusion, emissive.
    std::array<int, 5> textures{-1,-1,-1,-1,-1};
    uint32_t uv1Mask{};
    // Skinned materials: zero reads the view's own pose palette, k reads palette
    // k-1 of SceneView::actorPoses. Lets one frame draw several characters.
    uint32_t palette{};
    struct Mapping {
        glm::vec4 offsetScale{0,0,1,1};
        glm::vec4 cosSin{1,0,0,0};
    };
    std::array<Mapping, 5> mapping{};
};

struct LodRange {
    uint32_t firstIndex{}, indexCount{}; // Relative to the optional LOD index stream.
    float error{}; // Conservative object-space error scaled to world units.
};

struct DrawRange {
    uint32_t firstIndex;
    uint32_t indexCount;
    bool solidOnly = false;
    uint32_t material{};
    glm::vec3 center{};
    glm::vec4 originHeight{}; // glTF node origin and vertical span, in world units.
    float radius{};
    std::array<LodRange,3> lods{};
    // Optional placed geometry. The project shader consumes scale*(cos yaw, sin yaw)
    // in screen.zw and a translated pivot in originHeight.xyz, with negative height.
    glm::vec2 placement{};
    // Positive for geometry whose center and radius bound it every frame, wind
    // aside. Only such parts are culled, as a whole and in clusters of up to
    // 128 consecutive triangles.
    float drawDistance{};
    bool skipShadow{};
    uint32_t variant{}; // Zero is shared. Otherwise draw if any matching layer is active.
    // Placed geometry that shrinks to nothing towards the end of its draw
    // distance and grows where it is added, instead of dissolving: for grass
    // and other small plants. The project shader scales its vertices by growth().
    bool grows{};
    // Hand-authored levels can express the loss of fine detail in metres,
    // even on a large object. Keep the diameter limits for automatic LODs.
    bool levelsByError{};
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<DrawRange> parts;
    std::vector<Texture> textures;
    std::vector<Material> materials;
    glm::vec3 minimum{}, maximum{};
    std::vector<uint32_t> lodIndices; // Separate from the source triangles used by collision and ray queries.
    std::shared_ptr<const IrradianceVolume> irradiance;
    // Metres. Positive values give the sun three shadow maps around the camera
    // instead of one of the whole scene: this far to each side, about fifty
    // metres, and as far as farShadowRadius, or where that is zero as the
    // scene's own size. So the world can extend without limit.
    float nearShadowRadius{};
    float farShadowRadius{};
};

} // namespace be
