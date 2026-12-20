#include "RHI/Vulkan/Materials.hpp"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>

#include "Renderer/Daylight.hpp"

namespace be::vulkan {
namespace {
using Stage = vk::PipelineStageFlagBits2;
using AccessMask = vk::AccessFlagBits2;
using Layout = vk::ImageLayout;
using Usage = vk::ImageUsageFlagBits;

struct Lighting {
    glm::mat4 lightMatrix;
    glm::vec4 sun;
    glm::vec4 radianceDay;
    glm::vec4 sky;
    glm::vec4 localCount;
    std::array<PointLight,8> lights;
    glm::mat4 previousViewProjection;
    glm::vec4 previousSurface;
    glm::vec4 motion; // clip jitter in pixels, previous time, history reset
    glm::vec4 reflection;
    glm::mat4 captureProjection;
    glm::vec4 mirrorInfo;
    AtmosphereUniform atmosphere;
    glm::mat4 closeMatrix;
    glm::vec4 solar,lunar;
    std::array<glm::mat4,64> pose{};
    std::array<glm::mat4,64> previousPose{};
    DeformationPalette deformation{},previousDeformation{};
};
static_assert(sizeof(Lighting)<=16384); // Vulkan minimum maxUniformBufferRange

struct Parameters {
    glm::vec4 base;
    glm::vec4 emissionCutoff;
    glm::vec4 surface;
    glm::vec4 flags;
    std::array<Material::Mapping,5> mapping;
};
static_assert(sizeof(Parameters) == 224 && offsetof(Parameters, mapping) == 64);

vk::SamplerAddressMode address(Wrap w) {
    if (w == Wrap::Mirror) return vk::SamplerAddressMode::eMirroredRepeat;
    if (w == Wrap::Clamp) return vk::SamplerAddressMode::eClampToEdge;
    return vk::SamplerAddressMode::eRepeat;
}

void generateMips(vk::CommandBuffer cmd,vk::Image image,uint32_t width,uint32_t height,
                  uint32_t levels,Layout from,Stage writer,AccessMask access) {
    constexpr auto color = vk::ImageAspectFlagBits::eColor;
    const auto barrier = [&](uint32_t level, uint32_t count, Layout from, Layout to,
                             Stage src, AccessMask read, Stage dst, AccessMask write) {
        vk::ImageMemoryBarrier2 b(src,read,dst,write,from,to,VK_QUEUE_FAMILY_IGNORED,
            VK_QUEUE_FAMILY_IGNORED,image,{color,level,count,0,1});
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
    };
    // Only the base level was uploaded or rendered. Subsequent levels may
    // still be sampled by the preceding frame when the atlas is shared.
    if(levels>1)barrier(1,levels-1,Layout::eUndefined,Layout::eTransferDstOptimal,
        Stage::eAllCommands,AccessMask::eMemoryRead,Stage::eBlit,AccessMask::eTransferWrite);
    int32_t w = int32_t(width), h = int32_t(height);
    for (uint32_t i=1;i<levels;++i) {
        barrier(i-1,1,from,Layout::eTransferSrcOptimal,writer,access,Stage::eBlit,AccessMask::eTransferRead);
        vk::ImageBlit region;
        region.srcSubresource = vk::ImageSubresourceLayers(color,i-1,0,1);
        region.dstSubresource = vk::ImageSubresourceLayers(color,i,0,1);
        region.srcOffsets[1] = vk::Offset3D(w,h,1);
        w = std::max(w/2,1);
        h = std::max(h/2,1);
        region.dstOffsets[1] = vk::Offset3D(w,h,1);
        cmd.blitImage(image,Layout::eTransferSrcOptimal,image,Layout::eTransferDstOptimal,region,vk::Filter::eLinear);
        from=Layout::eTransferDstOptimal;writer=Stage::eBlit;access=AccessMask::eTransferWrite;
    }
    if (levels>1) {
        barrier(0,levels-1,Layout::eTransferSrcOptimal,Layout::eShaderReadOnlyOptimal,
            Stage::eAllTransfer,AccessMask::eTransferRead,Stage::eFragmentShader,AccessMask::eShaderSampledRead);
    }
    barrier(levels-1,1,from,Layout::eShaderReadOnlyOptimal,writer,access,Stage::eFragmentShader,AccessMask::eShaderSampledRead);
}

void fillMipChain(vk::CommandBuffer cmd, vk::Image image, const Texture& t,
                  vk::Buffer buffer, vk::DeviceSize offset, uint32_t levels) {
    constexpr auto color=vk::ImageAspectFlagBits::eColor;
    vk::ImageMemoryBarrier2 b(Stage::eNone,AccessMask::eNone,Stage::eCopy,AccessMask::eTransferWrite,
        Layout::eUndefined,Layout::eTransferDstOptimal,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image,{color,0,1,0,1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
    vk::BufferImageCopy copy(offset,0,0,{color,0,0,1},{},{t.width,t.height,1});
    cmd.copyBufferToImage(buffer,image,Layout::eTransferDstOptimal,copy);
    generateMips(cmd,image,t.width,t.height,levels,Layout::eTransferDstOptimal,Stage::eCopy,AccessMask::eTransferWrite);
}

void uploadTextures(Context& ctx, Materials& gpu, const Mesh& mesh) {
    Texture white, normal;
    white.width = white.height = normal.width = normal.height = 1;
    white.rgba = {255,255,255,255};
    normal.rgba = {128,128,255,255};
    std::vector<const Texture*> sources;
    for (const auto& t : mesh.textures) sources.push_back(&t);
    sources.push_back(&white);
    sources.push_back(&normal);

    std::vector<uint32_t> levels;
    std::vector<vk::DeviceSize> offsets;
    size_t total = 0;
    for (const auto* t : sources) {
        if (!t->width || !t->height || size_t(t->width)*t->height*4 != t->rgba.size())
            throw std::invalid_argument("Invalid RGBA texture");
        offsets.push_back(total);
        total += t->rgba.size();
        const auto fmt = t->srgb ? vk::Format::eR8G8B8A8Srgb : vk::Format::eR8G8B8A8Unorm;
        const auto features = ctx.gpu.getFormatProperties(fmt).optimalTilingFeatures;
        using F = vk::FormatFeatureFlagBits;
        const auto needs = F::eBlitSrc | F::eBlitDst | F::eSampledImageFilterLinear;
        const auto count = (features & needs) == needs ? std::bit_width(std::max(t->width,t->height)) : 1u;
        levels.push_back(count);
        gpu.images.push_back(std::make_unique<ImageResource>(ctx,vk::Extent2D(t->width,t->height),fmt,
            Usage::eSampled | Usage::eTransferSrc | Usage::eTransferDst,vk::SampleCountFlagBits::e1,count));
        vk::SamplerCreateInfo s;
        s.addressModeU = address(t->u);
        s.addressModeV = address(t->v);
        s.magFilter = s.minFilter = t->nearest ? vk::Filter::eNearest : vk::Filter::eLinear;
        s.mipmapMode = t->nearest ? vk::SamplerMipmapMode::eNearest : vk::SamplerMipmapMode::eLinear;
        s.maxLod = float(count-1);
        s.anisotropyEnable = !t->nearest && ctx.anisotropy > 1 && count > 1;
        s.maxAnisotropy = ctx.anisotropy;
        gpu.samplers.push_back(ctx.device->createSamplerUnique(s));
    }
    Buffer staging(ctx,total,vk::BufferUsageFlagBits::eTransferSrc,Access::Upload);
    for (size_t i=0;i<sources.size();++i)
        staging.write(sources[i]->rgba.data(),sources[i]->rgba.size(),offsets[i]);
    upload(ctx,[&](vk::CommandBuffer cmd) {
        for (size_t i=0;i<sources.size();++i)
            fillMipChain(cmd,gpu.images[i]->image(),*sources[i],staging.handle(),offsets[i],levels[i]);
    });
    ctx.log.info("Uploaded {} scene textures ({} MiB before mipmaps, {}x anisotropy)",
                 mesh.textures.size(),total/1048576,ctx.anisotropy);
}

} // namespace

void Materials::filterMirrors(vk::CommandBuffer cmd,uint32_t layers) const {
    // The atlas boundary must coincide with a texel boundary at every level.
    static_assert(mirrorHeight%16==0 && mirrorWidth%16==0);
    generateMips(cmd,mirrorColor->image(),mirrorWidth,mirrorHeight*layers,mirrorLevels,
                 Layout::eColorAttachmentOptimal,Stage::eColorAttachmentOutput,AccessMask::eColorAttachmentWrite);
}

Materials::Materials(Context& ctx, const Mesh& mesh, vk::AccelerationStructureKHR acceleration):atmosphere(ctx,mesh) {
    uploadTextures(ctx,*this,mesh);
    const auto count = uint32_t(mesh.materials.size());
    const auto device = *ctx.device;
    const auto cap = ctx.gpu.getProperties().limits.minUniformBufferOffsetAlignment;
    const size_t stride = ((sizeof(Parameters)+cap-1)/cap)*cap;
    parameters = std::make_unique<Buffer>(ctx,stride*count,vk::BufferUsageFlagBits::eUniformBuffer,Access::Upload);
    std::vector<std::byte> uniforms(stride*count);

    shadow = std::make_unique<ImageResource>(ctx,vk::Extent2D(shadowSize,shadowSize),ctx.depthFormat,
        Usage::eDepthStencilAttachment | Usage::eSampled,vk::SampleCountFlagBits::e1);
    if(mesh.nearShadowRadius>0){
        nearRadius=mesh.nearShadowRadius;
        dynamicSize=3072;
    }
    if (nearRadius>0||std::ranges::any_of(mesh.materials, &Material::animatedCaster))
        movingShadow = std::make_unique<ImageResource>(ctx,vk::Extent2D(dynamicSize,dynamicSize),ctx.depthFormat,
            Usage::eDepthStencilAttachment | Usage::eSampled,vk::SampleCountFlagBits::e1);
    vk::SamplerCreateInfo sampler;
    sampler.addressModeU = sampler.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    shadowSampler = device.createSamplerUnique(sampler);

    using Type = vk::DescriptorType;
    using StageBit = vk::ShaderStageFlagBits;
    std::vector<vk::DescriptorSetLayoutBinding> bindings;
    for (uint32_t i=0;i<5;++i)
        bindings.emplace_back(i,Type::eCombinedImageSampler,1,StageBit::eFragment);
    bindings.emplace_back(5,Type::eUniformBuffer,1,StageBit::eVertex|StageBit::eFragment);
    bindings.emplace_back(6,Type::eCombinedImageSampler,1,StageBit::eFragment);
    bindings.emplace_back(7,Type::eCombinedImageSampler,1,StageBit::eFragment);
    layout = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
    const std::array sizes{vk::DescriptorPoolSize(Type::eUniformBuffer,count),
                           vk::DescriptorPoolSize(Type::eCombinedImageSampler,7*count)};
    pool = device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},count,sizes));
    const std::vector<vk::DescriptorSetLayout> layouts(count,*layout);
    sets = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool,layouts));

    center = (mesh.maximum+mesh.minimum)*0.5f;
    radius = std::max(0.1f,glm::length(mesh.maximum-mesh.minimum)*0.505f);
    if(nearRadius>=radius)nearRadius=0;
    size_t environment = mesh.textures.size();

    for (uint32_t i=0;i<count;++i) {
        const Material& m = mesh.materials[i];
        alpha.push_back(m.alpha);
        unlit.push_back(m.unlit);
        animated.push_back(m.animatedCaster);
        reflectable.push_back(!m.waterSurface&&!m.unlit&&m.alpha!=AlphaMode::Blend);
        if (m.environment && m.textures[0]>=0) {
            environment = size_t(m.textures[0]);
            panorama = true;
        }
        const Parameters params{m.base,{m.emissive,m.cutoff},
            {m.metallic,m.roughness,m.normalScale,m.occlusion},
            {m.surfaceId!=0 ? m.surfaceId : (m.environment ? 2.f : float(m.unlit)),
             float(m.doubleSided),float(m.uv1Mask),float(m.alpha)},m.mapping};
        std::memcpy(uniforms.data()+stride*i,&params,sizeof(params));
        const vk::DescriptorBufferInfo buffer(parameters->handle(),stride*i,sizeof(Parameters));
        std::array<vk::DescriptorImageInfo,7> textures;
        std::array<vk::WriteDescriptorSet,8> writes;
        for (uint32_t j=0;j<5;++j) {
            const auto t = m.textures[j]<0 ? mesh.textures.size()+(j==2?1:0) : size_t(m.textures[j]);
            textures[j] = vk::DescriptorImageInfo(*samplers.at(t),images.at(t)->view(),Layout::eShaderReadOnlyOptimal);
            writes[j] = vk::WriteDescriptorSet(sets[i],j,0,1,Type::eCombinedImageSampler,&textures[j]);
        }
        writes[5] = vk::WriteDescriptorSet(sets[i],5,0,1,Type::eUniformBuffer,nullptr,&buffer);
        textures[5] = vk::DescriptorImageInfo(*shadowSampler,shadow->view(),Layout::eDepthStencilReadOnlyOptimal);
        writes[6] = vk::WriteDescriptorSet(sets[i],6,0,1,Type::eCombinedImageSampler,&textures[5]);
        textures[6] = vk::DescriptorImageInfo(*shadowSampler,movingShadow?movingShadow->view():shadow->view(),
                                              Layout::eDepthStencilReadOnlyOptimal);
        writes[7] = vk::WriteDescriptorSet(sets[i],7,0,1,Type::eCombinedImageSampler,&textures[6]);
        device.updateDescriptorSets(writes,{});
    }
    parameters->write(uniforms.data(),uniforms.size());

    const auto both = StageBit::eVertex | StageBit::eFragment;
    std::vector<vk::DescriptorSetLayoutBinding> shared{{0,Type::eUniformBuffer,1,both},
                                                        {1,Type::eCombinedImageSampler,1,StageBit::eFragment}};
    std::vector<vk::DescriptorPoolSize> counts{{Type::eUniformBuffer,FramesInFlight},
                                                {Type::eCombinedImageSampler,FramesInFlight}};
    if (acceleration) {
        shared.emplace_back(2,Type::eAccelerationStructureKHR,1,StageBit::eFragment);
        counts.emplace_back(Type::eAccelerationStructureKHR,FramesInFlight);
    }
