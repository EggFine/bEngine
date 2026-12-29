#include "RHI/Vulkan/Parts.hpp"
#include "RHI/Vulkan/Swapchain.hpp"

#include <algorithm>
#include <cassert>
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
    uint32_t flags, stamp;
};
static_assert(sizeof(Instance)==36);
enum InstanceFlag : uint32_t { Bounded=1, SkipShadow=2, SolidOnly=4, Leaving=8, ByError=16 };
// Matches Geometry in Instances.slang: per level the index range and its clusters.
struct GpuGeometry { std::array<glm::uvec4,4> levels; };
static_assert(sizeof(GpuGeometry)==64);
// Bounds allow for wind and jitter (.38) and the shadow passes' allowance (.42).
constexpr float Margin=.42f;
// The most the geometry may ever take, where the device binds memory to
// buffers in blocks: address space only, memory follows use. Growing then
// copies nothing, which matters once uploads reach hundreds of megabytes.
constexpr vk::DeviceSize VertexReach=vk::DeviceSize(4)<<30, IndexReach=vk::DeviceSize(2)<<30;
constexpr vk::DeviceSize GeometryAhead=vk::DeviceSize(32)<<20;

// Only placed parts have world bounds that hold every frame; the margin
// matches the CPU frustum test's allowance for wind and jitter. The flags
// are those of DrawRecord in Material.slang.
DrawRecord recordOf(const DrawRange& p) {
    uint32_t flags=0;
    if (p.drawDistance>0) flags=1u|(p.grows?2u:0u)|uint32_t(std::min(p.drawDistance*4.f,float((1<<24)-1)))<<8;
    return {p.originHeight,p.placement,p.material,flags,glm::vec4(p.center,p.radius+.38f)};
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
// Ordinary buffers grow geometrically to amortize copies. Sparse geometry
// grows in small steps that fit inside the memory bound ahead of demand.
size_t growth(size_t streamed, size_t least, bool sparse=false) {
    return sparse ? least : std::max(streamed/2,least);
}
template<class Grow>
uint32_t take(Blocks& blocks, uint32_t n, size_t capacity, size_t step, Grow grow) {
    if (const auto at=blocks.take(n)) return *at;
    const auto from=blocks.takeTail(uint32_t(capacity));
    const size_t target=std::max(size_t(from)+n,capacity+step);
    if (target>std::numeric_limits<uint32_t>::max()/4) throw std::length_error("Renderer storage full");
    grow(target);
    if (target>size_t(from)+n) blocks.give(from+n,uint32_t(target-from-n));
    return from;
}
} // namespace

std::optional<uint32_t> Blocks::take(uint32_t n) {
    auto best=free_.end();
    for (auto it=free_.begin();it!=free_.end();++it)
        if (it->second>=n && (best==free_.end() || it->second<best->second)) {
            best=it;
            if (it->second==n) break;
        }
    if (best==free_.end()) return std::nullopt;
    const auto at=best->first, left=best->second-n;
    free_.erase(best);
    if (left) free_.emplace(at+n,left);
    return at;
}

void Blocks::give(uint32_t first, uint32_t n) {
    if (!n) return;
    auto [it,added]=free_.emplace(first,n);
    if (it!=free_.begin()) {
        const auto before=std::prev(it);
        if (before->first+before->second==it->first) { before->second+=it->second; free_.erase(it); it=before; }
    }
    const auto after=std::next(it);
    if (after!=free_.end() && it->first+it->second==after->first) { it->second+=after->second; free_.erase(after); }
}

uint32_t Blocks::takeTail(uint32_t end) {
    if (free_.empty()) return end;
    const auto last=std::prev(free_.end());
    if (last->first+last->second!=end) return end;
    const auto at=last->first;
    free_.erase(last);
    return at;
}

size_t PartStore::ShapeHash::operator()(const Shape& s) const {
    uint64_t h=1469598103934665603ull;
    for (const auto v : s.key) { h^=v; h*=1099511628211ull; }
    return size_t(h^(h>>29));
}

