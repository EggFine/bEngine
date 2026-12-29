#include "RHI/Vulkan/Materials.hpp"
#include "RHI/Vulkan/Textures.hpp"
#include "Assets/TextureCook.hpp"

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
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
    glm::mat4 laterMatrix{1};
    std::array<glm::mat4,2> nearMatrix{glm::mat4(1),glm::mat4(1)},middleMatrix{glm::mat4(1),glm::mat4(1)};
    glm::vec4 cascades{};
    glm::mat4 spotMatrix{1};
    glm::vec4 surfaceWater{};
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
// Texture slots the array leaves for textures added while the scene runs.
constexpr uint32_t StreamedTextures = 16384;
// Bytes of finished textures the worker may hold before frames copy them in.
constexpr vk::DeviceSize StreamAhead = 96ull<<20;

// Seven directional maps and a perspective spot, as in Material.slang.
constexpr uint32_t SunMaps = 8;

// Missing maps read the white texture, or the flat normal for slot 2; both
// follow the mesh's own textures.
Parameters parametersOf(const Material& m, uint32_t meshTextures) {
    Parameters params{m.base,{m.emissive,m.cutoff},
        {m.metallic,m.roughness,m.normalScale,m.occlusion},
        {m.surfaceId!=0 ? m.surfaceId : (m.environment ? 2.f : float(m.unlit)),
         float(m.doubleSided),float(m.uv1Mask|(m.palette<<8)),float(m.alpha)},m.mapping,{}};
    for (uint32_t j=0;j<5;++j)
        params.maps[j] = m.textures[j]<0 ? meshTextures+(j==2?1u:0u) : uint32_t(m.textures[j]);
    // Spare words of moreMaps. The descriptor layout, texture indices
    // and 256-byte stride are shared with user shaders and remain unchanged.
    params.maps[5]=(m.waterSurface?1u:0u)|(m.textures[3]<0?2u:0u)|(m.textures[4]<0?4u:0u);
    return params;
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

void uploadTextures(Context& ctx, Materials& gpu, const Mesh& mesh) {
    Texture white, normal;
    white.width = white.height = normal.width = normal.height = 1;
    white.rgba = {255,255,255,255};
    normal.rgba = {128,128,255,255};
    std::vector<const Texture*> sources;
    // A device without the block formats gets the cooked levels decoded instead.
    std::vector<std::unique_ptr<Texture>> copies;
    for (const auto& t : mesh.textures) {
        if (!sampleable(ctx,t)) {
            copies.push_back(std::make_unique<Texture>(decoded(t)));
            sources.push_back(copies.back().get());
        } else sources.push_back(&t);
    }
    sources.push_back(&white);
    sources.push_back(&normal);

    std::vector<uint32_t> levels;
    std::vector<vk::DeviceSize> offsets;
    size_t total = 0, compressed = 0;
    for (const auto* t : sources) {
        offsets.push_back(total);
        checkTexture(*t);
        vk::Format fmt;
        if (t->format!=TextureFormat::RGBA8) {
            for (const auto& level : t->levels) total += level.size();
            fmt = blockFormat(*t);
            ++compressed;
        } else {
            total += t->rgba.size();
            fmt = t->srgb ? vk::Format::eR8G8B8A8Srgb : vk::Format::eR8G8B8A8Unorm;
        }
        const auto count=imageLevels(ctx,*t);
        levels.push_back(count);
        gpu.images.push_back(std::make_unique<ImageResource>(ctx,vk::Extent2D(t->width,t->height),fmt,
            Usage::eSampled | Usage::eTransferSrc | Usage::eTransferDst,vk::SampleCountFlagBits::e1,count));
        gpu.samplers.push_back(makeSampler(ctx,*t,count));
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

void Materials::fitMirrors(vk::Extent2D renderSize) {
    if(!mirrorSampler)return;
    // Match or exceed the scene's pixel density inside the guard band,
    // up to the existing full-size target. Keep the boundary between the
    // two planes on an exact texel at all five mip levels.
    constexpr uint32_t maxWidth=1536,maxHeight=864;
    const float scale=std::clamp(std::max(float(renderSize.width)/maxWidth,float(renderSize.height)/maxHeight)/mirrorGuard,.5f,1.f);
    const auto aligned=[&](uint32_t n){return 16u*uint32_t(std::ceil(float(n)*scale/16.f));};
    const auto width=aligned(maxWidth),height=aligned(maxHeight);
    if(mirrorColor&&width==mirrorWidth&&height==mirrorHeight)return;
    const vk::Extent2D size{width,2*height};
    auto usage=Usage::eColorAttachment|Usage::eSampled;
    if(mirrorLevels>1)usage|=Usage::eTransferSrc|Usage::eTransferDst;
    auto color=std::make_unique<ImageResource>(ctx_,size,HdrFormat,usage,vk::SampleCountFlagBits::e1,mirrorLevels);
    auto attachment=makeView(*ctx_.device,color->image(),HdrFormat,vk::ImageAspectFlagBits::eColor);
    auto depth=std::make_unique<ImageResource>(ctx_,size,ctx_.depthFormat,Usage::eDepthStencilAttachment|Usage::eSampled,vk::SampleCountFlagBits::e1);
    const vk::DescriptorImageInfo sky(*mirrorSampler,color->view(),Layout::eShaderReadOnlyOptimal);
    const vk::DescriptorImageInfo z(*depthSampler,depth->view(),Layout::eDepthStencilReadOnlyOptimal);
    for(auto set:skySets){
        constexpr auto type=vk::DescriptorType::eCombinedImageSampler;
        const std::array writes{vk::WriteDescriptorSet(set,3,0,1,type,&sky),vk::WriteDescriptorSet(set,4,0,1,type,&z)};
        ctx_.device->updateDescriptorSets(writes,{});
    }
    mirrorAttachment=std::move(attachment);
    mirrorColor=std::move(color);
    mirrorDepth=std::move(depth);
    mirrorWidth=width;mirrorHeight=height;
    mirrorsReady=false;
    ctx_.log.info("Planar reflections: {}x{} per plane, {} levels",width,height,mirrorLevels);
}

void Materials::filterMirrors(vk::CommandBuffer cmd,uint32_t layers) const {
    generateMips(cmd,mirrorColor->image(),mirrorWidth,mirrorHeight*layers,mirrorLevels,
                 Layout::eColorAttachmentOptimal,Stage::eColorAttachmentOutput,AccessMask::eColorAttachmentWrite);
}

void Materials::bindRecords(uint32_t frame, vk::Buffer records) {
    const vk::DescriptorBufferInfo info(records,0,VK_WHOLE_SIZE);
    const vk::WriteDescriptorSet write(scenes[frame],0,0,1,vk::DescriptorType::eStorageBuffer,nullptr,&info);
    device.updateDescriptorSets(write,{});
}

void Materials::resetShadows() {
    for(auto* map:{nearby.get(),middle.get(),distant.get()})if(map)map->reset();
}

Materials::Materials(Context& ctx, const Mesh& mesh, vk::AccelerationStructureKHR acceleration):atmosphere(ctx,mesh),ctx_(ctx) {
    if (!ctx.bindless) throw std::runtime_error("Scene materials need descriptor indexing (partially bound sampled image arrays)");
    const auto limits = ctx.gpu.getProperties().limits;
    // A scene shares the fragment stage with shadows, UI, sky, cloud maps
    // and (optionally) two mirror maps. Some bindless devices expose 64 samplers.
    constexpr uint32_t reserved = SunMaps + 1 + 1 + std::tuple_size_v<decltype(atmosphere.descriptors())>
#ifdef BENGINE_PLANAR
        + 2
#endif
        ;
    // Two scene buffers, four lighting buffers and an optional acceleration structure.
    const uint32_t buffers = acceleration ? 7u : 6u;
    const uint32_t resources = limits.maxPerStageResources;
    const uint32_t limit = std::min({limits.maxPerStageDescriptorSamplers,limits.maxPerStageDescriptorSampledImages,
                                     limits.maxDescriptorSetSamplers,limits.maxDescriptorSetSampledImages,
                                     resources>buffers ? resources-buffers : 0u,65536u});
    textureLimit = limit>reserved ? limit-reserved : 0;
    uploadTextures(ctx,*this,mesh);
    if (images.size()>textureLimit) throw std::runtime_error("Scene has more textures than the device can bind");
    const auto count = uint32_t(mesh.materials.size());
    device = *ctx.device;
    std::vector<Parameters> uniforms(count);

    center = (mesh.maximum+mesh.minimum)*0.5f;
    radius = std::max(0.1f,glm::length(mesh.maximum-mesh.minimum)*0.505f);
    shadowRadius = radius;
    const auto sampled = Usage::eDepthStencilAttachment | Usage::eSampled;
    if (mesh.nearShadowRadius>0) {
        nearRadius = mesh.nearShadowRadius;
        dynamicSize = NearSize;
        if (mesh.farShadowRadius>0) shadowRadius = mesh.farShadowRadius;
        nearby = std::make_unique<RollingShadow>(ctx,nearRadius,NearSize,NearSteps,shadowRadius);
        middle = std::make_unique<RollingShadow>(ctx,std::min(MiddleRadius,shadowRadius),MiddleSize,MiddleSteps,shadowRadius);
        distant = std::make_unique<RollingShadow>(ctx,shadowRadius,shadowSize,FarSteps,shadowRadius);
    } else shadow = std::make_unique<ImageResource>(ctx,vk::Extent2D(shadowSize,shadowSize),ctx.depthFormat,sampled,vk::SampleCountFlagBits::e1);
    if (nearRadius>0||std::ranges::any_of(mesh.materials, &Material::animatedCaster))
        movingShadow = std::make_unique<ImageResource>(ctx,vk::Extent2D(dynamicSize,dynamicSize),
            nearRadius>0?RollingShadow::Format:ctx.depthFormat,sampled,vk::SampleCountFlagBits::e1);
    vk::SamplerCreateInfo sampler;
    sampler.addressModeU = sampler.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    depthSampler = device.createSamplerUnique(sampler);
    // One sample compares four texels and blends the results, where the format
    // allows it. Elsewhere the edges are a little rougher.
    auto comparing = sampler;
    comparing.compareEnable = VK_TRUE;
    comparing.compareOp = vk::CompareOp::eLessOrEqual;
    const auto blends = [&](vk::Format f) {
        return bool(ctx.gpu.getFormatProperties(f).optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImageFilterLinear);
    };
    if (blends(ctx.depthFormat) && blends(RollingShadow::Format)) comparing.minFilter = comparing.magFilter = vk::Filter::eLinear;
    shadowSampler = device.createSamplerUnique(comparing);

    using Type = vk::DescriptorType;
    using StageBit = vk::ShaderStageFlagBits;
    const auto both = StageBit::eVertex | StageBit::eFragment;
    const std::array bindings{vk::DescriptorSetLayoutBinding(0,Type::eStorageBuffer,1,both),
                              vk::DescriptorSetLayoutBinding(1,Type::eStorageBuffer,1,both),
                              vk::DescriptorSetLayoutBinding(2,Type::eCombinedImageSampler,SunMaps,StageBit::eFragment),
                              vk::DescriptorSetLayoutBinding(4,Type::eCombinedImageSampler,textureLimit,both)};
    using Bind = vk::DescriptorBindingFlagBits;
    const std::array<vk::DescriptorBindingFlags,4> bindingFlags{{{},{},{},Bind::ePartiallyBound|Bind::eVariableDescriptorCount}};
    vk::DescriptorSetLayoutBindingFlagsCreateInfo flagInfo(bindingFlags);
    layout = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings).setPNext(&flagInfo));
    const auto textures = uint32_t(images.size());
    meshTextures_=uint32_t(mesh.textures.size());
    ownTextures_=textures;
    // Room for textures added while the scene runs.
    textureCapacity_=std::min(textureLimit,textures+StreamedTextures);
    const std::array sizes{vk::DescriptorPoolSize(Type::eStorageBuffer,2*FramesInFlight),
                           vk::DescriptorPoolSize(Type::eCombinedImageSampler,(SunMaps+textureCapacity_)*FramesInFlight)};
    pool = device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},FramesInFlight,sizes));
    const std::array<uint32_t,FramesInFlight> variableCounts=[&]{std::array<uint32_t,FramesInFlight> a{};a.fill(textureCapacity_);return a;}();
    vk::DescriptorSetVariableDescriptorCountAllocateInfo variable;
    variable.setDescriptorCounts(variableCounts);
    const std::vector<vk::DescriptorSetLayout> sceneLayouts(FramesInFlight,*layout);
    const auto allocated = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool,sceneLayouts).setPNext(&variable));
    std::copy(allocated.begin(),allocated.end(),scenes.begin());

    size_t environment = mesh.textures.size();

    for (uint32_t i=0;i<count;++i) {
        const Material& m = mesh.materials[i];
        if (m.environment && m.textures[0]>=0) {
            environment = size_t(m.textures[0]);
            panorama = true;
        }
        uniforms[i]=parametersOf(m,meshTextures_);
    }
    meshMaterials_=count;
    parameters_.resize(count);
    liveMaterials_.assign(count,1);
    for (uint32_t i=0;i<count;++i) std::memcpy(parameters_[i].data(),&uniforms[i],sizeof(Parameters));
    using BufferUse = vk::BufferUsageFlagBits;
    surfaces = std::make_unique<DeviceTable>(ctx,BufferUse::eStorageBuffer,std::max<size_t>(uniforms.size(),1)*sizeof(Parameters));
    surfaces->uploadNow(0,uniforms.data(),uniforms.size()*sizeof(Parameters));
    // Binding 0, the draw records, is written by bindRecords, and binding 2, the shadow maps, by update.
    surfacesBound_.fill({surfaces->handle(),surfaces->size()});
    for (const auto scene : scenes) {
        const vk::DescriptorBufferInfo surfaceInfo(surfaces->handle(),0,VK_WHOLE_SIZE);
        std::vector<vk::DescriptorImageInfo> maps;
        for (uint32_t t=0;t<textures;++t)
            maps.emplace_back(*samplers[t],images[t]->view(),Layout::eShaderReadOnlyOptimal);
        const std::array writes{vk::WriteDescriptorSet(scene,1,0,1,Type::eStorageBuffer,nullptr,&surfaceInfo),
                                vk::WriteDescriptorSet(scene,4,0,textures,Type::eCombinedImageSampler,maps.data())};
        device.updateDescriptorSets(writes,{});
    }

    std::vector<vk::DescriptorSetLayoutBinding> shared{{0,Type::eUniformBuffer,1,both},
                                                        {1,Type::eCombinedImageSampler,1,StageBit::eFragment},
                                                        {16,Type::eStorageBuffer,1,both},
                                                        // The light in rooms, which RoomTable writes each frame.
                                                        {17,Type::eStorageBuffer,1,StageBit::eFragment},
                                                        {18,Type::eStorageBuffer,1,StageBit::eFragment}};
    std::vector<vk::DescriptorPoolSize> counts{{Type::eUniformBuffer,FramesInFlight},
                                                {Type::eCombinedImageSampler,FramesInFlight},
                                                {Type::eStorageBuffer,3*FramesInFlight}};
    if (acceleration) {
        shared.emplace_back(2,Type::eAccelerationStructureKHR,1,StageBit::eFragment);
        counts.emplace_back(Type::eAccelerationStructureKHR,FramesInFlight);
    }
