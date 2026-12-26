#include "RHI/Vulkan/Pictures.hpp"

#include <algorithm>
#include <stdexcept>

namespace be::vulkan {

Pictures::Pictures(Context& ctx) : ctx_(ctx) {
    constexpr auto type=vk::DescriptorType::eCombinedImageSampler;
    const vk::DescriptorSetLayoutBinding binding(0,type,1,vk::ShaderStageFlagBits::eFragment);
    layout_=ctx.device->createDescriptorSetLayoutUnique(vk::DescriptorSetLayoutCreateInfo{}.setBindings(binding));
    const vk::DescriptorPoolSize size(type,Most);
    pool_=ctx.device->createDescriptorPoolUnique({vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,Most,1,&size});
}

uint32_t Pictures::add(Texture picture) {
    checkTexture(picture);
    if (all_.size()+retired_.size()>=Most) throw std::runtime_error("Too many overlay pictures");
    picture.u=picture.v=Wrap::Clamp;
    if (!worker_) worker_=std::make_unique<TextureStreamer>(ctx_,vk::DeviceSize(64)<<20);
    all_[++last_]={};
    worker_->submit(last_,0,std::move(picture));
    return last_;
}

void Pictures::remove(uint32_t id, uint64_t frame) {
    const auto it=all_.find(id);
    if (it==all_.end()) return;
    if (it->second.image) retired_.push_back({frame,std::move(it->second),{}});
    all_.erase(it); // One still on its way is dropped when it arrives.
}

vk::DescriptorSet Pictures::set(uint32_t id) const {
    const auto it=all_.find(id);
    return it==all_.end()?vk::DescriptorSet{}:it->second.set;
}

vk::DeviceSize Pictures::flush(vk::CommandBuffer cmd, vk::DeviceSize budget, uint64_t frame) {
    auto left=budget;
    vk::DeviceSize copied=0;
    while (worker_ && left) {
        if (!copying_ && !(copying_=worker_->next(budget))) break;
        auto& u=*copying_;
        const auto it=all_.find(u.slot);
        if (it==all_.end() || !u.error.empty()) {
            if (it!=all_.end()) ctx_.log.warn("Overlay picture unavailable: {}",u.error);
            retired_.push_back({frame,{std::move(u.image),std::move(u.sampler),{}},std::move(u.staging)});
            copying_.reset();
            continue;
        }
        const auto sent=recordPiece(cmd,u,left);
        copied+=sent;
        left=sent<left?left-sent:0;
        if (!u.copied()) break;
        auto& p=it->second;
        p.image=std::move(u.image);
        p.sampler=std::move(u.sampler);
        p.set=ctx_.device->allocateDescriptorSets({*pool_,1,&*layout_}).front();
        const vk::DescriptorImageInfo info(*p.sampler,p.image->view(),vk::ImageLayout::eShaderReadOnlyOptimal);
        ctx_.device->updateDescriptorSets(vk::WriteDescriptorSet(p.set,0,0,1,vk::DescriptorType::eCombinedImageSampler,&info),{});
        retired_.push_back({frame,{},std::move(u.staging)});
        copying_.reset();
    }
    return copied;
}

void Pictures::release(uint64_t frame) {
    std::erase_if(retired_,[&](Old& o){
        if (o.frame+FramesInFlight>frame) return false;
        if (o.picture.set) ctx_.device->freeDescriptorSets(*pool_,o.picture.set);
        if (worker_) worker_->dispose({std::move(o.picture.image),std::move(o.picture.sampler),std::move(o.staging)});
        return true;
    });
}

} // namespace be::vulkan
