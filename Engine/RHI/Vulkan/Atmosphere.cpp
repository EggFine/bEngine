#include "RHI/Vulkan/Atmosphere.hpp"
#include "RHI/Vulkan/Pipeline.hpp"
#include "Environment/Irradiance.hpp"
#include "Environment/CloudField.hpp"
#include <chrono>
#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>

#include "RHI/Vulkan/PassTimer.hpp"

namespace be::vulkan {
namespace {
using Stage=vk::PipelineStageFlagBits2;
using Mask=vk::AccessFlagBits2;
using Layout=vk::ImageLayout;
using Use=vk::ImageUsageFlagBits;
constexpr auto color=vk::ImageAspectFlagBits::eColor;
constexpr auto one=vk::SampleCountFlagBits::e1;
void barrier(vk::CommandBuffer cmd,vk::Image image,Layout old,Layout next,
             Stage src,vk::AccessFlags2 read,Stage dst,vk::AccessFlags2 write,uint32_t levels=1){
    vk::ImageMemoryBarrier2 b(src,read,dst,write,old,next,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,
                              image,{color,0,levels,0,1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
}
// The data holds every level, the largest first.
std::unique_ptr<ImageResource> volume(Context& ctx,glm::ivec3 size,std::span<const uint8_t> data,uint32_t levels=1){
    std::vector<vk::BufferImageCopy> regions;
    size_t bytes=0;
    for(uint32_t level=0;level<levels;++level){
        const auto side=glm::max(size>>int(level),glm::ivec3(1));
        regions.emplace_back(bytes,0,0,vk::ImageSubresourceLayers(color,level,0,1),vk::Offset3D{},vk::Extent3D(side.x,side.y,side.z));
        bytes+=size_t(side.x)*side.y*side.z*4;
    }
    if(glm::any(glm::lessThanEqual(size,glm::ivec3(0)))||data.size()!=bytes)
        throw std::invalid_argument("Invalid environment volume");
    auto out=std::make_unique<ImageResource>(ctx,vk::Extent2D(size.x,size.y),vk::Format::eR8G8B8A8Unorm,
        Use::eTransferDst|Use::eSampled,one,levels,size.z);
    Buffer staging(ctx,data.size_bytes(),vk::BufferUsageFlagBits::eTransferSrc,Access::Upload);
    staging.write(data.data(),data.size_bytes());
    upload(ctx,[&](vk::CommandBuffer cmd){
        barrier(cmd,out->image(),Layout::eUndefined,Layout::eTransferDstOptimal,
            Stage::eNone,Mask::eNone,Stage::eCopy,Mask::eTransferWrite,levels);
        cmd.copyBufferToImage(staging.handle(),out->image(),Layout::eTransferDstOptimal,regions);
        barrier(cmd,out->image(),Layout::eTransferDstOptimal,Layout::eShaderReadOnlyOptimal,
            Stage::eCopy,Mask::eTransferWrite,Stage::eFragmentShader,Mask::eShaderSampledRead,levels);
    });
    return out;
}
}
Atmosphere::Atmosphere(Context& ctx,const Mesh& mesh){
    const auto start=std::chrono::steady_clock::now();
    std::string storage;
    const auto texels=ctx.cache.cloudField(storage);
    noise=volume(ctx,glm::ivec3(CloudFieldSize),texels,CloudFieldLevels);
    ctx.log.info("Cloud field | {} | {:.2f} ms including upload",storage.empty()?"generated":"cached",
                 std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
    if(mesh.irradiance){
        const auto& source=*mesh.irradiance;
        probes=volume(ctx,source.size*glm::ivec3(1,3,1),source.rgba);
        gridMin={source.first,source.spacing};
        gridSize=glm::vec4(source.size,1);
        bakedSun=source.sunDirection;
        ctx.log.info("Indirect lighting | {} x {} x {} probes at {:.2f} m",
                     source.size.x,source.size.y,source.size.z,source.spacing);
    }else{
        constexpr std::array<uint8_t,4> empty{0,0,0,255};
        probes=volume(ctx,glm::ivec3(1),empty);
    }
    sky=std::make_unique<ImageResource>(ctx,vk::Extent2D(extent,extent),HdrFormat,Use::eColorAttachment|Use::eSampled,one);
    vk::SamplerCreateInfo s;
    s.magFilter=s.minFilter=vk::Filter::eLinear;
    s.mipmapMode=vk::SamplerMipmapMode::eLinear;s.maxLod=vk::LodClampNone;
    repeat=ctx.device->createSamplerUnique(s);
    s.addressModeU=s.addressModeV=s.addressModeW=vk::SamplerAddressMode::eClampToEdge;
    clamp=ctx.device->createSamplerUnique(s);
}
std::array<vk::DescriptorImageInfo,4> Atmosphere::descriptors() const {
    constexpr auto read=Layout::eShaderReadOnlyOptimal;
    return {{{*repeat,noise->view(),read},{*clamp,sky->view(),read},{*clamp,probes->view(),read},{*clamp,sky->view(),read}}};
}
AtmosphereUniform Atmosphere::constants(const SceneView& view,glm::vec3 sun)const{
    const auto& e=view.environment;
    const auto& w=e.weather.state;
    const float indirect=e.enabled&&gridSize.w>0?std::clamp(e.indirectStrength,0.f,3.f):0.f;
    const float match=glm::smoothstep(.56f,.96f,glm::dot(bakedSun,sun));
    return {{w.cover,w.density,w.rain,e.weather.wetness},{e.weather.displacement,w.wind},
        {e.cloudBase,std::max(e.cloudTop,e.cloudBase+2.f),std::max(e.cloudScale,.05f),float(e.clouds)},
        {w.haze,float(e.enabled),indirect,match},{e.skyTint,float(direct&&e.clouds)},{e.hazeTint,view.hazeBase},{view.eye,float(view.diagnostic)},gridMin,gridSize};
}
void Atmosphere::record(vk::CommandBuffer cmd,const SceneView& view,vk::Pipeline pipeline,bool refresh){
    const auto& e=view.environment;
    const float cameraShift=glm::distance(view.eye,eye);
    const bool stationary=previous==e&&view.solarHour==hour&&cameraShift<.01f;
    if(initialized&&!refresh&&e.enabled==previous.enabled&&
        (!e.enabled||(stationary&&!interleaved)))return;
    const auto& a=previous.weather;
    const auto& b=e.weather;
    // Reuse the stable world-direction grid for slow motion. Update full
    // coverage on a cut, parameter edit, accelerated time or the first frame
    // after stopping. No history from the previous preset can leak through.
    const bool partial=initialized&&!refresh&&!view.cameraCut&&!stationary&&
        e.enabled&&e.clouds&&previous.enabled&&previous.clouds&&
        e.cloudBase==previous.cloudBase&&e.cloudTop==previous.cloudTop&&e.cloudScale==previous.cloudScale&&
        e.skyTint==previous.skyTint&&e.hazeTint==previous.hazeTint&&std::abs(view.solarHour-hour)<.001f&&
        std::abs(a.state.cover-b.state.cover)<.002f&&std::abs(a.state.density-b.state.density)<.003f&&
        std::abs(a.state.rain-b.state.rain)<.004f&&
        cameraShift+glm::distance(a.displacement,b.displacement)<.95f;
    // A single hemisphere serves reflections, ambient light and cloud shadows,
    // independent of camera rotation, the display mode and UI resolution. None
    // of them needs it finer: a CloudView draws the background.
    barrier(cmd,sky->image(),partial?Layout::eShaderReadOnlyOptimal:Layout::eUndefined,Layout::eColorAttachmentOptimal,
            Stage::eAllGraphics,Mask::eMemoryRead|Mask::eColorAttachmentWrite,Stage::eColorAttachmentOutput,
            Mask::eColorAttachmentRead|Mask::eColorAttachmentWrite);
    vk::RenderingAttachmentInfo target;
    target.imageView=sky->view();target.imageLayout=Layout::eColorAttachmentOptimal;
    target.loadOp=partial?vk::AttachmentLoadOp::eLoad:vk::AttachmentLoadOp::eClear;
    target.storeOp=vk::AttachmentStoreOp::eStore;
    target.clearValue.color=vk::ClearColorValue(std::array{0.f,0.f,0.f,1.f});
    vk::RenderingInfo pass;
    pass.renderArea=vk::Rect2D({0,0},{extent,extent});pass.layerCount=1;
    pass.setColorAttachments(target);
    cmd.beginRendering(pass);
    if(e.enabled&&e.clouds){
        cmd.setViewport(0,vk::Viewport(0,0,float(extent),float(extent),0,1));
        cmd.setScissor(0,pass.renderArea);
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,pipeline);
        if(partial){
            static_assert(extent==576); // Matches the tile grid in Clouds.slang.
            constexpr uint32_t vertices=6*(extent/32)*(extent/8);
            cmd.draw(vertices,1,3+vertices*phase,0);
            phase=(phase+1)%4;
        }else cmd.draw(3,1,0,0);
    }
    cmd.endRendering();
    barrier(cmd,sky->image(),Layout::eColorAttachmentOptimal,Layout::eShaderReadOnlyOptimal,
            Stage::eColorAttachmentOutput,Mask::eColorAttachmentWrite,Stage::eFragmentShader,Mask::eShaderSampledRead);
    initialized=true;interleaved=partial;previous=e;eye=view.eye;hour=view.solarHour;
}

namespace {
constexpr auto RangeFormat=vk::Format::eR16G16Sfloat;
struct CloudFrame {
    glm::vec4 across,down,ahead,size,phase,drift,depth;
};
static_assert(sizeof(CloudFrame)<=128); // Matches CloudView.slang.

vk::UniquePipeline fullscreen(vk::Device device,PipelineCache& cache,vk::PipelineLayout layout,const std::filesystem::path& shaders,const char* file){
    const auto vert=loadShader(device,shaders/"Clouds.vertex.spv"),frag=loadShader(device,shaders/file);
    const std::array stages{vk::PipelineShaderStageCreateInfo({},vk::ShaderStageFlagBits::eVertex,*vert,"main"),
                            vk::PipelineShaderStageCreateInfo({},vk::ShaderStageFlagBits::eFragment,*frag,"main")};
    const vk::PipelineVertexInputStateCreateInfo input;
    const vk::PipelineInputAssemblyStateCreateInfo assembly({},vk::PrimitiveTopology::eTriangleList);
    const vk::PipelineViewportStateCreateInfo viewport({},1,nullptr,1,nullptr);
    vk::PipelineRasterizationStateCreateInfo raster;
    raster.lineWidth=1;
    const vk::PipelineMultisampleStateCreateInfo single({},one);
    vk::PipelineColorBlendAttachmentState write;
    write.colorWriteMask=vk::ColorComponentFlags(0xf);
    const std::array writes{write,write};
    vk::PipelineColorBlendStateCreateInfo blend;
    blend.setAttachments(writes);
    const std::array dynamic{vk::DynamicState::eViewport,vk::DynamicState::eScissor};
    const vk::PipelineDynamicStateCreateInfo dynamicState({},dynamic);
    const std::array formats{HdrFormat,RangeFormat};
    vk::PipelineRenderingCreateInfo targets;
    targets.setColorAttachmentFormats(formats);
    vk::GraphicsPipelineCreateInfo info;
    info.setStages(stages);
    info.pNext=&targets;
    info.pVertexInputState=&input;
    info.pInputAssemblyState=&assembly;
    info.pViewportState=&viewport;
    info.pRasterizationState=&raster;
    info.pMultisampleState=&single;
    info.pColorBlendState=&blend;
    info.pDynamicState=&dynamicState;
    info.layout=layout;
    return cache.graphics(info);
}
}
CloudView::CloudView(Context& ctx,const Swapchain& swapchain,const std::filesystem::path& shaders,const Atmosphere& atmosphere,
                     vk::DescriptorSetLayout materials,vk::DescriptorSetLayout environment):
    swap(swapchain),size(swapchain.renderSize),
    depthReadable(ctx.samples==one){
    const auto device=*ctx.device;
    const auto make=[&](vk::Extent2D extent){
        constexpr auto use=Use::eColorAttachment|Use::eSampled;
        return Picture{std::make_unique<ImageResource>(ctx,extent,HdrFormat,use,one),
                       std::make_unique<ImageResource>(ctx,extent,RangeFormat,use,one)};
    };
    marched=make({(size.width+1)/2,(size.height+1)/2}); // The most any quality marches.
    for(auto& r:resolved)r=make(size);
    vk::SamplerCreateInfo s;
    s.addressModeU=s.addressModeV=s.addressModeW=vk::SamplerAddressMode::eClampToEdge;
    point=device.createSamplerUnique(s);
    s.magFilter=s.minFilter=vk::Filter::eLinear;
    clamp=device.createSamplerUnique(s);

    constexpr auto type=vk::DescriptorType::eCombinedImageSampler;
    constexpr uint32_t Inputs=5,Passes=2;
    std::array<vk::DescriptorSetLayoutBinding,Inputs> bindings;
    for(uint32_t k=0;k<Inputs;++k)bindings[k]=vk::DescriptorSetLayoutBinding(k,type,1,vk::ShaderStageFlagBits::eFragment);
    inputs=device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
    const vk::DescriptorPoolSize count(type,Inputs*Passes*FramesInFlight);
    pool=device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},Passes*FramesInFlight,1,&count));
    const std::vector<vk::DescriptorSetLayout> layouts(Passes*FramesInFlight,*inputs);
    sets_=device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool,layouts));
    constexpr auto read=Layout::eShaderReadOnlyOptimal;
    const auto stand=atmosphere.descriptors()[1];
    for(uint32_t f=0;f<FramesInFlight;++f){
        const auto& before=resolved[(f+FramesInFlight-1)%FramesInFlight];
        const vk::DescriptorImageInfo depth(*point,depthReadable?swap.targets[f].depth->view():stand.imageView,
                                            depthReadable?Layout::eDepthStencilReadOnlyOptimal:read);
        const std::array<vk::DescriptorImageInfo,Inputs> images{{depth,{*point,marched.sky->view(),read},{*point,marched.range->view(),read},
                                                                 {*clamp,before.sky->view(),read},{*clamp,before.range->view(),read}}};
        std::vector<vk::WriteDescriptorSet> writes;
        for(uint32_t pass=0;pass<Passes;++pass)for(uint32_t k=0;k<Inputs;++k)
            writes.emplace_back(sets_[f*Passes+pass],k,0,1,type,&images[k]);
        device.updateDescriptorSets(writes,{});
    }
    const std::array all{*inputs,materials,environment};
    const vk::PushConstantRange constants(ShaderStages,0,sizeof(CloudFrame));
    layout=device.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(all).setPushConstantRanges(constants));
    march=fullscreen(device,ctx.cache,*layout,shaders,"CloudMarch.fragment.spv");
    resolve=fullscreen(device,ctx.cache,*layout,shaders,"CloudResolve.fragment.spv");
}
void CloudView::prepare(vk::Device device,vk::CommandBuffer cmd,uint32_t frame,vk::DescriptorSet set){
    // Transition the unread first history in this submission. No startup
    // upload or wait. Only update a descriptor after its own slot fence.
    if(!initialized_){
        const auto init=[&](const Picture& picture){
            for(const auto* image:{picture.sky.get(),picture.range.get()})
                barrier(cmd,image->image(),Layout::eUndefined,Layout::eShaderReadOnlyOptimal,Stage::eNone,Mask::eNone,
                        Stage::eFragmentShader,Mask::eShaderSampledRead);
        };
        init(marched);
        for(const auto& r:resolved)init(r);
        initialized_=true;
    }
    if(bound_[frame])return;
    const vk::DescriptorImageInfo finished(*clamp,resolved[frame].sky->view(),Layout::eShaderReadOnlyOptimal);
    device.updateDescriptorSets(vk::WriteDescriptorSet(set,8,0,1,vk::DescriptorType::eCombinedImageSampler,&finished),{});
    bound_[frame]=true;
}