#ifdef BENGINE_PLANAR
    using F=vk::FormatFeatureFlagBits;
    const auto blit=F::eBlitSrc|F::eBlitDst|F::eSampledImageFilterLinear;
    const auto flags=ctx.gpu.getFormatProperties(HdrFormat).optimalTilingFeatures;
    if((flags&blit)==blit)mirrorLevels=5;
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
        if (acceleration) {
            rayInfo.setAccelerationStructures(acceleration);
            writes.emplace_back(skySets[i],2,0,1,Type::eAccelerationStructureKHR);
            writes.back().pNext = &rayInfo;
        }
        device.updateDescriptorSets(writes,{});
    }
}

Materials::~Materials() = default;

uint32_t Materials::addTexture(Texture texture) {
    checkTexture(texture);
    uint32_t slot;
    if (!freeSlots_.empty()) { slot=freeSlots_.back(); freeSlots_.pop_back(); }
    else {
        slot=ownTextures_+uint32_t(slots_.size());
        if (slot>=textureCapacity_) throw std::length_error("Texture array full");
        slots_.emplace_back();
        images.emplace_back();
        samplers.emplace_back();
    }
    auto& s=slots_[slot-ownTextures_];
    s={++serial_,true,false,texture.format==TextureFormat::BC5};
    for (auto& d : dirty_) d.push_back(slot);
    if (!streamer_) streamer_=std::make_unique<TextureStreamer>(ctx_,StreamAhead);
    streamer_->submit(slot,s.serial,std::move(texture));
    ++addedTextures_;
    return slot;
}

