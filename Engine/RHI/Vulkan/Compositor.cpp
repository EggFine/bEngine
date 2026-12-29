#include "RHI/Vulkan/Compositor.hpp"
#include <array>
#include <algorithm>

#include "Renderer/Daylight.hpp"
#include "RHI/Presentation/DisplayFrame.hpp"

namespace be::vulkan {
namespace {

using Layout = vk::ImageLayout;
using Stage = vk::PipelineStageFlagBits2;
using Mask = vk::AccessFlagBits2;
using Aspect = vk::ImageAspectFlagBits;

struct Constants {
    glm::mat4 clipToPrevious;
    glm::vec4 render, output, flags, custom;
};
static_assert(sizeof(Constants)==128);

void barrier(vk::CommandBuffer cmd, const ImageResource& image, Aspect aspect, Layout from, Layout to,
             vk::PipelineStageFlags2 src, vk::AccessFlags2 wrote,
             vk::PipelineStageFlags2 dst, vk::AccessFlags2 read) {
    const vk::ImageMemoryBarrier2 dependency(src,wrote,dst,read,from,to,VK_QUEUE_FAMILY_IGNORED,
        VK_QUEUE_FAMILY_IGNORED,image.image(),{aspect,0,1,0,1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(dependency));
}

void sample(vk::CommandBuffer cmd,const ImageResource& image,bool depth=false) {
    barrier(cmd,image,depth?Aspect::eDepth:Aspect::eColor,
        depth?Layout::eDepthStencilAttachmentOptimal:Layout::eColorAttachmentOptimal,
        Layout::eShaderReadOnlyOptimal,Stage::eAllGraphics,
        depth ? Mask::eDepthStencilAttachmentWrite|Mask::eColorAttachmentWrite : Mask::eColorAttachmentWrite,
        Stage::eFragmentShader|Stage::eComputeShader,Mask::eShaderSampledRead);
}

void start(vk::CommandBuffer cmd, vk::ImageView target, vk::Extent2D size, const ImageResource* image) {
    if (image) barrier(cmd,*image,Aspect::eColor,Layout::eUndefined,Layout::eColorAttachmentOptimal,
        Stage::eNone,Mask::eNone,Stage::eColorAttachmentOutput,Mask::eColorAttachmentWrite);
    vk::RenderingAttachmentInfo dst;
    dst.imageView = target;
    dst.imageLayout = Layout::eColorAttachmentOptimal;
    dst.loadOp = vk::AttachmentLoadOp::eClear;
    dst.storeOp = vk::AttachmentStoreOp::eStore;
    dst.clearValue.color = vk::ClearColorValue(std::array{0.f,0.f,0.f,0.f});
    vk::RenderingInfo pass;
    pass.renderArea = vk::Rect2D({0,0},size);
    pass.layerCount = 1;
    pass.setColorAttachments(dst);
    cmd.beginRendering(pass);
    cmd.setViewport(0,vk::Viewport(0,0,float(size.width),float(size.height),0,1));
    cmd.setScissor(0,pass.renderArea);
}

vk::UniquePipeline fullscreen(vk::Device device,PipelineCache& cache,vk::PipelineLayout layout,vk::Format format,
                              vk::ShaderModule vert,const std::filesystem::path& file) {
    auto fragment = loadShader(device,file);
    const std::array stages{
        vk::PipelineShaderStageCreateInfo({},vk::ShaderStageFlagBits::eVertex,vert,"main"),
        vk::PipelineShaderStageCreateInfo({},vk::ShaderStageFlagBits::eFragment,*fragment,"main")
    };
    const vk::PipelineVertexInputStateCreateInfo input;
    const vk::PipelineInputAssemblyStateCreateInfo assembly({},vk::PrimitiveTopology::eTriangleList);
    const vk::PipelineViewportStateCreateInfo viewport({},1,nullptr,1,nullptr);
    vk::PipelineRasterizationStateCreateInfo raster;
    raster.lineWidth = 1.f;
    vk::PipelineMultisampleStateCreateInfo msaa({},vk::SampleCountFlagBits::e1);
    vk::PipelineColorBlendAttachmentState write;
    write.colorWriteMask = vk::ColorComponentFlags(0xf);
    vk::PipelineColorBlendStateCreateInfo blend;
    blend.setAttachments(write);
    const std::array dynamic{vk::DynamicState::eViewport,vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dynamicState({},dynamic);
    vk::PipelineRenderingCreateInfo formats;
    formats.setColorAttachmentFormats(format);
    vk::GraphicsPipelineCreateInfo info;
    info.setStages(stages);
    info.pNext = &formats;
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &msaa;
    info.pDynamicState = &dynamicState;
    info.pColorBlendState = &blend;
    info.layout = layout;
    return cache.graphics(info);
}

constexpr auto ShotFormat = vk::Format::eR8G8B8A8Srgb;

} // namespace

Shot::Shot(Context& ctx,vk::Extent2D extent)
    : size(extent), image(ctx,extent,ShotFormat,vk::ImageUsageFlagBits::eColorAttachment|vk::ImageUsageFlagBits::eTransferSrc,
                          vk::SampleCountFlagBits::e1),
      pixels(ctx,vk::DeviceSize(extent.width)*extent.height*4,vk::BufferUsageFlagBits::eTransferDst,Access::Readback) {}

Compositor::Compositor(Context& ctx,const Swapchain& swap,const std::filesystem::path& shaders) : ctx_(ctx) {
    const auto device = *ctx.device;
    vk::SamplerCreateInfo sampler;
    sampler.addressModeU = sampler.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    point_ = device.createSamplerUnique(sampler);
    sampler.minFilter = sampler.magFilter = vk::Filter::eLinear;
    linear_ = device.createSamplerUnique(sampler);

    const auto type = vk::DescriptorType::eCombinedImageSampler;
    const auto stage = vk::ShaderStageFlagBits::eFragment;
    const std::array bindings{vk::DescriptorSetLayoutBinding(0,type,1,stage),
                              vk::DescriptorSetLayoutBinding(1,type,1,stage),
                              vk::DescriptorSetLayoutBinding(2,type,1,stage)};
    descriptors_ = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
    constexpr uint32_t count = FramesInFlight * 3;
    const vk::DescriptorPoolSize poolSize(type,count*3);
    pool_ = device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},count,1,&poolSize));
    const std::vector<vk::DescriptorSetLayout> layouts(count,*descriptors_);
    sets_ = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool_,layouts));

    for (uint32_t i=0;i<FramesInFlight;++i) {
        const auto& t = swap.targets[i];
        const auto link = [&](uint32_t pass,const ImageResource& first,const ImageResource& second,bool depth=false) {
            const auto set = sets_[3*i+pass];
            const vk::DescriptorImageInfo a(depth?*point_:*linear_,first.view(),Layout::eShaderReadOnlyOptimal);
            const vk::DescriptorImageInfo b(*point_,second.view(),Layout::eShaderReadOnlyOptimal);
            const vk::DescriptorImageInfo depthMap(*point_,t.readableDepth().view(),Layout::eShaderReadOnlyOptimal);
            const std::array writes{vk::WriteDescriptorSet(set,0,0,1,type,&a),
                                    vk::WriteDescriptorSet(set,1,0,1,type,&b),
                                    vk::WriteDescriptorSet(set,2,0,1,type,&depthMap)};
            device.updateDescriptorSets(writes,{});
        };
        link(0,t.readableDepth(),t.readableDepth(),true);
        link(1,t.upscaled?*t.upscaled:*t.hdr,*t.motion);
        link(2,*t.hudless,*t.ui);
    }
    const vk::PushConstantRange constants(ShaderStages,0,sizeof(Constants));
    layout_ = device.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(*descriptors_)
                                                  .setPushConstantRanges(constants));
    auto vert = loadShader(device,shaders/"Post.vertex.spv");
    motion_ = fullscreen(device,ctx.cache,*layout_,MotionFormat,*vert,shaders/"Motion.fragment.spv");
    tone_ = fullscreen(device,ctx.cache,*layout_,swap.sceneOutput,*vert,shaders/"Post.fragment.spv");
    if(swap.sceneOutput!=ShotFormat)plain_ = fullscreen(device,ctx.cache,*layout_,ShotFormat,*vert,shaders/"Post.fragment.spv");
    combine_ = fullscreen(device,ctx.cache,*layout_,swap.format,*vert,shaders/"Composite.fragment.spv");
    ctx.log.info("FP16 scene {}x{} | RG16F motion + depth | UI and HUD-less {}x{} | {} output",
        swap.renderSize.width,swap.renderSize.height,swap.size.width,swap.size.height,
        swap.output==DisplayOutput::HDR10?"HDR10 PQ":swap.output==DisplayOutput::ScRGB?"FP16 scRGB":"SDR");
}

