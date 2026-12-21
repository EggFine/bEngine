#include "Renderer/Renderer.hpp"
#include "Renderer/LodSelection.hpp"
#include "RHI/Vulkan/Pipeline.hpp"
#include "RHI/Vulkan/Materials.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Compositor.hpp"
#include "RHI/Vulkan/RayScene.hpp"
#include "RHI/Vulkan/Occlusion.hpp"
#include "Renderer/Daylight.hpp"

#include <array>
#include <algorithm>
#include <limits>
#include <glm/gtc/matrix_access.hpp>
#include <stdexcept>
#include <chrono>
#include <unordered_map>

namespace be {
namespace {
// Only placed ranges opt into per-object visibility. Camera-facing tests use the
// unjittered Vulkan frustum. Keep a small guard band for wind and TAA samples.
struct Visibility {
    std::array<glm::vec4,6> planes;
    explicit Visibility(const glm::mat4& m) {
        auto r0=glm::row(m,0),r1=glm::row(m,1),r2=glm::row(m,2),r3=glm::row(m,3);
        planes={r3+r0,r3-r0,r3+r1,r3-r1,r2,r3-r2};
        for(auto& p:planes)p/=std::max(glm::length(glm::vec3(p)),1.e-9f);
    }
    bool visible(const DrawRange& part,glm::vec3 eye) const {
        auto d=part.center-eye;
        const float r=part.radius+.38f;
        if(glm::dot(d,d)>(part.drawDistance+r)*(part.drawDistance+r))return false;
        for(auto p:planes) if(glm::dot(p,glm::vec4(part.center,1)) < -r)return false;
        return true;
    }
};

using Stage = vk::PipelineStageFlagBits2;
using Mask = vk::AccessFlagBits2;
using Layout = vk::ImageLayout;
using Aspect = vk::ImageAspectFlagBits;

void transition(vk::CommandBuffer cmd, vk::Image image, Aspect aspect,
                Layout from, vk::PipelineStageFlags2 before, vk::AccessFlags2 writes, Layout to, vk::PipelineStageFlags2 after,
                vk::AccessFlags2 accesses) {
    vk::ImageMemoryBarrier2 barrier(before, writes, after, accesses, from, to,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, {aspect, 0, 1, 0, 1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(barrier));
}

struct Frame {
    vk::UniqueCommandPool pool;
    vk::CommandBuffer cmd;
    vk::UniqueSemaphore acquired;
    vk::UniqueFence complete;
    std::unique_ptr<vulkan::Buffer> readback;

    void wait(vk::Device device) const {
        if (device.waitForFences(*complete, true, UINT64_MAX) != vk::Result::eSuccess) {
            throw std::runtime_error("Frame fence wait failed");
        }
    }
};

void validate(const Mesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty() || mesh.parts.empty()) {
        throw std::invalid_argument("Mesh requires vertices, indices and draw ranges");
    }
    if (mesh.indices.size()+mesh.lodIndices.size()>std::numeric_limits<uint32_t>::max())
        throw std::invalid_argument("Index stream too large");
    for (const auto& part : mesh.parts) {
        if (!mesh.materials.empty() && part.material >= mesh.materials.size())
            throw std::invalid_argument("Material index outside mesh");
        if (!part.indexCount || part.indexCount % 3 || uint64_t(part.firstIndex) + part.indexCount > mesh.indices.size()) {
            throw std::invalid_argument("Invalid indexed triangle range");
        }
        for (const auto& lod : part.lods) {
            if (lod.indexCount%3 || uint64_t(lod.firstIndex)+lod.indexCount>mesh.lodIndices.size())
                throw std::invalid_argument("Invalid LOD range");
        }
    }
    for (uint32_t i : mesh.indices) {
        if (i >= mesh.vertices.size()) throw std::invalid_argument("Vertex index outside mesh");
    }
    for (uint32_t i : mesh.lodIndices)
        if (i>=mesh.vertices.size()) throw std::invalid_argument("LOD vertex outside mesh");
}

} // namespace

struct Renderer::Impl {
    Window& window;
    vulkan::Context ctx;
    std::filesystem::path shaders;
    std::unique_ptr<vulkan::Buffer> geometry;
    std::unique_ptr<vulkan::Atlas> atlas;
    std::unique_ptr<vulkan::RayScene> rays;
    std::unique_ptr<vulkan::Materials> materials;
    bool shadowReady{};
    float lastSunHour{};
    float lastShadowTime{};
    glm::vec4 lastSurface{};
    TemporalHistory history;
    vk::DeviceSize indexOffset;
    std::vector<DrawRange> ranges;
    std::vector<uint8_t> levels;
    uint32_t lodBase{};
    LodStats lodStats{};
    std::unique_ptr<vulkan::Swapchain> swap;
    std::unique_ptr<vulkan::Pipeline> pipeline;
    std::unique_ptr<vulkan::Compositor> compositor;
    std::unique_ptr<vulkan::Occlusion> occlusion;
    // Part slots: the scene mesh's parts, then room for streamed ones.
    uint32_t streamCapacity{};
    size_t baseParts{};
    uint32_t meshIndices{}, meshLodIndices{};
    std::vector<uint8_t> live;
    std::vector<uint32_t> freeSlots;
    struct Retired { uint64_t frame; uint32_t slot; };
    std::vector<Retired> retired;
    std::unordered_map<uint32_t,std::vector<uint32_t>> chunks;
    uint32_t nextChunk=1;
    uint64_t frameCount{};
    // CPU copies for the clusters of streamed parts: positions, and the base
    // and LOD index streams back to back, as in the GPU buffer.
    std::vector<glm::vec3> streamPositions;
    std::vector<uint32_t> streamIndices;
    // GPU culling writes the instance counts of indirect commands, so it needs
    // indirect first instance, a material scene and single-sample depth.
    void makeOcclusion(){
        occlusion.reset();
        if(!materials||!swap||!swap->valid()||ctx.samples!=vk::SampleCountFlagBits::e1||!ctx.indirectFirstInstance)return;
        std::array<vk::Buffer,vulkan::FramesInFlight> buffers{},owners{};
        for(uint32_t f=0;f<vulkan::FramesInFlight;++f){buffers[f]=indirect[f]->handle();owners[f]=clusterOf[f]->handle();}
        occlusion=std::make_unique<vulkan::Occlusion>(ctx,*swap,shaders,buffers,owners,materials->records->handle(),
                                                      clusterBuffer->handle(),ranges.size());
    }
    // Clusters of up to 128 consecutive triangles for every placed part and
    // LOD level, with bounding spheres in vertex space. Instances of one
    // template share them. The index order is unchanged, so blending order,
    // collision and ray queries see the same triangles.
    static constexpr uint32_t ClusterTriangles=128;
    struct Cluster { glm::vec4 sphere; uint32_t firstIndex, indexCount, pad0, pad1; };
    static_assert(sizeof(Cluster)==32);
    struct ClusterSpan { uint32_t first{}, count{}; };
    std::vector<std::array<ClusterSpan,4>> spans; // Per part: full detail, then each LOD.
    std::vector<Cluster> clusterTable;
    std::unordered_map<uint64_t,ClusterSpan> clusterRanges; // Index range to its clusters.
    std::unique_ptr<vulkan::Buffer> clusterBuffer;
    size_t clusterCapacity{};
    size_t clusterBudget{}; // Sum over parts of their largest span.
    // The clusters of one index range, built once. `vertexOf` maps an index
    // position to its vertex and `positionOf` a vertex to its position. An
    // empty span when the table is full: such parts are drawn whole.
    template<class Vertices,class Positions>
    ClusterSpan clusterRange(uint32_t first,uint32_t count,Vertices vertexOf,Positions positionOf){
        auto [it,fresh]=clusterRanges.try_emplace((uint64_t(first)<<32)|count);
        if(!fresh)return it->second;
        const size_t needed=(count+ClusterTriangles*3-1)/(ClusterTriangles*3);
        if(clusterBuffer&&clusterTable.size()+needed>clusterCapacity){clusterRanges.erase(it);return {};}
        it->second.first=uint32_t(clusterTable.size());
        for(uint32_t at=0;at<count;at+=ClusterTriangles*3){
            const uint32_t n=std::min(ClusterTriangles*3,count-at);
            glm::vec3 lo(std::numeric_limits<float>::max()),hi(-std::numeric_limits<float>::max());
            for(uint32_t k=0;k<n;++k){
                const glm::vec3 v=positionOf(vertexOf(first+at+k));
                lo=glm::min(lo,v);hi=glm::max(hi,v);
            }
            const glm::vec3 c=(lo+hi)*.5f;
            float r=0;
            for(uint32_t k=0;k<n;++k){
                const auto d=positionOf(vertexOf(first+at+k))-c;
                r=std::max(r,glm::dot(d,d));
            }
            clusterTable.push_back({glm::vec4(c,std::sqrt(r)),first+at,n,0,0});
        }
        it->second.count=uint32_t(clusterTable.size())-it->second.first;
        // A streamed range goes straight into slots no frame has read yet.
        if(clusterBuffer)clusterBuffer->write(clusterTable.data()+it->second.first,it->second.count*sizeof(Cluster),
                                              it->second.first*sizeof(Cluster));
        return it->second;
    }
    template<class Vertices,class Positions>
    uint32_t clusterPart(size_t slot,const DrawRange& p,Vertices vertexOf,Positions positionOf){
        spans[slot]={};
        if(p.drawDistance<=0)return 0;
        uint32_t largest=0;
        for(uint32_t level=0;level<4;++level){
            const uint32_t first=level?lodBase+p.lods[level-1].firstIndex:p.firstIndex;
            const uint32_t count=level?p.lods[level-1].indexCount:p.indexCount;
            if(!count)continue;
            spans[slot][level]=clusterRange(first,count,vertexOf,positionOf);
            largest=std::max(largest,spans[slot][level].count);
        }
        return largest;
    }
    static uint32_t largestSpan(const std::array<ClusterSpan,4>& s){
        return std::max({s[0].count,s[1].count,s[2].count,s[3].count});
    }
    void buildClusters(const Mesh& mesh){
        const auto start=std::chrono::steady_clock::now();
        spans.assign(ranges.size(),{});
        clusterTable.clear();
        clusterRanges.clear();
        clusterBuffer.reset();
        clusterBudget=0;
        const auto vertexOf=[&](uint32_t at){return at<lodBase?mesh.indices[at]:mesh.lodIndices[at-lodBase];};
        const auto positionOf=[&](uint32_t v){return mesh.vertices[v].position;};
        for(size_t i=0;i<baseParts;++i)clusterBudget+=clusterPart(i,mesh.parts[i],vertexOf,positionOf);
        // Streaming leaves room for the clusters of ranges only chunks use.
        clusterCapacity=streamCapacity?std::max<size_t>(clusterTable.size()*2,clusterTable.size()+65536):clusterTable.size();
        using Use=vk::BufferUsageFlagBits;
        if(streamCapacity){
            clusterBuffer=std::make_unique<vulkan::Buffer>(ctx,std::max<size_t>(clusterCapacity,1)*sizeof(Cluster),Use::eStorageBuffer,vulkan::Access::Stream);
            if(!clusterTable.empty())clusterBuffer->write(clusterTable.data(),clusterTable.size()*sizeof(Cluster));
        } else clusterBuffer=vulkan::uploadBuffer(ctx,clusterTable.data(),clusterTable.size()*sizeof(Cluster),Use::eStorageBuffer);
        ctx.log.info("Clusters: {} of up to {} triangles, {} shared ranges, {:.0f} ms",clusterTable.size(),ClusterTriangles,
                     clusterRanges.size(),std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
    }
    // A fresh scene: its own parts first, then empty slots for chunks.
    void adoptScene(const Mesh& mesh){
        baseParts=mesh.parts.size();
        meshIndices=uint32_t(mesh.indices.size());
        meshLodIndices=uint32_t(mesh.lodIndices.size());
        lodBase=meshIndices;
        ranges=mesh.parts;
        ranges.resize(baseParts+streamCapacity);
        live.assign(ranges.size(),0);
        std::fill_n(live.begin(),baseParts,uint8_t(1));
        levels.assign(ranges.size(),0);
        freeSlots.clear();
        for(size_t s=ranges.size();s>baseParts;--s)freeSlots.push_back(uint32_t(s-1));
        retired.clear();
        chunks.clear();
        sunPatches.clear();
        farPatches.clear();
        streamPositions.clear();streamIndices.clear();
        if(streamCapacity){
            streamPositions.reserve(mesh.vertices.size());
            for(const auto& v:mesh.vertices)streamPositions.push_back(v.position);
            streamIndices=mesh.indices;
            streamIndices.insert(streamIndices.end(),mesh.lodIndices.begin(),mesh.lodIndices.end());
        }
        buildClusters(mesh);
        reserveCommands(ranges.size());
    }
    // Chunk parts came or went. The near cache rebuilds only when they touch
    // its window; the distant map is patched where they are.
    void sceneChanged(std::span<const uint32_t> slots,bool added){
        bool near=false;
        glm::vec4 area(1e9f,1e9f,-1e9f,-1e9f),farArea=area;
        for(const auto s:slots){
            const auto& p=ranges[s];
            if(materials->nearRadius>0&&!near)
                for(const int k:{materials->nearActive,materials->nearBuilding})
                    if(k>=0&&insideNear(p,materials->nearSlots[size_t(k)].matrix)){near=true;break;}
            if(added){
                sunPatches.adds.push_back(s);
                if(materials->farBuilding)farPatches.adds.push_back(s);
            } else{
                const auto r=sunRect(p,materials->lightMatrix);
                area={glm::min(glm::vec2(area),glm::vec2(r)),glm::max(glm::vec2(area.z,area.w),glm::vec2(r.z,r.w))};
                if(materials->farBuilding){
                    const auto q=sunRect(p,materials->farNext.matrix);
                    farArea={glm::min(glm::vec2(farArea),glm::vec2(q)),glm::max(glm::vec2(farArea.z,farArea.w),glm::vec2(q.z,q.w))};
                }
            }
        }
        if(!added&&!slots.empty()){
            sunPatches.clears.push_back(area);
            if(materials->farBuilding)farPatches.clears.push_back(farArea);
        }
        if(near)materials->invalidateNear();
    }
    uint32_t addChunk(std::span<const DrawRange> parts){
        if(!materials||!streamCapacity)throw std::logic_error("Renderer has no room for streamed parts");
        if(parts.size()>freeSlots.size())throw std::length_error("Streamed parts exceed RendererOptions::streamedParts");
        for(const auto& p:parts){
            if(p.material>=materials->alpha.size())throw std::invalid_argument("Chunk material outside the scene");
            if(!p.indexCount||p.indexCount%3||uint64_t(p.firstIndex)+p.indexCount>meshIndices)
                throw std::invalid_argument("Chunk part outside the scene's triangles");
            for(const auto& l:p.lods)
                if(l.indexCount%3||uint64_t(l.firstIndex)+l.indexCount>meshLodIndices)throw std::invalid_argument("Chunk LOD outside the scene");
        }
        const auto vertexOf=[&](uint32_t at){return streamIndices[at];};
        const auto positionOf=[&](uint32_t v){return streamPositions[v];};
        std::vector<uint32_t> slots;
        slots.reserve(parts.size());
        for(const auto& p:parts){
            const auto slot=freeSlots.back();
            freeSlots.pop_back();
            ranges[slot]=p;
            levels[slot]=0;
            clusterBudget+=clusterPart(slot,p,vertexOf,positionOf);
            materials->writeRecord(slot,p);
            live[slot]=1;
            slots.push_back(slot);
        }
        sceneChanged(slots,true);
        const auto id=nextChunk++;
        chunks.emplace(id,std::move(slots));
        return id;
    }
    void removeChunk(uint32_t id){
        const auto it=chunks.find(id);
        if(it==chunks.end())throw std::invalid_argument("Unknown chunk");
        for(const auto slot:it->second){
            live[slot]=0;
            clusterBudget-=largestSpan(spans[slot]);
            retired.push_back({frameCount,slot});
        }
        sceneChanged(it->second,false);
        chunks.erase(it);
    }
    // Frames recorded before a removal may still read the slot's record.
    void recycle(){
        std::erase_if(retired,[&](const Retired& r){
            if(frameCount<r.frame+vulkan::FramesInFlight+1)return false;
            freeSlots.push_back(r.slot);
            return true;
        });
    }
    std::array<Frame, vulkan::FramesInFlight> frames;
    uint32_t current{};
    Extent lastSize{};
    bool rebuild{true};
    bool rayCapable{};
    bool shadowRays{},reflectionRays{};
    // Timestamps around each pass, one block of queries per frame in flight.
    static constexpr uint32_t Marks=FrameTimings::Passes+1;
    vk::UniqueQueryPool timers,statistics;
    // Passes with pipeline statistics, one query each per frame in flight.
    static constexpr uint32_t Counted=3;
    static constexpr std::array<FrameTimings::Pass,Counted> countedPass{FrameTimings::MovingShadow,FrameTimings::Mirrors,FrameTimings::Scene};
    void count(vk::CommandBuffer cmd,uint32_t k,bool begin){
        if(!statistics)return;
        if(begin)cmd.beginQuery(*statistics,current*Counted+k,{});
        else cmd.endQuery(*statistics,current*Counted+k);
    }
    float tick{};          // Milliseconds per timestamp unit.
    uint64_t validMask{};
    std::array<bool,vulkan::FramesInFlight> stamped{};
    std::array<float,vulkan::FramesInFlight> recorded{};
    std::array<uint32_t,vulkan::FramesInFlight> drawn{},issued{};
    uint32_t draws{},calls{},triangles{};
    std::array<std::array<uint32_t,Marks>,vulkan::FramesInFlight> drawMarks{},triangleMarks{};
    FrameTimings latest{};
    // Scene draws for the frame being recorded. Each run of commands that shares
    // a pipeline and push constants becomes one indirect call. The commands are
    // copied into this frame's buffer once recording ends.
    std::array<std::unique_ptr<vulkan::Buffer>,vulkan::FramesInFlight> indirect;
    size_t indirectCapacity{};
    uint32_t indirectLimit{};
    std::vector<vk::DrawIndexedIndirectCommand> commands;
    std::vector<uint32_t> commandClusters; // Parallel to commands: the cluster drawn, or ~0 for a whole part.
    std::array<std::unique_ptr<vulkan::Buffer>,vulkan::FramesInFlight> clusterOf;
    size_t open{};
    void reserveCommands(size_t parts){
        // Main pass, two shadow maps and two reflection layers draw each part
        // at most once. The main view's three ranges and both reflection
        // layers may draw it as clusters.
        indirectCapacity=parts*5+clusterBudget*5+64;
        // Streamed chunks bring clusters of their own; full passes fall back
        // to whole parts, then skip, rather than overflow.
        if(streamCapacity)indirectCapacity=std::max<size_t>(indirectCapacity,size_t(1)<<20);
        for(auto& b:indirect)b=std::make_unique<vulkan::Buffer>(ctx,indirectCapacity*sizeof(vk::DrawIndexedIndirectCommand),
            vk::BufferUsageFlagBits::eIndirectBuffer|vk::BufferUsageFlagBits::eStorageBuffer,vulkan::Access::Stream);
        for(auto& b:clusterOf)b=std::make_unique<vulkan::Buffer>(ctx,indirectCapacity*sizeof(uint32_t),
            vk::BufferUsageFlagBits::eStorageBuffer,vulkan::Access::Stream);
        commands.reserve(indirectCapacity);
        commandClusters.reserve(indirectCapacity);
    }
    bool overflowed{};
    size_t add(uint32_t count,uint32_t first,size_t part){
        if(commands.size()>=indirectCapacity){
            if(!overflowed)ctx.log.warn("Indirect command buffer full: skipping draws this frame");
            overflowed=true;
            return 0;
        }
        commands.push_back({count,1,first,0,uint32_t(part)});
        commandClusters.push_back(~0u);
        ++draws;triangles+=count/3;
        return 1;
    }
    // A part at one LOD level, as one command or, for culling, one per cluster.
    size_t addPart(size_t part,uint8_t level,bool clustered){
        const auto& p=ranges[part];
        const uint32_t count=level?p.lods[level-1].indexCount:p.indexCount;
        const uint32_t first=level?lodBase+p.lods[level-1].firstIndex:p.firstIndex;
        auto span=clustered&&part<spans.size()?spans[part][level]:ClusterSpan{};
        // Keep room for whole parts once clusters would crowd the buffer.
        if(commands.size()+span.count+65536>indirectCapacity)span={};
        if(span.count<2)return add(count,first,part);
        for(uint32_t k=0;k<span.count;++k){
            const auto& c=clusterTable[span.first+k];
            commands.push_back({c.indexCount,1,c.firstIndex,0,uint32_t(part)});
            commandClusters.push_back(span.first+k);
        }
        ++draws;triangles+=count/3;
        return span.count;
    }
    void issue(vk::CommandBuffer cmd,size_t first,size_t count){
        constexpr auto stride=uint32_t(sizeof(vk::DrawIndexedIndirectCommand));
        const auto buffer=indirect[current]->handle();
        for(size_t at=first,end=first+count;at<end;++calls){
            if(!ctx.indirectFirstInstance){
                const auto& c=commands[at++];
                cmd.drawIndexed(c.indexCount,1,c.firstIndex,0,c.firstInstance);
            } else {
                const auto n=ctx.multiDraw?uint32_t(std::min<size_t>(end-at,indirectLimit)):1u;
                cmd.drawIndexedIndirect(buffer,at*stride,n,stride);
                at+=n;
            }
        }
    }
    void flush(vk::CommandBuffer cmd){
        issue(cmd,open,commands.size()-open);
        open=commands.size();
    }
    void mark(vk::CommandBuffer cmd,uint32_t slot){
        drawMarks[current][slot]=draws;triangleMarks[current][slot]=triangles;
        if(timers)cmd.writeTimestamp2(Stage::eAllCommands,*timers,current*Marks+slot);
    }
    // Called once the frame's fence has signalled, so its queries are complete.
    void collect(){
        if(!stamped[current])return;
        latest.record=recorded[current];latest.draws=drawn[current];latest.calls=issued[current];
        for(size_t k=0;k<FrameTimings::Passes;++k){
            latest.passDraws[k]=drawMarks[current][k+1]-drawMarks[current][k];
            latest.passTriangles[k]=triangleMarks[current][k+1]-triangleMarks[current][k];
        }
        if(statistics){
            // Flag bit order: vertex invocations, clipped primitives, fragment invocations.
            std::array<std::array<uint64_t,3>,Counted> s{};
            if(ctx.device->getQueryPoolResults(*statistics,current*Counted,Counted,sizeof(s),s.data(),sizeof(s[0]),
                                               vk::QueryResultFlagBits::e64)==vk::Result::eSuccess)
                for(uint32_t k=0;k<Counted;++k)latest.work[countedPass[k]]={s[k][0],s[k][1],s[k][2]};
        }
        if(!timers)return;
        std::array<uint64_t,Marks> t{};
        if(ctx.device->getQueryPoolResults(*timers,current*Marks,Marks,sizeof(t),t.data(),sizeof(uint64_t),
                                           vk::QueryResultFlagBits::e64)!=vk::Result::eSuccess)return;
        const auto span=[&](size_t a,size_t b){return float(((t[b]-t[a])&validMask))*tick;};
        for(size_t k=0;k<FrameTimings::Passes;++k)latest.gpu[k]=span(k,k+1);
        latest.gpuTotal=span(0,FrameTimings::Passes);
        latest.timed=true;
    }

    Impl(Window& owner, spdlog::logger& log, ValidationLog& validation,
         const RendererOptions& options, const Mesh& mesh)
        : window(owner), ctx(owner, log, validation, options), shaders(options.shaderDirectory),
          geometry(vulkan::uploadMesh(ctx, mesh,ctx.rayQueries)), indexOffset(mesh.vertices.size() * sizeof(Vertex)),
          ranges(mesh.parts), levels(ranges.size()), lodBase(uint32_t(mesh.indices.size())) {
        if (!options.atlas.empty()) atlas = std::make_unique<vulkan::Atlas>(ctx, options.atlas);
        rayCapable = ctx.rayQueries;
        ctx.rayQueries = rayCapable && (options.rayShadows||options.rayReflections);
        shadowRays=options.rayShadows;reflectionRays=options.rayReflections;
        if (ctx.rayQueries && !mesh.materials.empty()) {
            try {
                rays = std::make_unique<vulkan::RayScene>(ctx,mesh,*geometry);
            } catch (const std::exception& error) {
                ctx.log.warn("Ray scene unavailable: {}. Using raster shadows.",error.what());
                ctx.rayQueries = false;
            }
        }
        streamCapacity=mesh.materials.empty()?0:options.streamedParts;
        if (!mesh.materials.empty()) materials = std::make_unique<vulkan::Materials>(
            ctx,mesh,rays?rays->handle():vk::AccelerationStructureKHR{},streamCapacity);
        const auto bits=ctx.gpu.getQueueFamilyProperties()[ctx.graphicsFamily].timestampValidBits;
        if(bits&&ctx.gpu.getProperties().limits.timestampComputeAndGraphics){
            timers=ctx.device->createQueryPoolUnique({{},vk::QueryType::eTimestamp,Marks*vulkan::FramesInFlight});
            tick=ctx.gpu.getProperties().limits.timestampPeriod*1e-6f;
            validMask=bits>=64?~0ull:(1ull<<bits)-1;
        }
        indirectLimit=std::max(1u,ctx.gpu.getProperties().limits.maxDrawIndirectCount);
        if(ctx.pipelineStatistics){
            using S=vk::QueryPipelineStatisticFlagBits;
            statistics=ctx.device->createQueryPoolUnique({{},vk::QueryType::ePipelineStatistics,Counted*vulkan::FramesInFlight,
                S::eVertexShaderInvocations|S::eClippingPrimitives|S::eFragmentShaderInvocations});
        }
        if(materials)adoptScene(mesh);
        else {baseParts=ranges.size();live.assign(ranges.size(),1);}
        for (auto& frame : frames) {
            frame.pool = ctx.device->createCommandPoolUnique({{}, ctx.graphicsFamily});
            frame.cmd = ctx.device->allocateCommandBuffers({*frame.pool, vk::CommandBufferLevel::ePrimary, 1}).front();
            frame.acquired = ctx.device->createSemaphoreUnique({});
            frame.complete = ctx.device->createFenceUnique({vk::FenceCreateFlagBits::eSignaled});
        }
    }

    bool reconfigure(const RendererOptions& options, const Mesh& mesh) {
        if(!ctx.presentation.compatible(options))return false;
        const bool needRays=options.rayShadows||options.rayReflections;
        if (needRays && !rayCapable) throw std::runtime_error("Ray queries unavailable");
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for graphics settings");
        ctx.presentation.release();
        pipeline.reset();
        if (ctx.rayQueries != needRays) {
            std::unique_ptr<vulkan::RayScene> next;
            if (needRays) next = std::make_unique<vulkan::RayScene>(ctx,mesh,*geometry);
            auto replacement = std::make_unique<vulkan::Materials>(
                ctx,mesh,next?next->handle():vk::AccelerationStructureKHR{},streamCapacity);
            for(size_t s=baseParts;s<ranges.size();++s)
                if(live[s])replacement->writeRecord(uint32_t(s),ranges[s]);
            occlusion.reset(); // It refers to the old scene's draw records.
            materials = std::move(replacement);
            rays = std::move(next);
            ctx.rayQueries = needRays;
            shadowReady = false;
        }
        shadowRays=options.rayShadows;reflectionRays=options.rayReflections;
        shadowReady=false;history.invalidate();
        ctx.presentation.updateOptions(options);
        ctx.configureDisplay(options);
        rebuild = true;
        prepare(window.pixelSize());
        return true;
    }

    auto makePipeline(const std::filesystem::path& directory) {
        return std::make_unique<vulkan::Pipeline>(ctx, swap->format, directory,
            atlas ? *atlas->layout : vk::DescriptorSetLayout{},
            materials ? *materials->layout : vk::DescriptorSetLayout{},
            materials ? *materials->skyLayout : vk::DescriptorSetLayout{});
    }

    void reloadShaders(std::filesystem::path directory) {
        if (!swap || !swap->valid()) throw std::runtime_error("No active swapchain for shader reload");
        const auto before=ctx.validation.errors.load();
        auto next=makePipeline(directory);
        std::unique_ptr<vulkan::Compositor> post;
        if (materials) post=std::make_unique<vulkan::Compositor>(ctx,*swap,directory);
        if (ctx.validation.errors.load()!=before) throw std::runtime_error("Shader interface validation failed");
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for shader swap");
        ctx.presentation.reload(directory);
        pipeline.swap(next);
        compositor.swap(post);
        shaders.swap(directory);
        makeOcclusion();
        shadowReady=false;
        history.invalidate();
    }

    void reloadScene(const Mesh& mesh) {
        validate(mesh);
        if (mesh.materials.empty() || !materials) throw std::invalid_argument("Reload expects a material scene");
        const auto before=ctx.validation.errors.load();
        auto vertices=vulkan::uploadMesh(ctx,mesh,rayCapable);
        std::unique_ptr<vulkan::RayScene> acceleration;
        if (ctx.rayQueries) acceleration=std::make_unique<vulkan::RayScene>(ctx,mesh,*vertices);
        auto surfaces=std::make_unique<vulkan::Materials>(
            ctx,mesh,acceleration?acceleration->handle():vk::AccelerationStructureKHR{},streamCapacity);
        if (ctx.validation.errors.load()!=before) throw std::runtime_error("Replacement scene failed GPU validation");
        // Layouts are structurally identical. The old BLAS outlives its descriptors.
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for scene swap");
        geometry.swap(vertices);
        materials.swap(surfaces);
        rays.swap(acceleration);
        adoptScene(mesh);
        makeOcclusion();
        lodStats={};
        indexOffset=mesh.vertices.size()*sizeof(Vertex);
        shadowReady=false;
        history.invalidate();
    }

    void reloadAtlas(const std::filesystem::path& image) {
        if (!atlas) throw std::runtime_error("No UI atlas to replace");
        auto replacement=std::make_unique<vulkan::Atlas>(ctx,image);
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for font swap");
        atlas.swap(replacement);
    }

    ~Impl() {
        // This must happen before any of the dependent resources are destroyed.
        if (ctx.presentation.wsi.idle(*ctx.device) != VK_SUCCESS) ++ctx.validation.errors;
        try{ctx.presentation.release();}
        catch(const std::exception& e){++ctx.validation.errors;ctx.log.error("Presentation shutdown: {}",e.what());}
    }

    bool prepare(Extent extent) {
        if (extent.width <= 0 || extent.height <= 0 || window.isMinimized()) return false;
        if (!rebuild && lastSize == extent) return true;
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for presentation");
        ctx.presentation.release();
        history.invalidate();
        compositor.reset();
        occlusion.reset();
        swap.reset();
        swap = std::make_unique<vulkan::Swapchain>(ctx,window,extent,bool(materials));
        if (!swap->valid()) {
            rebuild = true;
            return false;
        }
        if (!pipeline || pipeline->format != swap->format) {
            pipeline = makePipeline(shaders);
        }
        if (materials) compositor = std::make_unique<vulkan::Compositor>(ctx,*swap,shaders);
        makeOcclusion();
        lastSize = extent;
        rebuild = false;
        return true;
    }

    void beginShadow(vk::CommandBuffer cmd,vk::ImageView view,uint32_t dim,bool clear,const glm::mat4& light,const SceneView& scene){
        vk::RenderingAttachmentInfo depth;
        depth.imageView = view;
        depth.imageLayout = Layout::eDepthStencilAttachmentOptimal;
        depth.loadOp = clear ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad;
        depth.storeOp = vk::AttachmentStoreOp::eStore;
        depth.clearValue.depthStencil = vk::ClearDepthStencilValue(1.0f,0);
        vk::RenderingInfo pass;
        pass.renderArea = vk::Rect2D({0,0},{dim,dim});
        pass.layerCount = 1;
        pass.pDepthAttachment = &depth;
        cmd.beginRendering(pass);
        cmd.setViewport(0,vk::Viewport(0,0,float(dim),float(dim),0,1));
        cmd.setScissor(0,pass.renderArea);
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->shadow);
        const vulkan::Push push{light,scene.surfaceParams,glm::vec4(scene.eye,scene.seconds),{}};
        cmd.pushConstants(*pipeline->layout,vulkan::ShaderStages,0,sizeof(push),&push);
    }
    bool caster(const DrawRange& part,const SceneView& view) const {
        if(part.skipShadow || (part.variant && !(part.variant&view.variant)))return false;
        return !materials->unlit[part.material] && materials->alpha[part.material]!=AlphaMode::Blend;
    }

