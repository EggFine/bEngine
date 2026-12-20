#pragma once
#include "RHI/Vulkan/Memory.hpp"

namespace be::vulkan {
struct AtmosphereUniform {
    glm::vec4 climate,flow,layer,control,skyTint,hazeTint,eye,gridMin,gridSize;
};

// Shared by all shadow, mirror, and main views of the same material scene.
class Atmosphere {
public:
    Atmosphere(Context&,const Mesh&);
    AtmosphereUniform constants(const SceneView&,glm::vec3 sun) const;
    std::array<vk::DescriptorImageInfo,3> descriptors() const;
    void record(vk::CommandBuffer,const SceneView&,vk::Pipeline,bool refresh);
private:
    static constexpr uint32_t extent=1152;
    std::unique_ptr<ImageResource> noise,sky,probes;
    vk::UniqueSampler repeat,clamp;
    glm::vec4 gridMin{},gridSize{};
    glm::vec3 bakedSun{};
    bool initialized{};
    unsigned phase{};
    bool interleaved{};
    Environment previous{};
    glm::vec3 eye{};
    float hour{};
};
}