PartStore::PartStore(Context& ctx, const Mesh& mesh, std::vector<uint32_t> materials, uint32_t streamed, bool drawRecords, bool rayInput,
                     std::array<uint32_t,2> reserved)
    : ctx_(ctx), pack_(ctx.gpu), streaming_(streamed>0), base_(mesh.parts.size()), lodBase_(uint32_t(mesh.indices.size())),
      meshIndices_(uint32_t(mesh.indices.size())), meshLodIndices_(uint32_t(mesh.lodIndices.size())),
      meshVertices_(uint32_t(mesh.vertices.size())), materials_(std::move(materials)), materialUses_(materials_.size()) {
    const auto start=std::chrono::steady_clock::now();
    if (!streaming_) reserved={};
    vertexCapacity_=mesh.vertices.size()+reserved[0];
    indexCapacity_=mesh.indices.size()+mesh.lodIndices.size()+reserved[1];
    freeVertices_.give(meshVertices_,reserved[0]);
    freeIndices_.give(meshIndices_+meshLodIndices_,reserved[1]);
    if (streaming_) {
        positions_.resize(vertexCapacity_);
        for (size_t v=0;v<mesh.vertices.size();++v) positions_[v]=mesh.vertices[v].position;
        indices_.resize(indexCapacity_);
        for (size_t i=0;i<mesh.indices.size();++i) indices_[i]=mesh.indices[i];
        for (size_t i=0;i<mesh.lodIndices.size();++i) indices_[lodBase_+i]=mesh.lodIndices[i];
    }
    const size_t capacity=base_+streamed;
    using Use=vk::BufferUsageFlagBits;
    {
        // The scene mesh's geometry arrives whole with the scene, as before.
        const vk::BufferUsageFlags rays=rayInput?Use::eShaderDeviceAddress|Use::eAccelerationStructureBuildInputReadOnlyKHR:vk::BufferUsageFlags{};
        const auto vertexBytes=mesh.vertices.size()*sizeof(PackedVertex);
        const auto indexBytes=(mesh.indices.size()+mesh.lodIndices.size())*sizeof(uint32_t);
        vertices=std::make_unique<DeviceTable>(ctx_,Use::eVertexBuffer|rays,vertexCapacity_*sizeof(PackedVertex),VertexReach);
        indices=std::make_unique<DeviceTable>(ctx_,Use::eIndexBuffer|rays,indexCapacity_*sizeof(uint32_t),IndexReach);
        constexpr size_t Batch=1u<<18; // Copying all of a large scene at once would take twice its memory.
        std::vector<PackedVertex> packed;
        for (size_t v=0;v<mesh.vertices.size();v+=Batch) {
            packed.clear();
            for (size_t k=v;k<std::min(v+Batch,mesh.vertices.size());++k) packed.push_back(pack_(mesh.vertices[k]));
            vertices->uploadNow(v*sizeof(PackedVertex),packed.data(),packed.size()*sizeof(PackedVertex));
        }
        indices->uploadNow(0,mesh.indices.data(),mesh.indices.size()*sizeof(uint32_t));
        indices->uploadNow(mesh.indices.size()*sizeof(uint32_t),mesh.lodIndices.data(),mesh.lodIndices.size()*sizeof(uint32_t));
        // Streaming scenes keep room bound for the first uploads.
        if (streaming_) {
            vertices->prebind(vertexCapacity_*sizeof(PackedVertex)+GeometryAhead);
            indices->prebind(indexCapacity_*sizeof(uint32_t)+GeometryAhead);
        }
        ctx_.log.info("Uploaded {} vertices, {} base and {} LOD indices ({} bytes)",mesh.vertices.size(),mesh.indices.size(),
                      mesh.lodIndices.size(),vertexBytes+indexBytes);
    }
    if (drawRecords) {
        const auto storage=Use::eStorageBuffer;
        // Small next to the geometry: growing them by a copy costs little.
        records=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(DrawRecord));
        instances=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(Instance));
        levels=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(glm::uvec2));
        visible=std::make_unique<DeviceTable>(ctx_,storage,capacity*sizeof(uint32_t));
        geometries=std::make_unique<DeviceTable>(ctx_,storage,256*sizeof(GpuGeometry));
        clusterTable=std::make_unique<DeviceTable>(ctx_,storage,4096*sizeof(Cluster));
        materialTable=std::make_unique<DeviceTable>(ctx_,storage,std::max<size_t>(materials_.size(),1)*sizeof(uint32_t));
        if (!materials_.empty()) materialTable->write(0,materials_.data(),materials_.size()*sizeof(uint32_t));
    }
    growSlots(capacity);
    const auto vertexOf=[&](uint32_t at){return at<lodBase_?mesh.indices[at]:mesh.lodIndices[at-lodBase_];};
    const auto positionOf=[&](uint32_t v){return mesh.vertices[v].position;};
    for (size_t i=0;i<base_;++i) {
        const auto& p=mesh.parts[i];
        parts_[i]=p;
        live_[i]=1;
        geometry_[i]=geometryOf(p,vertexOf,positionOf,baseLookup_);
        if (p.drawDistance>0) { ++bounded_; clusterBudget_+=largest(shapes_[geometry_[i]].spans); }
    }
    writeGpu(0,mesh.parts);
    segment(0,uint32_t(base_),0,baseSegments_);
    if (streamed) freeSlots_.give(uint32_t(base_),streamed);
    size_t made=0;
    for (const auto& [key,range] : baseLookup_.ranges) made+=range.count;
    if (drawRecords) ctx_.log.info("Clusters: {} of up to {} triangles, {} geometries, {} segments, {:.0f} ms",made,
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
PartStore::Span PartStore::clusterRange(uint32_t first, uint32_t count, Vertices vertexOf, Positions positionOf, Lookup& lookup) {
    const uint64_t key=(uint64_t(first)<<32)|count;
    auto [it,fresh]=lookup.ranges.try_emplace(key);
    if (!fresh) return it->second;
    std::vector<Cluster> made;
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
        made.push_back({glm::vec4(c,std::sqrt(r)),first+at,n,0,0});
    }
    const auto n=uint32_t(made.size());
    const auto at=take(freeClusters_,n,clusterCapacity_,growth(clusterCapacity_,4096),[&](size_t c){growClusters(c);});
    for (uint32_t k=0;k<n;++k) clusters_[at+k]=made[k];
    if (clusterTable) clusterTable->write(at*sizeof(Cluster),made.data(),n*sizeof(Cluster));
    it->second={at,n};
    return it->second;
}