    bool sunCaster(size_t i,const SceneView& view,bool moving) const {
        const auto& part=ranges[i];
        if(!caster(part,view))return false;
        const bool near=materials->nearRadius>0;
        // With a near cascade the distant map keeps animated casters, frozen.
        if(!near&&materials->animated[part.material]!=moving)return false;
        return moving||!(rays&&shadowRays&&!near&&materials->alpha[part.material]==AlphaMode::Opaque);
    }
    void addSun(size_t i){
        const auto& part=ranges[i];
        // The district covers hundreds of metres in one shadow atlas.
        // Sub-texel foliage details need not be rasterized at LOD0.
        if(part.drawDistance>0 && part.lods[0].indexCount && part.lods[0].error<.035f)
            add(part.lods[0].indexCount,lodBase+part.lods[0].firstIndex,i);
        else add(part.indexCount,part.firstIndex,i);
    }
    // Chunk changes since the distant map was drawn whole: parts to add, and
    // light-space rectangles (NDC min and max) to clear and draw again where
    // parts left. Patching costs what changed, not the whole scene. A map being
    // rebuilt over several frames keeps lists of its own, in its own frame.
    struct Patches {
        std::vector<uint32_t> adds;
        std::vector<glm::vec4> clears;
        bool empty() const { return adds.empty()&&clears.empty(); }
        void clear() { adds.clear(); clears.clear(); }
    };
    Patches sunPatches, farPatches;
    glm::vec4 sunRect(const DrawRange& p,const glm::mat4& matrix) const {
        const glm::vec2 c=matrix*glm::vec4(p.center,1);
        const float r=(p.radius+.42f)/materials->shadowRadius;
        return {c-r,c+r};
    }
    // Inside a shadow pass drawn with `matrix`.
    void drawPatches(vk::CommandBuffer cmd,const SceneView& view,const Patches& patches,const glm::mat4& matrix){
        constexpr auto dim=vulkan::Materials::shadowSize;
        std::vector<vk::ClearRect> areas;
        for(const auto& r:patches.clears){
            const auto lo=glm::clamp((glm::vec2(r.x,r.y)*.5f+.5f)*float(dim),glm::vec2(0),glm::vec2(float(dim)));
            const auto hi=glm::clamp((glm::vec2(r.z,r.w)*.5f+.5f)*float(dim),glm::vec2(0),glm::vec2(float(dim)));
            const vk::Rect2D area({int32_t(lo.x),int32_t(lo.y)},{uint32_t(std::ceil(hi.x))-uint32_t(lo.x),uint32_t(std::ceil(hi.y))-uint32_t(lo.y)});
            if(area.extent.width&&area.extent.height)areas.emplace_back(area,0,1);
        }
        if(!areas.empty()){
            const vk::ClearAttachment clear(vk::ImageAspectFlagBits::eDepth,0,vk::ClearDepthStencilValue(1.f,0));
            cmd.clearAttachments(clear,areas);
        }
        // Every caster over a cleared rectangle goes back in, once. Where its
        // depth was not cleared it writes the same values again.
        if(!patches.clears.empty())
            for(size_t i=0;i<ranges.size();++i){
                if(!live[i]||!sunCaster(i,view,false))continue;
                const auto q=sunRect(ranges[i],matrix);
                if(std::ranges::any_of(patches.clears,[&](const glm::vec4& r){return q.x<=r.z&&q.z>=r.x&&q.y<=r.w&&q.w>=r.y;}))addSun(i);
            }
        for(const auto s:patches.adds)
            if(live[s]&&sunCaster(s,view,false))addSun(s);
        flush(cmd);
    }
    void patchSun(vk::CommandBuffer cmd,const SceneView& view){
        const auto& map=*materials->shadow;
        constexpr auto dim=vulkan::Materials::shadowSize;
        transition(cmd,map.image(),Aspect::eDepth,Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eNone,
                   Layout::eDepthStencilAttachmentOptimal,Stage::eEarlyFragmentTests|Stage::eLateFragmentTests,
                   Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite);
        beginShadow(cmd,map.view(),dim,false,materials->lightMatrix,view);
        drawPatches(cmd,view,sunPatches,materials->lightMatrix);
        cmd.endRendering();
        transition(cmd,map.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eShaderSampledRead);
        sunPatches.clear();
    }
    // The camera-centred distant map: this frame's share of a rebuild into
    // farTarget, then on its last step the patches since it began and a copy
    // into the sampled map. Otherwise the sampled map is patched in place.
    std::vector<std::pair<size_t,uint32_t>> farList;
    std::array<size_t,vulkan::Materials::FarSteps+1> farBounds{};
    void recordFar(vk::CommandBuffer cmd,const SceneView& view){
        auto& m=*materials;
        constexpr auto dim=vulkan::Materials::shadowSize;
        constexpr auto Steps=vulkan::Materials::FarSteps;
        constexpr auto Tests=Stage::eEarlyFragmentTests|Stage::eLateFragmentTests;
        constexpr auto DepthAccess=Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite;
        const bool finishing=m.farFinishing();
        if(m.farChunks){
            const auto& target=m.farNext;
            const auto& image=*m.farTarget;
            const bool fresh=m.farStep==0;
            if(fresh){
                farList.clear();
                farPatches.clear();
                size_t total=0;
                const float reach=1.f/m.farRadius;
                for(size_t i=0;i<ranges.size();++i){
                    if(!live[i]||!sunCaster(i,view,false))continue;
                    const auto& p=ranges[i];
                    if(p.drawDistance>0){
                        const glm::vec2 c=target.matrix*glm::vec4(p.center,1);
                        const float limit=1.f+(p.radius+.42f)*reach;
                        if(std::abs(c.x)>limit||std::abs(c.y)>limit)continue;
                    }
                    farList.emplace_back(i,p.indexCount/3);
                    total+=p.indexCount/3;
                }
                size_t j=0,sum=0;
                for(uint32_t k=1;k<Steps;++k){
                    while(j<farList.size()&&sum<total*k/Steps)sum+=farList[j++].second;
                    farBounds[k]=j;
                }
                farBounds[0]=0;
                farBounds[Steps]=farList.size();
            }
            transition(cmd,image.image(),Aspect::eDepth,fresh?Layout::eUndefined:Layout::eDepthStencilAttachmentOptimal,
                       fresh?vk::PipelineStageFlags2(Stage::eNone):vk::PipelineStageFlags2(Tests),fresh?Mask::eNone:Mask::eDepthStencilAttachmentWrite,
                       Layout::eDepthStencilAttachmentOptimal,Tests,DepthAccess);
            beginShadow(cmd,image.view(),dim,fresh,target.matrix,view);
            for(size_t j=farBounds[m.farStep];j<farBounds[std::min(Steps,m.farStep+m.farChunks)];++j)
                if(live[farList[j].first])addSun(farList[j].first);
            flush(cmd);
            if(finishing)drawPatches(cmd,view,farPatches,target.matrix);
            cmd.endRendering();
            if(finishing){
                transition(cmd,image.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Tests,Mask::eDepthStencilAttachmentWrite,
                           Layout::eTransferSrcOptimal,Stage::eCopy,Mask::eTransferRead);
                const auto& map=*m.shadow;
                transition(cmd,map.image(),Aspect::eDepth,shadowReady?Layout::eDepthStencilReadOnlyOptimal:Layout::eUndefined,
                           Stage::eFragmentShader,Mask::eNone,Layout::eTransferDstOptimal,Stage::eCopy,Mask::eTransferWrite);
                const vk::ImageSubresourceLayers layer(vk::ImageAspectFlagBits::eDepth,0,0,1);
                cmd.copyImage(image.image(),Layout::eTransferSrcOptimal,map.image(),Layout::eTransferDstOptimal,
                              vk::ImageCopy(layer,{},layer,{},{dim,dim,1}));
                transition(cmd,map.image(),Aspect::eDepth,Layout::eTransferDstOptimal,Stage::eCopy,Mask::eTransferWrite,
                           Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eShaderSampledRead);
                // The old map's patches died with it.
                sunPatches.clear();
                farPatches.clear();
            }
        }
        if(!finishing&&!sunPatches.empty()&&m.farReady)patchSun(cmd,view);
        m.farRecorded();
    }

