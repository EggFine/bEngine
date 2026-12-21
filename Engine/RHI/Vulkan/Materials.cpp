#include "RHI/Vulkan/Materials.hpp"
#include "Assets/TextureCook.hpp"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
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

// Matches Surface and DrawRecord in Material.slang (std430).
struct Parameters {
    glm::vec4 base;
    glm::vec4 emissionCutoff;
    glm::vec4 surface;
    glm::vec4 flags;
    std::array<Material::Mapping,5> mapping;
    std::array<uint32_t,8> maps; // Texture array indices: base, metallic-roughness, normal, occlusion, emission.
};
static_assert(sizeof(Parameters) == 256 && offsetof(Parameters, mapping) == 64 && offsetof(Parameters, maps) == 224);
struct DrawRecord {
    glm::vec4 originHeight;
    glm::vec2 placement;
    uint32_t material, flags;
    glm::vec4 sphere;
};
static_assert(sizeof(DrawRecord) == 48);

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

// Cooked textures arrive with every level in a block format.
void copyLevels(vk::CommandBuffer cmd, vk::Image image, const Texture& t, vk::Buffer buffer, vk::DeviceSize offset) {
    constexpr auto color=vk::ImageAspectFlagBits::eColor;
    const auto levels=uint32_t(t.levels.size());
    vk::ImageMemoryBarrier2 b(Stage::eNone,AccessMask::eNone,Stage::eCopy,AccessMask::eTransferWrite,
        Layout::eUndefined,Layout::eTransferDstOptimal,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image,{color,0,levels,0,1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
    std::vector<vk::BufferImageCopy> regions;
    for (uint32_t l=0;l<levels;++l) {
        regions.push_back(vk::BufferImageCopy(offset,0,0,{color,l,0,1},{},
            {std::max(1u,t.width>>l),std::max(1u,t.height>>l),1}));
        offset+=t.levels[l].size();
    }
    cmd.copyBufferToImage(buffer,image,Layout::eTransferDstOptimal,regions);
    b=vk::ImageMemoryBarrier2(Stage::eCopy,AccessMask::eTransferWrite,Stage::eFragmentShader,AccessMask::eShaderSampledRead,
        Layout::eTransferDstOptimal,Layout::eShaderReadOnlyOptimal,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image,{color,0,levels,0,1});
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(b));
}

vk::Format blockFormat(const Texture& t) {
    if (t.format==TextureFormat::BC5) return vk::Format::eBc5UnormBlock;
    return t.srgb ? vk::Format::eBc7SrgbBlock : vk::Format::eBc7UnormBlock;
}

void uploadTextures(Context& ctx, Materials& gpu, const Mesh& mesh) {
    Texture white, normal;
    white.width = white.height = normal.width = normal.height = 1;
    white.rgba = {255,255,255,255};
    normal.rgba = {128,128,255,255};
    std::vector<const Texture*> sources;
    // A device without the block formats gets the cooked levels decoded instead.
    std::vector<std::unique_ptr<Texture>> decoded;
    using F = vk::FormatFeatureFlagBits;
    for (const auto& t : mesh.textures) {
        if (t.format!=TextureFormat::RGBA8) {
            const auto needs = F::eSampledImage | F::eSampledImageFilterLinear | F::eTransferDst;
            if ((ctx.gpu.getFormatProperties(blockFormat(t)).optimalTilingFeatures & needs) != needs) {
                auto copy=std::make_unique<Texture>(t);
                copy->rgba=texturePixels(t,0);
                copy->levels.clear();
                copy->format=TextureFormat::RGBA8;
                if (t.format==TextureFormat::BC5)
                    for (size_t i=0;i<copy->rgba.size();i+=4) {
                        const float x=copy->rgba[i]/127.5f-1, y=copy->rgba[i+1]/127.5f-1;
                        copy->rgba[i+2]=uint8_t(std::lround((std::sqrt(std::max(0.f,1-x*x-y*y))+1)*127.5f));
                    }
                decoded.push_back(std::move(copy));
                sources.push_back(decoded.back().get());
                continue;
            }
        }
        sources.push_back(&t);
    }
    sources.push_back(&white);
    sources.push_back(&normal);

    std::vector<uint32_t> levels;
    std::vector<vk::DeviceSize> offsets;
    size_t total = 0, compressed = 0;
    for (const auto* t : sources) {
        offsets.push_back(total);
        vk::Format fmt;
        uint32_t count;
        if (t->format!=TextureFormat::RGBA8) {
            count = uint32_t(t->levels.size());
            if (!t->width || !t->height || count != uint32_t(std::bit_width(std::max(t->width,t->height))))
                throw std::invalid_argument("Invalid cooked texture");
            for (uint32_t l=0;l<count;++l) {
                const size_t w=std::max(1u,t->width>>l), h=std::max(1u,t->height>>l);
                if (t->levels[l].size()!=(w+3)/4*((h+3)/4)*16) throw std::invalid_argument("Invalid cooked texture level");
                total += t->levels[l].size();
            }
            fmt = blockFormat(*t);
            ++compressed;
        } else {
            if (!t->width || !t->height || size_t(t->width)*t->height*4 != t->rgba.size())
                throw std::invalid_argument("Invalid RGBA texture");
            total += t->rgba.size();
            fmt = t->srgb ? vk::Format::eR8G8B8A8Srgb : vk::Format::eR8G8B8A8Unorm;
            const auto features = ctx.gpu.getFormatProperties(fmt).optimalTilingFeatures;
            const auto needs = F::eBlitSrc | F::eBlitDst | F::eSampledImageFilterLinear;
            count = (features & needs) == needs ? std::bit_width(std::max(t->width,t->height)) : 1u;
        }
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
    for (size_t i=0;i<sources.size();++i) {
        if (sources[i]->format==TextureFormat::RGBA8) {
            staging.write(sources[i]->rgba.data(),sources[i]->rgba.size(),offsets[i]);
            continue;
        }
        auto at=offsets[i];
        for (const auto& level : sources[i]->levels) { staging.write(level.data(),level.size(),at); at+=level.size(); }
    }
    upload(ctx,[&](vk::CommandBuffer cmd) {
        for (size_t i=0;i<sources.size();++i) {
            if (sources[i]->format!=TextureFormat::RGBA8)
                copyLevels(cmd,gpu.images[i]->image(),*sources[i],staging.handle(),offsets[i]);
            else fillMipChain(cmd,gpu.images[i]->image(),*sources[i],staging.handle(),offsets[i],levels[i]);
        }
    });
    ctx.log.info("Uploaded {} scene textures ({} MiB, {} block-compressed with mipmaps, {}x anisotropy)",
                 mesh.textures.size(),total/1048576,compressed,ctx.anisotropy);
}

} // namespace

void Materials::filterMirrors(vk::CommandBuffer cmd,uint32_t layers) const {
    // The atlas boundary must coincide with a texel boundary at every level.
    static_assert(mirrorHeight%16==0 && mirrorWidth%16==0);
    generateMips(cmd,mirrorColor->image(),mirrorWidth,mirrorHeight*layers,mirrorLevels,
                 Layout::eColorAttachmentOptimal,Stage::eColorAttachmentOutput,AccessMask::eColorAttachmentWrite);
}

namespace {
// Only placed parts have world bounds that hold every frame; the margin
// matches the CPU frustum test's allowance for wind and jitter.
DrawRecord recordOf(const DrawRange& p) {
    return {p.originHeight,p.placement,p.material,p.drawDistance>0?1u:0u,glm::vec4(p.center,p.radius+.38f)};
}
} // namespace

void Materials::writeRecord(uint32_t slot, const DrawRange& part) {
    const auto record = recordOf(part);
    records->write(&record,sizeof(record),size_t(slot)*sizeof(DrawRecord));
}

void Materials::invalidateNear() {
    if(nearActive>=0)nearSlots[size_t(nearActive)].hour=-1;
    nearBuilding=-1;
    nearStep=nearChunks=0;
}

Materials::Materials(Context& ctx, const Mesh& mesh, vk::AccelerationStructureKHR acceleration, uint32_t streamed):atmosphere(ctx,mesh) {
    if (!ctx.bindless) throw std::runtime_error("Scene materials need descriptor indexing (partially bound sampled image arrays)");
    const auto limits = ctx.gpu.getProperties().limits;
    // Leave room for the frame and UI sets, which share the per-stage sampler limit.
    const uint32_t limit = std::min({limits.maxPerStageDescriptorSamplers,limits.maxPerStageDescriptorSampledImages,
                                     limits.maxDescriptorSetSamplers,limits.maxDescriptorSetSampledImages,65536u});
    textureLimit = limit>64 ? limit-64 : 0;
    uploadTextures(ctx,*this,mesh);
    if (images.size()>textureLimit) throw std::runtime_error("Scene has more textures than the device can bind");
    const auto count = uint32_t(mesh.materials.size());
    const auto device = *ctx.device;
    std::vector<Parameters> uniforms(count);

    shadow = std::make_unique<ImageResource>(ctx,vk::Extent2D(shadowSize,shadowSize),ctx.depthFormat,
        Usage::eDepthStencilAttachment | Usage::eSampled | Usage::eTransferDst,vk::SampleCountFlagBits::e1);
    center = (mesh.maximum+mesh.minimum)*0.5f;
    radius = std::max(0.1f,glm::length(mesh.maximum-mesh.minimum)*0.505f);
    if(mesh.farShadowRadius>0 && mesh.nearShadowRadius>0){
        farRadius=mesh.farShadowRadius;
        farTarget=std::make_unique<ImageResource>(ctx,vk::Extent2D(shadowSize,shadowSize),ctx.depthFormat,
            Usage::eDepthStencilAttachment | Usage::eTransferSrc,vk::SampleCountFlagBits::e1);
    }
    shadowRadius=farRadius>0?farRadius:radius;
    if(mesh.nearShadowRadius>0 && (mesh.nearShadowRadius<radius || farRadius>0)){
        nearRadius=mesh.nearShadowRadius;
        // The cached window is wider than the cascade by the drift margin.
        // Its texels match a 3072 map over the cascade itself.
        nearMargin=std::max(.5f,nearRadius*.08f);
        nearCover=nearRadius+nearMargin;
        dynamicSize=uint32_t(std::ceil(3072.f*nearCover/nearRadius/64.f))*64u;
        for(auto& slot:nearStatic)
            slot=std::make_unique<ImageResource>(ctx,vk::Extent2D(dynamicSize,dynamicSize),ctx.depthFormat,
                Usage::eDepthStencilAttachment | Usage::eTransferSrc,vk::SampleCountFlagBits::e1);
    }
    if (nearRadius>0||std::ranges::any_of(mesh.materials, &Material::animatedCaster))
        movingShadow = std::make_unique<ImageResource>(ctx,vk::Extent2D(dynamicSize,dynamicSize),ctx.depthFormat,
            Usage::eDepthStencilAttachment | Usage::eSampled | Usage::eTransferDst,vk::SampleCountFlagBits::e1);
    vk::SamplerCreateInfo sampler;
    sampler.addressModeU = sampler.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    shadowSampler = device.createSamplerUnique(sampler);

    using Type = vk::DescriptorType;
    using StageBit = vk::ShaderStageFlagBits;
    const auto both = StageBit::eVertex | StageBit::eFragment;
    const std::array bindings{vk::DescriptorSetLayoutBinding(0,Type::eStorageBuffer,1,both),
                              vk::DescriptorSetLayoutBinding(1,Type::eStorageBuffer,1,both),
                              vk::DescriptorSetLayoutBinding(2,Type::eCombinedImageSampler,1,StageBit::eFragment),
                              vk::DescriptorSetLayoutBinding(3,Type::eCombinedImageSampler,1,StageBit::eFragment),
                              vk::DescriptorSetLayoutBinding(4,Type::eCombinedImageSampler,textureLimit,both)};
    using Bind = vk::DescriptorBindingFlagBits;
    const std::array<vk::DescriptorBindingFlags,5> bindingFlags{{{},{},{},{},Bind::ePartiallyBound|Bind::eVariableDescriptorCount}};
    vk::DescriptorSetLayoutBindingFlagsCreateInfo flagInfo(bindingFlags);
    layout = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings).setPNext(&flagInfo));
    const auto textures = uint32_t(images.size());
    const std::array sizes{vk::DescriptorPoolSize(Type::eStorageBuffer,2),
                           vk::DescriptorPoolSize(Type::eCombinedImageSampler,2+textures)};
    pool = device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},1,sizes));
    vk::DescriptorSetVariableDescriptorCountAllocateInfo variable;
    variable.descriptorSetCount = 1;
    variable.pDescriptorCounts = &textures;
    scene = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool,*layout).setPNext(&variable)).front();

    size_t environment = mesh.textures.size();

    for (uint32_t i=0;i<count;++i) {
        const Material& m = mesh.materials[i];
        alpha.push_back(m.alpha);
        unlit.push_back(m.unlit);
        animated.push_back(m.animatedCaster);
        prepass.push_back(m.depthPrepass && (m.alpha==AlphaMode::Opaque || m.alpha==AlphaMode::Mask));
        reflectable.push_back(!m.waterSurface&&!m.unlit&&m.alpha!=AlphaMode::Blend);
        if (m.environment && m.textures[0]>=0) {
            environment = size_t(m.textures[0]);
            panorama = true;
        }
        auto& params = uniforms[i];
        params = {m.base,{m.emissive,m.cutoff},
            {m.metallic,m.roughness,m.normalScale,m.occlusion},
            {m.surfaceId!=0 ? m.surfaceId : (m.environment ? 2.f : float(m.unlit)),
             float(m.doubleSided),float(m.uv1Mask|(m.palette<<8)),float(m.alpha)},m.mapping,{}};
        // Missing maps read the white texture, or the flat normal for slot 2.
        for (uint32_t j=0;j<5;++j)
            params.maps[j] = m.textures[j]<0 ? uint32_t(mesh.textures.size())+(j==2?1u:0u) : uint32_t(m.textures[j]);
    }
    std::vector<DrawRecord> draws;
    draws.reserve(mesh.parts.size()+streamed);
    for (const auto& p : mesh.parts) draws.push_back(recordOf(p));
    draws.resize(mesh.parts.size()+streamed);
    using BufferUse = vk::BufferUsageFlagBits;
    parameters = uploadBuffer(ctx,uniforms.data(),uniforms.size()*sizeof(Parameters),BufferUse::eStorageBuffer);
    // Streamed slots are written in place, so the table lives in memory the CPU can map.
    if (streamed) {
        records = std::make_unique<Buffer>(ctx,draws.size()*sizeof(DrawRecord),BufferUse::eStorageBuffer,Access::Stream);
        records->write(draws.data(),draws.size()*sizeof(DrawRecord));
    } else records = uploadBuffer(ctx,draws.data(),draws.size()*sizeof(DrawRecord),BufferUse::eStorageBuffer);
    {
        const vk::DescriptorBufferInfo recordInfo(records->handle(),0,VK_WHOLE_SIZE);
        const vk::DescriptorBufferInfo surfaceInfo(parameters->handle(),0,VK_WHOLE_SIZE);
        const vk::DescriptorImageInfo sun(*shadowSampler,shadow->view(),Layout::eDepthStencilReadOnlyOptimal);
        const vk::DescriptorImageInfo moving(*shadowSampler,movingShadow?movingShadow->view():shadow->view(),
                                             Layout::eDepthStencilReadOnlyOptimal);
        std::vector<vk::DescriptorImageInfo> maps;
        for (uint32_t t=0;t<textures;++t)
            maps.emplace_back(*samplers[t],images[t]->view(),Layout::eShaderReadOnlyOptimal);
        const std::array writes{vk::WriteDescriptorSet(scene,0,0,1,Type::eStorageBuffer,nullptr,&recordInfo),
                                vk::WriteDescriptorSet(scene,1,0,1,Type::eStorageBuffer,nullptr,&surfaceInfo),
                                vk::WriteDescriptorSet(scene,2,0,1,Type::eCombinedImageSampler,&sun),
                                vk::WriteDescriptorSet(scene,3,0,1,Type::eCombinedImageSampler,&moving),
                                vk::WriteDescriptorSet(scene,4,0,textures,Type::eCombinedImageSampler,maps.data())};
        device.updateDescriptorSets(writes,{});
    }

    std::vector<vk::DescriptorSetLayoutBinding> shared{{0,Type::eUniformBuffer,1,both},
                                                        {1,Type::eCombinedImageSampler,1,StageBit::eFragment},
                                                        {16,Type::eStorageBuffer,1,StageBit::eVertex}};
    std::vector<vk::DescriptorPoolSize> counts{{Type::eUniformBuffer,FramesInFlight},
                                                {Type::eCombinedImageSampler,FramesInFlight},
                                                {Type::eStorageBuffer,FramesInFlight}};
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
        constexpr auto actorBytes=sizeof(glm::mat4)*2*SceneView::ActorJoints*SceneView::MaxActors;
        actorBuffers[i] = std::make_unique<Buffer>(ctx,actorBytes,vk::BufferUsageFlagBits::eStorageBuffer,Access::Upload);
        vk::DescriptorBufferInfo actors(actorBuffers[i]->handle(),0,actorBytes);
        vk::DescriptorImageInfo map(*samplers.at(environment),images.at(environment)->view(),Layout::eShaderReadOnlyOptimal);
        std::vector<vk::WriteDescriptorSet> writes{{skySets[i],0,0,1,Type::eUniformBuffer,nullptr,&buffer},
                                                   {skySets[i],1,0,1,Type::eCombinedImageSampler,&map},
                                                   {skySets[i],16,0,1,Type::eStorageBuffer,nullptr,&actors}};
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

