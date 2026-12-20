#include "Renderer/TemporalHistory.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace be {
namespace {
float halton(uint32_t i, uint32_t base) {
    float v = 0, f = 1;
    for (; i; i /= base) {
        f /= float(base);
        v += f * float(i % base);
    }
    return v;
}
}

TemporalFrame TemporalHistory::begin(const SceneView& view, Extent render, Extent output, bool jitter) const {
    if (render.width<=0 || render.height<=0 || output.width<=0 || output.height<=0)
        throw std::invalid_argument("Invalid temporal frame size");
    TemporalFrame result;
    result.number = frame_;
    result.reset = !valid_ || view.cameraCut || wire_ != view.wireframe ||
                   glm::distance(eye_,view.eye) > view.farPlane*0.1f;
    result.previousViewProjection=result.reset?view.viewProjection:previous_;
    result.previousSurface=result.reset?view.surfaceParams:surface_;
    result.previousSeconds=result.reset?view.seconds:seconds_;
    if (!result.reset && previous_ != view.viewProjection) {
        result.clipToPrevious = glm::mat4(glm::dmat4(previous_) * glm::inverse(glm::dmat4(view.viewProjection)));
    }
    result.jitteredViewProjection = view.viewProjection;
    if (jitter) {
        const auto ratio = float(output.width)/float(render.width);
        const auto period = std::clamp(uint32_t(std::round(8*ratio*ratio)),8u,64u);
        const auto sample = 1u + frame_%period;
        result.jitterPixels = {halton(sample,2)-0.5f, halton(sample,3)-0.5f};
        glm::mat4 translation(1);
        translation[3][0] = 2*result.jitterPixels.x/float(render.width);
        translation[3][1] = 2*result.jitterPixels.y/float(render.height);
        result.jitteredViewProjection = translation * view.viewProjection;
    }
    return result;
}

void TemporalHistory::presented(const SceneView& view) {
    previous_ = view.viewProjection;
    surface_=view.surfaceParams;
    seconds_=view.seconds;
    eye_ = view.eye;
    wire_ = view.wireframe;
    ++frame_;
    valid_ = true;
}

} // namespace be