void Materials::removeTexture(uint32_t slot, uint64_t frame) {
    if (slot<ownTextures_ || slot>=ownTextures_+slots_.size() || !slots_[slot-ownTextures_].used)
        throw std::invalid_argument("Unknown texture");
    auto& s=slots_[slot-ownTextures_];
    // A newer serial drops an upload still under way.
    s={++serial_,false,false,false};
    for (auto& d : dirty_) d.push_back(slot);
    retired_.push_back({frame,std::move(images[slot]),std::move(samplers[slot]),{},slot,~0u});
    --addedTextures_;
}

bool Materials::textureReady(uint32_t slot) const {
    if (slot<ownTextures_) return true;
    return slot<ownTextures_+slots_.size() && slots_[slot-ownTextures_].ready;
}

size_t Materials::pendingTextures() const { return (streamer_ ? streamer_->pending() : 0)+(copying_ ? 1 : 0); }

uint32_t Materials::addMaterial(const Material& m) {
    // The scene decides at load whether it has a panorama and a moving shadow map.
    if (m.environment) throw std::invalid_argument("Added materials cannot be environment maps");
    if (m.animatedCaster && !movingShadow) throw std::invalid_argument("Scene has no shadow map for animated casters");
    for (const auto t : m.textures) {
        if (t<0) continue;
        const auto slot=uint32_t(t);
        const bool own=slot<meshTextures_;
        const bool added=slot>=ownTextures_ && slot<ownTextures_+slots_.size() && slots_[slot-ownTextures_].used;
        if (!own && !added) throw std::invalid_argument("Material texture outside the scene");
    }
    uint32_t id;
    if (!freeMaterials_.empty()) { id=freeMaterials_.back(); freeMaterials_.pop_back(); }
    else { id=uint32_t(parameters_.size()); parameters_.emplace_back(); liveMaterials_.push_back(0); }
    const auto params=parametersOf(m,meshTextures_);
    std::memcpy(parameters_[id].data(),&params,sizeof(params));
    liveMaterials_[id]=1;
    surfaces->reserve((size_t(id)+1)*sizeof(Parameters));
    surfaces->write(id*sizeof(Parameters),&params,sizeof(params));
    return id;
}

