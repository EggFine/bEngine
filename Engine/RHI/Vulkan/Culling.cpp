#include "RHI/Vulkan/Culling.hpp"
#include "RHI/Vulkan/Pipeline.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "RHI/Vulkan/PassTimer.hpp"

namespace be::vulkan {
namespace {
using Stage = vk::PipelineStageFlagBits2;
using Mask = vk::AccessFlagBits2;
using Use = vk::BufferUsageFlagBits;

struct Dispatch {
    uint32_t candidates, groups, outputs, blocks;
    uint32_t sortedCount, sortedLargest, now, last;
    std::array<uint32_t,SceneCulling::MaxSorted> sortedOutputs;
    uint32_t frame, pad0, pad1, pad2;
};
static_assert(sizeof(Dispatch)==80);

constexpr uint32_t MaxGroups=16, BlockSize=1024, StatWords=SceneCulling::MaxOutputs*8+8;
// The plan buffer: groups, outputs, then ranges, each at an offset every
// device accepts for storage buffers.
constexpr vk::DeviceSize OutputsAt=MaxGroups*sizeof(SceneCulling::Group);
constexpr vk::DeviceSize RangesAt=OutputsAt+4096;
static_assert(OutputsAt%256==0 && RangesAt%256==0 && SceneCulling::MaxOutputs*sizeof(SceneCulling::Output)<=4096);
constexpr std::array kernelNames{"classify","buckets","scatter","order","reduce","finish","expand"};
enum Kernel { Classify, BucketStarts, Scatter, Sort, Reduce, Finish, Expand };

uint32_t roundUp(uint32_t v, uint32_t to) { return (v+to-1)/to*to; }

void barrier(vk::CommandBuffer cmd, vk::PipelineStageFlags2 from, vk::AccessFlags2 wrote,
             vk::PipelineStageFlags2 to, vk::AccessFlags2 reads) {
    const vk::MemoryBarrier2 b(from,wrote,to,reads);
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(b));
}
void computeBarrier(vk::CommandBuffer cmd) {
    barrier(cmd,Stage::eComputeShader,Mask::eShaderStorageWrite,Stage::eComputeShader,Mask::eShaderStorageRead|Mask::eShaderStorageWrite);
}
} // namespace

void SceneCulling::Plan::clear() {
    groups.clear(); ranges.clear(); outputs.clear(); roles.clear(); passes.clear(); candidates=0;
}

uint32_t SceneCulling::Plan::group(const Group& g) {
    if (groups.size()>=MaxGroups) return ~0u;
    groups.push_back(g);
    auto& added=groups.back();
    added.outputs=glm::uvec4(~0u);
    added.rangeFirst=uint32_t(ranges.size());
    added.rangeCount=0;
    added.candidates=0;
    return uint32_t(groups.size()-1);
}

void SceneCulling::Plan::segment(uint32_t g, uint32_t first, uint32_t count) {
    if (g==~0u || !count) return;
    auto& group=groups[g];
    // A group's ranges are consecutive: add them before the next group.
    if (group.rangeFirst+group.rangeCount!=ranges.size()) throw std::logic_error("Plan segments out of order");
    // Neighbouring slots join into one range.
    if (group.rangeCount && ranges.back().first+ranges.back().count==first) ranges.back().count+=count;
    else { ranges.push_back({first,count,group.candidates,0}); ++group.rangeCount; }
    group.candidates+=count;
}

uint32_t SceneCulling::Plan::output(uint32_t g, uint32_t which, Order order, bool clustered, uint32_t role, uint32_t pass) {
    if (g==~0u || outputs.size()>=MaxOutputs) return ~0u;
    if (order!=SlotOrder && std::ranges::count_if(outputs,[](const Output& o){return o.kind!=SlotOrder;})>=int(MaxSorted)) return ~0u;
    const auto index=uint32_t(outputs.size());
    outputs.push_back({uint32_t(order),0,0,0,0,0,~0u,0,clustered?1u:0u,g,0,0});
    roles.push_back(role);
    passes.push_back(pass);
    groups[g].outputs[which]=index;
    return index;
}