    // The distant map covers the whole scene. Without a near cascade, casters
    // that move get a map of their own with the same bounds, so updating them
    // leaves the static geometry and the ray acceleration structure untouched.
    void recordSun(vk::CommandBuffer cmd,const SceneView& view,bool moving) {
        const auto& map = moving ? *materials->movingShadow : *materials->shadow;
        const auto dim = moving ? materials->dynamicSize : vulkan::Materials::shadowSize;
        transition(cmd,map.image(),Aspect::eDepth,shadowReady ? Layout::eDepthStencilReadOnlyOptimal : Layout::eUndefined,
                   shadowReady ? Stage::eFragmentShader : Stage::eNone,shadowReady ? Mask::eShaderSampledRead : Mask::eNone,
                   Layout::eDepthStencilAttachmentOptimal,Stage::eEarlyFragmentTests|Stage::eLateFragmentTests,
                   Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite);
        beginShadow(cmd,map.view(),dim,true,materials->lightMatrix,view);
        for (size_t i=0;i<ranges.size();++i)
            if(live[i]&&sunCaster(i,view,moving))addSun(i);
        flush(cmd);
        cmd.endRendering();
        transition(cmd,map.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,
                   Stage::eFragmentShader,Mask::eShaderSampledRead);
    }

    // Static casters of the near slot being rebuilt, with chunk boundaries of
    // about equal triangle counts. Chosen when the rebuild starts.
    std::vector<std::pair<size_t,uint32_t>> nearList;
    std::array<size_t,vulkan::Materials::NearSteps+1> nearBounds{};
    // Only light-space X/Y is tested: geometry outside the camera's view can
    // still cast onto a visible receiver from far up the light ray.
    bool insideNear(const DrawRange& part,const glm::mat4& light) const {
        if(part.drawDistance<=0)return true;
        const glm::vec2 pos=light*glm::vec4(part.center,1);
        const float limit=1.f+(part.radius+.42f)/materials->nearCover;
        return std::abs(pos.x)<=limit&&std::abs(pos.y)<=limit;
    }
    // The reflected camera of capture layer i, with a guard band for ripples.
    static glm::mat4 reflection(const SceneView& view,uint32_t i){
        const float y=view.reflectionPlanes[i];
        glm::mat4 flip(1.f);flip[1][1]=-1;flip[3][1]=2*y;
        glm::mat4 guard(1.f);guard[0][0]=guard[1][1]=.88f;
        return guard*view.viewProjection*flip;
    }
    // Moving casters whose shadow can reach a receiver some view of the frame
    // sees. Each frustum is swept back towards the sun: a plane the light
    // crosses on its way out bounds the casters, a plane it crosses on its way
    // in does not. Ray-traced reflections can see anywhere, so they keep all.
    std::vector<Visibility> receivers;
    void gatherReceivers(const SceneView& view){
        receivers.clear();
        receivers.emplace_back(view.viewProjection);
        if(!pipeline->mirror)return;
        const uint32_t layers=view.reflectionPlanes.x==view.reflectionPlanes.y?1u:2u;
        for(uint32_t i=0;i<layers;++i)receivers.emplace_back(reflection(view,i));
    }
    bool shadowReaches(const DrawRange& part,glm::vec3 travel) const {
        for(const auto& f:receivers){
            const bool blocked=std::ranges::any_of(f.planes,[&](const glm::vec4& p){
                return glm::dot(glm::vec3(p),travel)<0&&glm::dot(p,glm::vec4(part.center,1))<-(part.radius+.42f);
            });
            if(!blocked)return true;
        }
        return false;
    }
    // The near cascade: this frame's share of a static rebuild, a copy of the
    // ready slot into the moving map, then the casters that move.
    void recordNear(vk::CommandBuffer cmd,const SceneView& view) {
        auto& m=*materials;
        const auto dim=m.dynamicSize;
        constexpr auto Steps=vulkan::Materials::NearSteps;
        constexpr auto Tests=Stage::eEarlyFragmentTests|Stage::eLateFragmentTests;
        constexpr auto DepthAccess=Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite;
        if(m.nearChunks){
            const auto slot=size_t(m.nearBuilding);
            const auto& target=m.nearSlots[slot];
            const auto& image=*m.nearStatic[slot];
            if(m.nearStep==0){
                nearList.clear();
                size_t total=0;
                for(size_t i=0;i<ranges.size();++i){
                    if(!live[i])continue;
                    const auto& part=ranges[i];
                    if(m.animated[part.material]||!caster(part,view)||!insideNear(part,target.matrix))continue;
                    nearList.emplace_back(i,part.indexCount/3);
                    total+=part.indexCount/3;
                }
                size_t j=0,sum=0;
                nearBounds[0]=0;
                for(uint32_t k=1;k<Steps;++k){
                    while(j<nearList.size()&&sum<total*k/Steps)sum+=nearList[j++].second;
                    nearBounds[k]=j;
                }
                nearBounds[Steps]=nearList.size();
            }
            const bool fresh=m.nearStep==0;
            transition(cmd,image.image(),Aspect::eDepth,fresh?Layout::eUndefined:Layout::eTransferSrcOptimal,Stage::eCopy,Mask::eNone,
                       Layout::eDepthStencilAttachmentOptimal,Tests,DepthAccess);
            beginShadow(cmd,image.view(),dim,fresh,target.matrix,view);
            for(size_t j=nearBounds[m.nearStep];j<nearBounds[m.nearStep+m.nearChunks];++j){
                const auto& part=ranges[nearList[j].first];
                add(part.indexCount,part.firstIndex,nearList[j].first);
            }
            flush(cmd);
            cmd.endRendering();
            transition(cmd,image.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Tests,Mask::eDepthStencilAttachmentWrite,
                       Layout::eTransferSrcOptimal,Stage::eCopy,Mask::eTransferRead);
        }
        const auto& moving=*m.movingShadow;
        transition(cmd,moving.image(),Aspect::eDepth,shadowReady?Layout::eDepthStencilReadOnlyOptimal:Layout::eUndefined,
                   Stage::eFragmentShader,Mask::eNone,Layout::eTransferDstOptimal,Stage::eCopy,Mask::eTransferWrite);
        const vk::ImageSubresourceLayers layer(vk::ImageAspectFlagBits::eDepth,0,0,1);
        cmd.copyImage(m.nearStatic[size_t(m.nearSource)]->image(),Layout::eTransferSrcOptimal,moving.image(),Layout::eTransferDstOptimal,
                      vk::ImageCopy(layer,{},layer,{},{dim,dim,1}));
        transition(cmd,moving.image(),Aspect::eDepth,Layout::eTransferDstOptimal,Stage::eCopy,Mask::eTransferWrite,
                   Layout::eDepthStencilAttachmentOptimal,Tests,DepthAccess);
        beginShadow(cmd,moving.view(),dim,false,m.closeMatrix,view);
        // Only this layer depends on the camera: the cached static casters do not.
        const bool reach=view.occlusionCulling&&!(rays&&reflectionRays);
        if(reach)gatherReceivers(view);
        const glm::vec3 travel=-daylight(m.nearSlots[size_t(m.nearSource)].hour).direction;
        for(size_t i=0;i<ranges.size();++i){
            if(!live[i])continue;
            const auto& part=ranges[i];
            if(!m.animated[part.material]||!caster(part,view)||!insideNear(part,m.closeMatrix))continue;
            if(reach&&part.drawDistance>0&&!shadowReaches(part,travel))continue;
            add(part.indexCount,part.firstIndex,i);
        }
        flush(cmd);
        cmd.endRendering();
        transition(cmd,moving.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eShaderSampledRead);
        m.nearRecorded();
    }

