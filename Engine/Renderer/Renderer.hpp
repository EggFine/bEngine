#pragma once

#include "Renderer/Display.hpp"
#include "Renderer/RoomLight.hpp"
#include "Renderer/SceneView.hpp"
#include "Scene/Mesh.hpp"
#include "Platform/Window.hpp"
#include <spdlog/logger.h>
#include <atomic>
#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace be {

struct LodStats {
    std::array<uint32_t,4> draws{};
    uint64_t sourceTriangles{}, submittedTriangles{};
};

// GPU work in one pass, counted by pipeline statistics queries.
struct PassWork {
    uint64_t vertices{},primitives{},fragments{}; // Vertex shader invocations, primitives clipped, fragment shader invocations.
};
// Identifies a successful queue submission, even when presentation needs a
// retry. An empty key denotes no submission. Slots can outlive a resize.
struct FrameKey {
    uint64_t submission{}, generation{};
    bool operator==(const FrameKey&) const = default;
};
// Completion returned by the last draw attempt. Missing results have an
// empty key. Only consume GPU times, counters and workload when their own
// validity bit is set. Host durations and GPU timestamps are in milliseconds.
struct FrameTimings {
    enum Pass {Culling,Atmosphere,SunShadow,MovingShadow,Mirrors,Prepass,Clouds,Scene,Post,Passes};
    static constexpr std::array<const char*,Passes> names{"Culling","Atmosphere","Sun shadow","Moving shadow","Mirrors","Depth prepass","Clouds","Scene","Post"};
    std::array<float,Passes> gpu{};
    float gpuTotal{},record{};
    uint32_t draws{},calls{};
    std::array<uint32_t,Passes> passDraws{},passTriangles{}; // Submitted per pass, before GPU occlusion culling.
    bool gpuDriven{}; // The GPU chose the parts and wrote the commands.
    // Counted where pipeline statistics are available: the moving shadow and
    // mirror passes whole, the scene pass after its depth prepass. Scene
    // fragments over rendered pixels is the overdraw.
    std::array<PassWork,Passes> work{};
    bool timed{}; // GPU times are measured.
    FrameKey key{};
    LodStats lod{};
    bool presented{}, countsValid{}, workValid{}, occlusion{}, external{};
    bool rayShadows{}, rayReflections{}, upscaling{}, mirrored{}, relit{};
    uint32_t samples{}, renderWidth{}, renderHeight{}, width{}, height{};
    DisplayOutput output{};
    // Host intervals exclude PNG readback. External presenters submit and
    // present as a single call, reported as submit, without a present interval.
    float wait{}, acquire{}, submit{}, present{}, inputToSubmit{};
    bool inputTimed{};
    uint64_t uploads{}, textureBytes{}, pictureBytes{}, stagingBytes{};
    // Geometry and table growth since last submission. Deferred bytes are
    // previous table allocations still retained for in-flight commands.
    uint64_t growthBytes{}, sparseBytes{}, deferredBytes{};
    enum ShadowUpdate : uint32_t {
        SunChanged=1, StaticDirty=2, CameraCut=4, Full=8, Sliced=16, Moving=32, Spot=64, First=128
    };
    uint32_t shadowUpdates{}, mirrorLayers{};
    uint32_t rainParticles{};
    // Optional subdivisions of the standard passes. Absence is distinct
    // from zero-cost work, e.g. native resolution has no upscaler interval.
    enum Detail { Upload, Commands, DepthFirst, Pyramid, DepthSecond,
                  Opaque, Coverage, Blend, Motion, Upscale, Tone, SnapshotCopy, UI, Composite,
                  Classify, Sort, Expand, MiddleShadow, DistantShadow, NearShadow, DynamicShadow, SpotShadow,
                  CloudMarch, CloudResolve, Rain, Details };
    static constexpr std::array<const char*,Details> detailNames{
        "upload","commands","depth_first","pyramid","depth_second","opaque","coverage","blend",
        "motion","upscale","tone","snapshot","ui","composite",
        "classify","sort","expand","shadow_middle","shadow_distant","shadow_near","shadow_dynamic",
        "shadow_spot","cloud_march","cloud_resolve","rain"};
    std::array<float,Details> detail{};
    std::array<bool,Details> measured{};
};
// Device-local memory the engine has allocated, and the budget the driver reports.
struct MemoryUse {
    uint64_t usedBytes{},budgetBytes{};
};

struct ValidationLog {
    std::atomic_uint warnings{};
    std::atomic_uint errors{};
};

struct AdapterInfo {
    uint32_t vendor{},device{},driver{},api{};
    bool discrete{},software{};
    uint64_t pipelineCacheBytes{};
    // Cumulative host cost of Vulkan construction calls, including reloads.
    uint32_t graphicsPipelines{},computePipelines{};
    double graphicsMs{},computeMs{},blasMs{},tlasMs{},materialsMs{};
};