SceneCulling::SceneCulling(Context& ctx, const std::filesystem::path& shaders) : ctx_(ctx) {
    const auto device=*ctx.device;
    std::array<vk::DescriptorSetLayoutBinding,19> bindings;
    for (uint32_t b=0;b<bindings.size();++b)
        bindings[b]=vk::DescriptorSetLayoutBinding(b,vk::DescriptorType::eStorageBuffer,1,vk::ShaderStageFlagBits::eCompute);
    layout_=device.createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(bindings));
    const vk::PushConstantRange push(vk::ShaderStageFlagBits::eCompute,0,sizeof(Dispatch));
    pipelineLayout_=device.createPipelineLayoutUnique(vk::PipelineLayoutCreateInfo{}.setSetLayouts(*layout_).setPushConstantRanges(push));
    for (size_t k=0;k<kernels_.size();++k) {
        const auto module=loadShader(device,shaders/(std::string("Instances.")+kernelNames[k]+".compute.spv"));
        const vk::ComputePipelineCreateInfo info({},{{},vk::ShaderStageFlagBits::eCompute,*module,"main"},*pipelineLayout_);
        kernels_[k]=ctx.cache.compute(info);
    }
    const vk::DescriptorPoolSize size(vk::DescriptorType::eStorageBuffer,uint32_t(bindings.size())*FramesInFlight);
    pool_=device.createDescriptorPoolUnique(vk::DescriptorPoolCreateInfo({},FramesInFlight,size));
    const std::vector<vk::DescriptorSetLayout> layouts(FramesInFlight,*layout_);
    const auto sets=device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo(*pool_,layouts));
    for (uint32_t f=0;f<FramesInFlight;++f) {
        auto& frame=frames_[f];
        frame.set=sets[f];
        frame.draws=std::make_unique<Buffer>(ctx,MaxOutputs*16,Use::eStorageBuffer|Use::eIndirectBuffer|Use::eTransferDst,Access::Device);
        frame.stats=std::make_unique<Buffer>(ctx,StatWords*4,Use::eStorageBuffer|Use::eTransferSrc|Use::eTransferDst,Access::Device);
        frame.readback=std::make_unique<Buffer>(ctx,StatWords*4,Use::eTransferDst,Access::Readback);
    }
    state_=std::make_unique<Buffer>(ctx,MaxOutputs*16,Use::eStorageBuffer|Use::eTransferDst,Access::Device);
    for (auto& frame : frames_) {
        frame.commandBytes=1024*Stride;
        frame.commands=std::make_unique<Buffer>(ctx,frame.commandBytes,Use::eStorageBuffer|Use::eIndirectBuffer,Access::Device);
    }
}

