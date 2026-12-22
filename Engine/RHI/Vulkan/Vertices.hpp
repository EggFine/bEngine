#pragma once
#include "RHI/Vulkan/Context.hpp"
#include "Scene/Mesh.hpp"
#include <cmath>

namespace be::vulkan {
// A Vertex as the graphics card keeps it, 52 bytes instead of 72. Shaders see
// no difference: the directions are unpacked as vertices are fetched. Color
// and the second UV keep their floats, since scenes store codes in them.
struct PackedVertex {
    glm::vec3 position;
    uint32_t normal, tangent; // In `format`.
    glm::vec4 color;
    glm::vec2 uv, uv1;
};
static_assert(sizeof(PackedVertex)==52);

class VertexPacking {
public:
    explicit VertexPacking(vk::PhysicalDevice gpu)
        : fine_(bool(gpu.getFormatProperties(vk::Format::eA2B10G10R10SnormPack32).bufferFeatures&vk::FormatFeatureFlagBits::eVertexBuffer)) {}
    // Every device fetches the second one.
    vk::Format format() const { return fine_ ? vk::Format::eA2B10G10R10SnormPack32 : vk::Format::eR8G8B8A8Snorm; }
    PackedVertex operator()(const Vertex& v) const {
        return {v.position,direction({v.normal,0}),direction(v.tangent),v.color,v.uv,v.uv1};
    }
private:
    bool fine_;
    uint32_t direction(glm::vec4 d) const {
        // Of unit length first, or what is longer would bend towards a corner.
        const float square=d.x*d.x+d.y*d.y+d.z*d.z;
        if (square>0 && std::abs(square-1)>1e-3f) { const float s=1/std::sqrt(square); d.x*=s; d.y*=s; d.z*=s; }
        const auto part=[](float x,float most,uint32_t mask) {
            x=x>-1 ? (x<1 ? x : 1) : -1; // Also what is not a number.
            return uint32_t(int32_t(x*most+(x<0 ? -.5f : .5f)))&mask;
        };
        if (!fine_) return part(d.x,127,0xff)|part(d.y,127,0xff)<<8|part(d.z,127,0xff)<<16|part(d.w,127,0xff)<<24;
        const uint32_t side=d.w>0 ? 1u : d.w<0 ? 3u : 0u;
        return part(d.x,511,0x3ff)|part(d.y,511,0x3ff)<<10|part(d.z,511,0x3ff)<<20|side<<30;
    }
};
} // namespace be::vulkan
