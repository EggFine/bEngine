#include "Renderer/Renderer.hpp"
#include "Renderer/LodSelection.hpp"
#include "RHI/Vulkan/Pipeline.hpp"
#include "RHI/Vulkan/Materials.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Compositor.hpp"
#include "RHI/Vulkan/RayScene.hpp"
#include "RHI/Vulkan/Occlusion.hpp"
#include "RHI/Vulkan/Parts.hpp"
#include "RHI/Vulkan/Culling.hpp"
#include "Renderer/Daylight.hpp"

#include <array>
#include <algorithm>
#include <limits>
#include <glm/gtc/matrix_access.hpp>
#include <stdexcept>
#include <chrono>

namespace be {
namespace {
using Segment = vulkan::PartStore::Segment;
using Culling = vulkan::SceneCulling;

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
    // A box wholly outside one of the planes.
    bool outside(glm::vec3 low,glm::vec3 high) const {
        for(const auto& p:planes){
            const glm::vec3 far{p.x>0?high.x:low.x,p.y>0?high.y:low.y,p.z>0?high.z:low.z};
            if(glm::dot(glm::vec3(p),far)+p.w<0)return true;
        }
        return false;
    }
};
float distanceTo(const Segment& s,glm::vec3 p){
    return glm::length(glm::max(glm::max(s.low-p,p-s.high),glm::vec3(0)));
}
// Light-space XY bounds of a segment's box under an orthographic light matrix.
glm::vec4 lightBounds(const Segment& s,const glm::mat4& m){
    glm::vec2 lo(std::numeric_limits<float>::max()),hi(-std::numeric_limits<float>::max());
    for(int k=0;k<8;++k){
        const glm::vec3 c{(k&1)?s.high.x:s.low.x,(k&2)?s.high.y:s.low.y,(k&4)?s.high.z:s.low.z};
        const glm::vec2 q(m*glm::vec4(c,1));
        lo=glm::min(lo,q);hi=glm::max(hi,q);
    }
    return {lo,hi};
}
bool overlaps(const glm::vec4& a,const glm::vec4& b){return a.x<=b.z&&a.z>=b.x&&a.y<=b.w&&a.w>=b.y;}
constexpr glm::vec4 UnitSquare{-1,-1,1,1}; // A light-space window.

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

// What the passes test per material, for the part store and the GPU.
uint32_t flagsOf(const Material& m){
    using P=vulkan::PartStore;
    uint32_t f=uint32_t(m.alpha)&P::AlphaBits;
    if(m.unlit)f|=P::Unlit;
    if(m.animatedCaster)f|=P::Animated;
    if(m.depthPrepass&&(m.alpha==AlphaMode::Opaque||m.alpha==AlphaMode::Mask))f|=P::Prepass;
    if(!m.waterSurface&&!m.unlit&&m.alpha!=AlphaMode::Blend)f|=P::Reflectable;
    return f;
}
std::vector<uint32_t> materialFlags(const Mesh& mesh){
    std::vector<uint32_t> flags;
    for(const auto& m:mesh.materials)flags.push_back(flagsOf(m));
    return flags;
}

// Names for the GPU outputs, so each keeps its command region size across frames.
enum Role : uint32_t { RoleMain,RolePrepass,RoleCoverage,RoleBlend,RoleMirror,RoleMirror2,RoleFarStep,RoleFarClears,RoleFarAdds,
                       RoleSunClears,RoleSunAdds,RoleSunAll,RoleMovingAll,RoleNearStep,RoleNearMoving };

} // namespace