void Materials::farRecorded() {
    if(!farBuilding)return;
    farStep+=farChunks;
    farChunks=0;
    if(farStep>=FarSteps){
        farSlot=farNext;
        farReady=true;
        farBuilding=false;
        farStep=0;
    }
}

namespace {
// Light view: the sun's direction from the world origin, so light-space XY is
// a fixed frame for a given sun and texel snapping holds as the window moves.
glm::mat4 lightView(glm::vec3 direction) {
    return glm::lookAtRH(direction,glm::vec3(0),glm::vec3(0,1,0));
}
// An orthographic window of half width `half` around light-space XY `c`, whose
// depth spans 1.9 `range` towards the sun and 2 `range` away from `depth`, as
// the scene-wide map does around the scene's centre. Shaders assume 3.9 range.
glm::mat4 cascade(const glm::mat4& view, glm::vec2 c, float half, float depth, float range) {
    glm::mat4 flip(1.f);
    flip[1][1]=-1;
    return flip*glm::orthoRH_ZO(c.x-half,c.x+half,c.y-half,c.y+half,depth-1.9f*range,depth+2.f*range)*view;
}
} // namespace

void Materials::nearRecorded() {
    if(nearBuilding<0)return;
    nearStep+=nearChunks;
    nearChunks=0;
    if(nearStep>=NearSteps){
        nearActive=nearBuilding;
        nearBuilding=-1;
        nearStep=0;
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
    glm::vec3 forward{-view.cameraView[0][2],-view.cameraView[1][2],-view.cameraView[2][2]};
    auto sampled=light;
    if(farRadius>0){
        const auto basis=lightView(distant.direction);
        const glm::vec3 f=basis*glm::vec4(view.eye+forward*(.25f*farRadius),1);
        const glm::vec2 xy(f);
        const float depth=-f.z;
        const auto stale=[&](const FarSlot& s){
            return s.hour!=farHour||s.variant!=view.variant||std::abs(depth-s.depth)>.3f*farRadius||
                   glm::any(glm::greaterThan(glm::abs(xy-s.center),glm::vec2(.2f*farRadius)));
        };
        // A cut may land anywhere: draw the map it needs now.
        const bool jump=view.cameraCut;
        if(jump&&farBuilding&&stale(farNext))farBuilding=false;
        if(!farBuilding&&(!farReady||stale(farSlot))){
            const float step=2.f*farRadius/float(shadowSize);
            const auto c=glm::round(xy/step)*step;
            const float d=std::round(depth);
            farNext={cascade(basis,c,farRadius,d,farRadius),c,d,farHour,view.variant};
            farBuilding=true;
            farStep=0;
        }
        farChunks=farBuilding?(!farReady||jump?FarSteps-farStep:1u):0u;
        sampled=farFinishing()?farNext.matrix:farSlot.matrix;
    }
    Lighting data{sampled,{sun.direction,shadowRadius},{sun.radiance,sun.day},
                  {sun.sunset,float(panorama),hour,1.f/float(shadowSize)},{},{},
                  temporal.previousViewProjection,temporal.previousSurface,
                  {temporal.jitterPixels,temporal.previousSeconds,float(temporal.reset)},
                  {float(shadowRays),float(reflectionRays),view.reflectionPlanes},view.viewProjection,
                  {1.f/mirrorWidth,1.f/mirrorHeight,-view.projection[2][2],view.projection[3][2]},
                  atmosphere.constants(view,sun.direction),sampled,glm::vec4(sun.solar,0),glm::vec4(sun.lunar,0)};
    data.captureProjection=glm::scale(glm::mat4(1),glm::vec3(.88f,.88f,1))*view.viewProjection;
    const auto count = std::min(view.lights.size(),data.lights.size());
    std::copy_n(view.lights.begin(),count,data.lights.begin());
    data.localCount.x = float(count);
    data.localCount.y = movingShadow ? 1.f/float(dynamicSize) : 0.f;
    lightMatrix=closeMatrix=sampled;
    if(nearRadius>0&&farRadius>0){
        // The same light frame as the distant map, at the near sun step, with
        // the depth window following the focus and the distant map's range.
        const float zoom=shadowRadius/nearCover;
        const float nearHour=std::round(hour*480.f)/480.f;
        const auto basis=lightView(daylight(nearHour).direction);
        const glm::vec3 f=basis*glm::vec4(view.eye+forward*std::min(4.f,nearRadius*.3f),1);
        const glm::vec2 xy(f);
        const float depth=-f.z;
        const auto stale=[&](const NearSlot& s){
            return s.hour!=nearHour||s.variant!=view.variant||std::abs(depth-s.depth)>.3f*shadowRadius||
                   glm::any(glm::greaterThan(glm::abs(xy-s.center),glm::vec2(.5f*nearMargin)));
        };
        if(view.cameraCut)nearActive=nearBuilding=-1;
        if(nearBuilding<0&&(nearActive<0||stale(nearSlots[size_t(nearActive)]))){
            const float step=2.f*nearCover/float(dynamicSize);
            const auto c=glm::round(xy/step)*step;
            const float d=std::round(depth);
            nearBuilding=nearActive==0?1:0;
            nearSlots[size_t(nearBuilding)]={cascade(basis,c,nearCover,d,shadowRadius),c,d,nearHour,view.variant};
            nearStep=0;
        }
        nearChunks=nearBuilding<0?0u:nearActive<0?NearSteps-nearStep:1u;
        nearSource=nearBuilding>=0&&nearStep+nearChunks>=NearSteps?nearBuilding:nearActive;
        const auto& source=nearSlots[size_t(nearSource)];
        data.closeMatrix=closeMatrix=source.matrix;
        data.localCount={float(count),zoom,source.center};
    } else if(nearRadius>0){
        // Retain the distant map's depth range, including tall occluders.
        // Snap the XY window to texels in light space to avoid swimming. The
        // sun steps by 7.5 game seconds, well under a texel for near casters.
        const float zoom=radius/nearCover;
        const float nearHour=std::round(hour*480.f)/480.f;
        const auto close=projection*glm::lookAtRH(center+2.f*radius*daylight(nearHour).direction,center,glm::vec3(0,1,0));
        const glm::vec2 focus=close*glm::vec4(view.eye+forward*std::min(4.f,nearRadius*.3f),1);
        // Rebuild once the focus has used half the margin, leaving the other
        // half for the frames the rebuild takes.
        const float slack=.5f*nearMargin/radius;
        const auto stale=[&](const NearSlot& s){
            return s.hour!=nearHour||s.variant!=view.variant||
                   glm::any(glm::greaterThan(glm::abs(focus-s.center),glm::vec2(slack)));
        };
        if(view.cameraCut)nearActive=nearBuilding=-1;
        if(nearBuilding<0&&(nearActive<0||stale(nearSlots[size_t(nearActive)]))){
            const float step=2.f/(zoom*float(dynamicSize));
            const auto snapped=glm::round(focus/step)*step;
            glm::mat4 crop(1);
            crop[0][0]=crop[1][1]=zoom;
            crop[3][0]=-snapped.x*zoom;crop[3][1]=-snapped.y*zoom;
            nearBuilding=nearActive==0?1:0;
            nearSlots[size_t(nearBuilding)]={crop*close,snapped,0.f,nearHour,view.variant};
            nearStep=0;
        }
        // Without a ready slot the whole rebuild happens now.
        nearChunks=nearBuilding<0?0u:nearActive<0?NearSteps-nearStep:1u;
        nearSource=nearBuilding>=0&&nearStep+nearChunks>=NearSteps?nearBuilding:nearActive;
        const auto& source=nearSlots[size_t(nearSource)];
        data.closeMatrix=closeMatrix=source.matrix;
        data.localCount={float(count),zoom,source.center};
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
    if(!view.actorPoses.empty()){
        // Actor k: its current palette, then its previous one. Without history, reuse the current.
        constexpr size_t J=SceneView::ActorJoints;
        const size_t actors=view.actorPoses.size()/J;
        if(view.actorPoses.size()%J||actors>SceneView::MaxActors)throw std::invalid_argument("Actor palettes must be whole and at most MaxActors");
        const bool history=!temporal.reset&&view.previousActorPoses.size()==view.actorPoses.size();
        std::vector<glm::mat4> packed(2*J*actors);
        for(size_t a=0;a<actors;++a){
            std::copy_n(view.actorPoses.begin()+std::ptrdiff_t(a*J),J,packed.begin()+std::ptrdiff_t(2*a*J));
            const auto& prior=history?view.previousActorPoses:view.actorPoses;
            std::copy_n(prior.begin()+std::ptrdiff_t(a*J),J,packed.begin()+std::ptrdiff_t((2*a+1)*J));
        }
        actorBuffers.at(frame)->write(packed.data(),packed.size()*sizeof(glm::mat4));
    }
}

} // namespace be::vulkan
