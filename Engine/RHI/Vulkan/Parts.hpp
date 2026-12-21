#pragma once

#include "RHI/Vulkan/Memory.hpp"
#include <glm/glm.hpp>
#include <array>
#include <map>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace be::vulkan {

// Storage in fixed pages, so growing never moves or copies what is stored.
template<class T, unsigned Shift = 12>
class Paged {
public:
    T& operator[](size_t i) { return (*pages_[i>>Shift])[i&Mask]; }
    const T& operator[](size_t i) const { return (*pages_[i>>Shift])[i&Mask]; }
    void resize(size_t n) {
        while (pages_.size()<<Shift < n) pages_.push_back(std::make_unique<std::array<T,size_t(1)<<Shift>>());
        size_=n;
    }
    void clear() { pages_.clear(); size_=0; }
    [[nodiscard]] size_t size() const { return size_; }
private:
    static constexpr size_t Mask=(size_t(1)<<Shift)-1;
    std::vector<std::unique_ptr<std::array<T,size_t(1)<<Shift>>> pages_;
    size_t size_{};
};

// Every part the renderer can draw, in slots: the scene mesh's parts first,
// then the parts of streamed chunks. A chunk takes a block of consecutive
// slots, split into segments of at most SegmentParts. Segments carry bounds
// and summaries, so a pass tests segments on the CPU and leaves the parts
// of the ones it keeps to the GPU.
//
// The GPU copy holds per slot a draw record, culling data, the LOD level
// chosen last frame and last frame's visibility; per geometry the index
// ranges of each level and their clusters. Instances of one geometry share
// it. The store also holds the vertices and indices every part draws from,
// the scene mesh's first. Updates are staged and applied at the start of the
// next frame.
class PartStore final {
public:
    static constexpr uint32_t SegmentParts=256;
    static constexpr uint32_t ClusterTriangles=128;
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

    // `materials` gives each material's flags. Without `drawRecords` the
    // store keeps only CPU copies of the parts, for scenes drawn without draw
    // records. `rayInput` lets ray tracing build from the vertices and indices.
    PartStore(Context&, const Mesh&, std::vector<uint32_t> materials, uint32_t streamed, bool drawRecords, bool rayInput);

    [[nodiscard]] size_t slots() const { return live_.size(); }
    [[nodiscard]] size_t baseParts() const { return base_; }
    [[nodiscard]] bool live(size_t slot) const { return live_[slot]!=0; }
    [[nodiscard]] const DrawRange& part(size_t slot) const { return parts_[slot]; }
    [[nodiscard]] uint8_t& level(size_t slot) { return levels_[slot]; }
    [[nodiscard]] uint32_t lodBase() const { return lodBase_; }
    // The clusters of a slot's part at a level: none for parts without bounds.
    [[nodiscard]] Span span(size_t slot, uint32_t level) const;
    [[nodiscard]] const Cluster& cluster(size_t i) const { return clusters_[i]; }
    [[nodiscard]] size_t clusterBudget() const { return clusterBudget_; } // Sum over live parts of their largest span.
    [[nodiscard]] uint32_t materialFlags(uint32_t material) const { return materials_.at(material); }

    [[nodiscard]] bool streaming() const { return streaming_; }
    uint32_t add(std::span<const DrawRange> parts);   // A new chunk's id.
    // Returns the chunk's slots, live until now. They are reused once no frame in flight reads them.
    std::pair<uint32_t,uint32_t> remove(uint32_t chunk, uint64_t frame);
    [[nodiscard]] std::pair<uint32_t,uint32_t> slotsOf(uint32_t chunk) const;
    [[nodiscard]] bool hasChunk(uint32_t chunk) const { return chunks_.contains(chunk); }
    [[nodiscard]] size_t streamedParts() const { return streamed_; }
    [[nodiscard]] size_t chunkCount() const { return chunks_.size(); }
    void recycle(uint64_t frame);

    [[nodiscard]] const std::vector<Segment>& segments() const { return segments_; }
    [[nodiscard]] const std::vector<uint32_t>& inSlotOrder() const { return order_; } // Live segments by first slot.
    [[nodiscard]] const std::vector<uint32_t>& segmentsOf(uint32_t chunk) const;

    // Vertices and indices; the scene mesh's indices, then its LOD indices.
    std::unique_ptr<DeviceTable> vertices, indices;
    // GPU part tables, present with draw records.
    std::unique_ptr<DeviceTable> records, instances, levels, visible, geometries, clusterTable, materialTable;
    [[nodiscard]] vk::DeviceSize staged() const;
    bool flush(vk::CommandBuffer, Buffer& staging, uint64_t frame); // True if it recorded transfers.
    void release(uint64_t frame);

private:
    // A part's index ranges at every level, and whether it has bounds.
    struct Shape {
        std::array<uint32_t,9> key{};
        bool operator==(const Shape&) const = default;
    };
    struct ShapeHash { size_t operator()(const Shape&) const; };
    struct Geometry { std::array<Span,4> spans{}; };
    template<class Vertices,class Positions> Span clusterRange(uint32_t first, uint32_t count, Vertices, Positions);
    template<class Vertices,class Positions> uint32_t geometryOf(const DrawRange&, Vertices, Positions);
    void segment(uint32_t first, uint32_t count, uint32_t chunk, std::vector<uint32_t>& into);
    uint32_t allocate(uint32_t count);
    void grow(size_t slots);
    void writeGpu(uint32_t first, std::span<const DrawRange>);

    Context& ctx_;
    bool streaming_{};
    size_t base_{};
    uint32_t lodBase_{}, meshIndices_{}, meshLodIndices_{};
    std::vector<uint32_t> materials_;
    Paged<DrawRange> parts_;
    std::vector<uint8_t> live_, levels_;
    std::vector<uint32_t> geometry_; // Per slot.
    std::vector<Geometry> shapes_;
    std::unordered_map<Shape,uint32_t,ShapeHash> shapeIds_;
    std::unordered_map<uint64_t,Span> clusterRanges_;   // Index range to its clusters.
    std::vector<Cluster> clusters_;
    size_t clusterBudget_{};
    // Positions and the base and LOD index streams back to back, as on the
    // GPU, for clustering geometry first used by a chunk.
    std::vector<glm::vec3> positions_;
    std::vector<uint32_t> indices_;
    std::map<uint32_t,uint32_t> free_; // First slot to count.
    struct Retired { uint64_t frame; uint32_t first, count; };
    std::vector<Retired> retired_;
    struct Chunk { uint32_t first, count; std::vector<uint32_t> segments; };
    std::unordered_map<uint32_t,Chunk> chunks_;
    uint32_t nextChunk_=1;
    size_t streamed_{};
    std::vector<Segment> segments_;
    std::vector<uint32_t> freeSegments_, baseSegments_, order_;
};

} // namespace be::vulkan
