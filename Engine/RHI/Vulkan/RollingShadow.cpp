#include "RHI/Vulkan/RollingShadow.hpp"
#include "Renderer/Daylight.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

namespace be::vulkan {

glm::mat4 sunWindow(glm::vec3 direction, glm::vec3 focus, float half, uint32_t size, float range) {
    // Seen from the world's origin. Doubles keep far places steady.
    const auto view=glm::lookAtRH(glm::dvec3(direction),glm::dvec3(0),glm::dvec3(0,1,0));
    const glm::dvec3 f=view*glm::dvec4(focus,1);
    // Whole texels from a place that stays put, so that neither the camera nor
    // the turning sun makes the texels slide over the ground around it.
    const glm::dvec2 anchor=view*glm::dvec4(glm::round(glm::dvec3(focus)/32.)*32.,1);
    const double texel=2.*half/size;
    const glm::dvec2 c=anchor+glm::round((glm::dvec2(f)-anchor)/texel)*texel;
    const double depth=std::round(-f.z);
    auto window=glm::orthoRH_ZO(c.x-half,c.x+half,c.y+half,c.y-half,depth-1.9*range,depth+2.*range);
    return glm::mat4(window*view);
}

RollingShadow::RollingShadow(Context& ctx, float radius, uint32_t size, uint32_t steps, float range)
    :radius(radius),size(size),steps(steps),range_(range) {
    for (auto& map : maps_)
        map.image=std::make_unique<ImageResource>(ctx,vk::Extent2D(size,size),Format,
            vk::ImageUsageFlagBits::eDepthStencilAttachment|vk::ImageUsageFlagBits::eSampled,vk::SampleCountFlagBits::e1);
}

void RollingShadow::begin(glm::vec3 focus, float hour, float seconds) {
    auto& map=maps_[drawing_];
    map.matrix=sunWindow(daylight(hour-24.f*std::floor(hour/24.f)).direction,focus,radius,size,range_);
    map.seconds=seconds;
    step_=0;
}

void RollingShadow::update(glm::vec3 focus, float hour, float seconds, bool cut) {
    // The hour wraps at midnight. A frame moves both clocks a little; anything
    // else is someone setting them.
    float passed=hour-hour_;
    passed-=24.f*std::round(passed/24.f);
    const float ticked=seconds-seconds_;
    const bool set=std::abs(passed)>.02f;
    if (!set) hourRate_+=.1f*(passed-hourRate_);
    if (ticked>=0&&ticked<.25f) secondsRate_+=.1f*(ticked-secondsRate_);
    hour_=hour;
    seconds_=seconds;

    // A camera that outran the last map needs one where it is now.
    const auto at=ready_?maps_[later_].matrix*glm::vec4(focus,1):glm::vec4(0);
    whole_=!ready_||cut||set||std::max(std::abs(at.x),std::abs(at.y))>.75f||std::abs(at.z-1.9f/3.9f)>.15f;
    if (whole_) {
        begin(focus,hour,seconds);
        share_=steps;
        return;
    }
    if (step_==steps) {
        earlier_=later_;
        later_=drawing_;
        drawing_=3-earlier_-later_;
        step_=0;
    }
    // Drawn over `steps` frames, then faded in over as many.
    const float ahead=float(2*steps-1);
    if (step_==0) begin(focus,hour+hourRate_*ahead,seconds+secondsRate_*ahead);
    share_=1;
}

void RollingShadow::recorded() {
    step_+=share_;
    if (!whole_) return;
    // Nothing to fade from. The next map starts with the next frame.
    earlier_=later_=drawing_;
    drawing_=(drawing_+1)%3;
    step_=0;
    ready_=true;
}

} // namespace be::vulkan