void Materials::removeMaterial(uint32_t id, uint64_t frame) {
    if (id<meshMaterials_ || id>=liveMaterials_.size() || !liveMaterials_[id]) throw std::invalid_argument("Unknown material");
    liveMaterials_[id]=0;
    retired_.push_back({frame,{},{},{},~0u,id});
}

void Materials::writeSlot(uint32_t frame, uint32_t slot) {
    const bool ready=textureReady(slot) && images[slot];
    const auto fallback=meshTextures_+(slot>=ownTextures_ && slots_[slot-ownTextures_].normal ? 1u : 0u);
    const auto shown=ready ? slot : fallback;
    const vk::DescriptorImageInfo map(*samplers[shown],images[shown]->view(),Layout::eShaderReadOnlyOptimal);
    const vk::WriteDescriptorSet write(scenes[frame],4,slot,1,vk::DescriptorType::eCombinedImageSampler,&map);
    device.updateDescriptorSets(write,{});
}

void Materials::streamTextures(vk::CommandBuffer cmd, uint32_t frame, uint64_t frameCount, vk::DeviceSize budget) {
    // Whole textures while they fit, then rows of the next: at least one row a frame.
    auto left=budget;
    while (streamer_ && left) {
        if (!copying_ && !(copying_=streamer_->next(budget))) break;
        auto& u=*copying_;
        const bool current=u.slot>=ownTextures_ && u.slot<ownTextures_+slots_.size() &&
                           slots_[u.slot-ownTextures_].used && slots_[u.slot-ownTextures_].serial==u.serial;
        if (!current || !u.error.empty()) {
            if (current) ctx_.log.warn("Texture {} unavailable: {}",u.slot,u.error);
            // Removed while it was made or copied: earlier frames may still be copying in.
            retired_.push_back({frameCount,std::move(u.image),std::move(u.sampler),std::move(u.staging),~0u,~0u});
            copying_.reset();
            continue;
        }
        const auto sent=recordPiece(cmd,u,left);
        addedBytes_+=sent;
        left=sent<left?left-sent:0;
        if (!u.copied()) break;
        images[u.slot]=std::move(u.image);
        samplers[u.slot]=std::move(u.sampler);
        slots_[u.slot-ownTextures_].ready=true;
        retired_.push_back({frameCount,{},{},std::move(u.staging),~0u,~0u});
        for (auto& d : dirty_) d.push_back(u.slot);
        copying_.reset();
    }
    // This frame's set: its earlier frame has finished, and the copies above
    // come first. Only what changed is written.
    const std::pair table{surfaces->handle(),surfaces->size()};
    if (surfacesBound_[frame]!=table) {
        const vk::DescriptorBufferInfo surfaceInfo(table.first,0,VK_WHOLE_SIZE);
        device.updateDescriptorSets(vk::WriteDescriptorSet(scenes[frame],1,0,1,vk::DescriptorType::eStorageBuffer,nullptr,&surfaceInfo),{});
        surfacesBound_[frame]=table;
    }
    for (const auto slot : dirty_[frame]) writeSlot(frame,slot);
    dirty_[frame].clear();
}

