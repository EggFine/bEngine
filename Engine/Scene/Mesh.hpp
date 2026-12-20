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
struct Texture {
    uint32_t width{}, height{};
    bool srgb{};
    Wrap u = Wrap::Repeat, v = Wrap::Repeat;
    bool nearest{};
    std::vector<uint8_t> rgba;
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
    // Base color, metallic-roughness, normal, occlusion, emissive.
    std::array<int, 5> textures{-1,-1,-1,-1,-1};
    uint32_t uv1Mask{};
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
    float drawDistance{};
    bool skipShadow{};
    uint32_t variant{}; // Zero is shared. Otherwise draw if any matching layer is active.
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
    float nearShadowRadius{}; // Metres. Positive values reserve a camera-centred cascade.
};

} // namespace be
