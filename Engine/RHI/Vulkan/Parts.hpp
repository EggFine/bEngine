#pragma once

#include "RHI/Vulkan/Memory.hpp"
#include "RHI/Vulkan/Vertices.hpp"
#include <glm/glm.hpp>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace be::vulkan {

// Storage in fixed pages, so growing never moves or copies what is stored.
// A page is allocated when an entry of it is first reached for writing; read
// only entries that were written.
template<class T, unsigned Shift = 12>
class Paged {
public:
    T& operator[](size_t i) {
        auto& page=pages_[i>>Shift];
        if (!page) page=std::make_unique<std::array<T,size_t(1)<<Shift>>();
        return (*page)[i&Mask];
    }
    const T& operator[](size_t i) const { return (*pages_[i>>Shift])[i&Mask]; }
    void resize(size_t n) {
        pages_.resize(std::max(pages_.size(),(n+Mask)>>Shift));
        size_=n;
    }
    void clear() { pages_.clear(); size_=0; }
    [[nodiscard]] size_t size() const { return size_; }
private:
    static constexpr size_t Mask=(size_t(1)<<Shift)-1;
    std::vector<std::unique_ptr<std::array<T,size_t(1)<<Shift>>> pages_;
    size_t size_{};
};

// Free blocks of consecutive entries. The smallest block that fits is taken,
// so blocks of one size keep reusing the same holes and space does not
// fragment. Neighbouring free blocks merge.
class Blocks {
public:
    std::optional<uint32_t> take(uint32_t count);
    void give(uint32_t first, uint32_t count);
    // Takes the free block that ends at `end`, if there is one: its first
    // entry, or else `end`.
    uint32_t takeTail(uint32_t end);
private:
    std::map<uint32_t,uint32_t> free_; // First entry to count.
};

// Every part the renderer can draw, in slots: the scene mesh's parts first,
// then the parts of streamed chunks. A chunk takes a block of consecutive
// slots, split into segments of at most SegmentParts. Segments carry bounds
// and summaries, so a pass tests segments on the CPU and leaves the parts
// of the ones it keeps to the GPU.
//
// The GPU copy holds per slot a draw record, culling data, what the main
// camera draws of it and last frame's visibility; per geometry the index
// ranges of each level and their clusters. Instances of one geometry share
// it. The store also holds the vertices and indices every part draws from:
// the scene mesh's first, then geometry uploaded while the scene runs, in
// blocks that are reused once it is removed. Updates are staged and applied
// at the start of the next frame.
class PartStore final {
public:
    static constexpr uint32_t SegmentParts=256;
    static constexpr uint32_t ClusterTriangles=128;
    static constexpr uint32_t MaxSlots=1u<<22;  // Draws carry more than the slot in their first instance.
    static constexpr uint32_t Fade=400;         // Milliseconds a change of what is drawn takes, as in Instances.slang.
    struct Cluster { glm::vec4 sphere; uint32_t firstIndex, indexCount, pad0, pad1; };
    static_assert(sizeof(Cluster)==32);
    struct Span { uint32_t first{}, count{}; };
    // Material summaries the passes test, also read by the GPU.
    enum MaterialFlag : uint32_t { AlphaBits=3, Unlit=4, Animated=8, Prepass=16, Reflectable=32 };
    enum SegmentFlag : uint32_t { Unbounded=1, StaticCasters=2, AnimatedCasters=4, Reflectables=8 };
    struct Segment {
        uint32_t first{}, count{}, chunk{}, flags{};
        glm::vec3 low{}, high{};   // Bounds of the placed parts' spheres, with margins for wind and shadows.
        float reach{};             // Largest draw distance.
        uint32_t casterTriangles{};
        bool alive{};
    };
    // Where uploaded geometry went: parts that draw it add firstIndex to
    // their firstIndex and lodFirstIndex to their LOD ranges' firstIndex.
    struct Placed { uint32_t id{}, firstIndex{}, lodFirstIndex{}; };

    // `materials` gives each material's flags. Without `drawRecords` the
    // store keeps only CPU copies of the parts, for scenes drawn without draw
    // records. `rayInput` lets ray tracing build from the vertices and indices.
    // `reserved` vertices and indices are room for uploaded geometry before
    // the buffers grow, which copies them.
    PartStore(Context&, const Mesh&, std::vector<uint32_t> materials, uint32_t streamed, bool drawRecords, bool rayInput,
              std::array<uint32_t,2> reserved = {});

