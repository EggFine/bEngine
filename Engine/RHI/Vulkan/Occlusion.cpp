#include "RHI/Vulkan/Occlusion.hpp"
#include "RHI/Vulkan/Pipeline.hpp"

#include <bit>
#include <vector>

namespace be::vulkan {
namespace {
using Stage = vk::PipelineStageFlagBits2;
using Mask = vk::AccessFlagBits2;
using Layout = vk::ImageLayout;

struct Reduce {
    uint32_t sourceWidth, sourceHeight, targetWidth, targetHeight;
    uint32_t reverse, pad[3];
};
struct Cull {
    glm::mat4 viewProjection;
    uint32_t first, count, mode, reverse;
    float width, height;
    uint32_t levels, drawn;
};
static_assert(sizeof(Cull) == 96);

vk::UniquePipeline compute(vk::Device device,PipelineCache& cache, vk::PipelineLayout layout, const std::filesystem::path& file) {
    const auto module = loadShader(device, file);
    const vk::ComputePipelineCreateInfo info({}, {{}, vk::ShaderStageFlagBits::eCompute, *module, "main"}, layout);
    return cache.compute(info);
}

vk::Extent2D half(vk::Extent2D e) { return {std::max(1u,(e.width+1)/2), std::max(1u,(e.height+1)/2)}; }
// Logical reduction rounds up to keep the last pixel. Vulkan mip extents
// round down. Align the allocation once so every logical level fits, even
// when the render target has an odd width or height. Dispatch only the
// logical area and clamp reads to it; padding is never sampled.
constexpr uint32_t padded(uint32_t n, uint32_t levels) {
    const auto alignment=1u<<(levels-1);
    return (n+alignment-1)&~(alignment-1);
}
static_assert(padded(534,6)==544 && padded(300,6)==320 && padded(1,1)==1);
} // namespace

Occlusion::Occlusion(Context& ctx, const Swapchain& swap, const std::filesystem::path& shaders)
    : ctx_(ctx), swap_(swap), size_(half(swap.renderSize)) {
    const auto device = *ctx.device;
    // Six levels: a texel of the last covers 64 pixels. Larger rectangles read
    // a few more texels instead of costing more dispatches.
    levels_ = std::min(6u,uint32_t(std::bit_width(std::max(size_.width,size_.height))));
    using Usage = vk::ImageUsageFlagBits;
    const vk::Extent2D allocated{padded(size_.width,levels_),padded(size_.height,levels_)};
    pyramid_ = std::make_unique<ImageResource>(ctx,allocated,vk::Format::eR32Sfloat,Usage::eStorage|Usage::eSampled,
                                               vk::SampleCountFlagBits::e1,levels_);
    for (uint32_t l=0;l<levels_;++l)
        levelViews_.push_back(device.createImageViewUnique({{},pyramid_->image(),vk::ImageViewType::e2D,vk::Format::eR32Sfloat,{},
                                                            {vk::ImageAspectFlagBits::eColor,l,1,0,1}}));
    // The pyramid stays in the general layout: the culling shader binds it even
    // in the phase that does not read it, the first frame included.
    upload(ctx,[&](vk::CommandBuffer cmd){
        const vk::ImageMemoryBarrier2 general(Stage::eNone,Mask::eNone,Stage::eComputeShader,Mask::eShaderSampledRead,
            Layout::eUndefined,Layout::eGeneral,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,pyramid_->image(),
            {vk::ImageAspectFlagBits::eColor,0,levels_,0,1});
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(general));
    });
    none_ = std::make_unique<Buffer>(ctx,16,vk::BufferUsageFlagBits::eStorageBuffer,Access::Device);

