#pragma once

#include "RHI/Vulkan/Memory.hpp"
#include <glm/glm.hpp>
#include <array>
#include <memory>

namespace be::vulkan {

// The sun's orthographic view of a window around `focus`, `half` metres to each
// side. Its depth spans 1.9 `range` towards the sun and 2 `range` away from the
// focus, which the shaders assume, so tall casters far up the light still count.
glm::mat4 sunWindow(glm::vec3 direction, glm::vec3 focus, float half, uint32_t size, float range);

// A shadow map around the camera that is always being drawn anew, a share of
// its casters each frame. Shading fades from the last finished map but one to
// the last one while the next is drawn, and each map shows the moment at which
// it will have faded in. So the sun and the wind move shadows evenly, however
// many frames a map takes, and the work of a frame stays the same.
class RollingShadow final {
public:
    static constexpr vk::Format Format=vk::Format::eD16Unorm;
    struct Map {
        std::unique_ptr<ImageResource> image;
        glm::mat4 matrix{1};
        float seconds{}; // For casters that move by themselves.
    };
    // Half the window's width in metres, the map's width in texels, the frames
    // a map takes, and metres of depth as in sunWindow.
    RollingShadow(Context&, float radius, uint32_t size, uint32_t steps, float range);

    // Decides this frame's share. The first map, a cut and a leap of the camera
    // or the sun are drawn whole at once.
    void update(glm::vec3 focus, float hour, float seconds, bool cut);
    void recorded();
    void reset() { ready_=false; }

    // The map being drawn, and the shares of it that are done and due now.
    [[nodiscard]] const Map& target() const { return maps_[drawing_]; }
    [[nodiscard]] uint32_t step() const { return step_; }
    [[nodiscard]] uint32_t share() const { return share_; }
    [[nodiscard]] bool finishing() const { return step_+share_==steps; }
    // The maps to sample, and how far the later one has faded in.
    [[nodiscard]] const Map& earlier() const { return maps_[whole_?drawing_:earlier_]; }
    [[nodiscard]] const Map& later() const { return maps_[whole_?drawing_:later_]; }
    [[nodiscard]] float texel() const { return 2.f*radius/float(size); } // Metres.
    [[nodiscard]] float fade() const { return whole_?1.f:float(step_+share_)/float(steps); }

    const float radius;
    const uint32_t size, steps;

private:
    void begin(glm::vec3 focus, float hour, float seconds);
    float range_;
    std::array<Map,3> maps_;
    uint32_t earlier_=0, later_=0, drawing_=0;
    uint32_t step_=0, share_=0;
    bool ready_{}, whole_{};
    float hour_{}, seconds_{};           // Last frame's,
    float hourRate_{}, secondsRate_{};   // and how fast they pass, per frame.
};

} // namespace be::vulkan
