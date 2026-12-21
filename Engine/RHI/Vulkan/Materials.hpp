#pragma once

#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Atmosphere.hpp"

namespace be::vulkan {

// Immutable descriptor sets are shared by both in-flight frames. One scene set
// holds every part's draw record, every material and every texture, so scene
// draws need no per-draw bindings and can come from indirect buffers.
struct Materials final {
    // `streamed` reserves draw record slots after the mesh's own parts.
    Materials(Context&, const Mesh&, vk::AccelerationStructureKHR, uint32_t streamed = 0);
    // A draw record for one slot. Only for slots no frame in flight reads.
    void writeRecord(uint32_t slot, const DrawRange&);
    // Static casters changed: rebuild the near cache over the next frames,
    // keeping the ready slot until then.
    void invalidateNear();
    void update(uint32_t frame, const SceneView&,const TemporalFrame&,bool shadowRays,bool reflectionRays);
    Atmosphere atmosphere;
    static constexpr uint32_t mirrorWidth=1536,mirrorHeight=864;
    uint32_t mirrorLevels=1;
    std::unique_ptr<ImageResource> mirrorColor,mirrorDepth;
    vk::UniqueImageView mirrorAttachment;
    void filterMirrors(vk::CommandBuffer cmd,uint32_t layers) const;
    vk::UniqueSampler mirrorSampler;
    std::vector<bool> reflectable;
    glm::vec3 center{};
    float radius{};
    bool panorama{};
    static constexpr uint32_t shadowSize = 4096;
    uint32_t dynamicSize=2048;
    float nearRadius{};
    glm::mat4 lightMatrix{1},closeMatrix{1};
    // Near cascade cache. Static casters are drawn into one of two slots, spread
    // over NearSteps frames, whenever the focus drifts or the sun steps. Each
    // frame the moving map starts as a copy of the ready slot and then adds the
    // animated casters, so a frame never redraws the whole near cascade.
    static constexpr uint32_t NearSteps=4;
    struct NearSlot {
        glm::mat4 matrix{1};
        glm::vec2 center{}; // Light-space XY of the window centre.
        float depth{};      // Light-space depth of the focus, camera-centred maps only.
        float hour=-1;
        uint32_t variant{};
    };
    std::array<NearSlot,2> nearSlots{};
    std::array<std::unique_ptr<ImageResource>,2> nearStatic;
    int nearActive=-1, nearBuilding=-1, nearSource=-1; // Slot indices, -1 for none.
    uint32_t nearStep=0, nearChunks=0; // Chunks recorded so far and to record this frame.
    float nearMargin{}, nearCover{};   // Metres the focus may drift; window half size.
    void nearRecorded();
    // Camera-centred distant map. The map in `shadow` is sampled while the
    // next is drawn into `farTarget` over FarSteps frames, then copied in.
    // A rebuild starts when the focus drifts, the sun steps or the variant
    // changes; after a camera cut it happens at once.
    float farRadius{};    // Zero: the distant map covers the mesh's bounds.
    float shadowRadius{}; // Half width of the distant map, metres.
    static constexpr uint32_t FarSteps=8;
    struct FarSlot {
        glm::mat4 matrix{1};
        glm::vec2 center{}; // Light-space XY of the window, metres.
        float depth{}, hour=-1;
        uint32_t variant{};
    };
    FarSlot farSlot, farNext;
    bool farReady{}, farBuilding{};
    uint32_t farStep=0, farChunks=0;
    std::unique_ptr<ImageResource> farTarget;
    void farRecorded();
    void resetFar() { farReady=farBuilding=false; farStep=farChunks=0; }
    [[nodiscard]] bool farFinishing() const { return farBuilding && farStep+farChunks>=FarSteps; }
    float farHour{};
    std::unique_ptr<ImageResource> shadow, movingShadow;
    vk::UniqueSampler shadowSampler;
    std::unique_ptr<Buffer> parameters, records;
    std::vector<std::unique_ptr<ImageResource>> images;
    std::vector<vk::UniqueSampler> samplers;
    uint32_t textureLimit{}; // Upper bound of the texture array. Fixed per device, so reloaded scenes keep the layout.
    vk::UniqueDescriptorSetLayout layout;
    vk::UniqueDescriptorPool pool;
    vk::DescriptorSet scene;
    std::vector<AlphaMode> alpha;
    std::vector<bool> unlit, animated, prepass;
    std::array<std::unique_ptr<Buffer>,FramesInFlight> skyBuffers,actorBuffers;
    vk::UniqueDescriptorSetLayout skyLayout;
    vk::UniqueDescriptorPool skyPool;
    std::vector<vk::DescriptorSet> skySets;
};

} // namespace be::vulkan