void SceneCulling::record(vk::CommandBuffer cmd, uint32_t f, Plan& plan, const PartStore& store, uint32_t now, uint32_t last, PassTimer& timer) {
    auto& frame=frames_[f];
    frame.recorded=false;
    ++generation_;
    std::erase_if(retired_,[&](const Old& o){return o.generation+FramesInFlight+1<=generation_;});
    if (plan.outputs.empty()) return;
    // Lay out candidates, elements and command regions.
    uint32_t candidates=0;
    for (auto& g : plan.groups) { g.candidateStart=candidates; candidates+=roundUp(g.candidates,64); }
    plan.candidates=candidates;
    uint32_t elements=0, sortedElements=0, commands=0, sortedCount=0, sortedLargest=0;
    Dispatch push{};
    if (lastCommands_.size()<64) lastCommands_.resize(64,0);
    for (size_t j=0;j<plan.outputs.size();++j) {
        auto& o=plan.outputs[j];
        const auto& g=plan.groups[o.group];
        o.element=elements;
        o.candidates=g.candidates;
        o.size=roundUp(g.candidates,BlockSize);
        elements+=o.size;
        if (o.kind!=SlotOrder && g.candidates) {
            o.sorted=sortedCount;
            push.sortedOutputs[sortedCount++]=uint32_t(j);
            o.sortBase=sortedElements;
            sortedElements+=g.candidates;
            sortedLargest=std::max(sortedLargest,g.candidates);
        }
        // Room for every candidate whole, so parts always fit, and for the
        // clusters drawn lately with some headroom.
        const auto role=plan.roles[j];
        const auto recent=role<lastCommands_.size()?lastCommands_[role]:0u;
        o.capacity=g.candidates?std::max(g.candidates,recent+recent/4+256):0u;
        o.region=commands;
        commands+=o.capacity;
    }
    const uint32_t blocks=elements/BlockSize;
    ensure(counts_,elements,8);
    ensure(items_,elements,8);
    ensure(keys_,sortedElements,8);
    ensure(sorted_,sortedElements,8);
    ensure(blocks_,blocks+1,8);
    if (!buckets_) buckets_=std::make_unique<Buffer>(ctx_,vk::DeviceSize(MaxSorted)*3*Buckets*4,
                                                     Use::eStorageBuffer|Use::eTransferDst,Access::Device);
    // Per frame: the plan and the commands. This frame's earlier use has finished.
    const vk::DeviceSize planBytes=RangesAt+std::max<size_t>(plan.ranges.size(),1)*sizeof(Range);
    if (!frame.plan || frame.planBytes<planBytes) {
        frame.planBytes=std::max(planBytes,frame.planBytes+frame.planBytes/2);
        frame.plan=std::make_unique<Buffer>(ctx_,frame.planBytes,Use::eStorageBuffer,Access::Upload);
    }
    const vk::DeviceSize commandBytes=std::max<vk::DeviceSize>(commands,1)*Stride;
    if (!frame.commands || frame.commandBytes<commandBytes) {
        frame.commandBytes=std::max(commandBytes,frame.commandBytes+frame.commandBytes/2);
        frame.commands=std::make_unique<Buffer>(ctx_,frame.commandBytes,Use::eStorageBuffer|Use::eIndirectBuffer,Access::Device);
    }
    frame.plan->write(plan.groups.data(),plan.groups.size()*sizeof(Group));
    frame.plan->write(plan.outputs.data(),plan.outputs.size()*sizeof(Output),OutputsAt);
    if (!plan.ranges.empty()) frame.plan->write(plan.ranges.data(),plan.ranges.size()*sizeof(Range),RangesAt);
    frame.roles=plan.roles;
    frame.passes=plan.passes;

    // Descriptors follow the buffers they name.
    const std::array<vk::Buffer,19> next{store.records->handle(),store.instances->handle(),store.levels->handle(),
        store.geometries->handle(),store.clusterTable->handle(),store.materialTable->handle(),frame.plan->handle(),
        frame.plan->handle(),frame.plan->handle(),counts_.buffer->handle(),items_.buffer->handle(),keys_.buffer->handle(),
        sorted_.buffer->handle(),buckets_->handle(),blocks_.buffer->handle(),state_->handle(),frame.draws->handle(),
        frame.commands->handle(),frame.stats->handle()};
    // Rewritten every frame: a replaced buffer's handle may come back for another.
    {
        std::array<vk::DescriptorBufferInfo,19> infos;
        std::array<vk::WriteDescriptorSet,19> writes;
        for (uint32_t b=0;b<next.size();++b) {
            vk::DeviceSize offset=0, range=VK_WHOLE_SIZE;
            if (b==6) range=OutputsAt;
            if (b==7) { offset=OutputsAt; range=RangesAt-OutputsAt; }
            if (b==8) offset=RangesAt;
            infos[b]=vk::DescriptorBufferInfo(next[b],offset,range);
            writes[b]=vk::WriteDescriptorSet(frame.set,b,0,1,vk::DescriptorType::eStorageBuffer,nullptr,&infos[b]);
        }
        ctx_.device->updateDescriptorSets(writes,{});
    }

    push.candidates=candidates;
    push.groups=uint32_t(plan.groups.size());
    push.outputs=uint32_t(plan.outputs.size());
    push.blocks=blocks;
    push.sortedCount=sortedCount;
    push.sortedLargest=sortedLargest;
    push.now=now;
    push.last=last;
    push.frame=uint32_t(generation_+1); // Never the first: a new part has not been seen in the frame before.

    // Scratch was last used by the previous frame's generation, commands by
    // this frame's previous draws, which its fence has seen finish.
    barrier(cmd,Stage::eComputeShader|Stage::eDrawIndirect|Stage::eCopy,Mask::eShaderStorageRead|Mask::eShaderStorageWrite|Mask::eIndirectCommandRead|Mask::eTransferRead,
            Stage::eClear|Stage::eComputeShader,Mask::eTransferWrite|Mask::eShaderStorageWrite|Mask::eShaderStorageRead);
    cmd.fillBuffer(state_->handle(),0,VK_WHOLE_SIZE,0);
    cmd.fillBuffer(frame.stats->handle(),0,VK_WHOLE_SIZE,0);
    if (sortedCount) cmd.fillBuffer(buckets_->handle(),0,vk::DeviceSize(sortedCount)*3*Buckets*4,0);
    barrier(cmd,Stage::eClear,Mask::eTransferWrite,Stage::eComputeShader,Mask::eShaderStorageRead|Mask::eShaderStorageWrite);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute,*pipelineLayout_,0,frame.set,{});
    cmd.pushConstants(*pipelineLayout_,vk::ShaderStageFlagBits::eCompute,0,sizeof(push),&push);
    const auto run=[&](Kernel k,uint32_t x,uint32_t y){
        if (!x || !y) return;
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute,*kernels_[k]);
        cmd.dispatch(x,y,1);
    };
    // Rows of at most 65535 workgroups, the smallest limit devices allow.
    constexpr uint32_t RowGroups=65535;
    const uint32_t classifyGroups=candidates/64;
    run(Classify,std::min(classifyGroups,RowGroups),(classifyGroups+RowGroups-1)/RowGroups);
    computeBarrier(cmd);
    timer.cut(cmd,FrameTimings::Classify);
    if (sortedCount) {
        run(BucketStarts,sortedCount,1);
        computeBarrier(cmd);
        run(Scatter,(sortedLargest+255)/256,sortedCount);
        computeBarrier(cmd);
        run(Sort,(sortedLargest+255)/256,sortedCount);
        computeBarrier(cmd);
        timer.cut(cmd,FrameTimings::Sort);
    }
    run(Reduce,blocks,1);
    computeBarrier(cmd);
    run(Finish,1,1);
    computeBarrier(cmd);
    run(Expand,blocks,1);
    barrier(cmd,Stage::eComputeShader,Mask::eShaderStorageWrite,Stage::eDrawIndirect|Stage::eComputeShader|Stage::eCopy,
            Mask::eIndirectCommandRead|Mask::eShaderStorageRead|Mask::eTransferRead);
    cmd.copyBuffer(frame.stats->handle(),frame.readback->handle(),vk::BufferCopy(0,0,StatWords*4));
    const vk::MemoryBarrier2 host(Stage::eCopy,Mask::eTransferWrite,Stage::eHost,Mask::eHostRead);
    cmd.pipelineBarrier2(vk::DependencyInfo{}.setMemoryBarriers(host));
    frame.recorded=true;
}

