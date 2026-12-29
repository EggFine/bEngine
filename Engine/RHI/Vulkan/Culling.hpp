#pragma once

#include "RHI/Vulkan/Parts.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include <glm/glm.hpp>
#include <array>
#include <filesystem>
#include <vector>

namespace be::vulkan {
struct PassTimer;

// GPU-driven command generation for the scene's parts. Each frame the
// renderer plans groups, one per view of the scene (the main camera, a
// reflection layer, a shadow map pass), each with the part store's segments
// it kept and up to four outputs. The kernels in Instances.slang test every
// part of those segments, choose its level of detail and write each output's
// indirect commands into its own region, with the count on the GPU. All
// groups of a frame are generated together at its start, in a fixed number
// of dispatches. Outputs in slot order keep the CPU path's order; sorted
// outputs are ordered by distance, exactly and the same way every frame.
class SceneCulling final {
public:
    static constexpr uint32_t MaxOutputs=16, MaxSorted=8, Buckets=8192;
    enum Kind : uint32_t { MainView, Reflection, Shadow };
    enum Order : uint32_t { SlotOrder, NearestFirst, FarthestFirst };
    // Shadow tests, as in Instances.slang.
    enum Test : uint32_t { MatchAnimation=1, Moving=2, SkipOpaque=4, Window=8, Reach=16, Projector=32 };
    struct Group { // Matches Group in Instances.slang (std430).
        uint32_t kind{}, flags{}, rangeFirst{}, rangeCount{};
        uint32_t candidateStart{}, candidates{}, variant{}, receivers{};
        glm::uvec4 outputs{~0u};
        glm::vec4 eye{};
        std::array<glm::vec4,6> planes{};
        glm::vec4 depthRow{}, lod{}, window{}, travel{};
        glm::mat4 light{1};
        std::array<glm::vec4,18> receiverPlanes{};
    };
    static_assert(sizeof(Group)==576);
    struct Output { // Matches Output in Instances.slang.
        uint32_t kind, element, size, candidates;
        uint32_t region, capacity, sorted, sortBase;
        uint32_t clustered, group, pad0, pad1;
    };
    static_assert(sizeof(Output)==48);
    struct Range { uint32_t first, count, start, pad; };
    struct Command { uint32_t indexCount, instanceCount, firstIndex; int32_t vertexOffset; uint32_t firstInstance, cluster; };
    static_assert(sizeof(Command)==24);
    static constexpr uint32_t Stride=sizeof(Command);

    // A frame's work. Add groups, their segments, then their outputs.
    struct Plan {
        std::vector<Group> groups;
        std::vector<Range> ranges;
        std::vector<Output> outputs;
        std::vector<uint32_t> roles; // Per output, the caller's name for it, to size its region from earlier frames.
        std::vector<uint32_t> passes; // Per output, the FrameTimings pass its statistics count towards.
        uint32_t candidates{};
        void clear();
        uint32_t group(const Group&);
        void segment(uint32_t group, uint32_t first, uint32_t count);
        // Output `which` of a group (main view: 0 slot order, 1 prepass,
        // 2 coverage, 3 blend). Returns its index, or ~0 when the plan is full.
        uint32_t output(uint32_t group, uint32_t which, Order, bool clustered, uint32_t role, uint32_t pass);
    };
    struct Result {
        // Per output: parts and triangles drawn, commands, whether parts went whole (1) or did not fit (2),
        // and the commands with clusters and as whole parts.
        std::array<uint32_t,MaxOutputs> parts{}, triangles{}, commands{}, flags{}, clustered{}, whole{}, roles{}, passes{};
        uint32_t outputs{};
        std::array<uint32_t,6> levels{}; // Main view parts per level, then source and drawn triangles.
        bool valid{};
    };

    SceneCulling(Context&, const std::filesystem::path& shaders);
    SceneCulling(const SceneCulling&) = delete;
    SceneCulling& operator=(const SceneCulling&) = delete;

    // Lays out the plan's elements and command regions, then records the
    // generation. Outside a render pass, after the part store's flush. The
    // commands are ready for indirect draws and culling afterwards. `now` and
    // `last` are the times of this frame and the one before, in milliseconds,
    // for changes that take a while.
    void record(vk::CommandBuffer, uint32_t frame, Plan&, const PartStore&, uint32_t now, uint32_t last, PassTimer&);
    [[nodiscard]] vk::Buffer commands(uint32_t frame) const { return frames_[frame].commands->handle(); }
    [[nodiscard]] vk::Buffer draws(uint32_t frame) const { return frames_[frame].draws->handle(); }
    // Once the frame's fence has signalled.
    [[nodiscard]] Result collect(uint32_t frame);

private:
    struct Frame {
        std::unique_ptr<Buffer> plan, commands, draws, stats, readback;
        vk::DeviceSize planBytes{}, commandBytes{};
        vk::DescriptorSet set{};
        std::vector<uint32_t> roles, passes;
        bool recorded{};
    };
    Context& ctx_;
    vk::UniqueDescriptorSetLayout layout_;
    vk::UniquePipelineLayout pipelineLayout_;
    std::array<vk::UniquePipeline,7> kernels_;
    vk::UniqueDescriptorPool pool_;
    std::array<Frame,FramesInFlight> frames_;
    // Scratch shared by the frames: each frame's generation finishes before
    // the next one starts. A replaced buffer may still serve the frame in flight.
    struct Scratch { std::unique_ptr<Buffer> buffer; vk::DeviceSize capacity{}; };
    void ensure(Scratch&, vk::DeviceSize count, vk::DeviceSize unit);
    Scratch counts_, items_, keys_, sorted_, blocks_;
    std::unique_ptr<Buffer> buckets_, state_;
    std::vector<uint32_t> lastCommands_; // Per role, from the latest results.
    uint64_t generation_{};
    struct Old { uint64_t generation; std::unique_ptr<Buffer> buffer; };
    std::vector<Old> retired_;
};

} // namespace be::vulkan
