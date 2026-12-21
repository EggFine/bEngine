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

// Missing maps read the white texture, or the flat normal for slot 2; both
// follow the mesh's own textures.
Parameters parametersOf(const Material& m, uint32_t meshTextures) {
    Parameters params{m.base,{m.emissive,m.cutoff},
        {m.metallic,m.roughness,m.normalScale,m.occlusion},
        {m.surfaceId!=0 ? m.surfaceId : (m.environment ? 2.f : float(m.unlit)),
         float(m.doubleSided),float(m.uv1Mask|(m.palette<<8)),float(m.alpha)},m.mapping,{}};
    for (uint32_t j=0;j<5;++j)
        params.maps[j] = m.textures[j]<0 ? meshTextures+(j==2?1u:0u) : uint32_t(m.textures[j]);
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

void Materials::filterMirrors(vk::CommandBuffer cmd,uint32_t layers) const {
    // The atlas boundary must coincide with a texel boundary at every level.
    static_assert(mirrorHeight%16==0 && mirrorWidth%16==0);
    generateMips(cmd,mirrorColor->image(),mirrorWidth,mirrorHeight*layers,mirrorLevels,
                 Layout::eColorAttachmentOptimal,Stage::eColorAttachmentOutput,AccessMask::eColorAttachmentWrite);
}

void Materials::bindRecords(uint32_t frame, vk::Buffer records) {
    const vk::DescriptorBufferInfo info(records,0,VK_WHOLE_SIZE);
    const vk::WriteDescriptorSet write(scenes[frame],0,0,1,vk::DescriptorType::eStorageBuffer,nullptr,&info);
    device.updateDescriptorSets(write,{});
}

void Materials::invalidateNear() {
    if(nearActive>=0)nearSlots[size_t(nearActive)].hour=-1;
    nearBuilding=-1;
    nearStep=nearChunks=0;
}

Materials::Materials(Context& ctx, const Mesh& mesh, vk::AccelerationStructureKHR acceleration):atmosphere(ctx,mesh),ctx_(ctx) {
    if (!ctx.bindless) throw std::runtime_error("Scene materials need descriptor indexing (partially bound sampled image arrays)");
    const auto limits = ctx.gpu.getProperties().limits;
    // Leave room for the frame and UI sets, which share the per-stage sampler limit.
    const uint32_t limit = std::min({limits.maxPerStageDescriptorSamplers,limits.maxPerStageDescriptorSampledImages,
                                     limits.maxDescriptorSetSamplers,limits.maxDescriptorSetSampledImages,65536u});
    textureLimit = limit>64 ? limit-64 : 0;
    uploadTextures(ctx,*this,mesh);
    if (images.size()>textureLimit) throw std::runtime_error("Scene has more textures than the device can bind");
    const auto count = uint32_t(mesh.materials.size());
    device = *ctx.device;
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
    meshTextures_=uint32_t(mesh.textures.size());
    ownTextures_=textures;
    // Room for textures added while the scene runs.
    textureCapacity_=std::min(textureLimit,textures+StreamedTextures);
    const std::array sizes{vk::DescriptorPoolSize(Type::eStorageBuffer,2*FramesInFlight),
                           vk::DescriptorPoolSize(Type::eCombinedImageSampler,(2+textureCapacity_)*FramesInFlight)};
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
    // Binding 0, the draw records, is written by bindRecords.
    surfacesBound_.fill({surfaces->handle(),surfaces->size()});
    for (const auto scene : scenes) {
        const vk::DescriptorBufferInfo surfaceInfo(surfaces->handle(),0,VK_WHOLE_SIZE);
        const vk::DescriptorImageInfo sun(*shadowSampler,shadow->view(),Layout::eDepthStencilReadOnlyOptimal);
        const vk::DescriptorImageInfo moving(*shadowSampler,movingShadow?movingShadow->view():shadow->view(),
                                             Layout::eDepthStencilReadOnlyOptimal);
        std::vector<vk::DescriptorImageInfo> maps;
        for (uint32_t t=0;t<textures;++t)
            maps.emplace_back(*samplers[t],images[t]->view(),Layout::eShaderReadOnlyOptimal);
        const std::array writes{vk::WriteDescriptorSet(scene,1,0,1,Type::eStorageBuffer,nullptr,&surfaceInfo),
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
    auto left=std::max<vk::DeviceSize>(budget,1);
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