    struct MirrorDraw { float distance; size_t part; uint8_t level; };
    std::vector<MirrorDraw> mirrorDraws;
    // The two captures share a single atlas. Neither pass touches the HUD, motion
    // targets, or the temporal history of the player's camera.
    void recordMirrors(vk::CommandBuffer cmd,const SceneView& view){
        constexpr auto width=vulkan::Materials::mirrorWidth,height=vulkan::Materials::mirrorHeight;
        const auto& target=*materials->mirrorColor;
        const auto& z=*materials->mirrorDepth;
        const uint32_t layers=view.reflectionPlanes.x==view.reflectionPlanes.y?1u:2u;
        // Both layers' commands come first, so their clusters can be culled
        // against each reflected frustum before the capture begins.
        struct Layer { vulkan::Push push; size_t first, count; };
        std::array<Layer,2> plan{};
        const bool clustered=occlusion!=nullptr;
        for(uint32_t i=0;i<layers;++i){
            const float y=view.reflectionPlanes[i];
            auto eye=view.eye;eye.y=2*y-eye.y;
            const auto vp=reflection(view,i);
            const Visibility visible(vp);
            plan[i].push={vp,view.surfaceParams,{eye,view.seconds},{y,float(i),0,0}};
            // Reflections are rippled and filtered, so they take twice the pixel
            // error of the main view, and never finer than the second LOD.
            auto reflected=view;
            reflected.viewProjection=vp;
            reflected.lodPixelError*=2;
            reflected.cameraCut=true;
            mirrorDraws.clear();
            for(size_t k=0;k<ranges.size();++k){
                if(!live[k])continue;
                const auto& p=ranges[k];
                if(p.variant && !(p.variant&view.variant))continue;
                if(!materials->reflectable[p.material]||p.center.y+p.radius<y-.05f)continue;
                if(p.drawDistance>0){
                    if(!visible.visible(p,eye))continue;
                    const float limit=std::min(95.f,p.radius*190.f)+p.radius;
                    const auto d=p.center-eye;
                    if(glm::dot(d,d)>limit*limit)continue;
                }
                const auto level=std::max<uint8_t>(chooseLod(p,reflected,int(height),0),p.lods[1].indexCount?2:p.lods[0].indexCount?1:0);
                const auto d=p.center-eye;
                mirrorDraws.push_back({glm::dot(d,d),k,level});
            }
            // Nearest first, so depth testing rejects hidden pixels early.
            std::ranges::sort(mirrorDraws,{},&MirrorDraw::distance);
            plan[i].first=commands.size();
            for(const auto& m:mirrorDraws)addPart(m.part,m.level,clustered);
            plan[i].count=commands.size()-plan[i].first;
        }
        open=commands.size();
        if(clustered)
            for(uint32_t i=0;i<layers;++i)
                occlusion->cull(cmd,current,uint32_t(plan[i].first),uint32_t(plan[i].count),vulkan::Occlusion::Frustum,plan[i].push.viewProjection);
        transition(cmd,target.image(),Aspect::eColor,Layout::eUndefined,Stage::eAllGraphics,
                   Mask::eShaderSampledRead|Mask::eColorAttachmentWrite,Layout::eColorAttachmentOptimal,
                   Stage::eColorAttachmentOutput,Mask::eColorAttachmentWrite);
        transition(cmd,z.image(),Aspect::eDepth,Layout::eUndefined,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite|Mask::eShaderSampledRead,Layout::eDepthStencilAttachmentOptimal,
                   Stage::eEarlyFragmentTests|Stage::eLateFragmentTests,
                   Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite);
        vk::RenderingAttachmentInfo color,depth;
        color.imageView=*materials->mirrorAttachment;color.imageLayout=Layout::eColorAttachmentOptimal;
        color.loadOp=vk::AttachmentLoadOp::eClear;color.storeOp=vk::AttachmentStoreOp::eStore;
        color.clearValue.color=vk::ClearColorValue(std::array{0.f,0.f,0.f,0.f});
        depth.imageView=z.view();depth.imageLayout=Layout::eDepthStencilAttachmentOptimal;
        depth.loadOp=vk::AttachmentLoadOp::eClear;depth.storeOp=vk::AttachmentStoreOp::eStore;
        depth.clearValue.depthStencil=vk::ClearDepthStencilValue(ctx.reverseDepth?0.f:1.f,0);
        vk::RenderingInfo pass;
        pass.renderArea=vk::Rect2D({0,0},{width,height*layers});
        pass.layerCount=1;pass.setColorAttachments(color);pass.setPDepthAttachment(&depth);
        cmd.beginRendering(pass);
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->mirror);
        for(uint32_t i=0;i<layers;++i){
            cmd.setViewport(0,vk::Viewport(0,float(height*i),float(width),float(height),0,1));
            cmd.setScissor(0,vk::Rect2D({0,int(height*i)},{width,height}));
            cmd.pushConstants(*pipeline->layout,vulkan::ShaderStages,0,sizeof(plan[i].push),&plan[i].push);
            issue(cmd,plan[i].first,plan[i].count);
        }
        cmd.endRendering();
        transition(cmd,z.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eShaderSampledRead);
        materials->filterMirrors(cmd,layers);
    }

