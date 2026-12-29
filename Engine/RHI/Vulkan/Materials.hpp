#pragma once

#include "RHI/Vulkan/RollingShadow.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Atmosphere.hpp"
#include "RHI/Vulkan/Textures.hpp"

namespace be::vulkan {

// One scene set per frame in flight holds every part's draw record, every
// material and every texture, so scene draws need no per-draw bindings and
// can come from indirect buffers. The draw records belong to the renderer's
// part store, whose table grows: each frame binds the table it reads.
//
// Textures and materials can be added while the scene runs. A texture takes
// a slot of the array after the mesh's own; a worker thread makes it ready,
// and frames copy finished ones in within a byte budget, a large one in rows
// over several frames. Until then its slot
// shows a white texture, or a flat normal for BC5 normal maps, so materials
// may use it at once. Descriptors change only in a frame's own set, at the
// start of that frame, so nothing waits for the GPU.
struct Materials final {
    Materials(Context&, const Mesh&, vk::AccelerationStructureKHR);
    ~Materials();
    // Each frame, before its draws: only for a frame whose earlier work has finished.
    void bindRecords(uint32_t frame, vk::Buffer records);

    // Streaming. Ids are texture slots and material indices.
    uint32_t addTexture(Texture);
    void removeTexture(uint32_t slot, uint64_t frame);
    [[nodiscard]] bool textureReady(uint32_t slot) const;
    [[nodiscard]] size_t pendingTextures() const; // Added and not yet copied in.
    [[nodiscard]] size_t addedTextures() const { return addedTextures_; }
    [[nodiscard]] vk::DeviceSize addedBytes() const { return addedBytes_; }
    // Material textures name the mesh's textures or added ones; -1 for none.
    uint32_t addMaterial(const Material&);
    void removeMaterial(uint32_t id, uint64_t frame);
    [[nodiscard]] bool materialLive(uint32_t id) const { return id<liveMaterials_.size() && liveMaterials_[id]; }
    // At the start of a frame: copies in finished textures within `budget`
    // bytes, then writes this frame's descriptors that changed.
    void streamTextures(vk::CommandBuffer, uint32_t frame, uint64_t frameCount, vk::DeviceSize budget);
    [[nodiscard]] vk::DeviceSize staged() const { return surfaces->staged()+16; }
    bool flush(vk::CommandBuffer cmd, Buffer& staging, vk::DeviceSize& at, uint64_t frame);
    void release(uint64_t frame);
    // Takes over another set's added textures and materials, when the scene's
    // materials are rebuilt with the same mesh. Only between frames, idle.
    void adopt(Materials& old);
    void update(uint32_t frame, const SceneView&,const TemporalFrame&,bool shadowRays,bool reflectionRays);
    void resetShadows();
    Atmosphere atmosphere;
    // Size of one plane in the two-layer atlas. Allocate at swapchain
    // creation or while idle, never during a frame.
    static constexpr float mirrorGuard=.88f;
    uint32_t mirrorWidth=1536,mirrorHeight=864;
    bool mirrorsReady=false;
    uint32_t emptyMirrorLayers{};
    void fitMirrors(vk::Extent2D renderSize);
    uint32_t mirrorLevels=1;
    std::unique_ptr<ImageResource> mirrorColor,mirrorDepth;
    vk::UniqueImageView mirrorAttachment;
    void filterMirrors(vk::CommandBuffer cmd,uint32_t layers) const;
    vk::UniqueSampler mirrorSampler;
    glm::vec3 center{};
    float radius{};
    bool panorama{};
    static constexpr uint32_t shadowSize = 4096;
    // Scenes of a bounded size have one map for all casters that stay put and
    // one with the same bounds for those that move. Around a camera in a large
    // scene there are three cascades of rolling maps. The near one leaves the
    // casters that move to a map drawn anew each frame, and the distant one
    // shows plants at rest.
    std::unique_ptr<ImageResource> shadow, movingShadow; // With cascades the near one's, and null.
    // One perspective shadow, allocated on the first frame with a spotlight.
    static constexpr uint32_t spotSize=1024;
    std::unique_ptr<ImageResource> spotShadow;
    glm::mat4 spotMatrix{1};
    bool spotActive{};
    uint32_t dynamicSize=2048;
    static constexpr float MiddleRadius=56;
    static constexpr uint32_t NearSize=3072, MiddleSize=2048, NearSteps=8, MiddleSteps=6, FarSteps=32;
    float nearRadius{};   // Metres to each side of the near maps. Zero: no cascades.
    float shadowRadius{}; // The same of the farthest map. The depth of all of them follows from it.
    std::unique_ptr<RollingShadow> nearby, middle, distant;
    glm::mat4 lightMatrix{1},closeMatrix{1}; // The map of the whole scene, and of the casters that move.
    float steppedHour{}; // The solar hour in steps too small to see, for work redone when it changes.
    vk::UniqueSampler shadowSampler, depthSampler; // Comparing, and plain.
    std::unique_ptr<DeviceTable> surfaces; // Material parameters: the mesh's, then added ones.
    std::vector<std::unique_ptr<ImageResource>> images;
    std::vector<vk::UniqueSampler> samplers;
    uint32_t textureLimit{}; // Upper bound of the texture array. Fixed per device, so reloaded scenes keep the layout.
    vk::UniqueDescriptorSetLayout layout;
    vk::UniqueDescriptorPool pool;
    vk::Device device;
    std::array<vk::DescriptorSet,FramesInFlight> scenes{};
private:
    void writeSlot(uint32_t frame, uint32_t slot);
    Context& ctx_;
    uint32_t meshTextures_{}, ownTextures_{}, textureCapacity_{}; // Mesh textures; with the white and flat ones; the array.
    std::unique_ptr<TextureStreamer> streamer_;
    std::optional<TextureUpload> copying_; // Taken from the streamer, partly copied in.
    struct Slot { uint64_t serial{}; bool used{}, ready{}, normal{}; };
    std::vector<Slot> slots_;            // Per texture slot past the scene's own.
    std::vector<uint32_t> freeSlots_, freeMaterials_;
    std::array<std::array<vk::ImageView,8>,FramesInFlight> shadowViews_{};
    std::array<std::vector<uint32_t>,FramesInFlight> dirty_; // Slots whose descriptor a frame must write.
    // The parameter table each frame's set names. A grown table is larger, so
    // a handle that comes back for it still differs.
    std::array<std::pair<vk::Buffer,vk::DeviceSize>,FramesInFlight> surfacesBound_{};
    uint64_t serial_{};
    size_t addedTextures_{};
    vk::DeviceSize addedBytes_{};
    std::vector<std::array<uint8_t,256>> parameters_; // CPU copy of every material's parameters.
    std::vector<uint8_t> liveMaterials_;
    uint32_t meshMaterials_{};
    struct Retired {
        uint64_t frame;
        std::unique_ptr<ImageResource> image;
        vk::UniqueSampler sampler;
        std::unique_ptr<Buffer> staging;
        uint32_t slot, material; // ~0 when not freed with it.
    };
    std::vector<Retired> retired_;
public:
    std::array<std::unique_ptr<Buffer>,FramesInFlight> skyBuffers,actorBuffers;
    std::vector<glm::mat4> actorUpload;
    vk::UniqueDescriptorSetLayout skyLayout;
    vk::UniqueDescriptorPool skyPool;
    std::vector<vk::DescriptorSet> skySets;
};

} // namespace be::vulkan
