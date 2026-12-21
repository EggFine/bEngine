#pragma once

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
    vk::UniqueDescriptorSetLayout skyLayout;
    vk::UniqueDescriptorPool skyPool;
    std::vector<vk::DescriptorSet> skySets;
};

} // namespace be::vulkan