    using Type = vk::DescriptorType;
    const auto stage = vk::ShaderStageFlagBits::eCompute;
    const std::array reduceBindings{vk::DescriptorSetLayoutBinding(0,Type::eSampledImage,1,stage),
                                    vk::DescriptorSetLayoutBinding(1,Type::eStorageImage,1,stage)};
    reduceLayout_ = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(reduceBindings));
    const std::array cullBindings{vk::DescriptorSetLayoutBinding(0,Type::eStorageBuffer,1,stage),
                                  vk::DescriptorSetLayoutBinding(1,Type::eStorageBuffer,1,stage),
                                  vk::DescriptorSetLayoutBinding(2,Type::eStorageBuffer,1,stage),
                                  vk::DescriptorSetLayoutBinding(3,Type::eSampledImage,1,stage),
                                  vk::DescriptorSetLayoutBinding(4,Type::eStorageBuffer,1,stage),
                                  vk::DescriptorSetLayoutBinding(5,Type::eStorageBuffer,1,stage)};
    cullLayout_ = device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(cullBindings));
    const vk::PushConstantRange reducePush(stage,0,sizeof(Reduce)), cullPush(stage,0,sizeof(Cull));
    reducePipelineLayout_ = device.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(*reduceLayout_).setPushConstantRanges(reducePush));
    cullPipelineLayout_ = device.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(*cullLayout_).setPushConstantRanges(cullPush));
    reduce_ = compute(device,ctx.cache,*reducePipelineLayout_,shaders/"HiZ.compute.spv");
    cull_ = compute(device,ctx.cache,*cullPipelineLayout_,shaders/"Cull.compute.spv");

    const uint32_t reduceCount = FramesInFlight+levels_-1;
    const std::array sizes{vk::DescriptorPoolSize(Type::eSampledImage,reduceCount+FramesInFlight),
                           vk::DescriptorPoolSize(Type::eStorageImage,reduceCount),
                           vk::DescriptorPoolSize(Type::eStorageBuffer,5*FramesInFlight)};
    pool_ = device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},reduceCount+FramesInFlight,sizes));
    const std::vector<vk::DescriptorSetLayout> reduceLayouts(reduceCount,*reduceLayout_);
    reduceSets_ = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool_,reduceLayouts));
    const std::vector<vk::DescriptorSetLayout> cullLayouts(FramesInFlight,*cullLayout_);
    const auto sets = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool_,cullLayouts));
    std::copy(sets.begin(),sets.end(),cullSets_.begin());

    std::vector<vk::DescriptorImageInfo> images;
    images.reserve(2*reduceCount+FramesInFlight);
    std::vector<vk::WriteDescriptorSet> writes;
    const auto image = [&](vk::DescriptorSet set,uint32_t binding,Type type,vk::ImageView view,Layout layout){
        images.emplace_back(vk::Sampler{},view,layout);
        writes.emplace_back(set,binding,0,1,type,&images.back());
    };
    for (uint32_t f=0;f<FramesInFlight;++f) {
        image(reduceSets_[f],0,Type::eSampledImage,swap.targets[f].depth->view(),Layout::eDepthStencilReadOnlyOptimal);
        image(reduceSets_[f],1,Type::eStorageImage,*levelViews_[0],Layout::eGeneral);
    }
    for (uint32_t l=1;l<levels_;++l) {
        image(reduceSets_[FramesInFlight+l-1],0,Type::eSampledImage,*levelViews_[l-1],Layout::eGeneral);
        image(reduceSets_[FramesInFlight+l-1],1,Type::eStorageImage,*levelViews_[l],Layout::eGeneral);
    }
    for (uint32_t f=0;f<FramesInFlight;++f) image(cullSets_[f],3,Type::eSampledImage,pyramid_->view(),Layout::eGeneral);
    device.updateDescriptorSets(writes,{});
}

void Occlusion::bind(uint32_t frame, const Bindings& next) {
    // Rewritten every time: a replaced buffer's handle may come back for another.
    auto use=next;
    if (!use.draws) use.draws=none_->handle();
    bound_[frame]=use;
    const std::array<std::pair<uint32_t,vk::Buffer>,5> bound{{{0,use.commands},{1,use.records},{2,use.visible},
                                                              {4,use.clusters},{5,use.draws}}};
    std::array<vk::DescriptorBufferInfo,5> buffers;
    std::array<vk::WriteDescriptorSet,5> writes;
    for (size_t k=0;k<bound.size();++k) {
        buffers[k]=vk::DescriptorBufferInfo(bound[k].second,0,VK_WHOLE_SIZE);
        writes[k]=vk::WriteDescriptorSet(cullSets_[frame],bound[k].first,0,1,vk::DescriptorType::eStorageBuffer,nullptr,&buffers[k]);
    }
    ctx_.device->updateDescriptorSets(writes,{});
}

