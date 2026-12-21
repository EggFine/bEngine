#include "RHI/Vulkan/Parts.hpp"
#include "RHI/Vulkan/Swapchain.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>

namespace be::vulkan {
namespace {
// Matches DrawRecord in Material.slang (std430).
struct DrawRecord {
    glm::vec4 originHeight;
    glm::vec2 placement;
    uint32_t material, flags;
    glm::vec4 sphere;
};
static_assert(sizeof(DrawRecord)==48);
// Matches Instance in Instances.slang.
struct Instance {
    float radius, drawDistance;
    uint32_t geometry, variant;
    float error[3];
    uint32_t flags;
};
static_assert(sizeof(Instance)==32);
enum InstanceFlag : uint32_t { Placed=1, SkipShadow=2, SolidOnly=4 };
// Matches Geometry in Instances.slang: per level the index range and its clusters.
struct GpuGeometry { std::array<glm::uvec4,4> levels; };
static_assert(sizeof(GpuGeometry)==64);
// Bounds allow for wind and jitter (.38) and the shadow passes' allowance (.42).
constexpr float Margin=.42f;

// Only placed parts have world bounds that hold every frame; the margin
// matches the CPU frustum test's allowance for wind and jitter.
DrawRecord recordOf(const DrawRange& p) {
    return {p.originHeight,p.placement,p.material,p.drawDistance>0?1u:0u,glm::vec4(p.center,p.radius+.38f)};
}
bool casts(const DrawRange& p, uint32_t m) {
    return !p.skipShadow && !(m&PartStore::Unlit) && (m&PartStore::AlphaBits)!=uint32_t(AlphaMode::Blend);
}
uint32_t first(const DrawRange& p, uint32_t level, uint32_t lodBase) {
    return level ? lodBase+p.lods[level-1].firstIndex : p.firstIndex;
}
uint32_t count(const DrawRange& p, uint32_t level) { return level ? p.lods[level-1].indexCount : p.indexCount; }
uint32_t largest(const std::array<PartStore::Span,4>& s) {
    return std::max({s[0].count,s[1].count,s[2].count,s[3].count});
}
} // namespace

size_t PartStore::ShapeHash::operator()(const Shape& s) const {
    uint64_t h=1469598103934665603ull;
    for (const auto v : s.key) { h^=v; h*=1099511628211ull; }
    return size_t(h^(h>>29));
}

PartStore::PartStore(Context& ctx, const Mesh& mesh, std::vector<uint32_t> materials, uint32_t streamed, bool drawRecords, bool rayInput)
    : ctx_(ctx), streaming_(streamed>0), base_(mesh.parts.size()), lodBase_(uint32_t(mesh.indices.size())),
      meshIndices_(uint32_t(mesh.indices.size())), meshLodIndices_(uint32_t(mesh.lodIndices.size())),
      materials_(std::move(materials)) {
    const auto start=std::chrono::steady_clock::now();
    if (streaming_) {
        positions_.reserve(mesh.vertices.size());
        for (const auto& v : mesh.vertices) positions_.push_back(v.position);
        indices_=mesh.indices;
        indices_.insert(indices_.end(),mesh.lodIndices.begin(),mesh.lodIndices.end());
    }
    const size_t capacity=base_+streamed;
    using Use=vk::BufferUsageFlagBits;
    {
        // The scene mesh's geometry arrives whole with the scene, as before.
        const vk::BufferUsageFlags rays=rayInput?Use::eShaderDeviceAddress|Use::eAccelerationStructureBuildInputReadOnlyKHR:vk::BufferUsageFlags{};
        const auto vertexBytes=mesh.vertices.size()*sizeof(Vertex);
        const auto indexBytes=(mesh.indices.size()+mesh.lodIndices.size())*sizeof(uint32_t);
        vertices=std::make_unique<DeviceTable>(ctx_,Use::eVertexBuffer|rays,vertexBytes);
        indices=std::make_unique<DeviceTable>(ctx_,Use::eIndexBuffer|rays,indexBytes);
        vertices->uploadNow(0,mesh.vertices.data(),vertexBytes);
        indices->uploadNow(0,mesh.indices.data(),mesh.indices.size()*sizeof(uint32_t));
        indices->uploadNow(mesh.indices.size()*sizeof(uint32_t),mesh.lodIndices.data(),mesh.lodIndices.size()*sizeof(uint32_t));
        ctx_.log.info("Uploaded {} vertices, {} base and {} LOD indices ({} bytes)",mesh.vertices.size(),mesh.indices.size(),
                      mesh.lodIndices.size(),vertexBytes+indexBytes);
    }
    if (drawRecords) {
        const auto storage=Use::eStorageBuffer;
        records=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(DrawRecord));
        instances=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(Instance));
        levels=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(uint32_t));
        visible=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(uint32_t));
        geometries=std::make_unique<DeviceTable>(ctx_,storage,256*sizeof(GpuGeometry));
        clusterTable=std::make_unique<DeviceTable>(ctx_,storage,4096*sizeof(Cluster));
        materialTable=std::make_unique<DeviceTable>(ctx_,storage,std::max<size_t>(materials_.size(),1)*sizeof(uint32_t));
        if (!materials_.empty()) materialTable->write(0,materials_.data(),materials_.size()*sizeof(uint32_t));
    }
    grow(capacity);
    const auto vertexOf=[&](uint32_t at){return at<lodBase_?mesh.indices[at]:mesh.lodIndices[at-lodBase_];};
    const auto positionOf=[&](uint32_t v){return mesh.vertices[v].position;};
    for (size_t i=0;i<base_;++i) {
        const auto& p=mesh.parts[i];
        parts_[i]=p;
        live_[i]=1;
        geometry_[i]=geometryOf(p,vertexOf,positionOf);
        if (p.drawDistance>0) clusterBudget_+=largest(shapes_[geometry_[i]].spans);
    }
    writeGpu(0,mesh.parts);
    segment(0,uint32_t(base_),0,baseSegments_);
    if (streamed) free_.emplace(uint32_t(base_),streamed);
    if (drawRecords) ctx_.log.info("Clusters: {} of up to {} triangles, {} geometries, {} segments, {:.0f} ms",clusters_.size(),
        ClusterTriangles,shapes_.size(),segments_.size(),
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
}