    void record(Frame& frame, const vulkan::Swapchain::Image& image, const SceneView& view) {
        const auto cmd = frame.cmd;
        const auto& target = swap->targets[current];
        const auto size = swap->renderSize;
        const float w = static_cast<float>(size.width);
        const float h = static_cast<float>(size.height);
        cmd.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
        if(timers)cmd.resetQueryPool(*timers,current*Marks,Marks);
        if(statistics)cmd.resetQueryPool(*statistics,current*Counted,Counted);
        commands.clear();commandClusters.clear();open=0;
        mark(cmd,0);
        const vk::DeviceSize offset = 0;
        const auto buffer = geometry->handle();
        cmd.bindVertexBuffers(0, buffer, offset);
        cmd.bindIndexBuffer(buffer, indexOffset, vk::IndexType::eUint32);
        const auto temporal = history.begin(view,{int(size.width),int(size.height)},
            {int(swap->size.width),int(swap->size.height)},ctx.presentation.active());
        if (materials) {
            if(!shadowReady)materials->resetFar();
            materials->update(current,view,temporal,shadowRays,reflectionRays);
            const std::array sets{materials->scene,materials->skySets[current]};
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*pipeline->layout,1,sets,{});
            const bool relight=!shadowReady || lastSunHour != materials->farHour;
            materials->atmosphere.record(cmd,view,*pipeline->atmosphere,relight);
            mark(cmd,1);
            if (materials->farRadius>0) recordFar(cmd,view);
            else if (relight) {
                recordSun(cmd,view,false);
                sunPatches.clear();
            } else if (!sunPatches.empty()) patchSun(cmd,view);
            mark(cmd,2);
            count(cmd,0,true);
            if (materials->nearRadius>0) recordNear(cmd,view);
            else if (materials->movingShadow && (relight || view.cameraCut || lastShadowTime!=view.seconds || lastSurface!=view.surfaceParams)) {
                recordSun(cmd,view,true);
                lastShadowTime=view.seconds;
                lastSurface=view.surfaceParams;
            }
            count(cmd,0,false);
            mark(cmd,3);
            shadowReady=true;
            lastSunHour=materials->farHour;
            count(cmd,1,true);
            if(pipeline->mirror)recordMirrors(cmd,view);
            count(cmd,1,false);
            mark(cmd,4);
        } else for(uint32_t k=1;k<=4;++k)mark(cmd,k);