template<class Vertices,class Positions>
uint32_t PartStore::geometryOf(const DrawRange& p, Vertices vertexOf, Positions positionOf, Lookup& lookup) {
    const bool placed=p.drawDistance>0;
    const Shape shape{{p.firstIndex,p.indexCount,p.lods[0].firstIndex,p.lods[0].indexCount,p.lods[1].firstIndex,
                       p.lods[1].indexCount,p.lods[2].firstIndex,p.lods[2].indexCount,placed?1u:0u}};
    const auto known=lookup.shapes.find(shape);
    if (known!=lookup.shapes.end()) return known->second;
    Geometry g;
    GpuGeometry gpu{};
    for (uint32_t level=0;level<4;++level) {
        const auto n=count(p,level);
        if (!n) continue;
        const auto at=first(p,level,lodBase_);
        // Only parts with bounds are culled, so only they need clusters.
        if (placed) g.spans[level]=clusterRange(at,n,vertexOf,positionOf,lookup);
        gpu.levels[level]={at,n,g.spans[level].first,g.spans[level].count};
    }
    uint32_t id;
    if (!freeShapes_.empty()) { id=freeShapes_.back(); freeShapes_.pop_back(); }
    else { id=uint32_t(shapes_.size()); shapes_.resize(shapes_.size()+1); }
    shapes_[id]=g;
    lookup.shapes.emplace(shape,id);
    if (geometries) {
        geometries->reserve(shapes_.size()*sizeof(GpuGeometry));
        geometries->write(id*sizeof(GpuGeometry),&gpu,sizeof(gpu));
    }
    return id;
}

