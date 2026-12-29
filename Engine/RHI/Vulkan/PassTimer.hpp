#pragma once

#include "Renderer/Renderer.hpp"
#include <vulkan/vulkan.hpp>

namespace be::vulkan {

// A dense list of the timestamps actually written, followed by one read
// after the slot fence. Never query holes for absent optional passes.
struct PassTimer {
    static constexpr uint32_t Marks=FrameTimings::Passes+1;
    static constexpr uint32_t Capacity=Marks+FrameTimings::Details;
    struct Interval {uint32_t begin{}, end{};};
    std::array<Interval,FrameTimings::Details> cuts{};
    vk::QueryPool pool{};
    uint32_t base{},previous{},count=Marks;
    void reset(vk::CommandBuffer cmd,vk::QueryPool queries,uint32_t slot,bool enabled) {
        *this={};
        base=slot*Capacity;
        cmd.resetQueryPool(queries,base,enabled?Capacity:Marks);
        if(enabled)pool=queries;
    }
    void cut(vk::CommandBuffer cmd,FrameTimings::Detail part) {
        if(!pool)return;
        cuts[part]={previous,count};
        previous=count++;
        cmd.writeTimestamp2(vk::PipelineStageFlagBits2::eAllCommands,pool,base+previous);
    }
    // Share a boundary with a regular pass at no extra GPU cost.
    void end(FrameTimings::Detail part,uint32_t mark) {
        if(pool)cuts[part]={previous,mark};
    }
    void end(FrameTimings::Detail part,uint32_t mark,uint32_t first) {
        if(pool)cuts[part]={first,mark};
    }
    void read(FrameTimings& frame,const auto& elapsed) const {
        if(!pool)return;
        for(size_t i=0;i<cuts.size();++i)if(cuts[i].end){
            frame.detail[i]=elapsed(cuts[i].begin,cuts[i].end);
            frame.measured[i]=true;
        }
    }
};
} // namespace be::vulkan