struct RendererOptions {
    std::filesystem::path shaderDirectory;
    std::filesystem::path atlas;
    std::string gpuName;
    bool validation = false;
    bool rayShadows = false;
    bool probe = false;
    DlssMode upscaling = DlssMode::Native;
    uint32_t multiplier = 1;
    bool vsync = true;
    uint32_t maxSamples = 4;
    float resolutionScale = 1.0f;
    bool allowRayToggle = false;
    bool hdrOutput = false;
    FsrMode fsr=FsrMode::Off;
    bool fsrGeneration=false;
    LatencyMode reflex=LatencyMode::Off;
    bool rayReflections=false;
    std::string applicationName = "bEngine";
    bool reverseDepth=false; // Pair with the same option on perspectiveView.
    uint32_t streamedParts=0; // Room reserved for parts added with Renderer::addChunk. Zero: no streaming.
    // Room reserved for geometry uploaded while the scene runs. Past it the
    // vertex and index buffers grow: in place where the device binds sparse
    // memory, otherwise by copying what they hold in one frame.
    uint32_t streamedVertices=0, streamedIndices=0;
    // Bytes of added textures copied in per frame. A larger texture comes in
    // rows over several frames; at least one row goes each frame.
    uint64_t textureUploadBytes=16ull<<20;
    bool persistPipelineCache=true; // Per-device, driver-checked, best effort.
    std::filesystem::path pipelineCacheDirectory{}; // Empty selects the per-user cache.
    bool detailedTimings=false; // Extra timestamps only, never wait for another frame.
    bool externalPresentation() const {return multiplier>1 || fsrGeneration || fsr!=FsrMode::Off || reflex!=LatencyMode::Off;}
    bool needsNvidia() const {return multiplier>1 || reflex!=LatencyMode::Off || upscaling!=DlssMode::Native;}
};

// Geometry uploaded while the scene runs, laid out as in Mesh: vertices,
// indices into them, and simplified LOD indices into them.
struct GeometryUpload {
    std::span<const Vertex> vertices;
    std::span<const uint32_t> indices, lodIndices;
};
// Where uploaded geometry went. `place` turns a part that indexes the
// upload's own indices and LOD indices into one that indexes the renderer's.
struct GeometryPlace {
    uint32_t id{}, firstIndex{}, lodFirstIndex{};
    [[nodiscard]] DrawRange place(DrawRange part) const {
        part.firstIndex+=firstIndex;
        for (auto& l : part.lods) if (l.indexCount) l.firstIndex+=lodFirstIndex;
        return part;
    }
};

// The scene as it was drawn once, in standard range: sRGB with 4 bytes to a pixel.
struct Snapshot {
    uint32_t width{}, height{};
    std::vector<uint8_t> rgba;
};

struct TextureStreaming {
    size_t textures{};  // Added and not removed.
    size_t pending{};   // Of those, not yet copied in.
    uint64_t bytes{};   // Copied in since the scene loaded.
};

// The renderer owns its uploaded copy of the mesh. Window and loggers outlive it.
class Renderer final {
public:
    Renderer(Window&, spdlog::logger&, ValidationLog&, const RendererOptions&, const Mesh&);
    ~Renderer();