void PartStore::segment(uint32_t first, uint32_t count, uint32_t chunk, std::vector<uint32_t>& into) {
    if (!count) return;
    assert(into.empty());
    into.reserve((count+SegmentParts-1)/SegmentParts);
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
                // About the level the maps of the sun draw.
                uint32_t n=p.indexCount;
                if (p.drawDistance>0) for (const auto& l : p.lods) if (l.indexCount&&l.error<.055f) n=l.indexCount;
                s.casterTriangles+=n/3;
            }
            if (m&Reflectable) s.flags|=Reflectables;
        }
        uint32_t id;
        if (!freeSegments_.empty()) { id=freeSegments_.back(); freeSegments_.pop_back(); segments_[id]=s; }
        else { id=uint32_t(segments_.size()); segments_.push_back(s); }
        if(s.flags&Reflectables)++reflectableSegments_;
        into.push_back(id);
    }
    // One chunk owns one continuous slot range. Its segments always stay
    // together in slot order, even when IDs are recycled out of order.
    const auto where=std::ranges::lower_bound(order_,first,{},[&](uint32_t k){return segments_[k].first;});
    order_.insert(where,into.begin(),into.end());
}

void PartStore::growSlots(size_t slots) {
    const size_t before=live_.size();
    if (slots<=before) return;
    if (slots>MaxSlots) throw std::length_error("Too many parts");
    parts_.resize(slots);
    live_.resize(slots,0);
    levels_.resize(slots,0);
    geometry_.resize(slots,0);
    owner_.resize(slots,0);
    if (records) {
        records->reserve(slots*sizeof(DrawRecord));
        instances->reserve(slots*sizeof(Instance));
        levels->reserve(slots*sizeof(glm::uvec2));
        visible->reserve(slots*sizeof(uint32_t));
    }
}

void PartStore::growVertices(size_t count) {
    vertices->reserve(count*sizeof(PackedVertex));
    vertices->prebind(count*sizeof(PackedVertex)+GeometryAhead);
    positions_.resize(count);
    vertexCapacity_=count;
}

void PartStore::growIndices(size_t count) {
    indices->reserve(count*sizeof(uint32_t));
    indices->prebind(count*sizeof(uint32_t)+GeometryAhead);
    indices_.resize(count);
    indexCapacity_=count;
}

void PartStore::growClusters(size_t count) {
    if (clusterTable) clusterTable->reserve(count*sizeof(Cluster));
    clusters_.resize(count);
    clusterCapacity_=count;
}

void PartStore::writeInstances(uint32_t first, uint32_t count, uint32_t also, uint32_t stamp) {
    if (!instances || !count) return;
    std::vector<Instance> culled;
    culled.reserve(count);
    for (uint32_t k=first;k<first+count;++k) {
        const auto& p=parts_[k];
        const uint32_t flags=(p.drawDistance>0?Bounded:0u)|(p.skipShadow?SkipShadow:0u)|(p.solidOnly?SolidOnly:0u)|
                             (p.levelsByError?ByError:0u)|also;
        culled.push_back({p.radius,p.drawDistance,geometry_[k],p.variant,
                          {p.lods[0].error,p.lods[1].error,p.lods[2].error},flags,stamp});
    }
    instances->write(first*sizeof(Instance),culled.data(),culled.size()*sizeof(Instance));
}