        // The frame fence protects this frame's depth/MSAA attachments. Discard old pixels.
        const auto toColor = [cmd](vk::Image dst) {
            transition(cmd, dst, Aspect::eColor, Layout::eUndefined, Stage::eColorAttachmentOutput, Mask::eNone,
                       Layout::eColorAttachmentOptimal, Stage::eColorAttachmentOutput, Mask::eColorAttachmentWrite);
        };
        if (image.handle) toColor(image.handle);
        if (target.hdr) toColor(target.hdr->image());
        if (pipeline->writesMotion) toColor(target.motion->image());
        if (target.color) toColor(target.color->image());
        transition(cmd, target.depth->image(), Aspect::eDepth, Layout::eUndefined, Stage::eNone, Mask::eNone,
                   Layout::eDepthStencilAttachmentOptimal, Stage::eEarlyFragmentTests | Stage::eLateFragmentTests,
                   Mask::eDepthStencilAttachmentRead | Mask::eDepthStencilAttachmentWrite);
        vk::RenderingAttachmentInfo color;
        const auto destination = target.hdr ? target.hdr->view() : *image.view;
        color.imageView = target.color ? target.color->view() : destination;
        color.imageLayout = Layout::eColorAttachmentOptimal;
        color.loadOp = vk::AttachmentLoadOp::eClear;
        color.storeOp = target.color ? vk::AttachmentStoreOp::eDontCare : vk::AttachmentStoreOp::eStore;
        color.clearValue.color = vk::ClearColorValue(std::array{0.012f, 0.018f, 0.027f, 1.0f});
        if (target.color) {
            color.resolveMode = vk::ResolveModeFlagBits::eAverage;
            color.resolveImageView = destination;
            color.resolveImageLayout = Layout::eColorAttachmentOptimal;
        }
        vk::RenderingAttachmentInfo depth;
        depth.imageView = target.depth->view();
        depth.imageLayout = Layout::eDepthStencilAttachmentOptimal;
        depth.loadOp = vk::AttachmentLoadOp::eClear;
        depth.storeOp = target.hdr && !target.resolvedDepth ? vk::AttachmentStoreOp::eStore :
                                                              vk::AttachmentStoreOp::eDontCare;
        if (target.resolvedDepth) {
            transition(cmd,target.resolvedDepth->image(),Aspect::eDepth,Layout::eUndefined,
                Stage::eNone,Mask::eNone,Layout::eDepthStencilAttachmentOptimal,
                Stage::eAllGraphics,Mask::eDepthStencilAttachmentWrite|Mask::eColorAttachmentWrite);
            depth.resolveMode = vk::ResolveModeFlagBits::eSampleZero;
            depth.resolveImageView = target.resolvedDepth->view();
            depth.resolveImageLayout = Layout::eDepthStencilAttachmentOptimal;
        }
        depth.clearValue.depthStencil = vk::ClearDepthStencilValue(ctx.reverseDepth?0.f:1.f,0);
        vk::RenderingInfo rendering;
        rendering.renderArea = vk::Rect2D({0, 0}, size);
        rendering.layerCount = 1;
        std::array attachments{color,color};
        if (pipeline->writesMotion) {
            attachments[1].imageView=target.motion->view();
            attachments[1].clearValue.color=vk::ClearColorValue(std::array{0.f,0.f,0.f,0.f});
            rendering.setColorAttachments(attachments);
        } else rendering.setColorAttachments(color);
        rendering.setPDepthAttachment(&depth);
        const bool srgb = swap->format == vk::Format::eB8G8R8A8Srgb || swap->format == vk::Format::eR8G8B8A8Srgb;
        vulkan::Push push{temporal.jitteredViewProjection, {}, glm::vec4(view.eye, view.seconds),
                          {w, h, srgb ? 0.0f : 1.0f, 0.0f}};
        push.rotation = view.surfaceParams;
        // Material scenes read placement from draw records, so one set of push
        // constants serves every part. screen.zw: SDR encode, wireframe tint.
        push.screen.w = view.wireframe && pipeline->lines ? 1.0f : 0.0f;
        lodStats={};
        const Visibility frustum(view.viewProjection);
        struct Draw { size_t part; uint32_t count, first; float distance; uint8_t level; };
        // One LOD decision per part and frame: its hysteresis lives in levels.
        // Use output height even with DLSS. The static shadow map and BLAS
        // keep LOD0 so camera movement never invalidates their geometry.
        const auto choose = [&](size_t i) {
            const auto& part = ranges[i];
            const auto level=chooseLod(part,view,int(swap->size.height),levels[i]);
            levels[i]=level;
            const auto count=level ? part.lods[level-1].indexCount : part.indexCount;
            ++lodStats.draws[level];
            lodStats.sourceTriangles+=part.indexCount/3;
            lodStats.submittedTriangles+=count/3;
            const auto d = part.center - view.eye;
            return Draw{i,count,level ? lodBase+part.lods[level-1].firstIndex : part.firstIndex,glm::dot(d,d),level};
        };
        const auto pick = [&](const Draw& d, AlphaMode mode) {
            const bool wire = view.wireframe && pipeline->lines && !ranges[d.part].solidOnly;
            return wire ? *pipeline->lines : mode==AlphaMode::Blend ? *pipeline->transparent :
                mode==AlphaMode::Coverage ? *pipeline->coverage : *pipeline->solid;
        };
        // Opaque depth goes first for every surface whose discards the project's
        // depth shader reproduces, so the main shader runs about once per visible
        // pixel. The prepass is sorted nearest first; the main pass keeps scene
        // order. Coverage cutouts stay out: measured, a second run of their wind
        // vertex shaders costs more than the blended pixels it would save.
        const bool prepass = materials && !(view.wireframe && pipeline->lines);
        std::vector<Draw> opaque,early,coverage,transparent;
        for (size_t i=0;i<ranges.size();++i) {
            if(!live[i])continue;
            if(ranges[i].variant && !(ranges[i].variant&view.variant))continue;
            if(ranges[i].drawDistance>0 && !frustum.visible(ranges[i],view.eye))continue;
            const auto mode=materials?materials->alpha[ranges[i].material]:AlphaMode::Opaque;
            const auto d=choose(i);
            if (mode==AlphaMode::Blend) transparent.push_back(d);
            else if (mode==AlphaMode::Coverage) coverage.push_back(d);
            else {
                opaque.push_back(d);
                if (prepass && materials->prepass[ranges[i].material]) early.push_back(d);
            }
        }
        const auto farthest=[](const Draw& a,const Draw& b){return a.distance>b.distance||(a.distance==b.distance&&a.part>b.part);};
        std::ranges::sort(coverage,farthest);
        std::ranges::sort(transparent,farthest);
        std::ranges::sort(early,[](const Draw& a,const Draw& b){return a.distance<b.distance;});
        // Material scenes write every command first: the prepass, its second
        // phase when culling, then the main pass in runs that share a pipeline.
        const bool occlude = prepass && occlusion && view.occlusionCulling;
        struct Run { vk::Pipeline pipeline; size_t first, count; };
        std::vector<Run> runs;
        const size_t firstPhase=commands.size();
        if (prepass) for (const auto& d : early) addPart(d.part,d.level,occlude);
        const size_t secondPhase=commands.size();
        if (occlude) for (const auto& d : early) addPart(d.part,d.level,true);
        const size_t shading=commands.size();
        if (materials) {
            const auto queue = [&](const Draw& d, AlphaMode mode) {
                const auto next = pick(d,mode);
                if (runs.empty() || runs.back().pipeline!=next) runs.push_back({next,commands.size(),0});
                runs.back().count+=addPart(d.part,d.level,occlude);
            };
            for (const auto& d : opaque) queue(d,AlphaMode::Opaque);
            for (const auto& d : coverage) queue(d,AlphaMode::Coverage);
            for (const auto& d : transparent) queue(d,AlphaMode::Blend);
        }
        const size_t finished=commands.size();
        open=finished;
        cmd.setViewport(0, vk::Viewport(0, 0, w, h, 0, 1));
        cmd.setScissor(0, rendering.renderArea);
        if (prepass) {
            // Depth-only passes. Compute work in between may disturb push
            // constants, so each pass pushes them again.
            vk::RenderingAttachmentInfo z = depth;
            z.storeOp = vk::AttachmentStoreOp::eStore;
            z.resolveMode = vk::ResolveModeFlagBits::eNone;
            z.resolveImageView = nullptr;
            vk::RenderingInfo depthPass;
            depthPass.renderArea = rendering.renderArea;
            depthPass.layerCount = 1;
            depthPass.setPDepthAttachment(&z);
            const auto depthPhase = [&](size_t first,size_t count,bool clear){
                z.loadOp = clear ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad;
                cmd.beginRendering(depthPass);
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->depth);
                cmd.pushConstants(*pipeline->layout, vulkan::ShaderStages, 0, sizeof(push), &push);
                issue(cmd,first,count);
                cmd.endRendering();
            };
            const auto& m = temporal.jitteredViewProjection;
            using O = vulkan::Occlusion;
            if (occlude) occlusion->cull(cmd,current,uint32_t(firstPhase),uint32_t(secondPhase-firstPhase),O::LastVisible,m);
            depthPhase(firstPhase,secondPhase-firstPhase,true);
            if (occlude) {
                occlusion->build(cmd,current);
                occlusion->cull(cmd,current,uint32_t(secondPhase),uint32_t(shading-secondPhase),O::Disoccluded,m);
                // The final test reuses the first pyramid. Without the newly
                // visible parts it is a little farther, so it can only keep more.
                occlusion->cull(cmd,current,uint32_t(shading),uint32_t(finished-shading),O::Final,m);
                depthPhase(secondPhase,shading-secondPhase,false);
            }
            depth.loadOp = vk::AttachmentLoadOp::eLoad;
        }
        mark(cmd,5);
        cmd.beginRendering(rendering);
        count(cmd,2,true);
        if (materials) {
            cmd.pushConstants(*pipeline->layout, vulkan::ShaderStages, 0, sizeof(push), &push);
            for (const auto& r : runs) {
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, r.pipeline);
                issue(cmd,r.first,r.count);
            }
        } else {
            vk::Pipeline bound{};
            for (const auto& d : opaque) {
                const auto& part = ranges[d.part];
                const auto next = pick(d,AlphaMode::Opaque);
                if (bound != next) cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, bound=next);
                const auto q = view.rotations[d.part];
                push.rotation = {q.x, q.y, q.z, q.w};
                push.screen.z = part.drawDistance>0 ? part.placement.x : (srgb ? 0.f : 1.f);
                push.screen.w = part.drawDistance>0 ? part.placement.y : (view.wireframe && pipeline->lines ? 1.0f : 0.0f);
                push.originHeight=part.originHeight;
                cmd.pushConstants(*pipeline->layout, vulkan::ShaderStages, 0, sizeof(push), &push);
                ++draws,++calls,triangles+=d.count/3;cmd.drawIndexed(d.count, 1, d.first, 0, 0);
            }
        }
        const auto& air=view.environment;
        const float rain=std::clamp(air.weather.state.rain*air.rainVisibility,0.f,1.f);
        if(materials&&air.enabled&&rain>.0001f){
            push.rotation.x=rain;
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->rain);
            cmd.pushConstants(*pipeline->layout,vulkan::ShaderStages,0,sizeof(push),&push);
            ++draws,++calls;triangles+=2u*uint32_t(38500*rain);cmd.draw(6u*uint32_t(38500*rain),1,0,0);
        }
        if (!compositor && atlas && !view.overlay.empty()) {
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, *pipeline->overlay);
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *pipeline->layout, 0, atlas->set, {});
            for (const auto& sprite : view.overlay) {
                const std::array ui{sprite.rect, sprite.uv, push.screen,sprite.tint,sprite.effect,sprite.params};
                cmd.pushConstants(*pipeline->layout, vulkan::ShaderStages, 0, sizeof(ui), ui.data());
                ++draws,++calls;cmd.draw(6,1,0,0);
            }
        }
        count(cmd,2,false);
        cmd.endRendering();
        mark(cmd,6);
        if (compositor) compositor->finish(cmd,current,*swap,*image.view,view,temporal,*pipeline,atlas.get());
        mark(cmd,7);

        if (!image.handle) { cmd.end();return; }
        if (frame.readback) {
            transition(cmd, image.handle, Aspect::eColor, Layout::eColorAttachmentOptimal,
                       Stage::eColorAttachmentOutput, Mask::eColorAttachmentWrite,
                       Layout::eTransferSrcOptimal, Stage::eCopy, Mask::eTransferRead);
            vk::BufferImageCopy copy(0, 0, 0, {Aspect::eColor, 0, 0, 1}, {}, {swap->size.width, swap->size.height, 1});
            cmd.copyImageToBuffer(image.handle, Layout::eTransferSrcOptimal, frame.readback->handle(), copy);
            vk::MemoryBarrier2 host(Stage::eCopy, Mask::eTransferWrite, Stage::eHost, Mask::eHostRead);
            cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(host));
            transition(cmd, image.handle, Aspect::eColor, Layout::eTransferSrcOptimal, Stage::eCopy,
                       Mask::eTransferRead, Layout::ePresentSrcKHR, Stage::eNone, Mask::eNone);
        } else {
            transition(cmd, image.handle, Aspect::eColor, Layout::eColorAttachmentOptimal,
                       Stage::eColorAttachmentOutput, Mask::eColorAttachmentWrite,
                       Layout::ePresentSrcKHR, Stage::eNone, Mask::eNone);
        }
        cmd.end();
    }

    void timedRecord(Frame& frame,const vulkan::Swapchain::Image& image,const SceneView& view){
        const auto start=std::chrono::steady_clock::now();
        draws=calls=triangles=0;
        record(frame,image,view);
        if(!commands.empty()){
            indirect[current]->write(commands.data(),commands.size()*sizeof(vk::DrawIndexedIndirectCommand));
            clusterOf[current]->write(commandClusters.data(),commandClusters.size()*sizeof(uint32_t));
        }
        recorded[current]=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-start).count();
        drawn[current]=draws;issued[current]=calls;stamped[current]=true;
    }

    std::vector<uint8_t> decodeOnGpu(TextureFormat format,uint32_t width,uint32_t height,std::span<const uint8_t> blocks){
        if(format==TextureFormat::RGBA8||!width||!height||blocks.size()!=size_t((width+3)/4)*((height+3)/4)*16)
            throw std::invalid_argument("Expected one level of BC7 or BC5 blocks");
        const auto fmt=format==TextureFormat::BC5?vk::Format::eBc5UnormBlock:vk::Format::eBc7UnormBlock;
        using U=vk::ImageUsageFlagBits;
        vulkan::ImageResource source(ctx,{width,height},fmt,U::eSampled|U::eTransferDst|U::eTransferSrc,vk::SampleCountFlagBits::e1);
        vulkan::ImageResource target(ctx,{width,height},vk::Format::eR8G8B8A8Unorm,U::eSampled|U::eTransferDst|U::eTransferSrc,
                                     vk::SampleCountFlagBits::e1);
        vulkan::Buffer staging(ctx,blocks.size(),vk::BufferUsageFlagBits::eTransferSrc,vulkan::Access::Upload);
        staging.write(blocks.data(),blocks.size());
        const size_t bytes=size_t(width)*height*4;
        vulkan::Buffer back(ctx,bytes,vk::BufferUsageFlagBits::eTransferDst,vulkan::Access::Readback);
        vulkan::upload(ctx,[&](vk::CommandBuffer cmd){
            transition(cmd,source.image(),Aspect::eColor,Layout::eUndefined,Stage::eNone,Mask::eNone,
                       Layout::eTransferDstOptimal,Stage::eCopy,Mask::eTransferWrite);
            transition(cmd,target.image(),Aspect::eColor,Layout::eUndefined,Stage::eNone,Mask::eNone,
                       Layout::eTransferDstOptimal,Stage::eBlit,Mask::eTransferWrite);
            cmd.copyBufferToImage(staging.handle(),source.image(),Layout::eTransferDstOptimal,
                vk::BufferImageCopy(0,0,0,{vk::ImageAspectFlagBits::eColor,0,0,1},{},{width,height,1}));
            transition(cmd,source.image(),Aspect::eColor,Layout::eTransferDstOptimal,Stage::eCopy,Mask::eTransferWrite,
                       Layout::eTransferSrcOptimal,Stage::eBlit,Mask::eTransferRead);
            vk::ImageBlit region;
            region.srcSubresource=region.dstSubresource=vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor,0,0,1);
            region.srcOffsets[1]=region.dstOffsets[1]=vk::Offset3D(int32_t(width),int32_t(height),1);
            cmd.blitImage(source.image(),Layout::eTransferSrcOptimal,target.image(),Layout::eTransferDstOptimal,region,vk::Filter::eNearest);
            transition(cmd,target.image(),Aspect::eColor,Layout::eTransferDstOptimal,Stage::eBlit,Mask::eTransferWrite,
                       Layout::eTransferSrcOptimal,Stage::eCopy,Mask::eTransferRead);
            cmd.copyImageToBuffer(target.image(),Layout::eTransferSrcOptimal,back.handle(),
                vk::BufferImageCopy(0,0,0,{vk::ImageAspectFlagBits::eColor,0,0,1},{},{width,height,1}));
            vk::MemoryBarrier2 host(Stage::eCopy,Mask::eTransferWrite,Stage::eHost,Mask::eHostRead);
            cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(host));
        });
        std::vector<uint8_t> out(bytes);
        back.read(out.data(),bytes);
        return out;
    }

    MemoryUse memoryUse() const {
        const VkPhysicalDeviceMemoryProperties* props{};
        vmaGetMemoryProperties(ctx.allocator.get(),&props);
        std::array<VmaBudget,VK_MAX_MEMORY_HEAPS> budgets{};
        vmaGetHeapBudgets(ctx.allocator.get(),budgets.data());
        MemoryUse use;
        for(uint32_t h=0;h<props->memoryHeapCount;++h){
            if(!(props->memoryHeaps[h].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT))continue;
            use.usedBytes+=budgets[h].usage;use.budgetBytes+=budgets[h].budget;
        }
        return use;
    }

    bool draw(const SceneView& view, const char* capture) {
        if (!materials && view.rotations.size() != baseParts) {
            throw std::invalid_argument("Each mesh part requires one rotation");
        }
        if (!prepare(window.pixelSize())) return false;
        swap->setPeak(ctx,std::clamp(view.hdrPeakNits,400.f,4000.f));
        auto& frame = frames[current];
        frame.wait(*ctx.device);
        collect();
        ++frameCount;
        recycle();
        overflowed=false;
        if (ctx.presentation.generationRequested()) {
            ctx.device->resetCommandPool(*frame.pool);
            ctx.presentation.beginRendering(view.interpolateScene);
            timedRecord(frame,{},view);
            ctx.presentation.submit(current,frame.cmd,*frame.complete,capture);
            current=(current+1)%vulkan::FramesInFlight;
            history.presented(view);
            return true;
        }
        uint32_t index{};
        const auto result = ctx.presentation.wsi.acquire(*ctx.device, *swap->chain, UINT64_MAX,
                                                  *frame.acquired, VK_NULL_HANDLE, &index);
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            rebuild = true;
            return false; // No submission, so keep this frame's fence signaled.
        }
        if (result == VK_SUBOPTIMAL_KHR) rebuild = true;
        else vulkan::check(result, "Acquire swapchain image");

        const auto& image = swap->images[index];
        if (capture) {
            if (!swap->canRead) throw std::runtime_error("Surface does not support framebuffer readback");
            const auto bytes = vk::DeviceSize(swap->size.width)*swap->size.height*
                (swap->output==DisplayOutput::ScRGB?8:4);
            frame.readback = std::make_unique<vulkan::Buffer>(ctx, bytes, vk::BufferUsageFlagBits::eTransferDst,
                                                               vulkan::Access::Readback);
        }
        ctx.device->resetCommandPool(*frame.pool);
        ctx.presentation.beginRendering(view.interpolateScene);
        timedRecord(frame, image, view);
        const vk::SemaphoreSubmitInfo wait(*frame.acquired, 0, Stage::eColorAttachmentOutput);
        const vk::SemaphoreSubmitInfo signal(*image.rendered, 0, Stage::eAllCommands);
        const vk::CommandBufferSubmitInfo command(frame.cmd);
        vk::SubmitInfo2 submit;
        submit.setWaitSemaphoreInfos(wait).setSignalSemaphoreInfos(signal).setCommandBufferInfos(command);
        ctx.device->resetFences(*frame.complete);
        ctx.graphics.submit2(submit, *frame.complete);
        current = (current + 1) % vulkan::FramesInFlight;

        vk::PresentInfoKHR present;
        const vk::SwapchainKHR currentChain = *swap->chain;
        present.setWaitSemaphores(*image.rendered).setSwapchains(currentChain).setImageIndices(index);
        ctx.presentation.beginPresent();
        const auto status = ctx.presentation.wsi.present(ctx.present,&static_cast<const VkPresentInfoKHR&>(present));
        ctx.presentation.endPresent();
        if (capture) {
            frame.wait(*ctx.device);
            const auto peak=frame.readback->savePng(swap->size, swap->format, capture);
            if(swap->output!=DisplayOutput::SDR)
                ctx.log.info("HDR readback | max encoded luminance {:.1f} nits | UI white {} nits",peak,view.uiWhiteNits);
            frame.readback.reset();
        }
        if (status == VK_ERROR_OUT_OF_DATE_KHR || status == VK_SUBOPTIMAL_KHR) rebuild = true;
        else vulkan::check(status, "Present swapchain image");
        if (status != VK_ERROR_OUT_OF_DATE_KHR) history.presented(view);
        return status != VK_ERROR_OUT_OF_DATE_KHR;
    }
};