bool Materials::flush(vk::CommandBuffer cmd, Buffer& staging, vk::DeviceSize& at, uint64_t frame) {
    if (!surfaces->pending()) return false;
    surfaces->flush(cmd,staging,at,frame);
    return true;
}

void Materials::release(uint64_t frame) {
    surfaces->release(frame);
    std::erase_if(retired_,[&](Retired& r){
        if (frame<r.frame+FramesInFlight+1) return false;
        if (r.slot!=~0u) freeSlots_.push_back(r.slot);
        if (r.material!=~0u) freeMaterials_.push_back(r.material);
        if (streamer_ && (r.image || r.sampler || r.staging))
            streamer_->dispose({std::move(r.image),std::move(r.sampler),std::move(r.staging)});
        return true;
    });
}

void Materials::adopt(Materials& old) {
    if (old.ownTextures_!=ownTextures_ || old.meshMaterials_!=meshMaterials_) throw std::logic_error("Adopting materials of another scene");
    images.resize(old.images.size());
    samplers.resize(old.samplers.size());
    for (size_t k=ownTextures_;k<old.images.size();++k) {
        images[k]=std::move(old.images[k]);
        samplers[k]=std::move(old.samplers[k]);
    }
    slots_=std::move(old.slots_);
    freeSlots_=std::move(old.freeSlots_);
    serial_=old.serial_;
    addedTextures_=old.addedTextures_;
    addedBytes_=old.addedBytes_;
    streamer_=std::move(old.streamer_);
    copying_=std::move(old.copying_);
    retired_=std::move(old.retired_);
    freeMaterials_=std::move(old.freeMaterials_);
    liveMaterials_=std::move(old.liveMaterials_);
    parameters_=std::move(old.parameters_);
    if (parameters_.size()>meshMaterials_) {
        surfaces->reserve(parameters_.size()*sizeof(Parameters));
        for (size_t k=meshMaterials_;k<parameters_.size();++k)
            surfaces->write(k*sizeof(Parameters),parameters_[k].data(),sizeof(Parameters));
    }
    for (auto& d : dirty_)
        for (uint32_t k=ownTextures_;k<ownTextures_+slots_.size();++k) d.push_back(k);
}