    [[nodiscard]] size_t slots() const { return live_.size(); }
    [[nodiscard]] size_t baseParts() const { return base_; }
    [[nodiscard]] bool live(size_t slot) const { return live_[slot]!=0; }
    // Skip reserved and retired ranges. A fading segment can outlive its
    // CPU-visible slots, so the per-slot live test is still required.
    template<class Visit> void eachLive(Visit visit) const {
        for (auto id:order_) {
            const auto& s=segments_[id];
            for (size_t i=s.first;i<size_t(s.first)+s.count;++i)
                if (live(i)) visit(i);
        }
    }
    [[nodiscard]] const DrawRange& part(size_t slot) const { return parts_[slot]; }
    [[nodiscard]] uint8_t& level(size_t slot) { return levels_[slot]; }
    [[nodiscard]] uint32_t lodBase() const { return lodBase_; }
    // The clusters of a slot's part at a level: none for parts without bounds.
    [[nodiscard]] Span span(size_t slot, uint32_t level) const;
    [[nodiscard]] const Cluster& cluster(size_t i) const { return clusters_[i]; }
    [[nodiscard]] bool hasBounds() const {return bounded_!=0;}
    [[nodiscard]] bool hasReflectors() const {return reflectableSegments_!=0;}
    [[nodiscard]] size_t clusterBudget() const { return clusterBudget_; } // Sum over live parts of their largest span.
    [[nodiscard]] uint32_t materialFlags(uint32_t material) const { return materials_.at(material); }
    // Materials added while the scene runs; streamed parts may name them.
    void setMaterial(uint32_t material, uint32_t flags);
    [[nodiscard]] size_t materialUses(uint32_t material) const { return material<materialUses_.size()?materialUses_[material]:0; }

    [[nodiscard]] bool streaming() const { return streaming_; }
    // Geometry uploaded while the scene runs. Its indices and LOD indices
    // index its own vertices.
    Placed addGeometry(std::span<const Vertex>, std::span<const uint32_t> indices, std::span<const uint32_t> lodIndices);
    // Only once no live part draws from it. Its space is reused once no
    // frame in flight can read it.
    void removeGeometry(uint32_t id, uint64_t frame);
    [[nodiscard]] size_t geometryCount() const { return owned_.size(); } // Uploaded and not yet reused.
    // A new chunk's id. Its parts may draw from the scene mesh or from
    // uploaded geometry; `own` names geometry removed with the chunk. With a
    // `stamp`, the time in milliseconds, it fades in from then on.
    uint32_t add(std::span<const DrawRange> parts, uint32_t own = 0, uint32_t stamp = 0);
    // Returns the chunk's slots, live until now. They are reused once no frame in flight reads them.
    std::pair<uint32_t,uint32_t> remove(uint32_t chunk, uint64_t frame);
    // Lets a chunk fade out from `stamp` on. To the CPU it is gone at once,
    // and geometry it draws may be removed. The GPU draws it for a while, and
    // then finish() removes it.
    void leave(uint32_t chunk, uint32_t stamp);
    void finish(uint32_t now, uint64_t frame);
    [[nodiscard]] std::pair<uint32_t,uint32_t> slotsOf(uint32_t chunk) const;
    [[nodiscard]] bool hasChunk(uint32_t chunk) const { const auto it=chunks_.find(chunk); return it!=chunks_.end()&&!it->second.leaving; }
    [[nodiscard]] size_t streamedParts() const { return streamed_; }
    [[nodiscard]] size_t chunkCount() const { return chunks_.size(); }
    void recycle(uint64_t frame);

    [[nodiscard]] const std::vector<Segment>& segments() const { return segments_; }
    [[nodiscard]] const std::vector<uint32_t>& inSlotOrder() const { return order_; } // Live segments by first slot.
    [[nodiscard]] const std::vector<uint32_t>& segmentsOf(uint32_t chunk) const;

