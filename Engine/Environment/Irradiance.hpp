#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace be {
struct Mesh;
struct PointLight;
struct ProbeSettings {
    glm::vec3 minimum{}, maximum{};
    float spacing=2.f;
    glm::vec3 sunDirection{.7f,.5f,-.45f};
    float traceDistance=24.f;
    int rays=32;
};

// Three stacked grids store square-root encoded diffuse transfer for sky,
// sun and fixed lights. Alpha stores sky visibility and overhead rain exposure
// in the first and second layers respectively.
struct IrradianceVolume {
    glm::vec3 first{}, sunDirection{};
    glm::ivec3 size{};
    float spacing{};
    std::vector<uint8_t> rgba;
};

// Build once per static region, before GPU upload. No device or window needed.
std::shared_ptr<const IrradianceVolume> bakeIrradiance(const Mesh&,const ProbeSettings&,
                                                      std::span<const PointLight> fixedLights={});
}