void CloudView::record(vk::CommandBuffer cmd,uint32_t frame,const SceneView& view,const TemporalFrame& temporal,vk::DescriptorSet environment, PassTimer& timer){
    // Every fourth, third or second pixel each way.
    const auto quality=view.environment.cloudQuality;
    const uint32_t apart=4u-uint32_t(quality);
    const vk::Extent2D cells((size.width+apart-1)/apart,(size.height+apart-1)/apart);
    // Rays through the screen, one metre deep: linear in clip space.
    const auto forward=glm::dmat4(view.viewProjection);
    const auto back=glm::inverse(forward);
    const glm::dvec3 eye(view.eye);
    const auto toward=[&](glm::dvec4 clip){const auto w=back*clip;return glm::dvec3(w)-eye*w.w;};
    const auto middle=toward({0,0,.5,1});
    const auto unit=forward*glm::dvec4(middle,0);
    CloudFrame push;
    push.across=glm::vec4(toward({1,0,0,0})/unit.w,quality==CloudQuality::High?1.f:1.3f);
    push.down=glm::vec4(toward({0,1,0,0})/unit.w,0);
    push.ahead=glm::vec4(middle/unit.w,0);
    push.size={size.width,size.height,cells.width,cells.height};
    // A sequence that fills the pixel and the march step together: any run of
    // frames spreads evenly over both.
    const double n=temporal.number%4096;
    const auto part=[](double v){return float(v-std::floor(v));};
    push.phase={part(.5+n*.8191725133961645)-.5f,part(.5+n*.6710436067037893)-.5f,part(n*.5497004779019703),float(2+4*apart)};
    const bool history=any&&!temporal.reset&&temporal.number==last+1;
    // Clouds wrap round with the wind's displacement.
    const auto moved=view.environment.weather.displacement-displacement;
    push.drift={moved-65536.f*glm::round(moved/65536.f),float(!history),float(depthReadable&&view.farPlane>0)};
    const double offset=(forward*glm::dvec4(eye,1)).z,limit=unit.z/unit.w;
    push.depth={std::abs(offset),limit,offset<0?-1.:1.,.35f*view.farPlane};
    last=temporal.number;any=true;
    displacement=view.environment.weather.displacement;

    const auto pass=[&](const Picture& to,vk::Extent2D extent,vk::Pipeline program,vk::DescriptorSet set){
        std::array<vk::RenderingAttachmentInfo,2> colors;
        const std::array<const ImageResource*,2> images{to.sky.get(),to.range.get()};
        for(size_t k=0;k<2;++k){
            barrier(cmd,images[k]->image(),Layout::eUndefined,Layout::eColorAttachmentOptimal,Stage::eFragmentShader,Mask::eNone,
                    Stage::eColorAttachmentOutput,Mask::eColorAttachmentWrite);
            colors[k].imageView=images[k]->view();colors[k].imageLayout=Layout::eColorAttachmentOptimal;
            colors[k].loadOp=vk::AttachmentLoadOp::eDontCare;colors[k].storeOp=vk::AttachmentStoreOp::eStore;
        }
        vk::RenderingInfo target;
        target.renderArea=vk::Rect2D({0,0},extent);target.layerCount=1;
        target.setColorAttachments(colors);
        cmd.beginRendering(target);
        cmd.setViewport(0,vk::Viewport(0,0,float(extent.width),float(extent.height),0,1));
        cmd.setScissor(0,target.renderArea);
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics,program);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*layout,0,set,{});
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics,*layout,2,environment,{});
        cmd.pushConstants(*layout,ShaderStages,0,sizeof(push),&push);
        cmd.draw(3,1,0,0);
        cmd.endRendering();
        for(const auto* image:images)
            barrier(cmd,image->image(),Layout::eColorAttachmentOptimal,Layout::eShaderReadOnlyOptimal,Stage::eColorAttachmentOutput,
                    Mask::eColorAttachmentWrite,Stage::eFragmentShader,Mask::eShaderSampledRead);
    };
    const auto depth=[&](Layout old,Layout next,Stage src,vk::AccessFlags2 wrote,Stage dst,vk::AccessFlags2 read){
        if(!depthReadable)return;
        const vk::ImageMemoryBarrier2 b(src,wrote,dst,read,old,next,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,
                                        swap.targets[frame].depth->image(),{vk::ImageAspectFlagBits::eDepth,0,1,0,1});
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
    };
    depth(Layout::eDepthStencilAttachmentOptimal,Layout::eDepthStencilReadOnlyOptimal,Stage::eLateFragmentTests,
          Mask::eDepthStencilAttachmentWrite,Stage::eFragmentShader,Mask::eShaderSampledRead);
    pass(marched,cells,*march,sets_[frame*2]);
    timer.cut(cmd,FrameTimings::CloudMarch);
    pass(resolved[frame],size,*resolve,sets_[frame*2+1]);
    depth(Layout::eDepthStencilReadOnlyOptimal,Layout::eDepthStencilAttachmentOptimal,Stage::eFragmentShader,Mask::eNone,
          Stage::eEarlyFragmentTests,Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite);
}
}