void Occlusion::build(vk::CommandBuffer cmd, uint32_t frame) const {
    const auto depth = swap_.targets[frame].depth->image();
    const auto depthRange = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eDepth,0,1,0,1);
    const auto colorRange = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor,0,levels_,0,1);
    // The pyramid is rebuilt from scratch; earlier reads must finish first.
    const std::array before{
        vk::ImageMemoryBarrier2(Stage::eEarlyFragmentTests|Stage::eLateFragmentTests,Mask::eDepthStencilAttachmentWrite,Stage::eComputeShader,Mask::eShaderSampledRead,
            Layout::eDepthStencilAttachmentOptimal,Layout::eDepthStencilReadOnlyOptimal,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,depth,depthRange),
        vk::ImageMemoryBarrier2(Stage::eComputeShader,Mask::eShaderSampledRead|Mask::eShaderStorageWrite,Stage::eComputeShader,Mask::eShaderStorageWrite,
            Layout::eGeneral,Layout::eGeneral,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,pyramid_->image(),colorRange)};
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(before));
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute,*reduce_);
    vk::Extent2D source = swap_.renderSize, target = size_;
    for (uint32_t l=0;l<levels_;++l) {
        const auto set = l==0 ? reduceSets_[frame] : reduceSets_[FramesInFlight+l-1];
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute,*reducePipelineLayout_,0,set,{});
        const Reduce push{source.width,source.height,target.width,target.height,uint32_t(ctx_.reverseDepth),{}};
        cmd.pushConstants(*reducePipelineLayout_,vk::ShaderStageFlagBits::eCompute,0,sizeof(push),&push);
        cmd.dispatch((target.width+7)/8,(target.height+7)/8,1);
        const vk::ImageMemoryBarrier2 next(Stage::eComputeShader,Mask::eShaderStorageWrite,Stage::eComputeShader,Mask::eShaderSampledRead|Mask::eShaderStorageWrite,
            Layout::eGeneral,Layout::eGeneral,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,pyramid_->image(),{vk::ImageAspectFlagBits::eColor,l,1,0,1});
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(next));
        source = target;
        target = half(target);
    }
    const vk::ImageMemoryBarrier2 after(Stage::eComputeShader,Mask::eShaderSampledRead,Stage::eEarlyFragmentTests|Stage::eLateFragmentTests,
        Mask::eDepthStencilAttachmentRead|Mask::eDepthStencilAttachmentWrite,Layout::eDepthStencilReadOnlyOptimal,Layout::eDepthStencilAttachmentOptimal,
        VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,depth,depthRange);
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setImageMemoryBarriers(after));
}

void Occlusion::begin(vk::CommandBuffer cmd, uint32_t frame, Mode mode, bool clear) const {
    // Earlier indirect reads and culling of these commands come first.
    const vk::MemoryBarrier2 before(Stage::eDrawIndirect|Stage::eComputeShader,Mask::eIndirectCommandRead|Mask::eShaderStorageRead|Mask::eShaderStorageWrite,
                                    Stage::eComputeShader|Stage::eClear,Mask::eShaderStorageRead|Mask::eShaderStorageWrite|Mask::eTransferWrite);
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(before));
    if (mode == Final && clear) {
        // Parts become visible again only where a final test finds them.
        cmd.fillBuffer(bound_[frame].visible,0,VK_WHOLE_SIZE,0);
        const vk::MemoryBarrier2 cleared(Stage::eClear,Mask::eTransferWrite,Stage::eComputeShader,Mask::eShaderStorageRead|Mask::eShaderStorageWrite);
        cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(cleared));
    }
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute,*cull_);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute,*cullPipelineLayout_,0,cullSets_[frame],{});
}

void Occlusion::end(vk::CommandBuffer cmd) const {
    const vk::MemoryBarrier2 after(Stage::eComputeShader,Mask::eShaderStorageWrite,
                                   Stage::eDrawIndirect|Stage::eComputeShader,Mask::eIndirectCommandRead|Mask::eShaderStorageRead);
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(after));
}

void Occlusion::cull(vk::CommandBuffer cmd, uint32_t frame, uint32_t first, uint32_t count, Mode mode,
                     const glm::mat4& viewProjection, bool clear) const {
    if (!count) return;
    begin(cmd,frame,mode,clear);
    const Cull push{viewProjection,first,count,uint32_t(mode),uint32_t(ctx_.reverseDepth),
                    float(swap_.renderSize.width),float(swap_.renderSize.height),levels_,~0u};
    cmd.pushConstants(*cullPipelineLayout_,vk::ShaderStageFlagBits::eCompute,0,sizeof(push),&push);
    cmd.dispatch((count+63)/64,1,1);
    end(cmd);
}

void Occlusion::cullDrawn(vk::CommandBuffer cmd, uint32_t frame, std::span<const Drawn> lists, Mode mode,
                          const glm::mat4& viewProjection, bool clear) const {
    if (lists.empty()) return;
    begin(cmd,frame,mode,clear);
    for (const auto& list : lists) {
        const Cull push{viewProjection,list.first,0,uint32_t(mode),uint32_t(ctx_.reverseDepth),
                        float(swap_.renderSize.width),float(swap_.renderSize.height),levels_,list.drawn};
        cmd.pushConstants(*cullPipelineLayout_,vk::ShaderStageFlagBits::eCompute,0,sizeof(push),&push);
        cmd.dispatchIndirect(bound_[frame].draws,vk::DeviceSize(list.drawn)*16+4);
    }
    end(cmd);
}

} // namespace be::vulkan