#ifdef BENGINE_PLANAR
    const vk::Extent2D size{mirrorWidth,2*mirrorHeight};
    using F=vk::FormatFeatureFlagBits;
    const auto blit=F::eBlitSrc|F::eBlitDst|F::eSampledImageFilterLinear;
    const auto flags=ctx.gpu.getFormatProperties(HdrFormat).optimalTilingFeatures;
    auto usage=Usage::eColorAttachment|Usage::eSampled;
    if((flags&blit)==blit){
        mirrorLevels=5;
        usage|=Usage::eTransferSrc|Usage::eTransferDst;
    }
    mirrorColor=std::make_unique<ImageResource>(ctx,size,HdrFormat,usage,vk::SampleCountFlagBits::e1,mirrorLevels);
    mirrorAttachment=makeView(device,mirrorColor->image(),HdrFormat,vk::ImageAspectFlagBits::eColor);
    mirrorDepth=std::make_unique<ImageResource>(ctx,size,ctx.depthFormat,Usage::eDepthStencilAttachment|Usage::eSampled,vk::SampleCountFlagBits::e1);
    sampler.magFilter=sampler.minFilter=vk::Filter::eLinear;
    sampler.mipmapMode=vk::SamplerMipmapMode::eLinear;
    sampler.maxLod=float(mirrorLevels-1);
    mirrorSampler=device.createSamplerUnique(sampler);
    shared.emplace_back(3,Type::eCombinedImageSampler,1,StageBit::eFragment);
    shared.emplace_back(4,Type::eCombinedImageSampler,1,StageBit::eFragment);
    counts[1].descriptorCount+=2*FramesInFlight;