void SceneCulling::ensure(Scratch& s, vk::DeviceSize count, vk::DeviceSize unit) {
    count=std::max<vk::DeviceSize>(count,1024);
    if (s.buffer && s.capacity>=count) return;
    s.capacity=std::max(count,s.capacity+s.capacity/2);
    if (s.buffer) retired_.push_back({generation_,std::move(s.buffer)});
    s.buffer=std::make_unique<Buffer>(ctx_,s.capacity*unit,Use::eStorageBuffer|Use::eTransferDst,Access::Device);
}

SceneCulling::Result SceneCulling::collect(uint32_t f) {
    auto& frame=frames_[f];
    Result r;
    if (!frame.recorded) return r;
    std::array<uint32_t,StatWords> words{};
    frame.readback->read(words.data(),sizeof(words));
    r.outputs=uint32_t(frame.roles.size());
    for (uint32_t j=0;j<r.outputs;++j) {
        r.parts[j]=words[j*8];r.triangles[j]=words[j*8+1];r.commands[j]=words[j*8+2];r.flags[j]=words[j*8+3];
        r.clustered[j]=words[j*8+4];r.whole[j]=words[j*8+5];r.roles[j]=frame.roles[j];r.passes[j]=frame.passes[j];
        const auto role=frame.roles[j];
        if (role>=lastCommands_.size()) lastCommands_.resize(role+1,0);
        lastCommands_[role]=r.clustered[j];
    }
    std::copy_n(words.begin()+MaxOutputs*8,6,r.levels.begin());
    r.valid=true;
    return r;
}

} // namespace be::vulkan