    // Vertices and indices; the scene mesh's indices, then its LOD indices,
    // then uploaded geometry.
    std::unique_ptr<DeviceTable> vertices, indices;
    // GPU part tables, present with draw records.
    std::unique_ptr<DeviceTable> records, instances, levels, visible, geometries, clusterTable, materialTable;
    [[nodiscard]] vk::DeviceSize staged() const;
    bool flush(vk::CommandBuffer, Buffer& staging, vk::DeviceSize& at, uint64_t frame); // True if it recorded transfers.
    void release(uint64_t frame);

private:
    // A part's index ranges at every level, and whether it has bounds.
    struct Shape {
        std::array<uint32_t,9> key{};
        bool operator==(const Shape&) const = default;
    };
    struct ShapeHash { size_t operator()(const Shape&) const; };
    struct Geometry { std::array<Span,4> spans{}; };
    // Index ranges never overlap between uploads. Keep their lookups local
    // so streaming a new block cannot rehash the whole scene in one frame.
    struct Lookup {
        std::unordered_map<Shape,uint32_t,ShapeHash> shapes;
        std::unordered_map<uint64_t,Span> ranges;
    };
    // Uploaded geometry: its vertices, its indices and LOD indices in one
    // block, the live parts that draw it and those that fade out, and the
    // shapes and clusters made for ranges inside it, which go with it.
    struct Owned {
        uint32_t vertexFirst{}, vertexCount{}, indexFirst{}, indexCount{}, lodFirst{};
        uint32_t uses{}, lingering{};
        bool removed{};
        Lookup lookup;
    };
    template<class Vertices,class Positions> Span clusterRange(uint32_t first, uint32_t count, Vertices, Positions, Lookup&);
    template<class Vertices,class Positions> uint32_t geometryOf(const DrawRange&, Vertices, Positions, Lookup&);
    uint32_t ownerOf(const DrawRange&) const; // Zero for the scene mesh. Throws for ranges outside live geometry.
    void segment(uint32_t first, uint32_t count, uint32_t chunk, std::vector<uint32_t>& into);
    void growSlots(size_t slots);
    void growVertices(size_t count);
    void growIndices(size_t count);
    void growClusters(size_t count);
    void writeGpu(uint32_t first, std::span<const DrawRange>, uint32_t stamp = 0);
    void writeInstances(uint32_t first, uint32_t count, uint32_t flags, uint32_t stamp);
    void freeGeometry(uint32_t id);

    Context& ctx_;
    const VertexPacking pack_;
    bool streaming_{};
    size_t base_{};
    uint32_t lodBase_{}, meshIndices_{}, meshLodIndices_{}, meshVertices_{};
    std::vector<uint32_t> materials_;
    std::vector<uint32_t> materialUses_; // Streamed parts per material.
    Paged<DrawRange> parts_;
    std::vector<uint8_t> live_, levels_;
    std::vector<uint32_t> geometry_, owner_; // Per slot: its shape, the geometry it draws.
    Paged<Geometry> shapes_;
    std::vector<uint32_t> freeShapes_;
    Lookup baseLookup_;
    Paged<Cluster,14> clusters_;
    size_t bounded_{},reflectableSegments_{};
    size_t clusterBudget_{}, clusterCapacity_{}, vertexCapacity_{}, indexCapacity_{};
    // Positions and the index space, as on the GPU, for clustering geometry
    // first used by a chunk. Kept when streaming.
    Paged<glm::vec3,16> positions_;
    Paged<uint32_t,16> indices_;
    Blocks freeSlots_, freeVertices_, freeIndices_, freeClusters_;
    std::unordered_map<uint32_t,Owned> owned_;
    std::map<uint32_t,uint32_t> byIndex_; // First index of live uploaded geometry to its id.
    uint32_t nextGeometry_=1;
    struct Retired { uint64_t frame; uint32_t first, count, geometry; }; // Slots, or a geometry when it is not zero.
    std::vector<Retired> retired_;
    struct Chunk { uint32_t first, count, geometry; std::vector<uint32_t> segments; bool leaving{}; };
    struct Leaver { uint32_t stamp, chunk; };
    std::vector<Leaver> leavers_;
    std::unordered_map<uint32_t,Chunk> chunks_;
    uint32_t nextChunk_=1;
    size_t streamed_{};
    std::vector<Segment> segments_;
    std::vector<uint32_t> freeSegments_, baseSegments_, order_;
};

} // namespace be::vulkan