struct Renderer::Impl {
    Window& window;
    vulkan::Context ctx;
    std::filesystem::path shaders;
    std::unique_ptr<vulkan::Atlas> atlas;
    std::unique_ptr<vulkan::RayScene> rays;
    std::unique_ptr<vulkan::Materials> materials;
    bool shadowReady{};
    float lastSunHour{};
    float lastShadowTime{};
    glm::vec4 lastSurface{};
    TemporalHistory history;
    LodStats lodStats{};
    std::unique_ptr<vulkan::Swapchain> swap;
    std::unique_ptr<vulkan::Pipeline> pipeline;
    std::unique_ptr<vulkan::Compositor> compositor;
    std::unique_ptr<vulkan::Occlusion> occlusion;
    // Every part the renderer draws: the scene mesh's, then streamed chunks'.
    std::unique_ptr<vulkan::PartStore> store;
    uint32_t streamCapacity{};
    std::array<uint32_t,2> reservedGeometry{}; // Vertices and indices for uploads.
    uint64_t frameCount{};
    vk::DeviceSize textureUploadBytes{};
    // Updates to the part store reach the GPU at the start of a frame, through this frame's staging.
    std::array<std::unique_ptr<vulkan::Buffer>,vulkan::FramesInFlight> uploads;
    std::array<vk::DeviceSize,vulkan::FramesInFlight> uploadBytes{};
    // GPU-driven frames: the culling kernels and this frame's plan of groups and outputs.
    std::unique_ptr<vulkan::SceneCulling> culling;
    Culling::Plan plan;
    bool driven{};
    std::array<bool,vulkan::FramesInFlight> drivenFrames{}, twicePrepass{};
    struct Outputs {
        uint32_t main=~0u,prepass=~0u,coverage=~0u,blend=~0u;
        std::array<uint32_t,2> mirror{~0u,~0u};
        uint32_t farStep=~0u,farClears=~0u,farAdds=~0u,sunClears=~0u,sunAdds=~0u,sunAll=~0u,movingAll=~0u,nearStep=~0u,nearMoving=~0u;
    } outs;
    // GPU culling writes the instance counts of indirect commands, so it needs
    // indirect first instance, a material scene and single-sample depth.
    void makeOcclusion(){
        occlusion.reset();
        if(!materials||!swap||!swap->valid()||ctx.samples!=vk::SampleCountFlagBits::e1||!ctx.indirectFirstInstance)return;
        occlusion=std::make_unique<vulkan::Occlusion>(ctx,*swap,shaders);
    }
    // GPU-driven frames need counted indirect draws, several per call, and
    // subgroup votes and sums in compute shaders.
    void makeCulling(){
        culling.reset();
        if(!materials||!ctx.indirectCount||!ctx.multiDraw||!ctx.indirectFirstInstance)return;
        if(ctx.gpu.getProperties().limits.maxDrawIndirectCount<(1u<<24))return;
        const auto chain=ctx.gpu.getProperties2<vk::PhysicalDeviceProperties2,vk::PhysicalDeviceSubgroupProperties>();
        const auto& subgroup=chain.get<vk::PhysicalDeviceSubgroupProperties>();
        using Op=vk::SubgroupFeatureFlagBits;
        const auto needs=Op::eBasic|Op::eBallot|Op::eArithmetic;
        if(!(subgroup.supportedStages&vk::ShaderStageFlagBits::eCompute)||(subgroup.supportedOperations&needs)!=needs)return;
        try{
            culling=std::make_unique<vulkan::SceneCulling>(ctx,shaders);
        }catch(const std::exception& e){
            ctx.log.warn("GPU-driven culling unavailable: {}. Recording draws on the CPU.",e.what());
        }
    }
    // A fresh scene: its geometry and its own parts first, then room for
    // chunks. Scenes without materials keep no draw records.
    std::unique_ptr<vulkan::PartStore> makeStore(const Mesh& mesh) {
        const bool records=!mesh.materials.empty();
        return std::make_unique<vulkan::PartStore>(ctx,mesh,materialFlags(mesh),records?streamCapacity:0,records,rayCapable,
                                                   std::array{reservedGeometry[0],reservedGeometry[1]});
    }
    void adoptScene(std::unique_ptr<vulkan::PartStore> next){
        store=std::move(next);
        sunPatches.clear();
        farPatches.clear();
        farList.clear();nearList.clear();farSegments.clear();nearSegments.clear();
    }
    // Chunk parts came or went. The near cache rebuilds only when they touch
    // its window; the distant map is patched where they are.
    void sceneChanged(uint32_t chunk,std::pair<uint32_t,uint32_t> slots,bool added){
        bool near=false;
        glm::vec4 area(1e9f,1e9f,-1e9f,-1e9f),farArea=area;
        for(uint32_t s=slots.first;s<slots.first+slots.second;++s){
            const auto& p=store->part(s);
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
        if(added&&slots.second){
            sunPatches.chunks.push_back(chunk);
            if(materials->farBuilding)farPatches.chunks.push_back(chunk);
        }
        // Only the part of a rectangle inside the map needs clearing, and so
        // only casters over that part draw again. Changes outside it need none.
        const auto inside=[](glm::vec4 r){
            r={glm::max(glm::vec2(r),glm::vec2(-1)),glm::min(glm::vec2(r.z,r.w),glm::vec2(1))};
            return std::pair{r,r.x<r.z&&r.y<r.w};
        };
        if(!added&&slots.second){
            if(const auto [r,any]=inside(area);any)sunPatches.clears.push_back(r);
            if(const auto [r,any]=inside(farArea);any&&materials->farBuilding)farPatches.clears.push_back(r);
        }
        if(near)materials->invalidateNear();
    }
    void checkMaterials(std::span<const DrawRange> parts) const{
        for(const auto& p:parts)
            if(!materials->materialLive(p.material))throw std::invalid_argument("Chunk material outside the scene");
    }
    uint32_t addChunk(std::span<const DrawRange> parts){
        if(!materials||!store->streaming())throw std::logic_error("Renderer has no room for streamed parts");
        checkMaterials(parts);
        const auto id=store->add(parts);
        sceneChanged(id,store->slotsOf(id),true);
        return id;
    }
    GeometryPlace addGeometry(const GeometryUpload& g){
        if(!materials||!store->streaming())throw std::logic_error("Renderer has no room for streamed parts");
        const auto at=store->addGeometry(g.vertices,g.indices,g.lodIndices);
        return {at.id,at.firstIndex,at.lodFirstIndex};
    }
    uint32_t addChunk(const GeometryUpload& g,std::span<const DrawRange> parts){
        if(!materials||!store->streaming())throw std::logic_error("Renderer has no room for streamed parts");
        checkMaterials(parts);
        const auto at=addGeometry(g);
        std::vector<DrawRange> placed;
        placed.reserve(parts.size());
        for(const auto& p:parts)placed.push_back(at.place(p));
        uint32_t id;
        try{ id=store->add(placed,at.id); }
        catch(...){ store->removeGeometry(at.id,frameCount); throw; }
        sceneChanged(id,store->slotsOf(id),true);
        return id;
    }
    vulkan::Materials& sceneMaterials() const{
        if(!materials)throw std::logic_error("Textures and materials stream only in material scenes");
        return *materials;
    }
    uint32_t addMaterial(const Material& m){
        const auto id=sceneMaterials().addMaterial(m);
        store->setMaterial(id,flagsOf(m));
        return id;
    }
    void removeMaterial(uint32_t id){
        auto& gpu=sceneMaterials();
        if(gpu.materialLive(id)&&store->materialUses(id))throw std::logic_error("Material still drawn by a chunk");
        gpu.removeMaterial(id,frameCount);
    }
    void removeChunk(uint32_t id){
        if(!store->hasChunk(id))throw std::invalid_argument("Unknown chunk");
        const auto slots=store->slotsOf(id);
        sceneChanged(id,slots,false);
        store->remove(id,frameCount);
    }
    std::array<Frame, vulkan::FramesInFlight> frames;
    uint32_t current{};
    Extent lastSize{};
    bool rebuild{true};
    bool rayCapable{};
    bool shadowRays{},reflectionRays{};
    bool rayScene{}; // The scene has something for rays to hit.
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
    // Scene draws the CPU records. Each run of commands that shares a pipeline
    // and push constants becomes one indirect call. The commands are copied
    // into this frame's buffer once recording ends.
    std::array<std::unique_ptr<vulkan::Buffer>,vulkan::FramesInFlight> indirect;
    std::array<size_t,vulkan::FramesInFlight> indirectSizes{};
    std::array<uint64_t,vulkan::FramesInFlight> indirectUsed{}; // The frame that last recorded into each buffer.
    size_t indirectCapacity{};
    uint32_t indirectLimit{};
    std::vector<Culling::Command> commands;
    size_t open{};
    static constexpr auto Stride=Culling::Stride;
    // Main pass, two shadow maps and two reflection layers draw each part
    // at most once. The main view's three ranges and both reflection layers
    // may draw it as clusters. Full passes fall back to whole parts, then
    // skip, rather than overflow. Large streamed scenes keep room for half as
    // much again as the CPU recorded last time, at least a million commands.
    // Only for this frame, whose buffer is free.
    size_t lastCommands{};
    void reserveCommands(){
        const size_t parts=store->baseParts()+store->streamedParts();
        indirectCapacity=parts*5+store->clusterBudget()*5+64;
        if(streamCapacity)indirectCapacity=std::min(indirectCapacity,std::max<size_t>(lastCommands+lastCommands/2,size_t(1)<<20));
        auto& buffer=indirect[current];
        if(!buffer||indirectSizes[current]<indirectCapacity){
            indirectSizes[current]=indirectCapacity;
            buffer=std::make_unique<vulkan::Buffer>(ctx,indirectCapacity*Stride,
                vk::BufferUsageFlagBits::eIndirectBuffer|vk::BufferUsageFlagBits::eStorageBuffer,vulkan::Access::Stream);
        }
        if(commands.capacity()<indirectCapacity)commands.reserve(indirectCapacity);
        indirectUsed[current]=frameCount;
    }
    // GPU-driven frames free the CPU path's buffers once it has been idle for
    // a while, so a few frames recorded on the CPU leave no memory behind.
    // This frame's buffer is free: its earlier frame has finished.
    static constexpr uint64_t IdleFrames=120;
    void releaseCpuCommands(){
        if(!indirect[current]||frameCount<indirectUsed[current]+IdleFrames)return;
        indirect[current].reset();
        indirectSizes[current]=0;
        if(std::ranges::none_of(indirect,[](const auto& b){return bool(b);}))std::vector<Culling::Command>().swap(commands);
    }
    bool overflowed{};
    size_t add(uint32_t count,uint32_t first,size_t part){
        if(commands.size()>=indirectCapacity){
            if(!overflowed)ctx.log.warn("Indirect command buffer full: skipping draws this frame");
            overflowed=true;
            return 0;
        }
        commands.push_back({count,1,first,0,uint32_t(part),~0u});
        ++draws;triangles+=count/3;
        return 1;
    }
    // A part at one LOD level, as one command or, for culling, one per cluster.
    size_t addPart(size_t part,uint8_t level,bool clustered){
        const auto& p=store->part(part);
        const uint32_t count=level?p.lods[level-1].indexCount:p.indexCount;
        const uint32_t first=level?store->lodBase()+p.lods[level-1].firstIndex:p.firstIndex;
        auto span=clustered?store->span(part,level):vulkan::PartStore::Span{};
        // Keep room for whole parts once clusters would crowd the buffer.
        if(commands.size()+span.count+65536>indirectCapacity)span={};
        if(span.count<2)return add(count,first,part);
        for(uint32_t k=0;k<span.count;++k){
            const auto& c=store->cluster(span.first+k);
            commands.push_back({c.indexCount,1,c.firstIndex,0,uint32_t(part),span.first+k});
        }
        ++draws;triangles+=count/3;
        return span.count;
    }
    void issue(vk::CommandBuffer cmd,size_t first,size_t count){
        const auto buffer=indirect[current]->handle();
        for(size_t at=first,end=first+count;at<end;++calls){
            if(!ctx.indirectFirstInstance){
                const auto& c=commands[at++];
                cmd.drawIndexed(c.indexCount,1,c.firstIndex,0,c.firstInstance);
            } else {
                const auto n=ctx.multiDraw?uint32_t(std::min<size_t>(end-at,indirectLimit)):1u;
                cmd.drawIndexedIndirect(buffer,at*Stride,n,Stride);
                at+=n;
            }
        }
    }
    void flush(vk::CommandBuffer cmd){
        issue(cmd,open,commands.size()-open);
        open=commands.size();
    }
    // One GPU output: its commands, with the count the kernels wrote.
    void drawOutput(vk::CommandBuffer cmd,uint32_t o){
        if(o==~0u)return;
        const auto& out=plan.outputs[o];
        if(!out.capacity)return;
        cmd.drawIndexedIndirectCount(culling->commands(current),vk::DeviceSize(out.region)*Stride,culling->draws(current),
                                     vk::DeviceSize(o)*16,out.capacity,Stride);
        ++calls;
    }
    void cullOutputs(vk::CommandBuffer cmd,std::initializer_list<uint32_t> list,vulkan::Occlusion::Mode mode,const glm::mat4& m){
        std::vector<vulkan::Occlusion::Drawn> lists;
        for(const auto o:list)
            if(o!=~0u&&plan.outputs[o].capacity)lists.push_back({plan.outputs[o].region,o});
        occlusion->cullDrawn(cmd,current,lists,mode,m);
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
        latest.gpuDriven=drivenFrames[current];
        if(drivenFrames[current]&&culling){
            const auto r=culling->collect(current);
            for(uint32_t j=0;j<r.outputs;++j){
                // The prepass draws its commands in both phases of occlusion culling.
                const uint32_t times=r.roles[j]==RolePrepass&&twicePrepass[current]?2u:1u;
                latest.passDraws[r.passes[j]]+=times*r.parts[j];
                latest.passTriangles[r.passes[j]]+=times*r.triangles[j];
                latest.draws+=times*r.parts[j];
                if(r.flags[j]&2)ctx.log.warn("GPU command region full: {} of {} parts drawn",r.commands[j],r.whole[j]);
            }
            if(r.valid){
                lodStats={};
                std::copy_n(r.levels.begin(),4,lodStats.draws.begin());
                lodStats.sourceTriangles=r.levels[4];
                lodStats.submittedTriangles=r.levels[5];
            }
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
        : window(owner), ctx(owner, log, validation, options), shaders(options.shaderDirectory) {
        if (!options.atlas.empty()) atlas = std::make_unique<vulkan::Atlas>(ctx, options.atlas);
        rayCapable = ctx.rayQueries;
        ctx.rayQueries = rayCapable && raysFor(mesh,options.rayShadows||options.rayReflections);
        shadowRays=options.rayShadows;reflectionRays=options.rayReflections;
        streamCapacity=mesh.materials.empty()?0:options.streamedParts;
        reservedGeometry={options.streamedVertices,options.streamedIndices};
        textureUploadBytes=options.textureUploadBytes;
        adoptScene(makeStore(mesh));
        if (ctx.rayQueries) {
            try {
                rays = std::make_unique<vulkan::RayScene>(ctx,mesh,store->vertices->handle(),store->indices->handle());
            } catch (const std::exception& error) {
                ctx.log.warn("Ray scene unavailable: {}. Using raster shadows.",error.what());
                ctx.rayQueries = false;
            }
        }
        if (!mesh.materials.empty()) materials = std::make_unique<vulkan::Materials>(
            ctx,mesh,rays?rays->handle():vk::AccelerationStructureKHR{});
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
        makeCulling();
        ctx.log.info("Scene parts | {} | GPU-driven culling {}",store->baseParts(),culling?"available":"unavailable");
        for (auto& frame : frames) {
            frame.pool = ctx.device->createCommandPoolUnique({{}, ctx.graphicsFamily});
            frame.cmd = ctx.device->allocateCommandBuffers({*frame.pool, vk::CommandBufferLevel::ePrimary, 1}).front();
            frame.acquired = ctx.device->createSemaphoreUnique({});
            frame.complete = ctx.device->createFenceUnique({vk::FenceCreateFlagBits::eSignaled});
        }
    }

    // A scene streamed in whole leaves nothing for rays to hit, and keeps its shadow maps.
    bool raysFor(const Mesh& mesh,bool wanted){
        rayScene=vulkan::RayScene::holds(mesh);
        if(wanted&&!rayScene)ctx.log.info("Ray queries off: this scene has nothing for rays to hit");
        return wanted&&rayScene;
    }

    bool reconfigure(const RendererOptions& options, const Mesh& mesh) {
        if(!ctx.presentation.compatible(options))return false;
        const bool wantRays=options.rayShadows||options.rayReflections;
        if (wantRays && !rayCapable) throw std::runtime_error("Ray queries unavailable");
        const bool needRays=raysFor(mesh,wantRays);
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for graphics settings");
        // What takes memory is made first. If that fails, the renderer goes on as it was.
        std::unique_ptr<vulkan::RayScene> next;
        std::unique_ptr<vulkan::Materials> replacement;
        if (ctx.rayQueries != needRays) {
            if (needRays) next = std::make_unique<vulkan::RayScene>(ctx,mesh,store->vertices->handle(),store->indices->handle());
            // Draw records live in the part store, so streamed parts carry over.
            replacement = std::make_unique<vulkan::Materials>(
                ctx,mesh,next?next->handle():vk::AccelerationStructureKHR{});
        }
        ctx.presentation.release();
        pipeline.reset();
        if (replacement) {
            replacement->adopt(*materials);
            occlusion.reset();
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
        makeCulling();
        shadowReady=false;
        history.invalidate();
    }

    void reloadScene(const Mesh& mesh) {
        validate(mesh);
        if (mesh.materials.empty() || !materials) throw std::invalid_argument("Reload expects a material scene");
        const auto before=ctx.validation.errors.load();
        auto next=makeStore(mesh);
        const bool needRays=raysFor(mesh,rayCapable&&(shadowRays||reflectionRays));
        std::unique_ptr<vulkan::RayScene> acceleration;
        if (needRays) acceleration=std::make_unique<vulkan::RayScene>(ctx,mesh,next->vertices->handle(),next->indices->handle());
        auto surfaces=std::make_unique<vulkan::Materials>(
            ctx,mesh,acceleration?acceleration->handle():vk::AccelerationStructureKHR{});
        if (ctx.validation.errors.load()!=before) throw std::runtime_error("Replacement scene failed GPU validation");
        // Layouts are structurally identical. The old BLAS outlives its descriptors.
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for scene swap");
        materials.swap(surfaces);
        rays.swap(acceleration);
        adoptScene(std::move(next));
        lodStats={};
        shadowReady=false;
        history.invalidate();
        if (ctx.rayQueries!=needRays) { // The shaders with ray queries are others.
            ctx.rayQueries=needRays;
            pipeline.reset();
            rebuild=true;
            prepare(window.pixelSize());
        } else makeOcclusion();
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
    uint32_t materialOf(const DrawRange& part) const {return store->materialFlags(part.material);}
    bool caster(const DrawRange& part,const SceneView& view) const {
        if(part.skipShadow || (part.variant && !(part.variant&view.variant)))return false;
        const auto m=materialOf(part);
        return !(m&vulkan::PartStore::Unlit) && (m&vulkan::PartStore::AlphaBits)!=uint32_t(AlphaMode::Blend);
    }
    bool animatedPart(const DrawRange& part) const {return (materialOf(part)&vulkan::PartStore::Animated)!=0;}

    bool sunCaster(size_t i,const SceneView& view,bool moving) const {
        const auto& part=store->part(i);
        if(!caster(part,view))return false;
        const bool near=materials->nearRadius>0;
        // With a near cascade the distant map keeps animated casters, frozen.
        if(!near&&animatedPart(part)!=moving)return false;
        return moving||!(rays&&shadowRays&&!near&&(materialOf(part)&vulkan::PartStore::AlphaBits)==uint32_t(AlphaMode::Opaque));
    }
    void addSun(size_t i){
        const auto& part=store->part(i);
        // The district covers hundreds of metres in one shadow atlas.
        // Sub-texel foliage details need not be rasterized at LOD0.
        if(part.drawDistance>0 && part.lods[0].indexCount && part.lods[0].error<.035f)
            add(part.lods[0].indexCount,store->lodBase()+part.lods[0].firstIndex,i);
        else add(part.indexCount,part.firstIndex,i);
    }
    // Chunk changes since the distant map was drawn whole: parts to add, and
    // light-space rectangles (NDC min and max) to clear and draw again where
    // parts left. Patching costs what changed, not the whole scene. A map being
    // rebuilt over several frames keeps lists of its own, in its own frame.
    // `chunks` names the added chunks, for GPU-driven frames.
    struct Patches {
        std::vector<uint32_t> adds, chunks;
        std::vector<glm::vec4> clears;
        bool empty() const { return adds.empty()&&clears.empty(); }
        void clear() { adds.clear(); chunks.clear(); clears.clear(); }
    };
    Patches sunPatches, farPatches;
    glm::vec4 sunRect(const DrawRange& p,const glm::mat4& matrix) const {
        const glm::vec2 c=matrix*glm::vec4(p.center,1);
        const float r=(p.radius+.42f)/materials->shadowRadius;
        return {c-r,c+r};
    }
    // Inside a shadow pass drawn with `matrix`. GPU-driven frames draw the
    // planned outputs for the cleared rectangles and the added chunks.
    void drawPatches(vk::CommandBuffer cmd,const SceneView& view,const Patches& patches,const glm::mat4& matrix,
                     uint32_t clearsOut,uint32_t addsOut){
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
        if(driven){
            drawOutput(cmd,clearsOut);
            drawOutput(cmd,addsOut);
            return;
        }
        // Every caster over a cleared rectangle goes back in, once. Where its
        // depth was not cleared it writes the same values again.
        if(!patches.clears.empty())
            for(size_t i=0;i<store->slots();++i){
                if(!store->live(i)||!sunCaster(i,view,false))continue;
                const auto q=sunRect(store->part(i),matrix);
                if(std::ranges::any_of(patches.clears,[&](const glm::vec4& r){return q.x<=r.z&&q.z>=r.x&&q.y<=r.w&&q.w>=r.y;}))addSun(i);
            }
        for(const auto s:patches.adds)
            if(store->live(s)&&sunCaster(s,view,false)&&
               (store->part(s).drawDistance<=0||overlaps(sunRect(store->part(s),matrix),UnitSquare)))addSun(s);
        flush(cmd);
    }
    void patchSun(vk::CommandBuffer cmd,const SceneView& view){
        const auto& map=*materials->shadow;
        constexpr auto dim=vulkan::Materials::shadowSize;
        transition(cmd,map.image(),Aspect::eDepth,Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eNone,
                   Layout::eDepthStencilAttachmentOptimal,Stage::eEarlyFragmentTests|Stage::eLateFragmentTests,
                   Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite);
        beginShadow(cmd,map.view(),dim,false,materials->lightMatrix,view);
        drawPatches(cmd,view,sunPatches,materials->lightMatrix,outs.sunClears,outs.sunAdds);
        cmd.endRendering();
        transition(cmd,map.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eShaderSampledRead);
        sunPatches.clear();
    }
    // Static casters of a map rebuilt over several frames, with step
    // boundaries of about equal triangle counts. Chosen when the rebuild
    // starts: parts on the CPU path, segments on GPU-driven frames, which
    // keep each segment's chunk so a removed chunk is skipped.
    std::vector<std::pair<size_t,uint32_t>> farList, nearList;
    std::vector<std::pair<uint32_t,uint32_t>> farSegments, nearSegments;
    std::array<size_t,vulkan::Materials::FarSteps+1> farBounds{}, farSegmentBounds{};
    std::array<size_t,vulkan::Materials::NearSteps+1> nearBounds{}, nearSegmentBounds{};
    bool farDriven{}, nearDriven{}; // Which way the lists of the rebuilds under way were made.
    // A rebuild under way whose lists the other path made starts again, before
    // the materials decide this frame's steps.
    void restartSwitchedRebuilds(){
        auto& m=*materials;
        if(m.farBuilding&&m.farStep>0&&farDriven!=driven)m.farStep=0;
        if(m.nearBuilding>=0&&m.nearStep>0&&nearDriven!=driven)m.nearStep=0;
    }
    template<class List,size_t N>
    static void divide(const List& list,std::array<size_t,N>& bounds,size_t total,const auto& weight){
        constexpr auto Steps=uint32_t(N-1);
        size_t j=0,sum=0;
        bounds[0]=0;
        for(uint32_t k=1;k<Steps;++k){
            while(j<list.size()&&sum<total*k/Steps)sum+=weight(list[j++]);
            bounds[k]=j;
        }
        bounds[Steps]=list.size();
    }
    // The camera-centred distant map: this frame's share of a rebuild into
    // farTarget, then on its last step the patches since it began and a copy
    // into the sampled map. Otherwise the sampled map is patched in place.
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
            if(fresh&&!driven){
                farList.clear();
                farPatches.clear();
                size_t total=0;
                const float reach=1.f/m.farRadius;
                for(size_t i=0;i<store->slots();++i){
                    if(!store->live(i)||!sunCaster(i,view,false))continue;
                    const auto& p=store->part(i);
                    if(p.drawDistance>0){
                        const glm::vec2 c=target.matrix*glm::vec4(p.center,1);
                        const float limit=1.f+(p.radius+.42f)*reach;
                        if(std::abs(c.x)>limit||std::abs(c.y)>limit)continue;
                    }
                    farList.emplace_back(i,p.indexCount/3);
                    total+=p.indexCount/3;
                }
                divide(farList,farBounds,total,[](const auto& e){return size_t(e.second);});
                farDriven=false;
            }
            transition(cmd,image.image(),Aspect::eDepth,fresh?Layout::eUndefined:Layout::eDepthStencilAttachmentOptimal,
                       fresh?vk::PipelineStageFlags2(Stage::eNone):vk::PipelineStageFlags2(Tests),fresh?Mask::eNone:Mask::eDepthStencilAttachmentWrite,
                       Layout::eDepthStencilAttachmentOptimal,Tests,DepthAccess);
            beginShadow(cmd,image.view(),dim,fresh,target.matrix,view);
            if(driven)drawOutput(cmd,outs.farStep);
            else{
                for(size_t j=farBounds[m.farStep];j<farBounds[std::min(Steps,m.farStep+m.farChunks)];++j)
                    if(store->live(farList[j].first))addSun(farList[j].first);
                flush(cmd);
            }
            if(finishing)drawPatches(cmd,view,farPatches,target.matrix,outs.farClears,outs.farAdds);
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
        if(driven)drawOutput(cmd,moving?outs.movingAll:outs.sunAll);
        else{
            for (size_t i=0;i<store->slots();++i)
                if(store->live(i)&&sunCaster(i,view,moving))addSun(i);
            flush(cmd);
        }
        cmd.endRendering();
        transition(cmd,map.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,
                   Stage::eFragmentShader,Mask::eShaderSampledRead);
    }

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
    bool reachCulling(const SceneView& view) const {return view.occlusionCulling&&!(rays&&reflectionRays);}
    // The near cascade: this frame's share of a static rebuild, a copy of the
    // ready slot into the moving map, then the casters that move.
    void recordNear(vk::CommandBuffer cmd,const SceneView& view) {
        auto& m=*materials;
        const auto dim=m.dynamicSize;
        constexpr auto Tests=Stage::eEarlyFragmentTests|Stage::eLateFragmentTests;
        constexpr auto DepthAccess=Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite;
        if(m.nearChunks){
            const auto slot=size_t(m.nearBuilding);
            const auto& target=m.nearSlots[slot];
            const auto& image=*m.nearStatic[slot];
            if(m.nearStep==0&&!driven){
                nearList.clear();
                size_t total=0;
                for(size_t i=0;i<store->slots();++i){
                    if(!store->live(i))continue;
                    const auto& part=store->part(i);
                    if(animatedPart(part)||!caster(part,view)||!insideNear(part,target.matrix))continue;
                    nearList.emplace_back(i,part.indexCount/3);
                    total+=part.indexCount/3;
                }
                divide(nearList,nearBounds,total,[](const auto& e){return size_t(e.second);});
                nearDriven=false;
            }
            const bool fresh=m.nearStep==0;
            transition(cmd,image.image(),Aspect::eDepth,fresh?Layout::eUndefined:Layout::eTransferSrcOptimal,Stage::eCopy,Mask::eNone,
                       Layout::eDepthStencilAttachmentOptimal,Tests,DepthAccess);
            beginShadow(cmd,image.view(),dim,fresh,target.matrix,view);
            if(driven)drawOutput(cmd,outs.nearStep);
            else{
                for(size_t j=nearBounds[m.nearStep];j<nearBounds[m.nearStep+m.nearChunks];++j){
                    const auto& part=store->part(nearList[j].first);
                    add(part.indexCount,part.firstIndex,nearList[j].first);
                }
                flush(cmd);
            }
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
        if(driven)drawOutput(cmd,outs.nearMoving);
        else{
            // Only this layer depends on the camera: the cached static casters do not.
            const bool reach=reachCulling(view);
            if(reach)gatherReceivers(view);
            const glm::vec3 travel=-daylight(m.nearSlots[size_t(m.nearSource)].hour).direction;
            for(size_t i=0;i<store->slots();++i){
                if(!store->live(i))continue;
                const auto& part=store->part(i);
                if(!animatedPart(part)||!caster(part,view)||!insideNear(part,m.closeMatrix))continue;
                if(reach&&part.drawDistance>0&&!shadowReaches(part,travel))continue;
                add(part.indexCount,part.firstIndex,i);
            }
            flush(cmd);
        }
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
        std::array<Layer,2> layerPlan{};
        const bool clustered=occlusion!=nullptr;
        for(uint32_t i=0;i<layers;++i){
            const float y=view.reflectionPlanes[i];
            auto eye=view.eye;eye.y=2*y-eye.y;
            const auto vp=reflection(view,i);
            layerPlan[i].push={vp,view.surfaceParams,{eye,view.seconds},{y,float(i),0,0}};
            if(driven)continue;
            const Visibility visible(vp);
            // Reflections are rippled and filtered, so they take twice the pixel
            // error of the main view, and never finer than the second LOD.
            auto reflected=view;
            reflected.viewProjection=vp;
            reflected.lodPixelError*=2;
            reflected.cameraCut=true;
            mirrorDraws.clear();
            for(size_t k=0;k<store->slots();++k){
                if(!store->live(k))continue;
                const auto& p=store->part(k);
                if(p.variant && !(p.variant&view.variant))continue;
                if(!(materialOf(p)&vulkan::PartStore::Reflectable)||p.center.y+p.radius<y-.05f)continue;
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
            layerPlan[i].first=commands.size();
            for(const auto& m:mirrorDraws)addPart(m.part,m.level,clustered);
            layerPlan[i].count=commands.size()-layerPlan[i].first;
        }
        open=commands.size();
        if(clustered)
            for(uint32_t i=0;i<layers;++i){
                if(driven)cullOutputs(cmd,{outs.mirror[i]},vulkan::Occlusion::Frustum,layerPlan[i].push.viewProjection);
                else occlusion->cull(cmd,current,uint32_t(layerPlan[i].first),uint32_t(layerPlan[i].count),vulkan::Occlusion::Frustum,
                                     layerPlan[i].push.viewProjection);
            }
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
            cmd.pushConstants(*pipeline->layout,vulkan::ShaderStages,0,sizeof(layerPlan[i].push),&layerPlan[i].push);
            if(driven)drawOutput(cmd,outs.mirror[i]);
            else issue(cmd,layerPlan[i].first,layerPlan[i].count);
        }
        cmd.endRendering();
        transition(cmd,z.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,Stage::eFragmentShader,Mask::eShaderSampledRead);
        materials->filterMirrors(cmd,layers);
    }

    // What the shadow passes do this frame, decided once the materials have
    // seen the view, so GPU-driven frames can plan the same work up front.
    struct ShadowWork { bool relight{}, far{}, sunAll{}, patchSun{}, near{}, movingAll{}; };
    ShadowWork shadowWork(const SceneView& view) const {
        ShadowWork w;
        const auto& m=*materials;
        w.relight=!shadowReady||lastSunHour!=m.farHour;
        if(m.farRadius>0){
            w.far=true;
            w.patchSun=!m.farFinishing()&&!sunPatches.empty()&&m.farReady;
        } else if(w.relight)w.sunAll=true;
        else w.patchSun=!sunPatches.empty();
        if(m.nearRadius>0)w.near=true;
        else w.movingAll=m.movingShadow&&(w.relight||view.cameraCut||lastShadowTime!=view.seconds||lastSurface!=view.surfaceParams);
        return w;
    }

    // GPU-driven frames: the segments each view keeps, tested on the CPU, and
    // the outputs they feed.
    template<class Keep> void segments(uint32_t g,Keep keep){
        if(g==~0u)return;
        const auto& all=store->segments();
        for(const auto i:store->inSlotOrder())
            if(keep(all[i]))plan.segment(g,all[i].first,all[i].count);
    }
    glm::vec4 lodParameters(const SceneView& view,int height,float error,bool cut) const {
        if(!(error>0)||height<=0||std::abs(view.projection[2].w)<1e-6f)return {};
        return {.5f*float(height)*std::abs(view.projection[1].y),view.nearPlane,error,cut?2.f:1.f};
    }
    uint32_t sunTests(bool moving) const {
        const bool near=materials->nearRadius>0;
        uint32_t f=Culling::SunLevels;
        if(!near)f|=Culling::MatchAnimation|(moving?Culling::Moving:0u);
        if(!moving&&rays&&shadowRays&&!near)f|=Culling::SkipOpaque;
        return f;
    }
    uint32_t casters(bool moving) const {
        using P=vulkan::PartStore;
        if(materials->nearRadius>0)return P::StaticCasters|P::AnimatedCasters;
        return moving?P::AnimatedCasters:P::StaticCasters;
    }
    // `scale` turns metres into the light window's units, for the window test.
    uint32_t shadowGroup(const SceneView& view,uint32_t tests,const glm::mat4& light,float scale){
        Culling::Group g{};
        g.kind=Culling::Shadow;
        g.flags=tests;
        g.variant=view.variant;
        g.light=light;
        g.window={scale,1.f/materials->shadowRadius,0,0};
        return plan.group(g);
    }
    // Casters over cleared rectangles, then the parts of added chunks.
    void planPatches(const SceneView& view,const Patches& patches,const glm::mat4& matrix,uint32_t& clearsOut,uint32_t& addsOut,
                     Role clearRole,Role addRole){
        const auto mask=casters(false);
        if(!patches.clears.empty()){
            const auto g=shadowGroup(view,sunTests(false)|Culling::Rects,matrix,0);
            if(g!=~0u){
                auto& group=plan.groups[g];
                // Up to eight rectangles; more join the last one.
                uint32_t n=0;
                for(const auto& r:patches.clears){
                    if(n<group.rects.size())group.rects[n++]=r;
                    else{
                        auto& last=group.rects.back();
                        last={glm::min(glm::vec2(last),glm::vec2(r)),glm::max(glm::vec2(last.z,last.w),glm::vec2(r.z,r.w))};
                    }
                }
                group.window.z=float(n);
                const auto rects=group.rects;
                segments(g,[&](const Segment& s){
                    if(!(s.flags&mask))return false;
                    if(s.flags&vulkan::PartStore::Unbounded)return true;
                    const auto b=lightBounds(s,matrix);
                    return std::any_of(rects.begin(),rects.begin()+n,[&](const glm::vec4& r){return overlaps(b,r);});
                });
                clearsOut=plan.output(g,0,Culling::SlotOrder,false,clearRole,FrameTimings::SunShadow);
            }
        }
        if(!patches.chunks.empty()){
            // Added parts the map sees: placed ones over its window.
            const auto g=shadowGroup(view,sunTests(false)|Culling::Window,matrix,1.f/materials->shadowRadius);
            for(const auto chunk:patches.chunks){
                if(!store->hasChunk(chunk))continue;
                for(const auto i:store->segmentsOf(chunk)){
                    const auto& s=store->segments()[i];
                    if(!(s.flags&mask))continue;
                    if(!(s.flags&vulkan::PartStore::Unbounded)&&!overlaps(lightBounds(s,matrix),UnitSquare))continue;
                    plan.segment(g,s.first,s.count);
                }
            }
            addsOut=plan.output(g,0,Culling::SlotOrder,false,addRole,FrameTimings::SunShadow);
        }
    }
    // Segments for a rebuild over several frames, split by caster triangles.
    template<size_t N>
    void chooseSteps(std::vector<std::pair<uint32_t,uint32_t>>& list,std::array<size_t,N>& bounds,const glm::mat4& matrix,uint32_t mask){
        list.clear();
        size_t total=0;
        const auto& all=store->segments();
        for(const auto i:store->inSlotOrder()){
            const auto& s=all[i];
            if(!(s.flags&mask))continue;
            if(!(s.flags&vulkan::PartStore::Unbounded)&&!overlaps(lightBounds(s,matrix),UnitSquare))continue;
            list.emplace_back(i,s.chunk);
            total+=s.casterTriangles;
        }
        divide(list,bounds,total,[&](const auto& e){return size_t(all[e.first].casterTriangles);});
    }
    void stepSegments(uint32_t g,const std::vector<std::pair<uint32_t,uint32_t>>& list,size_t from,size_t to){
        const auto& all=store->segments();
        for(size_t j=from;j<to;++j){
            const auto& s=all[list[j].first];
            if(s.alive&&s.chunk==list[j].second)plan.segment(g,s.first,s.count);
        }
    }
    void planShadows(const SceneView& view,const ShadowWork& w){
        auto& m=*materials;
        using P=vulkan::PartStore;
        if(w.far&&m.farChunks){
            constexpr auto Steps=vulkan::Materials::FarSteps;
            if(m.farStep==0){
                farPatches.clear();
                chooseSteps(farSegments,farSegmentBounds,m.farNext.matrix,casters(false));
                farDriven=true;
            }
            const auto g=shadowGroup(view,sunTests(false)|Culling::Window,m.farNext.matrix,1.f/m.farRadius);
            stepSegments(g,farSegments,farSegmentBounds[m.farStep],farSegmentBounds[std::min(Steps,m.farStep+m.farChunks)]);
            outs.farStep=plan.output(g,0,Culling::SlotOrder,false,RoleFarStep,FrameTimings::SunShadow);
            if(m.farFinishing())planPatches(view,farPatches,m.farNext.matrix,outs.farClears,outs.farAdds,RoleFarClears,RoleFarAdds);
        }
        if(w.patchSun)planPatches(view,sunPatches,m.lightMatrix,outs.sunClears,outs.sunAdds,RoleSunClears,RoleSunAdds);
        if(w.sunAll){
            const auto g=shadowGroup(view,sunTests(false),m.lightMatrix,0);
            const auto mask=casters(false);
            segments(g,[&](const Segment& s){return (s.flags&mask)!=0;});
            outs.sunAll=plan.output(g,0,Culling::SlotOrder,false,RoleSunAll,FrameTimings::SunShadow);
        }
        if(w.movingAll){
            const auto g=shadowGroup(view,sunTests(true),m.lightMatrix,0);
            segments(g,[&](const Segment& s){return (s.flags&P::AnimatedCasters)!=0;});
            outs.movingAll=plan.output(g,0,Culling::SlotOrder,false,RoleMovingAll,FrameTimings::MovingShadow);
        }
        if(w.near){
            if(m.nearChunks){
                const auto& target=m.nearSlots[size_t(m.nearBuilding)];
                if(m.nearStep==0){
                    chooseSteps(nearSegments,nearSegmentBounds,target.matrix,P::StaticCasters);
                    nearDriven=true;
                }
                const auto g=shadowGroup(view,Culling::MatchAnimation|Culling::Window,target.matrix,1.f/m.nearCover);
                stepSegments(g,nearSegments,nearSegmentBounds[m.nearStep],nearSegmentBounds[m.nearStep+m.nearChunks]);
                outs.nearStep=plan.output(g,0,Culling::SlotOrder,false,RoleNearStep,FrameTimings::MovingShadow);
            }
            const bool reach=reachCulling(view);
            const auto g=shadowGroup(view,Culling::MatchAnimation|Culling::Moving|Culling::Window|(reach?Culling::Reach:0u),
                                     m.closeMatrix,1.f/m.nearCover);
            if(g!=~0u){
                auto& group=plan.groups[g];
                group.travel=glm::vec4(-daylight(m.nearSlots[size_t(m.nearSource)].hour).direction,0);
                if(reach){
                    gatherReceivers(view);
                    group.receivers=uint32_t(receivers.size());
                    for(size_t f=0;f<receivers.size();++f)
                        std::copy(receivers[f].planes.begin(),receivers[f].planes.end(),group.receiverPlanes.begin()+f*6);
                }
                const auto close=m.closeMatrix;
                segments(g,[&](const Segment& s){
                    return (s.flags&P::AnimatedCasters)&&((s.flags&P::Unbounded)||overlaps(lightBounds(s,close),UnitSquare));
                });
            }
            outs.nearMoving=plan.output(g,0,Culling::SlotOrder,false,RoleNearMoving,FrameTimings::MovingShadow);
        }
    }
    void planMirrors(const SceneView& view){
        const uint32_t layers=view.reflectionPlanes.x==view.reflectionPlanes.y?1u:2u;
        for(uint32_t i=0;i<layers;++i){
            const float y=view.reflectionPlanes[i];
            auto eye=view.eye;eye.y=2*y-eye.y;
            const auto vp=reflection(view,i);
            const Visibility visible(vp);
            Culling::Group g{};
            g.kind=Culling::Reflection;
            g.variant=view.variant;
            g.eye=glm::vec4(eye,y);
            std::copy(visible.planes.begin(),visible.planes.end(),g.planes.begin());
            g.depthRow=glm::row(vp,3);
            // Rippled and filtered: twice the main view's pixel error.
            g.lod=lodParameters(view,int(vulkan::Materials::mirrorHeight),view.lodPixelError*2,true);
            const auto id=plan.group(g);
            using P=vulkan::PartStore;
            segments(id,[&](const Segment& s){
                if(!(s.flags&P::Reflectables))return false;
                if(s.flags&P::Unbounded)return true;
                return s.high.y>=y-.05f&&distanceTo(s,eye)<=std::min(s.reach,95.f)&&!visible.outside(s.low,s.high);
            });
            outs.mirror[i]=plan.output(id,0,Culling::NearestFirst,occlusion!=nullptr,i?RoleMirror2:RoleMirror,FrameTimings::Mirrors);
        }
    }
    void planMain(const SceneView& view,bool prepass,bool occlude){
        const Visibility frustum(view.viewProjection);
        Culling::Group g{};
        g.kind=Culling::MainView;
        g.variant=view.variant;
        g.eye=glm::vec4(view.eye,0);
        std::copy(frustum.planes.begin(),frustum.planes.end(),g.planes.begin());
        g.depthRow=glm::row(view.viewProjection,3);
        // Use output height even with DLSS.
        g.lod=lodParameters(view,int(swap->size.height),view.lodPixelError,view.cameraCut);
        const auto id=plan.group(g);
        segments(id,[&](const Segment& s){
            return (s.flags&vulkan::PartStore::Unbounded)||(distanceTo(s,view.eye)<=s.reach&&!frustum.outside(s.low,s.high));
        });
        outs.main=plan.output(id,0,Culling::SlotOrder,occlude,RoleMain,FrameTimings::Scene);
        // The prepass nearest first; blended surfaces farthest first, coverage before blend.
        if(prepass)outs.prepass=plan.output(id,1,Culling::NearestFirst,occlude,RolePrepass,FrameTimings::Prepass);
        outs.coverage=plan.output(id,2,Culling::FarthestFirst,occlude,RoleCoverage,FrameTimings::Scene);
        outs.blend=plan.output(id,3,Culling::FarthestFirst,occlude,RoleBlend,FrameTimings::Scene);
    }

    // Part store updates staged since the last frame, then make them visible.
    void flushStore(vk::CommandBuffer cmd){
        if(!store->records)return;
        auto& staging=uploads[current];
        const auto need=std::max<vk::DeviceSize>(store->staged()+materials->staged(),256);
        if(!staging||uploadBytes[current]<need){
            uploadBytes[current]=std::max(need,uploadBytes[current]+uploadBytes[current]/2);
            staging=std::make_unique<vulkan::Buffer>(ctx,uploadBytes[current],vk::BufferUsageFlagBits::eTransferSrc,vulkan::Access::Upload);
        }
        vk::DeviceSize at=0;
        const bool stored=store->flush(cmd,*staging,at,frameCount);
        if(materials->flush(cmd,*staging,at,frameCount)||stored){
            const vk::MemoryBarrier2 written(Stage::eCopy|Stage::eClear,Mask::eTransferWrite,
                Stage::eVertexShader|Stage::eFragmentShader|Stage::eComputeShader|Stage::eDrawIndirect|Stage::eCopy|Stage::eClear,
                Mask::eShaderStorageRead|Mask::eShaderStorageWrite|Mask::eIndirectCommandRead|Mask::eTransferRead|Mask::eTransferWrite);
            cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(written));
        }
        store->release(frameCount);
        materials->release(frameCount);
        // Before this frame's set is bound: its earlier frame has finished.
        materials->streamTextures(cmd,current,frameCount,textureUploadBytes);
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
        commands.clear();open=0;
        mark(cmd,0);
        const auto temporal = history.begin(view,{int(size.width),int(size.height)},
            {int(swap->size.width),int(swap->size.height)},ctx.presentation.active());
        // Opaque depth goes first for every surface whose discards the project's
        // depth shader reproduces, so the main shader runs about once per visible
        // pixel. The prepass is sorted nearest first; the main pass keeps scene
        // order. Coverage cutouts stay out: measured, a second run of their wind
        // vertex shaders costs more than the blended pixels it would save.
        const bool prepass = materials && !(view.wireframe && pipeline->lines);
        const bool occlude = prepass && occlusion && view.occlusionCulling;
        driven = materials && culling && view.gpuDriven && prepass;
        drivenFrames[current]=driven;
        twicePrepass[current]=occlude;
        ShadowWork work;
        if (materials) {
            flushStore(cmd);
            if(!shadowReady)materials->resetFar();
            restartSwitchedRebuilds();
            materials->update(current,view,temporal,shadowRays,reflectionRays);
            work=shadowWork(view);
            outs={};
            if(driven){
                plan.clear();
                planShadows(view,work);
                if(pipeline->mirror)planMirrors(view);
                planMain(view,prepass,occlude);
                culling->record(cmd,current,plan,*store);
                releaseCpuCommands();

            } else reserveCommands();
            materials->bindRecords(current,store->records->handle());
            if(occlusion)occlusion->bind(current,{driven?culling->commands(current):indirect[current]->handle(),store->records->handle(),
                                                  store->visible->handle(),store->clusterTable->handle(),
                                                  driven?culling->draws(current):vk::Buffer{}});
        }
        mark(cmd,1);
        // After the store's flush: a grown table has a new buffer.
        cmd.bindVertexBuffers(0, store->vertices->handle(), vk::DeviceSize(0));
        cmd.bindIndexBuffer(store->indices->handle(), 0, vk::IndexType::eUint32);
        if (materials) {
            const std::array sets{materials->scenes[current],materials->skySets[current]};
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*pipeline->layout,1,sets,{});
            materials->atmosphere.record(cmd,view,*pipeline->atmosphere,work.relight);
            mark(cmd,2);
            if (work.far) recordFar(cmd,view);
            else if (work.sunAll) {
                recordSun(cmd,view,false);
                sunPatches.clear();
            } else if (work.patchSun) patchSun(cmd,view);
            mark(cmd,3);
            count(cmd,0,true);
            if (work.near) recordNear(cmd,view);
            else if (work.movingAll) {
                recordSun(cmd,view,true);
                lastShadowTime=view.seconds;
                lastSurface=view.surfaceParams;
            }
            count(cmd,0,false);
            mark(cmd,4);
            shadowReady=true;
            lastSunHour=materials->farHour;
            count(cmd,1,true);
            if(pipeline->mirror)recordMirrors(cmd,view);
            count(cmd,1,false);
            mark(cmd,5);
        } else for(uint32_t k=2;k<=5;++k)mark(cmd,k);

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
        if(!driven)lodStats={};
        const Visibility frustum(view.viewProjection);
        struct Draw { size_t part; uint32_t count, first; float distance; uint8_t level; };
        // One LOD decision per part and frame: its hysteresis lives in levels.
        // Use output height even with DLSS. The static shadow map and BLAS
        // keep LOD0 so camera movement never invalidates their geometry.
        const auto choose = [&](size_t i) {
            const auto& part = store->part(i);
            const auto level=chooseLod(part,view,int(swap->size.height),store->level(i));
            store->level(i)=level;
            const auto count=level ? part.lods[level-1].indexCount : part.indexCount;
            ++lodStats.draws[level];
            lodStats.sourceTriangles+=part.indexCount/3;
            lodStats.submittedTriangles+=count/3;
            const auto d = part.center - view.eye;
            return Draw{i,count,level ? store->lodBase()+part.lods[level-1].firstIndex : part.firstIndex,glm::dot(d,d),level};
        };
        const auto pick = [&](const Draw& d, AlphaMode mode) {
            const bool wire = view.wireframe && pipeline->lines && !store->part(d.part).solidOnly;
            return wire ? *pipeline->lines : mode==AlphaMode::Blend ? *pipeline->transparent :
                mode==AlphaMode::Coverage ? *pipeline->coverage : *pipeline->solid;
        };
        std::vector<Draw> opaque,early,coverage,transparent;
        if(!driven){
            for (size_t i=0;i<store->slots();++i) {
                if(!store->live(i))continue;
                const auto& part=store->part(i);
                if(part.variant && !(part.variant&view.variant))continue;
                if(part.drawDistance>0 && !frustum.visible(part,view.eye))continue;
                const auto flags=materials?materialOf(part):0u;
                const auto mode=AlphaMode(flags&vulkan::PartStore::AlphaBits);
                const auto d=choose(i);
                if (mode==AlphaMode::Blend) transparent.push_back(d);
                else if (mode==AlphaMode::Coverage) coverage.push_back(d);
                else {
                    opaque.push_back(d);
                    if (prepass && (flags&vulkan::PartStore::Prepass)) early.push_back(d);
                }
            }
            const auto farthest=[](const Draw& a,const Draw& b){return a.distance>b.distance||(a.distance==b.distance&&a.part>b.part);};
            std::ranges::sort(coverage,farthest);
            std::ranges::sort(transparent,farthest);
            std::ranges::sort(early,[](const Draw& a,const Draw& b){return a.distance<b.distance;});
        }
        // Material scenes write every command first: the prepass, its second
        // phase when culling, then the main pass in runs that share a pipeline.
        struct Run { vk::Pipeline pipeline; size_t first, count; };
        std::vector<Run> runs;
        const size_t firstPhase=commands.size();
        if (prepass&&!driven) for (const auto& d : early) addPart(d.part,d.level,occlude);
        const size_t secondPhase=commands.size();
        if (occlude&&!driven) for (const auto& d : early) addPart(d.part,d.level,true);
        const size_t shading=commands.size();
        if (materials&&!driven) {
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
                if(driven)drawOutput(cmd,outs.prepass);
                else issue(cmd,first,count);
                cmd.endRendering();
            };
            const auto& m = temporal.jitteredViewProjection;
            using O = vulkan::Occlusion;
            if (occlude) {
                if(driven)cullOutputs(cmd,{outs.prepass},O::LastVisible,m);
                else occlusion->cull(cmd,current,uint32_t(firstPhase),uint32_t(secondPhase-firstPhase),O::LastVisible,m);
            }
            depthPhase(firstPhase,secondPhase-firstPhase,true);
            if (occlude) {
                occlusion->build(cmd,current);
                // The final test reuses the first pyramid. Without the newly
                // visible parts it is a little farther, so it can only keep more.
                if(driven){
                    cullOutputs(cmd,{outs.prepass},O::Disoccluded,m);
                    cullOutputs(cmd,{outs.main,outs.coverage,outs.blend},O::Final,m);
                } else {
                    occlusion->cull(cmd,current,uint32_t(secondPhase),uint32_t(shading-secondPhase),O::Disoccluded,m);
                    occlusion->cull(cmd,current,uint32_t(shading),uint32_t(finished-shading),O::Final,m);
                }
                depthPhase(secondPhase,shading-secondPhase,false);
            }
            depth.loadOp = vk::AttachmentLoadOp::eLoad;
        }
        mark(cmd,6);
        cmd.beginRendering(rendering);
        count(cmd,2,true);
        if (materials) {
            cmd.pushConstants(*pipeline->layout, vulkan::ShaderStages, 0, sizeof(push), &push);
            if(driven){
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->solid);
                drawOutput(cmd,outs.main);
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->coverage);
                drawOutput(cmd,outs.coverage);
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->transparent);
                drawOutput(cmd,outs.blend);
            } else for (const auto& r : runs) {
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, r.pipeline);
                issue(cmd,r.first,r.count);
            }
        } else {
            vk::Pipeline bound{};
            for (const auto& d : opaque) {
                const auto& part = store->part(d.part);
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
        mark(cmd,7);
        if (compositor) compositor->finish(cmd,current,*swap,*image.view,view,temporal,*pipeline,atlas.get());
        mark(cmd,8);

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
        if(!commands.empty())indirect[current]->write(commands.data(),commands.size()*Stride);
        if(!driven&&materials)lastCommands=commands.size();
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
        if (!materials && view.rotations.size() != store->baseParts()) {
            throw std::invalid_argument("Each mesh part requires one rotation");
        }
        if (!prepare(window.pixelSize())) return false;
        swap->setPeak(ctx,std::clamp(view.hdrPeakNits,400.f,4000.f));
        auto& frame = frames[current];
        frame.wait(*ctx.device);
        collect();
        ++frameCount;
        store->recycle(frameCount);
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
bool Renderer::rayScene() const { return impl_->rayScene; }
bool Renderer::usingDlss() const { return impl_->ctx.presentation.active() && !impl_->ctx.presentation.fsrActive(); }
DisplayOutput Renderer::displayOutput() const {return impl_->swap?impl_->swap->output:DisplayOutput::SDR;}
void Renderer::displayChanged(){impl_->rebuild=true;}
void Renderer::reloadShaders(const std::filesystem::path& directory) { impl_->reloadShaders(directory); }
void Renderer::reloadScene(const Mesh& mesh) { impl_->reloadScene(mesh); }
void Renderer::reloadAtlas(const std::filesystem::path& image) { impl_->reloadAtlas(image); }
uint32_t Renderer::addChunk(std::span<const DrawRange> parts) { return impl_->addChunk(parts); }
uint32_t Renderer::addChunk(const GeometryUpload& geometry, std::span<const DrawRange> parts) { return impl_->addChunk(geometry,parts); }
void Renderer::removeChunk(uint32_t chunk) { impl_->removeChunk(chunk); }
GeometryPlace Renderer::addGeometry(const GeometryUpload& geometry) { return impl_->addGeometry(geometry); }
void Renderer::removeGeometry(uint32_t id) { impl_->store->removeGeometry(id,impl_->frameCount); }
size_t Renderer::uploadedGeometry() const { return impl_->store->geometryCount(); }
size_t Renderer::streamedParts() const { return impl_->store->streamedParts(); }
uint32_t Renderer::addTexture(Texture texture) { return impl_->sceneMaterials().addTexture(std::move(texture)); }
void Renderer::removeTexture(uint32_t slot) { impl_->sceneMaterials().removeTexture(slot,impl_->frameCount); }
bool Renderer::textureReady(uint32_t slot) const { return impl_->sceneMaterials().textureReady(slot); }
TextureStreaming Renderer::textureStreaming() const {
    if (!impl_->materials) return {};
    const auto& m=*impl_->materials;
    return {m.addedTextures(),m.pendingTextures(),m.addedBytes()};
}
uint32_t Renderer::addMaterial(const Material& material) { return impl_->addMaterial(material); }
void Renderer::removeMaterial(uint32_t material) { impl_->removeMaterial(material); }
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