void Materials::update(uint32_t frame,const SceneView& view,const TemporalFrame& temporal,bool shadowRays,bool reflectionRays) {
    const auto hour = view.solarHour;
    const auto sun = daylight(hour);
    steppedHour=nearRadius>0?std::round(hour*120.f)/120.f:hour;
    const glm::vec3 forward{-view.cameraView[0][2],-view.cameraView[1][2],-view.cameraView[2][2]};
    std::array<vk::ImageView,SunMaps> maps;
    if(nearRadius>0){
        // The windows reach farther ahead of the camera than behind it.
        const auto ahead=[&](float metres){return view.eye+forward*metres;};
        const auto close=ahead(std::min(4.f,nearRadius*.3f));
        nearby->update(close,hour,view.seconds,view.cameraCut);
        middle->update(ahead(.25f*middle->radius),hour,view.seconds,view.cameraCut);
        distant->update(ahead(.25f*distant->radius),hour,view.seconds,view.cameraCut);
        closeMatrix=sunWindow(sun.direction,close,nearRadius,dynamicSize,shadowRadius);
        lightMatrix=distant->earlier().matrix;
        maps[0]=movingShadow->view();
        for(size_t k=1;const auto* map:{nearby.get(),middle.get(),distant.get()}){
            maps[k++]=map->earlier().image->view();
            maps[k++]=map->later().image->view();
        }
    } else {
        auto projection = glm::orthoRH_ZO(-radius,radius,-radius,radius,0.1f*radius,4.f*radius);
        projection[1][1] *= -1;
        lightMatrix=closeMatrix=projection*glm::lookAtRH(center+2.f*radius*sun.direction,center,glm::vec3(0,1,0));
        maps.fill(shadow->view());
        if(movingShadow)maps[0]=movingShadow->view();
    }
    // Bind a live fallback when there is no projector. Do not expose an
    // uninitialised image or reuse a light index from the previous frame.
    maps[7]=maps[5];
    spotActive=false;
    uint32_t projector=0;
    for(size_t k=0;k<std::min<size_t>(8,view.lights.size());++k){
        const auto& lamp=view.lights[k];
        const auto cone=lamp.spot;
        const auto reach=lamp.positionRadius.w;
        const glm::vec3 origin(lamp.positionRadius),axis(cone);
        if(!(cone.w>.05f&&cone.w<1.f&&reach>.08f&&lamp.colorIntensity.w>0&&glm::dot(axis,axis)>.001f))continue;
        const auto direction=glm::normalize(axis);
        const glm::vec3 up=std::abs(direction.y)>.995f?glm::vec3(0,0,1):glm::vec3(0,1,0);
        // Small guard band keeps the entire filter inside the map.
        const auto half=std::clamp(std::acos(cone.w)*1.04f,.016f,1.55f);
        auto projection=glm::perspectiveRH_ZO(half*2,1.f,.04f,reach);
        projection[1][1]*=-1;
        spotMatrix=projection*glm::lookAtRH(origin,origin+direction,up);
        if(!spotShadow)spotShadow=std::make_unique<ImageResource>(ctx_,vk::Extent2D(spotSize,spotSize),ctx_.depthFormat,
            Usage::eDepthStencilAttachment|Usage::eSampled,vk::SampleCountFlagBits::e1);
        maps[7]=spotShadow->view();
        projector=uint32_t(k+1);
        spotActive=true;
        break;
    }
    // Contents change on every shadow update. Descriptors change only
    // on a map rotation, first use or projector toggle, per frame slot.
    if(shadowViews_[frame]!=maps){
        std::array<vk::DescriptorImageInfo,SunMaps> infos;
        for(size_t k=0;k<maps.size();++k)infos[k]={*shadowSampler,maps[k],Layout::eDepthStencilReadOnlyOptimal};
        device.updateDescriptorSets(vk::WriteDescriptorSet(scenes[frame],2,0,vk::DescriptorType::eCombinedImageSampler,infos),{});
        shadowViews_[frame]=maps;
    }
    Lighting data{lightMatrix,{sun.direction,shadowRadius},{sun.radiance,sun.day},
                  {sun.sunset,float(panorama),hour,0},{},{},
                  temporal.previousViewProjection,temporal.previousSurface,
                  {temporal.jitterPixels,temporal.previousSeconds,float(temporal.reset)},
                  {float(shadowRays),float(reflectionRays),view.reflectionPlanes},view.viewProjection,
                  {1.f/mirrorWidth,1.f/mirrorHeight,-view.projection[2][2],view.projection[3][2]},
                  atmosphere.constants(view,sun.direction),closeMatrix,glm::vec4(sun.solar,0),glm::vec4(sun.lunar,0)};
    data.captureProjection=glm::scale(glm::mat4(1),glm::vec3(mirrorGuard,mirrorGuard,1))*view.viewProjection;
    const auto count = std::min(view.lights.size(),data.lights.size());
    std::copy_n(view.lights.begin(),count,data.lights.begin());
    data.localCount.x = float(count);
    data.localCount.z=float(projector);
    data.localCount.w=1.f/float(spotSize);
    data.spotMatrix=spotMatrix;
    data.surfaceWater=view.environment.weather.surfaceWater();
    if(nearRadius>0){
        data.localCount.y=nearby->fade();
        data.nearMatrix={nearby->earlier().matrix,nearby->later().matrix};
        data.laterMatrix=distant->later().matrix;
        data.middleMatrix={middle->earlier().matrix,middle->later().matrix};
        data.cascades={nearRadius,middle->radius,middle->fade(),distant->fade()};
    } else data.cascades={0,float(movingShadow!=nullptr),0,0};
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
        auto& packed=actorUpload;
        packed.resize(2*J*actors);
        for(size_t a=0;a<actors;++a){
            std::copy_n(view.actorPoses.begin()+std::ptrdiff_t(a*J),J,packed.begin()+std::ptrdiff_t(2*a*J));
            const auto& prior=history?view.previousActorPoses:view.actorPoses;
            std::copy_n(prior.begin()+std::ptrdiff_t(a*J),J,packed.begin()+std::ptrdiff_t((2*a+1)*J));
        }
        actorBuffers.at(frame)->write(packed.data(),packed.size()*sizeof(glm::mat4));
    }
}

} // namespace be::vulkan