Renderer::Renderer(Window& window, spdlog::logger& logger, ValidationLog& stats,
                   const RendererOptions& options, const Mesh& mesh) {
    validate(mesh);
    impl_ = std::make_unique<Impl>(window, logger, stats, options, mesh);
}
Renderer::~Renderer() = default;
const std::string& Renderer::gpuName() const { return impl_->ctx.name; }
bool Renderer::supportsWireframe() const { return impl_->ctx.wireframe; }
bool Renderer::rayShadows() const { return impl_->rays && impl_->shadowRays; }
bool Renderer::rayReflections() const { return impl_->rays && impl_->reflectionRays; }
bool Renderer::supportsRayQueries() const { return impl_->rayCapable; }
bool Renderer::usingDlss() const { return impl_->ctx.presentation.active() && !impl_->ctx.presentation.fsrActive(); }
DisplayOutput Renderer::displayOutput() const {return impl_->swap?impl_->swap->output:DisplayOutput::SDR;}
void Renderer::displayChanged(){impl_->rebuild=true;}
void Renderer::reloadShaders(const std::filesystem::path& directory) { impl_->reloadShaders(directory); }
void Renderer::reloadScene(const Mesh& mesh) { impl_->reloadScene(mesh); }
void Renderer::reloadAtlas(const std::filesystem::path& image) { impl_->reloadAtlas(image); }
uint32_t Renderer::addChunk(std::span<const DrawRange> parts) { return impl_->addChunk(parts); }
void Renderer::removeChunk(uint32_t chunk) { impl_->removeChunk(chunk); }
size_t Renderer::streamedParts() const {
    size_t n=0;
    for(const auto& [id,slots]:impl_->chunks)n+=slots.size();
    return n;
}
bool Renderer::reconfigure(const RendererOptions& options, const Mesh& mesh) {
    return impl_->reconfigure(options,mesh);
}
uint64_t Renderer::presentedFrames() const {return impl_->ctx.presentation.presentedFrames();}
uint64_t Renderer::renderedFrames() const {return impl_->ctx.presentation.renderedFrames();}
bool Renderer::prepareDisplay(){return impl_->prepare(impl_->window.pixelSize());}
bool Renderer::frameGenerationCandidate() const {
#ifdef BE_STREAMLINE
    // Screen out non-RTX adapters and missing interop. The final device,
    // driver, HAGS and multiplier checks are made by Streamline on activation.
    const auto gpu=impl_->ctx.gpu;
    if(gpu.getProperties().vendorID!=0x10de)return false;
    const auto extensions=gpu.enumerateDeviceExtensionProperties();
    for(auto name:{"VK_NV_optical_flow","VK_KHR_external_memory_win32","VK_KHR_external_semaphore_win32"})
        if(std::ranges::none_of(extensions,[&](const auto& e){return std::string_view(e.extensionName.data())==name;}))return false;
    return true;
#else
    return false;
#endif
}
void Renderer::beforeDisplayChange(){
    if(impl_->ctx.presentation.generationRequested()){
        impl_->ctx.presentation.stopGeneration();
        impl_->rebuild=true;
    }
}
void Renderer::beginInput() { impl_->ctx.presentation.beginInput(); }
LodStats Renderer::lodStats() const { return impl_->lodStats; }
FrameTimings Renderer::timings() const { return impl_->latest; }
MemoryUse Renderer::memoryUse() const { return impl_->memoryUse(); }
std::vector<uint8_t> Renderer::decodeOnGpu(TextureFormat format,uint32_t width,uint32_t height,std::span<const uint8_t> blocks){
    return impl_->decodeOnGpu(format,width,height,blocks);
}
Extent Renderer::renderSize() const {
    if (!impl_->swap) return {};
    const auto s = impl_->swap->renderSize;
    return {int(s.width), int(s.height)};
}
bool Renderer::draw(const SceneView& view, const char* capturePath) { return impl_->draw(view, capturePath); }

} // namespace be
