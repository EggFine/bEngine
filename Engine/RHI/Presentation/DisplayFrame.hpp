#pragma once
#include "Renderer/SceneView.hpp"

namespace be {
// Motion reconstruction has already consumed clipToPrevious. The display
// shader can reuse its four columns without increasing the push constant size.
inline glm::mat4 displayFrame(const SceneView& view,glm::vec2 jitter,float day,bool preview=true){
    const auto& p=view.projection;
    // Zero denotes a non-world pass. Above one, carry the optional
    // strength of the short-range bounce in the same display constants.
    const float world=view.environment.enabled&&!view.diagnostic&&!view.wireframe?
        1.f+glm::clamp(view.environment.indirectStrength,0.f,3.f):0.f;
    return {preview?view.previewRect:glm::vec4(0),preview?view.previewSource:glm::vec4(0),
            glm::vec4(p[0][0],p[1][1],p[2][2],p[3][2]),
            glm::vec4(jitter,world,day)};
}
}