    [[nodiscard]] const std::string& gpuName() const;
    [[nodiscard]] AdapterInfo adapterInfo() const;
    [[nodiscard]] bool supportsWireframe() const;
    [[nodiscard]] bool rayShadows() const;
    [[nodiscard]] bool rayReflections() const;
    [[nodiscard]] bool supportsRayQueries() const;
    // Whether the scene has anything for rays to hit. Without, as when all of it
    // is streamed in, shadow maps and mirrors stand in for the ray options.
    [[nodiscard]] bool rayScene() const;
    [[nodiscard]] bool usingDlss() const;
    [[nodiscard]] DisplayOutput displayOutput() const;
    void displayChanged();
    [[nodiscard]] Extent renderSize() const;
    // With GPU culling, counts come from the last completed frame slot.
    [[nodiscard]] LodStats lodStats() const;
    // One result per completed slot. If draw() returned false it can still
    // have completed a previous slot. Check key.submission before consuming.
    [[nodiscard]] FrameTimings timings() const;
    [[nodiscard]] FrameKey lastSubmission() const; // Empty if the last draw didn't submit.
    [[nodiscard]] MemoryUse memoryUse() const;
    // Diagnostic: decodes block-compressed level data with the GPU's own decoder,
    // through a blit to RGBA8, so tests can compare an encoder against hardware.
    [[nodiscard]] std::vector<uint8_t> decodeOnGpu(TextureFormat, uint32_t width, uint32_t height,
                                                   std::span<const uint8_t> blocks);
    // Change presentation/scaling without destroying the device or SDK session.
    // The caller supplies the original CPU mesh for optional ray scene construction.
    bool reconfigure(const RendererOptions&, const Mesh&);
    // Call only between frames. Stage a replacement before retiring any GPU resources.
    void reloadShaders(const std::filesystem::path& directory);
    void reloadScene(const Mesh&);
    void reloadAtlas(const std::filesystem::path& image);
    // Streaming. A chunk is a set of parts added and removed while the scene
    // runs. Room grows past RendererOptions::streamedParts as needed, which
    // must be positive to stream at all. Its parts use the scene mesh's
    // geometry and materials, like the mesh's own parts; placed ones (positive
    // drawDistance) need world bounds and are culled. Changes never wait for
    // the GPU: they reach it at the start of the next frame, and a removed
    // part's slot is reused once no frame in flight can read it. Where the
    // device allows, the GPU culls the parts and writes their draw commands,
    // so the CPU's work per frame follows the number of chunks, not parts.
    // Call between frames. reloadScene removes every chunk. Not yet streamed:
    // ray query scenes and irradiance. Set Mesh::farShadowRadius for a
    // distant shadow map that follows the camera.
    // With `fade` a chunk comes into view over 0.4 seconds, or goes out of it,
    // pixel by pixel; parts that grow (DrawRange::grows) change size instead.
    // Of chunks added and removed between the same two frames the ones show
    // exactly the pixels the others give up, so one can take another's place
    // unnoticed. A removed chunk is gone for the caller at once all the same:
    // geometry it drew may be removed, but its materials not until it has
    // faded. Out of view, at a camera cut and where the CPU records the draws
    // the change is immediate.
    // Without any of this the main camera's parts dissolve from one level of
    // detail to the next, and in and out at their draw distance.
    uint32_t addChunk(std::span<const DrawRange> parts, bool fade = false);
    // A chunk with geometry of its own, which its parts index as uploaded.
    // The geometry goes with the chunk.
    uint32_t addChunk(const GeometryUpload&, std::span<const DrawRange> parts, bool fade = false);
    void removeChunk(uint32_t chunk, bool fade = false);
    // Geometry uploaded while the scene runs, for parts of any chunk: place
    // them with the result. It reaches the GPU at the start of the next
    // frame, like chunk changes, and grows the renderer's vertex and index
    // buffers as needed. Remove it once no chunk draws it; its space is reused
    // once no frame in flight reads it. Uploaded geometry has clusters but is
    // left out of ray query scenes.
    GeometryPlace addGeometry(const GeometryUpload&);
    void removeGeometry(uint32_t id);
    [[nodiscard]] size_t uploadedGeometry() const; // Uploads not yet removed and reused.
    // Textures and materials added while a material scene runs. A texture
    // gets a slot that materials name in Material::textures, after the
    // mesh's own; a worker thread prepares it and frames copy it in within
    // RendererOptions::textureUploadBytes, never waiting for the GPU. Until
    // then the slot reads white, or a flat normal for BC5 textures. An added
    // material gets an index chunk parts may name; it may use the mesh's
    // textures or added ones. It cannot be an environment map, nor an
    // animated caster unless the scene has one or a near shadow radius:
    // both are decided at load. Remove a material once no
    // chunk draws it, and a texture once no material uses it; both slots are
    // reused once no frame in flight reads them. reconfigure keeps both;
    // reloadScene removes both.
    uint32_t addTexture(Texture);
    void removeTexture(uint32_t slot);
    [[nodiscard]] bool textureReady(uint32_t slot) const;
    [[nodiscard]] TextureStreaming textureStreaming() const;
    uint32_t addMaterial(const Material&);
    void removeMaterial(uint32_t material);
    // Daylight in the rooms of a building, for shaders that ask by position
    // (Rooms.slang). It reaches the GPU at the start of the next frame. Up to
    // 255 buildings are lit at a time. reconfigure keeps them; reloadScene
    // removes them all.
    uint32_t addRooms(const RoomLight&);
    void removeRooms(uint32_t building);
    [[nodiscard]] size_t streamedParts() const; // Parts in chunks now.
    // Pictures for overlay sprites, such as photographs: Sprite::picture names
    // one. A worker thread prepares it and frames copy it in, never waiting
    // for the GPU. Sprites that name one not yet ready draw nothing. At most
    // 64 at a time. They stay when the scene, the shaders or the display change.
    uint32_t addPicture(Texture);
    void removePicture(uint32_t);
    [[nodiscard]] bool pictureReady(uint32_t) const;
    // Asks for the scene of the next frame without the overlay, blur, grain
    // or preview, no wider than `width`. The frame copies it on the GPU, and
    // a few frames later it can be taken. `wait` waits for that frame instead.
    // Only in material scenes.
    void requestSnapshot(uint32_t width);
    [[nodiscard]] std::optional<Snapshot> takeSnapshot(bool wait = false);
    [[nodiscard]] uint64_t presentedFrames() const;
    [[nodiscard]] uint64_t renderedFrames() const;
    [[nodiscard]] bool frameGenerationCandidate() const;
    bool prepareDisplay();
    void beforeDisplayChange();
    void beginInput();
    // Returns false when the presentation surface must be retried.
    bool draw(const SceneView& view, const char* capturePath = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace be
