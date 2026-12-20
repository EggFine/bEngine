#include "Renderer/Renderer.hpp"
#include "Renderer/LodSelection.hpp"
#include "RHI/Vulkan/Pipeline.hpp"
#include "RHI/Vulkan/Materials.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "RHI/Vulkan/Compositor.hpp"
#include "RHI/Vulkan/RayScene.hpp"

#include <array>
#include <algorithm>
#include <limits>
#include <glm/gtc/matrix_access.hpp>
#include <stdexcept>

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
                Layout from, Stage before, vk::AccessFlags2 writes, Layout to, vk::PipelineStageFlags2 after,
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
    std::array<Frame, vulkan::FramesInFlight> frames;
    uint32_t current{};
    Extent lastSize{};
    bool rebuild{true};
    bool rayCapable{};
    bool shadowRays{},reflectionRays{};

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
        if (!mesh.materials.empty()) materials = std::make_unique<vulkan::Materials>(
            ctx,mesh,rays?rays->handle():vk::AccelerationStructureKHR{});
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
                ctx,mesh,next?next->handle():vk::AccelerationStructureKHR{});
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
        shadowReady=false;
        history.invalidate();
    }

    void reloadScene(const Mesh& mesh) {
        validate(mesh);
        if (mesh.materials.empty() || !materials) throw std::invalid_argument("Reload expects a material scene");
        const auto before=ctx.validation.errors.load();
        auto parts=mesh.parts;
        std::vector<uint8_t> freshLevels(parts.size());
        auto vertices=vulkan::uploadMesh(ctx,mesh,rayCapable);
        std::unique_ptr<vulkan::RayScene> acceleration;
        if (ctx.rayQueries) acceleration=std::make_unique<vulkan::RayScene>(ctx,mesh,*vertices);
        auto surfaces=std::make_unique<vulkan::Materials>(
            ctx,mesh,acceleration?acceleration->handle():vk::AccelerationStructureKHR{});
        if (ctx.validation.errors.load()!=before) throw std::runtime_error("Replacement scene failed GPU validation");
        // Layouts are structurally identical. The old BLAS outlives its descriptors.
        vulkan::check(ctx.presentation.wsi.idle(*ctx.device),"Wait for scene swap");
        geometry.swap(vertices);
        materials.swap(surfaces);
        rays.swap(acceleration);
        ranges.swap(parts);
        levels.swap(freshLevels);
        lodBase=uint32_t(mesh.indices.size());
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
        lastSize = extent;
        rebuild = false;
        return true;
    }

    // Foliage moves independently of the sun. Updating its smaller map leaves
    // the static geometry and the ray acceleration structure untouched.
    void recordSun(vk::CommandBuffer cmd,const SceneView& view,bool moving) {
        const auto& map = moving ? *materials->movingShadow : *materials->shadow;
        const auto dim = moving ? materials->dynamicSize : vulkan::Materials::shadowSize;
        const bool near=moving&&materials->nearRadius>0;
        const auto& light=moving?materials->closeMatrix:materials->lightMatrix;
        transition(cmd,map.image(),Aspect::eDepth,shadowReady ? Layout::eDepthStencilReadOnlyOptimal : Layout::eUndefined,
                   shadowReady ? Stage::eFragmentShader : Stage::eNone,shadowReady ? Mask::eShaderSampledRead : Mask::eNone,
                   Layout::eDepthStencilAttachmentOptimal,Stage::eEarlyFragmentTests|Stage::eLateFragmentTests,
                   Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite);
        vk::RenderingAttachmentInfo depth;
        depth.imageView = map.view();
        depth.imageLayout = Layout::eDepthStencilAttachmentOptimal;
        depth.loadOp = vk::AttachmentLoadOp::eClear;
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
        vulkan::Push push{light,view.surfaceParams,glm::vec4(view.eye,view.seconds),{}};
        for (const auto& part : ranges) {
            if(part.skipShadow || (part.variant && !(part.variant&view.variant)))continue;
            if (materials->unlit[part.material] || materials->alpha[part.material] == AlphaMode::Blend) continue;
            if(!near&&materials->animated[part.material]!=moving)continue;
            if(near&&part.drawDistance>0&&!materials->animated[part.material]){
                // Test only light-space X/Y. Off-camera geometry can cast
                // a shadow onto a visible receiver from far up the light ray.
                const glm::vec2 pos=light*glm::vec4(part.center,1);
                const float limit=1.f+(part.radius+.42f)/materials->nearRadius;
                if(std::abs(pos.x)>limit||std::abs(pos.y)>limit)continue;
            }
            if(!moving&&rays&&shadowRays&&!materials->nearRadius&&materials->alpha[part.material]==AlphaMode::Opaque)continue;
            push.originHeight=part.originHeight;
            push.screen.z=part.placement.x;push.screen.w=part.placement.y;
            cmd.pushConstants(*pipeline->layout,vulkan::ShaderStages,0,sizeof(push),&push);
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*pipeline->layout,1,
                                   materials->sets[part.material],{});
            // The district covers hundreds of metres in one shadow atlas.
            // Sub-texel foliage details need not be rasterized at LOD0.
            if(!near && part.drawDistance>0 && part.lods[0].indexCount && part.lods[0].error<.035f)
                cmd.drawIndexed(part.lods[0].indexCount,1,lodBase+part.lods[0].firstIndex,0,0);
            else cmd.drawIndexed(part.indexCount,1,part.firstIndex,0,0);
        }
        cmd.endRendering();
        transition(cmd,map.image(),Aspect::eDepth,Layout::eDepthStencilAttachmentOptimal,Stage::eAllGraphics,
                   Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,
                   Stage::eFragmentShader,Mask::eShaderSampledRead);
    }

    // The two captures share a single atlas. Neither pass touches the HUD, motion
    // targets, or the temporal history of the player's camera.
    void recordMirrors(vk::CommandBuffer cmd,const SceneView& view){
        constexpr auto width=vulkan::Materials::mirrorWidth,height=vulkan::Materials::mirrorHeight;
        const auto& target=*materials->mirrorColor;
        const auto& z=*materials->mirrorDepth;
        const uint32_t layers=view.reflectionPlanes.x==view.reflectionPlanes.y?1u:2u;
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
            const float y=view.reflectionPlanes[i];
            auto eye=view.eye;eye.y=2*y-eye.y;
            glm::mat4 flip(1.f);flip[1][1]=-1;flip[3][1]=2*y;
            glm::mat4 guard(1.f);guard[0][0]=guard[1][1]=.88f;
            const auto vp=guard*view.viewProjection*flip;
            const Visibility visible(vp);
            vulkan::Push push{vp,view.surfaceParams,{eye,view.seconds},{y,float(i),0,0}};
            cmd.setViewport(0,vk::Viewport(0,float(height*i),float(width),float(height),0,1));
            cmd.setScissor(0,vk::Rect2D({0,int(height*i)},{width,height}));
            uint32_t bound=~0u;
            for(const auto& p:ranges){
                if(p.variant && !(p.variant&view.variant))continue;
                if(!materials->reflectable[p.material]||p.center.y+p.radius<y-.05f)continue;
                if(p.drawDistance>0){
                    if(!visible.visible(p,eye))continue;
                    const float limit=std::min(95.f,p.radius*190.f)+p.radius;
                    const auto d=p.center-eye;
                    if(glm::dot(d,d)>limit*limit)continue;
                }
                if(bound!=p.material){
                    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*pipeline->layout,1,materials->sets[p.material],{});
                    bound=p.material;
                }
                push.originHeight=p.originHeight;
                push.screen.z=p.placement.x;push.screen.w=p.placement.y;
                cmd.pushConstants(*pipeline->layout,vulkan::ShaderStages,0,sizeof(push),&push);
                const auto& lod=p.lods[p.lods[1].indexCount?1:0];
                if(lod.indexCount)cmd.drawIndexed(lod.indexCount,1,lodBase+lod.firstIndex,0,0);
                else cmd.drawIndexed(p.indexCount,1,p.firstIndex,0,0);
            }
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
        const vk::DeviceSize offset = 0;
        const auto buffer = geometry->handle();
        cmd.bindVertexBuffers(0, buffer, offset);
        cmd.bindIndexBuffer(buffer, indexOffset, vk::IndexType::eUint32);
        const auto temporal = history.begin(view,{int(size.width),int(size.height)},
            {int(swap->size.width),int(swap->size.height)},ctx.presentation.active());
        if (materials) {
            materials->update(current,view,temporal,shadowRays,reflectionRays);
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*pipeline->layout,2,materials->skySets[current],{});
            const bool relight=!shadowReady || lastSunHour != materials->farHour;
            materials->atmosphere.record(cmd,view,*pipeline->atmosphere,relight);
            if (relight) recordSun(cmd,view,false);
            if (materials->movingShadow && (materials->nearRadius>0 || relight || view.cameraCut || lastShadowTime!=view.seconds || lastSurface!=view.surfaceParams)) {
                recordSun(cmd,view,true);
                lastShadowTime=view.seconds;
                lastSurface=view.surfaceParams;
            }
            shadowReady=true;
            lastSunHour=materials->farHour;
            if(pipeline->mirror)recordMirrors(cmd,view);
        }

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
        cmd.beginRendering(rendering);
        cmd.setViewport(0, vk::Viewport(0, 0, w, h, 0, 1));
        cmd.setScissor(0, rendering.renderArea);
        const bool srgb = swap->format == vk::Format::eB8G8R8A8Srgb || swap->format == vk::Format::eR8G8B8A8Srgb;
        vulkan::Push push{temporal.jitteredViewProjection, {}, glm::vec4(view.eye, view.seconds),
                          {w, h, srgb ? 0.0f : 1.0f, 0.0f}};
        push.rotation = view.surfaceParams;
        vk::Pipeline bound{};
        lodStats={};
        const Visibility frustum(view.viewProjection);
        const auto drawPart = [&](size_t i, AlphaMode mode) {
            const auto& part = ranges[i];
            const bool wire = view.wireframe && pipeline->lines && !part.solidOnly;
            const auto next=wire ? *pipeline->lines : mode==AlphaMode::Blend ? *pipeline->transparent :
                mode==AlphaMode::Coverage ? *pipeline->coverage : *pipeline->solid;
            if (bound != next) {
                cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, next);
                bound = next;
            }
            if (materials) {
                cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*pipeline->layout,1,
                                       materials->sets[part.material],{});
            } else {
                const auto q = view.rotations[i];
                push.rotation = {q.x, q.y, q.z, q.w};
            }
            push.screen.z = part.drawDistance>0 ? part.placement.x : (srgb ? 0.f : 1.f);
            push.screen.w = part.drawDistance>0 ? part.placement.y : (view.wireframe && pipeline->lines ? 1.0f : 0.0f);
            push.originHeight=part.originHeight;
            cmd.pushConstants(*pipeline->layout, vulkan::ShaderStages, 0, sizeof(push), &push);
            // Use output height even with DLSS. The static shadow map and BLAS
            // keep LOD0 so camera movement never invalidates their geometry.
            const auto level=chooseLod(part,view,int(swap->size.height),levels[i]);
            levels[i]=level;
            const auto count=level ? part.lods[level-1].indexCount : part.indexCount;
            const auto first=level ? lodBase+part.lods[level-1].firstIndex : part.firstIndex;
            ++lodStats.draws[level];
            lodStats.sourceTriangles+=part.indexCount/3;
            lodStats.submittedTriangles+=count/3;
            cmd.drawIndexed(count, 1, first, 0, 0);
        };
        std::vector<std::pair<float,size_t>> coverage,transparent;
        for (size_t i=0;i<ranges.size();++i) {
            if(ranges[i].variant && !(ranges[i].variant&view.variant))continue;
            if(ranges[i].drawDistance>0 && !frustum.visible(ranges[i],view.eye))continue;
            const auto mode=materials?materials->alpha[ranges[i].material]:AlphaMode::Opaque;
            if (mode==AlphaMode::Blend||mode==AlphaMode::Coverage) {
                const auto d = ranges[i].center - view.eye;
                (mode==AlphaMode::Coverage?coverage:transparent).emplace_back(glm::dot(d,d),i);
            } else drawPart(i,mode);
        }
        std::sort(coverage.rbegin(),coverage.rend());
        for (const auto& entry : coverage) drawPart(entry.second,AlphaMode::Coverage);
        std::sort(transparent.rbegin(),transparent.rend());
        for (const auto& entry : transparent) drawPart(entry.second,AlphaMode::Blend);
        const auto& air=view.environment;
        const float rain=std::clamp(air.weather.state.rain*air.rainVisibility,0.f,1.f);
        if(materials&&air.enabled&&rain>.0001f){
            push.rotation.x=rain;
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline->rain);
            cmd.pushConstants(*pipeline->layout,vulkan::ShaderStages,0,sizeof(push),&push);
            cmd.draw(6u*uint32_t(38500*rain),1,0,0);
        }
        if (!compositor && atlas && !view.overlay.empty()) {
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, *pipeline->overlay);
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *pipeline->layout, 0, atlas->set, {});
            for (const auto& sprite : view.overlay) {
                const std::array ui{sprite.rect, sprite.uv, push.screen,sprite.tint,sprite.effect,sprite.params};
                cmd.pushConstants(*pipeline->layout, vulkan::ShaderStages, 0, sizeof(ui), ui.data());
                cmd.draw(6,1,0,0);
            }
        }
        cmd.endRendering();
        if (compositor) compositor->finish(cmd,current,*swap,*image.view,view,temporal,*pipeline,atlas.get());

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

    bool draw(const SceneView& view, const char* capture) {
        if (!materials && view.rotations.size() != ranges.size()) {
            throw std::invalid_argument("Each mesh part requires one rotation");
        }
        if (!prepare(window.pixelSize())) return false;
        swap->setPeak(ctx,std::clamp(view.hdrPeakNits,400.f,4000.f));
        auto& frame = frames[current];
        frame.wait(*ctx.device);
        if (ctx.presentation.generationRequested()) {
            ctx.device->resetCommandPool(*frame.pool);
            ctx.presentation.beginRendering(view.interpolateScene);
            record(frame,{},view);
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
        record(frame, image, view);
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
Extent Renderer::renderSize() const {
    if (!impl_->swap) return {};
    const auto s = impl_->swap->renderSize;
    return {int(s.width), int(s.height)};
}
bool Renderer::draw(const SceneView& view, const char* capturePath) { return impl_->draw(view, capturePath); }

} // namespace be
