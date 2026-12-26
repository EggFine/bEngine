#include "Renderer/LodSelection.hpp"
#include <cmath>

namespace be {
uint8_t chooseLod(const DrawRange& part,const SceneView& view,int outputHeight,uint8_t previous) {
    if (!part.lods[0].indexCount || !(view.lodPixelError>0) || outputHeight<=0 ||
        !(part.radius>0) || std::abs(view.projection[2].w)<1e-6f) return 0;
    const float depth=(view.viewProjection * glm::vec4(part.center,1)).w-part.radius;
    if (!(depth>view.nearPlane)) return 0;
    const float pixelsPerUnit=.5f*float(outputHeight)*std::abs(view.projection[1].y)/depth;
    if (!(pixelsPerUnit>0)) return 0;
    const float diameter=2*part.radius*pixelsPerUnit;
    constexpr float maxPixels[]={460,185,76};
    uint8_t result=0;
    for (size_t i=0;i<part.lods.size();++i) {
        const auto& l=part.lods[i];
        // Re-enter a coarser LOD only after crossing a 16% dead band.
        const float hysteresis=(!view.cameraCut && previous>i)?1.f:.84f;
        if (!l.indexCount || (!part.levelsByError && diameter>maxPixels[i]*hysteresis) ||
            l.error*pixelsPerUnit>view.lodPixelError*hysteresis) break;
        result=uint8_t(i+1);
    }
    return result;
}

} // namespace be