void PartStore::writeGpu(uint32_t first, std::span<const DrawRange> parts, uint32_t stamp) {
    if (!records || parts.empty()) return;
    std::vector<DrawRecord> drawn;
    drawn.reserve(parts.size());
    for (const auto& p : parts) drawn.push_back(recordOf(p));
    records->write(first*sizeof(DrawRecord),drawn.data(),drawn.size()*sizeof(DrawRecord));
    writeInstances(first,uint32_t(parts.size()),0,stamp);
    levels->fill(first*sizeof(glm::uvec2),parts.size()*sizeof(glm::uvec2),0);
    // New parts count as visible, so the first phase draws them where they are in view.
    visible->fill(first*sizeof(uint32_t),parts.size()*sizeof(uint32_t),1);
}

PartStore::Placed PartStore::addGeometry(std::span<const Vertex> vs, std::span<const uint32_t> is, std::span<const uint32_t> ls) {
    if (!streaming_) throw std::logic_error("Renderer has no room for streamed parts");
    if (vs.empty() || is.empty() || is.size()%3 || ls.size()%3) throw std::invalid_argument("Geometry needs vertices and whole triangles");
    if (vs.size()>std::numeric_limits<uint32_t>::max()/8 || is.size()+ls.size()>std::numeric_limits<uint32_t>::max()/8)
        throw std::length_error("Geometry too large");
    for (const auto i : is) if (i>=vs.size()) throw std::invalid_argument("Geometry index outside its vertices");
    for (const auto i : ls) if (i>=vs.size()) throw std::invalid_argument("Geometry LOD index outside its vertices");
    const auto vertexCount=uint32_t(vs.size()), indexCount=uint32_t(is.size()+ls.size());
    const auto vertexStep=growth(vertexCapacity_-meshVertices_,1u<<16,vertices->sparse());
    const auto indexStep=growth(indexCapacity_-meshIndices_-meshLodIndices_,1u<<18,indices->sparse());
    const auto vertexFirst=take(freeVertices_,vertexCount,vertexCapacity_,vertexStep,[&](size_t c){growVertices(c);});
    const auto indexFirst=take(freeIndices_,indexCount,indexCapacity_,indexStep,[&](size_t c){growIndices(c);});
    {
        std::vector<PackedVertex> packed;
        packed.reserve(vs.size());
        for (const auto& v : vs) packed.push_back(pack_(v));
        vertices->write(vertexFirst*sizeof(PackedVertex),packed.data(),packed.size()*sizeof(PackedVertex));
    }
    // Indices name vertices of the shared space, so every draw keeps a zero vertex offset.
    std::vector<uint32_t> placed(indexCount);
    for (size_t k=0;k<is.size();++k) placed[k]=is[k]+vertexFirst;
    for (size_t k=0;k<ls.size();++k) placed[is.size()+k]=ls[k]+vertexFirst;
    indices->write(indexFirst*sizeof(uint32_t),placed.data(),placed.size()*sizeof(uint32_t));
    for (uint32_t k=0;k<vertexCount;++k) positions_[vertexFirst+k]=vs[k].position;
    for (uint32_t k=0;k<indexCount;++k) indices_[indexFirst+k]=placed[k];
    const auto id=nextGeometry_++;
    Owned g;
    g.vertexFirst=vertexFirst;
    g.vertexCount=vertexCount;
    g.indexFirst=indexFirst;
    g.indexCount=indexCount;
    g.lodFirst=indexFirst+uint32_t(is.size());
    owned_.emplace(id,std::move(g));
    byIndex_.emplace(indexFirst,id);
    return {id,indexFirst,indexFirst+uint32_t(is.size())-lodBase_};
}

void PartStore::removeGeometry(uint32_t id, uint64_t frame) {
    const auto it=owned_.find(id);
    if (it==owned_.end() || it->second.removed) throw std::invalid_argument("Unknown geometry");
    if (it->second.uses) throw std::logic_error("Geometry is still drawn by streamed parts");
    it->second.removed=true;
    byIndex_.erase(it->second.indexFirst);
    if (!it->second.lingering) retired_.push_back({frame,0,0,id}); // Else with the last part that fades out.
}