PartStore::Span PartStore::span(size_t slot, uint32_t level) const {
    if (parts_[slot].drawDistance<=0) return {};
    return shapes_[geometry_[slot]].spans[level];
}

// Clusters of up to 128 consecutive triangles, with bounding spheres in vertex
// space. Instances of one geometry share them. The index order is unchanged,
// so blending order, collision and ray queries see the same triangles.
template<class Vertices,class Positions>
PartStore::Span PartStore::clusterRange(uint32_t first, uint32_t count, Vertices vertexOf, Positions positionOf) {
    auto [it,fresh]=clusterRanges_.try_emplace((uint64_t(first)<<32)|count);
    if (!fresh) return it->second;
    it->second.first=uint32_t(clusters_.size());
    for (uint32_t at=0;at<count;at+=ClusterTriangles*3) {
        const uint32_t n=std::min(ClusterTriangles*3,count-at);
        glm::vec3 lo(std::numeric_limits<float>::max()),hi(-std::numeric_limits<float>::max());
        for (uint32_t k=0;k<n;++k) {
            const glm::vec3 v=positionOf(vertexOf(first+at+k));
            lo=glm::min(lo,v);hi=glm::max(hi,v);
        }
        const glm::vec3 c=(lo+hi)*.5f;
        float r=0;
        for (uint32_t k=0;k<n;++k) {
            const auto d=positionOf(vertexOf(first+at+k))-c;
            r=std::max(r,glm::dot(d,d));
        }
        clusters_.push_back({glm::vec4(c,std::sqrt(r)),first+at,n,0,0});
    }
    it->second.count=uint32_t(clusters_.size())-it->second.first;
    if (clusterTable && it->second.count) {
        clusterTable->reserve(clusters_.size()*sizeof(Cluster));
        clusterTable->write(it->second.first*sizeof(Cluster),clusters_.data()+it->second.first,it->second.count*sizeof(Cluster));
    }
    return it->second;
}

template<class Vertices,class Positions>
uint32_t PartStore::geometryOf(const DrawRange& p, Vertices vertexOf, Positions positionOf) {
    const bool placed=p.drawDistance>0;
    const Shape shape{{p.firstIndex,p.indexCount,p.lods[0].firstIndex,p.lods[0].indexCount,p.lods[1].firstIndex,
                       p.lods[1].indexCount,p.lods[2].firstIndex,p.lods[2].indexCount,placed?1u:0u}};
    const auto [it,fresh]=shapeIds_.try_emplace(shape,uint32_t(shapes_.size()));
    if (!fresh) return it->second;
    Geometry g;
    GpuGeometry gpu{};
    for (uint32_t level=0;level<4;++level) {
        const auto n=count(p,level);
        if (!n) continue;
        const auto at=first(p,level,lodBase_);
        // Only parts with bounds are culled, so only they need clusters.
        if (placed) g.spans[level]=clusterRange(at,n,vertexOf,positionOf);
        gpu.levels[level]={at,n,g.spans[level].first,g.spans[level].count};
    }
    shapes_.push_back(g);
    if (geometries) {
        geometries->reserve(shapes_.size()*sizeof(GpuGeometry));
        geometries->write(it->second*sizeof(GpuGeometry),&gpu,sizeof(gpu));
    }
    return it->second;
}