#endif
    const auto maps=atmosphere.descriptors();
    for(uint32_t i=0;i<maps.size();++i)
        shared.emplace_back(5+i,Type::eCombinedImageSampler,1,StageBit::eFragment);
    counts[1].descriptorCount+=uint32_t(maps.size())*FramesInFlight;
    skyLayout = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(shared));
    skyPool = device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},FramesInFlight,counts));
    const std::vector<vk::DescriptorSetLayout> skyLayouts(FramesInFlight,*skyLayout);
    skySets = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*skyPool,skyLayouts));
    for (uint32_t i=0;i<FramesInFlight;++i) {
        skyBuffers[i] = std::make_unique<Buffer>(ctx,sizeof(Lighting),vk::BufferUsageFlagBits::eUniformBuffer,Access::Upload);
        vk::DescriptorBufferInfo buffer(skyBuffers[i]->handle(),0,sizeof(Lighting));
        vk::DescriptorImageInfo map(*samplers.at(environment),images.at(environment)->view(),Layout::eShaderReadOnlyOptimal);
        std::vector<vk::WriteDescriptorSet> writes{{skySets[i],0,0,1,Type::eUniformBuffer,nullptr,&buffer},
                                                   {skySets[i],1,0,1,Type::eCombinedImageSampler,&map}};
        vk::WriteDescriptorSetAccelerationStructureKHR rayInfo;
        for(uint32_t j=0;j<maps.size();++j)
            writes.emplace_back(skySets[i],5+j,0,1,Type::eCombinedImageSampler,&maps[j]);
#ifdef BENGINE_PLANAR
        vk::DescriptorImageInfo mirror(*mirrorSampler,mirrorColor->view(),Layout::eShaderReadOnlyOptimal);
        vk::DescriptorImageInfo depth(*shadowSampler,mirrorDepth->view(),Layout::eDepthStencilReadOnlyOptimal);
        writes.emplace_back(skySets[i],3,0,1,Type::eCombinedImageSampler,&mirror);
        writes.emplace_back(skySets[i],4,0,1,Type::eCombinedImageSampler,&depth);
#endif
        if (acceleration) {
            rayInfo.setAccelerationStructures(acceleration);
            writes.emplace_back(skySets[i],2,0,1,Type::eAccelerationStructureKHR);
            writes.back().pNext = &rayInfo;
        }
        device.updateDescriptorSets(writes,{});
    }
}