void PartStore::freeGeometry(uint32_t id) {
    auto& g=owned_.at(id);
    for (const auto& [shape,slot] : g.lookup.shapes) freeShapes_.push_back(slot);
    for (const auto& [key,span] : g.lookup.ranges) freeClusters_.give(span.first,span.count);
    freeVertices_.give(g.vertexFirst,g.vertexCount);
    freeIndices_.give(g.indexFirst,g.indexCount);
    owned_.erase(id);
}

uint32_t PartStore::ownerOf(const DrawRange& p) const {
    if (!p.indexCount || p.indexCount%3) throw std::invalid_argument("Chunk part needs whole triangles");
    for (const auto& l : p.lods)
        if (l.indexCount%3) throw std::invalid_argument("Chunk LOD needs whole triangles");
    if (uint64_t(p.firstIndex)+p.indexCount<=meshIndices_) {
        for (const auto& l : p.lods)
            if (l.indexCount && uint64_t(l.firstIndex)+l.indexCount>meshLodIndices_)
                throw std::invalid_argument("Chunk LOD outside the scene");
        return 0;
    }
    auto it=byIndex_.upper_bound(p.firstIndex);
    if (it==byIndex_.begin()) throw std::invalid_argument("Chunk part outside the scene's triangles");
    --it;
    const auto& g=owned_.at(it->second);
    if (uint64_t(p.firstIndex)+p.indexCount>g.lodFirst) throw std::invalid_argument("Chunk part outside its geometry");
    for (const auto& l : p.lods) {
        if (!l.indexCount) continue;
        const uint64_t at=uint64_t(lodBase_)+l.firstIndex;
        if (at<g.lodFirst || at+l.indexCount>uint64_t(g.indexFirst)+g.indexCount)
            throw std::invalid_argument("Chunk LOD outside its geometry");
    }
    return it->second;
}

uint32_t PartStore::add(std::span<const DrawRange> parts, uint32_t own, uint32_t stamp) {
    if (!streaming_) throw std::logic_error("Renderer has no room for streamed parts");
    std::vector<uint32_t> owners;
    owners.reserve(parts.size());
    for (const auto& p : parts) {
        if (p.material>=materials_.size()) throw std::invalid_argument("Chunk material outside the scene");
        owners.push_back(ownerOf(p));
    }
    if (own && (!owned_.contains(own) || owned_.at(own).removed)) throw std::invalid_argument("Unknown geometry");
    const auto id=nextChunk_++;
    Chunk chunk{0,uint32_t(parts.size()),own,{}};
    if (parts.empty()) { chunks_.emplace(id,std::move(chunk)); return id; }
    const auto capacity=slots();
    chunk.first=take(freeSlots_,chunk.count,capacity,growth(capacity-base_,4096),[&](size_t c){growSlots(c);});
    const auto vertexOf=[&](uint32_t at){return indices_[at];};
    const auto positionOf=[&](uint32_t v){return positions_[v];};
    for (uint32_t k=0;k<chunk.count;++k) {
        const auto slot=chunk.first+k;
        const auto& p=parts[k];
        parts_[slot]=p;
        live_[slot]=1;
        levels_[slot]=0;
        owner_[slot]=owners[k];
        auto* source=owners[k]?&owned_.at(owners[k]):nullptr;
        if (source) ++source->uses;
        ++materialUses_[p.material];
        geometry_[slot]=geometryOf(p,vertexOf,positionOf,source?source->lookup:baseLookup_);
        if (p.drawDistance>0) { ++bounded_; clusterBudget_+=largest(shapes_[geometry_[slot]].spans); }
    }
    writeGpu(chunk.first,parts,stamp);
    segment(chunk.first,chunk.count,id,chunk.segments);
    streamed_+=chunk.count;
    chunks_.emplace(id,std::move(chunk));
    return id;
}

void PartStore::setMaterial(uint32_t material, uint32_t flags) {
    if (material>=materials_.size()) {
        materials_.resize(size_t(material)+1);
        materialUses_.resize(materials_.size());
    }
    materials_[material]=flags;
    if (!materialTable) return;
    materialTable->reserve(materials_.size()*sizeof(uint32_t));
    materialTable->write(material*sizeof(uint32_t),&flags,sizeof(flags));
}

