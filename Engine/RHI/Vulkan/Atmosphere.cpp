#include "RHI/Vulkan/Atmosphere.hpp"
#include "RHI/Vulkan/Swapchain.hpp"
#include "Environment/Irradiance.hpp"
#include "Environment/CloudField.hpp"
#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>

namespace be::vulkan {
namespace {
using Stage=vk::PipelineStageFlagBits2;
using Mask=vk::AccessFlagBits2;
using Layout=vk::ImageLayout;
using Use=vk::ImageUsageFlagBits;
constexpr auto color=vk::ImageAspectFlagBits::eColor;
constexpr auto one=vk::SampleCountFlagBits::e1;
void barrier(vk::CommandBuffer cmd,vk::Image image,Layout old,Layout next,
             Stage src,vk::AccessFlags2 read,Stage dst,vk::AccessFlags2 write){
    vk::ImageMemoryBarrier2 b(src,read,dst,write,old,next,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,
                              image,{color,0,1,0,1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
}
std::unique_ptr<ImageResource> volume(Context& ctx,glm::ivec3 size,std::span<const uint8_t> data){
    if(glm::any(glm::lessThanEqual(size,glm::ivec3(0)))||data.size()!=size_t(size.x)*size.y*size.z*4)
        throw std::invalid_argument("Invalid environment volume");
    auto out=std::make_unique<ImageResource>(ctx,vk::Extent2D(size.x,size.y),vk::Format::eR8G8B8A8Unorm,
        Use::eTransferDst|Use::eSampled,one,1,size.z);
    Buffer staging(ctx,data.size_bytes(),vk::BufferUsageFlagBits::eTransferSrc,Access::Upload);
    staging.write(data.data(),data.size_bytes());
    upload(ctx,[&](vk::CommandBuffer cmd){
        barrier(cmd,out->image(),Layout::eUndefined,Layout::eTransferDstOptimal,
            Stage::eNone,Mask::eNone,Stage::eCopy,Mask::eTransferWrite);
        vk::BufferImageCopy region(0,0,0,{color,0,0,1},{},vk::Extent3D(size.x,size.y,size.z));
        cmd.copyBufferToImage(staging.handle(),out->image(),Layout::eTransferDstOptimal,region);
        barrier(cmd,out->image(),Layout::eTransferDstOptimal,Layout::eShaderReadOnlyOptimal,
            Stage::eCopy,Mask::eTransferWrite,Stage::eFragmentShader,Mask::eShaderSampledRead);
    });
    return out;
}
}
Atmosphere::Atmosphere(Context& ctx,const Mesh& mesh){
    noise=volume(ctx,glm::ivec3(CloudFieldSize),cloudFieldTexels());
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
    repeat=ctx.device->createSamplerUnique(s);
    s.addressModeU=s.addressModeV=s.addressModeW=vk::SamplerAddressMode::eClampToEdge;
    clamp=ctx.device->createSamplerUnique(s);
}
std::array<vk::DescriptorImageInfo,3> Atmosphere::descriptors() const {
    constexpr auto read=Layout::eShaderReadOnlyOptimal;
    return {{{*repeat,noise->view(),read},{*clamp,sky->view(),read},{*clamp,probes->view(),read}}};
}
AtmosphereUniform Atmosphere::constants(const SceneView& view,glm::vec3 sun)const{
    const auto& e=view.environment;
    const auto& w=e.weather.state;
    const float indirect=e.enabled&&gridSize.w>0?std::clamp(e.indirectStrength,0.f,3.f):0.f;
    const float match=glm::smoothstep(.56f,.96f,glm::dot(bakedSun,sun));
    return {{w.cover,w.density,w.rain,e.weather.wetness},{e.weather.displacement,w.wind},
        {e.cloudBase,std::max(e.cloudTop,e.cloudBase+2.f),std::max(e.cloudScale,.05f),float(e.clouds)},
        {w.haze,float(e.enabled),indirect,match},{e.skyTint,1},{e.hazeTint,view.hazeBase},{view.eye,float(view.diagnostic)},gridMin,gridSize};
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
    // A single hemisphere fills the background, reflections and cloud shadows.
    // It is independent of camera rotation, the display mode and UI resolution.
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
            static_assert(extent==1152); // Matches the tile grid in Clouds.slang.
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
}