void PartStore::segment(uint32_t first, uint32_t count, uint32_t chunk, std::vector<uint32_t>& into) {
    for (uint32_t at=0;at<count;at+=SegmentParts) {
        Segment s;
        s.first=first+at;
        s.count=std::min(SegmentParts,count-at);
        s.chunk=chunk;
        s.alive=true;
        s.low=glm::vec3(std::numeric_limits<float>::max());
        s.high=-s.low;
        for (uint32_t k=s.first;k<s.first+s.count;++k) {
            const auto& p=parts_[k];
            const auto m=materials_.empty()?0u:materials_[p.material];
            if (p.drawDistance>0) {
                s.low=glm::min(s.low,p.center-(p.radius+Margin));
                s.high=glm::max(s.high,p.center+(p.radius+Margin));
                s.reach=std::max(s.reach,p.drawDistance);
            } else s.flags|=Unbounded;
            if (casts(p,m)) {
                s.flags|=(m&Animated)?AnimatedCasters:StaticCasters;
                if (!(m&Animated)) s.casterTriangles+=p.indexCount/3;
            }
            if (m&Reflectable) s.flags|=Reflectables;
        }
        uint32_t id;
        if (!freeSegments_.empty()) { id=freeSegments_.back(); freeSegments_.pop_back(); segments_[id]=s; }
        else { id=uint32_t(segments_.size()); segments_.push_back(s); }
        into.push_back(id);
        const auto where=std::ranges::lower_bound(order_,s.first,{},[&](uint32_t k){return segments_[k].first;});
        order_.insert(where,id);
    }
}

void PartStore::grow(size_t slots) {
    const size_t before=live_.size();
    if (slots<=before) return;
    parts_.resize(slots);
    live_.resize(slots,0);
    levels_.resize(slots,0);
    geometry_.resize(slots,0);
    if (records) {
        records->reserve(slots*sizeof(DrawRecord));
        instances->reserve(slots*sizeof(Instance));
        levels->reserve(slots*sizeof(uint32_t));
        visible->reserve(slots*sizeof(uint32_t));
    }
}

uint32_t PartStore::allocate(uint32_t n) {
    // The smallest block that fits, so chunks of one size keep reusing the
    // same holes and the slots do not fragment.
    auto best=free_.end();
    for (auto it=free_.begin();it!=free_.end();++it)
        if (it->second>=n && (best==free_.end() || it->second<best->second)) {
            best=it;
            if (it->second==n) break;
        }
    if (best!=free_.end()) {
        const auto at=best->first, left=best->second-n;
        free_.erase(best);
        if (left) free_.emplace(at+n,left);
        return at;
    }
    // Grow by half again at least. A free block at the end grows with it.
    const auto end=uint32_t(slots());
    auto from=end;
    if (!free_.empty()) {
        const auto last=std::prev(free_.end());
        if (last->first+last->second==end) { from=last->first; free_.erase(last); }
    }
    const size_t target=std::max<size_t>(size_t(from)+n,slots()+slots()/2);
    if (target>std::numeric_limits<uint32_t>::max()/4) throw std::length_error("Too many parts");
    grow(target);
    if (target>size_t(from)+n) free_.emplace(from+n,uint32_t(target-from-n));
    return from;
}

void PartStore::writeGpu(uint32_t first, std::span<const DrawRange> parts) {
    if (!records || parts.empty()) return;
    std::vector<DrawRecord> drawn;
    std::vector<Instance> culled;
    drawn.reserve(parts.size());
    culled.reserve(parts.size());
    for (size_t k=0;k<parts.size();++k) {
        const auto& p=parts[k];
        drawn.push_back(recordOf(p));
        uint32_t flags=(p.drawDistance>0?Placed:0u)|(p.skipShadow?SkipShadow:0u)|(p.solidOnly?SolidOnly:0u);
        culled.push_back({p.radius,p.drawDistance,geometry_[first+k],p.variant,
                          {p.lods[0].error,p.lods[1].error,p.lods[2].error},flags});
    }
    records->write(first*sizeof(DrawRecord),drawn.data(),drawn.size()*sizeof(DrawRecord));
    instances->write(first*sizeof(Instance),culled.data(),culled.size()*sizeof(Instance));
    levels->fill(first*sizeof(uint32_t),parts.size()*sizeof(uint32_t),0);
    // New parts count as visible, so the first phase draws them where they are in view.
    visible->fill(first*sizeof(uint32_t),parts.size()*sizeof(uint32_t),1);
}

