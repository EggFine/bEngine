#pragma once
#include "RHI/Vulkan/Memory.hpp"

namespace be::vulkan {

// Flat scenes use one BLAS. Prefab scenes share a BLAS per opaque primitive.
class RayScene {
public:
    // The mesh's vertices and its indices, as the renderer's geometry tables hold them.
    RayScene(Context&, const Mesh&, vk::Buffer vertices, vk::Buffer indices);
    vk::AccelerationStructureKHR handle() const { return top_.handle; }
    // Whether the mesh has anything for rays to hit. Streamed parts are not in it.
    [[nodiscard]] static bool holds(const Mesh&);

private:
    struct Acceleration {
        VkDevice device{};
        PFN_vkDestroyAccelerationStructureKHR destroy{};
        std::unique_ptr<Buffer> storage;
        VkAccelerationStructureKHR handle{};
        ~Acceleration();
    };
    std::vector<std::unique_ptr<Acceleration>> prototypes_;
    Acceleration bottom_, top_;
};

} // namespace be::vulkan