void Compositor::finish(vk::CommandBuffer cmd,uint32_t slot,const Swapchain& swap,vk::ImageView backBuffer,
                        const SceneView& view,const TemporalFrame& frame,const Pipeline& pipeline,const Atlas* atlas,
                        const Pictures& pictures,const Shot* shot,PassTimer& timer) const {
    const auto& target = swap.targets[slot];
    const auto size = swap.size;
    const auto render = swap.renderSize;
    const bool srgb = swap.format==vk::Format::eB8G8R8A8Srgb || swap.format==vk::Format::eR8G8B8A8Srgb;
    Constants params{frame.clipToPrevious,
        {float(render.width),float(render.height),frame.jitterPixels.x,frame.jitterPixels.y},
        {float(size.width),float(size.height),view.exposureEV,float(!view.overlay.empty())},
        {float(!srgb),float(frame.reset),float(view.showMotion),daylight(view.solarHour).day},view.postParams};
    const auto first=params;

    const auto draw = [&](uint32_t pass,vk::Pipeline program) {
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,program);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*layout_,0,sets_[slot*3+pass],{});
        cmd.pushConstants(*layout_,ShaderStages,0,sizeof(params),&params);
        cmd.draw(3,1,0,0);
        cmd.endRendering();
    };
    sample(cmd,*target.hdr);
    sample(cmd,target.readableDepth(),true);
    if (!pipeline.writesMotion) {
        start(cmd,target.motion->view(),render,target.motion.get());
        draw(0,*motion_);
    }
    sample(cmd,*target.motion);
    timer.cut(cmd,FrameTimings::Motion);

    constexpr auto read = Layout::eShaderReadOnlyOptimal;
    FrameResources resources{
        {target.hdr.get(),HdrFormat,read,render,ColorUse},
        {&target.readableDepth(),ctx_.depthFormat,read,render,DepthUse},
        {target.motion.get(),MotionFormat,read,render,ColorUse},
        {target.upscaled.get(),HdrFormat,Layout::eGeneral,size,ScaleUse},
        {target.hudless.get(),swap.sceneOutput,read,size,ColorUse},
        {target.ui.get(),UiFormat,read,size,ColorUse},view,frame};
    if (!swap.external) {
    if (target.upscaled) {
        barrier(cmd,*target.upscaled,Aspect::eColor,Layout::eUndefined,Layout::eGeneral,
                Stage::eNone,Mask::eNone,Stage::eAllCommands,Mask::eMemoryWrite|Mask::eMemoryRead);
        // The NGX feature is shared by the two frame slots. Its scratch
        // buffers (including transfer clears) are not part of our image barriers.
        constexpr auto ngxStages = Stage::eComputeShader | Stage::eAllTransfer;
        const vk::MemoryBarrier2 ngx(ngxStages, Mask::eMemoryWrite, ngxStages,
                                     Mask::eMemoryRead | Mask::eMemoryWrite);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(ngx));
        ctx_.presentation.evaluate(cmd,resources);
        barrier(cmd,*target.upscaled,Aspect::eColor,Layout::eGeneral,read,Stage::eAllCommands,
                Mask::eMemoryWrite,Stage::eFragmentShader,Mask::eShaderSampledRead);
    } else if (ctx_.presentation.generationRequested()) {
        ctx_.presentation.evaluate(cmd,resources);
    }
    if(target.upscaled)timer.cut(cmd,FrameTimings::Upscale);
    if(swap.output!=DisplayOutput::SDR){
        // Motion has already consumed the reset flag. Scene and UI remain
        // linear until the last pass encodes the monitor-specific signal.
        params.flags.x=swap.output==DisplayOutput::HDR10?2.f:3.f;
        params.flags.y=std::clamp(view.hdrPeakNits,400.f,4000.f);
        params.flags.w=std::clamp(view.uiWhiteNits,80.f,400.f);
        params.render.w=std::clamp(view.hdrPaperWhite,100.f,400.f);
    }
    params.clipToPrevious=displayFrame(view,frame.jitterPixels,first.flags.w);
    start(cmd,target.hudless->view(),size,target.hudless.get());
    draw(1,*tone_);
    sample(cmd,*target.hudless);
    timer.cut(cmd,FrameTimings::Tone);

    } else {
        ctx_.presentation.evaluate(cmd,resources); // Publish constants before the D3D12 evaluation.
    }
    if (shot) {
        const auto display=params;
        params=first;
        params.clipToPrevious=displayFrame(view,frame.jitterPixels,first.flags.w,false); // No preview,
        params.custom=glm::vec4(0);         // blur or grain.
        params.output={float(shot->size.width),float(shot->size.height),view.exposureEV,0};
        params.flags={0,0,0,first.flags.w};
        start(cmd,shot->image.view(),shot->size,&shot->image);
        draw(1,plain_?*plain_:*tone_);
        barrier(cmd,shot->image,Aspect::eColor,Layout::eColorAttachmentOptimal,Layout::eTransferSrcOptimal,
                Stage::eColorAttachmentOutput,Mask::eColorAttachmentWrite,Stage::eCopy,Mask::eTransferRead);
        cmd.copyImageToBuffer(shot->image.image(),Layout::eTransferSrcOptimal,shot->pixels.handle(),
            vk::BufferImageCopy(0,0,0,{Aspect::eColor,0,0,1},{},{shot->size.width,shot->size.height,1}));
        const vk::MemoryBarrier2 host(Stage::eCopy,Mask::eTransferWrite,Stage::eHost,Mask::eHostRead);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(host));
        params=display;
    }
    if(shot)timer.cut(cmd,FrameTimings::SnapshotCopy);
    // Each slot owns its UI image. Once cleared, an empty overlay can
    // reuse it in shader-read layout. An external SDK owns its transitions.
    const bool blank=!atlas||view.overlay.empty();
    if(swap.external||!blank||!clearUi_[slot]){
        // Linear, premultiplied UI at output resolution. It is never fed to DLSS SR.
        start(cmd,target.ui->view(),size,target.ui.get());
        if (!blank) {
            cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,*pipeline.overlay);
            vk::DescriptorSet bound;
            for (const auto& sprite : view.overlay) {
                const auto set=sprite.picture ? pictures.set(sprite.picture) : atlas->set;
                if (!set) continue;
                if (set!=bound) cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*pipeline.layout,0,bound=set,{});
                const std::array ui{sprite.rect,sprite.uv,glm::vec4(float(size.width),float(size.height),0,0),
                                    sprite.tint,sprite.effect,sprite.params};
                cmd.pushConstants(*pipeline.layout,ShaderStages,0,sizeof(ui),ui.data());
                cmd.draw(6,1,0,0);
            }
        }
        cmd.endRendering();
        sample(cmd,*target.ui);
        timer.cut(cmd,FrameTimings::UI);
        clearUi_[slot]=blank&&!swap.external;
    }
    if(swap.external){
        ctx_.presentation.tagPresentation(cmd,slot,resources);
        return;
    }
    start(cmd,backBuffer,size,nullptr);
    draw(2,*combine_);
    timer.end(FrameTimings::Composite,FrameTimings::Post+1);
}

} // namespace be::vulkan