uint32_t PartStore::add(std::span<const DrawRange> parts) {
    if (!streaming_) throw std::logic_error("Renderer has no room for streamed parts");
    for (const auto& p : parts) {
        if (p.material>=materials_.size()) throw std::invalid_argument("Chunk material outside the scene");
        if (!p.indexCount||p.indexCount%3||uint64_t(p.firstIndex)+p.indexCount>meshIndices_)
            throw std::invalid_argument("Chunk part outside the scene's triangles");
        for (const auto& l : p.lods)
            if (l.indexCount%3||uint64_t(l.firstIndex)+l.indexCount>meshLodIndices_)
                throw std::invalid_argument("Chunk LOD outside the scene");
    }
    const auto id=nextChunk_++;
    Chunk chunk{0,uint32_t(parts.size()),{}};
    if (parts.empty()) { chunks_.emplace(id,std::move(chunk)); return id; }
    chunk.first=allocate(chunk.count);
    const auto vertexOf=[&](uint32_t at){return indices_[at];};
    const auto positionOf=[&](uint32_t v){return positions_[v];};
    for (uint32_t k=0;k<chunk.count;++k) {
        const auto slot=chunk.first+k;
        const auto& p=parts[k];
        parts_[slot]=p;
        live_[slot]=1;
        levels_[slot]=0;
        geometry_[slot]=geometryOf(p,vertexOf,positionOf);
        if (p.drawDistance>0) clusterBudget_+=largest(shapes_[geometry_[slot]].spans);
    }
    writeGpu(chunk.first,parts);
    segment(chunk.first,chunk.count,id,chunk.segments);
    streamed_+=chunk.count;
    chunks_.emplace(id,std::move(chunk));
    return id;
}

std::pair<uint32_t,uint32_t> PartStore::remove(uint32_t id, uint64_t frame) {
    const auto it=chunks_.find(id);
    if (it==chunks_.end()) throw std::invalid_argument("Unknown chunk");
    const auto& c=it->second;
    for (uint32_t s=c.first;s<c.first+c.count;++s) {
        live_[s]=0;
        if (parts_[s].drawDistance>0) clusterBudget_-=largest(shapes_[geometry_[s]].spans);
    }
    for (const auto s : c.segments) {
        segments_[s].alive=false;
        freeSegments_.push_back(s);
        std::erase(order_,s);
    }
    if (c.count) retired_.push_back({frame,c.first,c.count});
    streamed_-=c.count;
    const std::pair<uint32_t,uint32_t> slots{c.first,c.count};
    chunks_.erase(it);
    return slots;
}

std::pair<uint32_t,uint32_t> PartStore::slotsOf(uint32_t chunk) const {
    const auto& c=chunks_.at(chunk);
    return {c.first,c.count};
}

const std::vector<uint32_t>& PartStore::segmentsOf(uint32_t chunk) const {
    return chunk ? chunks_.at(chunk).segments : baseSegments_;
}

// Frames recorded before a removal may still read the slots' records.
void PartStore::recycle(uint64_t frame) {
    std::erase_if(retired_,[&](const Retired& r){
        if (frame<r.frame+FramesInFlight+1) return false;
        auto [it,added]=free_.emplace(r.first,r.count);
        if (it!=free_.begin()) {
            const auto before=std::prev(it);
            if (before->first+before->second==it->first) { before->second+=it->second; free_.erase(it); it=before; }
        }
        const auto after=std::next(it);
        if (after!=free_.end() && it->first+it->second==after->first) { it->second+=after->second; free_.erase(after); }
        return true;
    });
}

vk::DeviceSize PartStore::staged() const {
    vk::DeviceSize n=0;
    for (const auto* t : {vertices.get(),indices.get(),records.get(),instances.get(),levels.get(),visible.get(),geometries.get(),clusterTable.get(),materialTable.get()})
        if (t) n+=t->staged()+16;
    return n;
}

bool PartStore::flush(vk::CommandBuffer cmd, Buffer& staging, uint64_t frame) {
    vk::DeviceSize at=0;
    bool recorded=false;
    for (auto* t : {vertices.get(),indices.get(),records.get(),instances.get(),levels.get(),visible.get(),geometries.get(),clusterTable.get(),materialTable.get()})
        if (t && t->pending()) { t->flush(cmd,staging,at,frame); recorded=true; }
    return recorded;
}

void PartStore::release(uint64_t frame) {
    for (auto* t : {vertices.get(),indices.get(),records.get(),instances.get(),levels.get(),visible.get(),geometries.get(),clusterTable.get(),materialTable.get()})
        if (t) t->release(frame);
}

} // namespace be::vulkan