std::pair<uint32_t,uint32_t> PartStore::remove(uint32_t id, uint64_t frame) {
    const auto it=chunks_.find(id);
    if (it==chunks_.end()) throw std::invalid_argument("Unknown chunk");
    const auto& c=it->second;
    for (uint32_t s=c.first;s<c.first+c.count;++s) {
        live_[s]=0;
        if (parts_[s].drawDistance>0) { --bounded_; clusterBudget_-=largest(shapes_[geometry_[s]].spans); }
        if (owner_[s]) {
            auto& g=owned_.at(owner_[s]);
            if (!c.leaving) --g.uses;
            else if (!--g.lingering && g.removed) retired_.push_back({frame,0,0,owner_[s]});
        }
        --materialUses_[parts_[s].material];
    }
    if (!c.segments.empty()) {
        const auto where=std::ranges::lower_bound(order_,c.first,{},[&](uint32_t k){return segments_[k].first;});
        assert(size_t(order_.end()-where)>=c.segments.size() &&
               std::equal(c.segments.begin(),c.segments.end(),where));
        order_.erase(where,where+c.segments.size());
        for (const auto s : c.segments) {
            if(segments_[s].flags&Reflectables)--reflectableSegments_;
            segments_[s].alive=false;
        }
        freeSegments_.insert(freeSegments_.end(),c.segments.begin(),c.segments.end());
    }
    if (c.count) retired_.push_back({frame,c.first,c.count,0});
    if (!c.leaving) streamed_-=c.count;
    const std::pair<uint32_t,uint32_t> slots{c.first,c.count};
    const auto own=c.geometry;
    chunks_.erase(it);
    if (own) removeGeometry(own,frame);
    return slots;
}

void PartStore::leave(uint32_t id, uint32_t stamp) {
    if (!hasChunk(id)) throw std::invalid_argument("Unknown chunk");
    auto& c=chunks_.at(id);
    c.leaving=true;
    for (uint32_t s=c.first;s<c.first+c.count;++s) {
        live_[s]=0;
        if (owner_[s]) { auto& g=owned_.at(owner_[s]); --g.uses; ++g.lingering; }
    }
    streamed_-=c.count;
    writeInstances(c.first,c.count,Leaving,stamp);
    leavers_.push_back({stamp,id});
}

void PartStore::finish(uint32_t now, uint64_t frame) {
    std::erase_if(leavers_,[&](const Leaver& l){
        if (now-l.stamp<Fade) return false;
        remove(l.chunk,frame);
        return true;
    });
}

std::pair<uint32_t,uint32_t> PartStore::slotsOf(uint32_t chunk) const {
    const auto& c=chunks_.at(chunk);
    return {c.first,c.count};
}

const std::vector<uint32_t>& PartStore::segmentsOf(uint32_t chunk) const {
    return chunk ? chunks_.at(chunk).segments : baseSegments_;
}

// Frames recorded before a removal may still read the slots' records and
// the geometry's vertices, indices, shapes and clusters.
void PartStore::recycle(uint64_t frame) {
    std::erase_if(retired_,[&](const Retired& r){
        if (frame<r.frame+FramesInFlight+1) return false;
        if (r.geometry) freeGeometry(r.geometry);
        else freeSlots_.give(r.first,r.count);
        return true;
    });
}

vk::DeviceSize PartStore::staged() const {
    vk::DeviceSize n=0;
    for (const auto* t : {vertices.get(),indices.get(),records.get(),instances.get(),levels.get(),visible.get(),geometries.get(),clusterTable.get(),materialTable.get()})
        if (t) n+=t->staged()+16;
    return n;
}

bool PartStore::flush(vk::CommandBuffer cmd, Buffer& staging, vk::DeviceSize& at, uint64_t frame) {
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
