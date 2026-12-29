#pragma once

#include "RHI/Vulkan/Parts.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "Renderer/RoomLight.hpp"

#include <array>
#include <map>
#include <memory>
#include <vector>

namespace be::vulkan {

// The light in the rooms of the buildings a scene has now, for Rooms.slang.
// The light itself lies in one table, where a building's block is reused once
// no frame in flight reads it. What finds a building from a place in the world
// is small and drawn up anew when one comes or goes, for each frame in flight.
class RoomTable final {
public:
    explicit RoomTable(Context&);
    uint32_t add(const RoomLight&); // Its id. At most Most at a time, the rest is not lit.
    void remove(uint32_t id, uint64_t frame);
    void clear(); // Only while the device is idle.
    [[nodiscard]] vk::DeviceSize staged() const { return light_.staged() + 16; }
    bool flush(vk::CommandBuffer, Buffer& staging, vk::DeviceSize& at, uint64_t frame);
    void recycle(uint64_t frame);
    // Once the frame's earlier work has finished, before its draws.
    // A replacement descriptor pool may recycle handles from an earlier generation.
    void invalidateBindings() { bound_={}; }
    void bind(uint32_t frame, vk::DescriptorSet);

    static constexpr uint32_t MapBinding = 17, LightBinding = 18;
    static constexpr size_t Most = 255;

private:
    static constexpr uint32_t Header = 8, HouseWords = 16, MostCells = 160 * 160;
    static constexpr size_t MapWords = Header + HouseWords * 256 + MostCells;
    struct House {
        RoomLight light; // Without its words.
        uint32_t first{}, count{};
    };
    struct Retired { uint64_t frame; uint32_t first, count; };
    void draw();

    vk::Device device_;
    DeviceTable light_;
    Blocks free_;
    uint32_t used_{};
    std::map<uint32_t, House> houses_;
    std::vector<Retired> retired_;
    uint32_t next_{1};
    std::vector<uint32_t> map_;
    uint64_t version_{1};
    std::array<uint64_t, FramesInFlight> written_{};
    std::array<vk::DescriptorSet,FramesInFlight> bound_{};
    std::array<vk::Buffer,FramesInFlight> lighting_{};
    std::array<std::unique_ptr<Buffer>, FramesInFlight> maps_;
};

} // namespace be::vulkan