void Materials::update(uint32_t frame,const SceneView& view,const TemporalFrame& temporal,bool shadowRays,bool reflectionRays) {
    const auto hour = view.solarHour;
    const auto sun = daylight(hour);
    auto projection = glm::orthoRH_ZO(-radius,radius,-radius,radius,0.1f*radius,4.f*radius);
    projection[1][1] *= -1;
    // A tiny angular change can reuse the distant static map. Always sample
    // with its own matrix. The near map and the celestial discs stay continuous.
    farHour=nearRadius>0?std::round(hour*120.f)/120.f:hour;
    const auto distant=daylight(farHour);
    const auto light=projection*glm::lookAtRH(center+2.f*radius*distant.direction,center,glm::vec3(0,1,0));
    Lighting data{light,{sun.direction,radius},{sun.radiance,sun.day},
                  {sun.sunset,float(panorama),hour,1.f/float(shadowSize)},{},{},
                  temporal.previousViewProjection,temporal.previousSurface,
                  {temporal.jitterPixels,temporal.previousSeconds,float(temporal.reset)},
                  {float(shadowRays),float(reflectionRays),view.reflectionPlanes},view.viewProjection,
                  {1.f/mirrorWidth,1.f/mirrorHeight,-view.projection[2][2],view.projection[3][2]},
                  atmosphere.constants(view,sun.direction),light,glm::vec4(sun.solar,0),glm::vec4(sun.lunar,0)};
    data.captureProjection=glm::scale(glm::mat4(1),glm::vec3(.88f,.88f,1))*view.viewProjection;
    const auto count = std::min(view.lights.size(),data.lights.size());
    std::copy_n(view.lights.begin(),count,data.lights.begin());
    data.localCount.x = float(count);
    data.localCount.y = movingShadow ? 1.f/float(dynamicSize) : 0.f;
    lightMatrix=closeMatrix=light;
    if(nearRadius>0){
        // Retain the distant map's depth range, including tall occluders.
        // Snap the XY window to texels in light space to avoid swimming.
        const float zoom=radius/nearRadius;
        const glm::vec3 forward{-view.cameraView[0][2],-view.cameraView[1][2],-view.cameraView[2][2]};
        const auto close=projection*glm::lookAtRH(center+2.f*radius*sun.direction,center,glm::vec3(0,1,0));
        const glm::vec2 focus=close*glm::vec4(view.eye+forward*std::min(4.f,nearRadius*.3f),1);
        const float step=2.f/(zoom*dynamicSize);
        const auto snapped=glm::round(focus/step)*step;
        glm::mat4 crop(1);
        crop[0][0]=crop[1][1]=zoom;
        crop[3][0]=-snapped.x*zoom;crop[3][1]=-snapped.y*zoom;
        data.closeMatrix=closeMatrix=crop*close;
        data.localCount={float(count),zoom,snapped.x,snapped.y};
    }
    if(view.pose.size()>data.pose.size())throw std::invalid_argument("Object palette exceeds 64 transforms");
    std::copy(view.pose.begin(),view.pose.end(),data.pose.begin());
    size_t bytes=offsetof(Lighting,pose);
    if(!view.pose.empty()){
        auto previous=temporal.reset||view.previousPose.empty()?view.pose:view.previousPose;
        if(previous.size()!=view.pose.size())throw std::invalid_argument("Pose history size mismatch");
        std::copy(previous.begin(),previous.end(),data.previousPose.begin());
        bytes=offsetof(Lighting,previousPose)+previous.size_bytes();
    }
    if(view.deformation){
        data.deformation=*view.deformation;
        data.previousDeformation=temporal.reset||!view.previousDeformation
            ?data.deformation:*view.previousDeformation;
        bytes=sizeof(Lighting);
    }
    skyBuffers.at(frame)->write(&data,bytes);
}

} // namespace be::vulkan
