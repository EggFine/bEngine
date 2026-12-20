#include "Renderer/Daylight.hpp"
#include <cmath>

namespace be {
Daylight daylight(float hour) {
    // +X east, +Y up, -Z north. Equinoctial paths at a northern latitude.
    // The fixed lunar phase places moonrise twelve solar hours after sunrise.
    const float h=std::remainder(hour-12.f,24.f)*glm::radians(15.f);
    const float east=-std::sin(h),altitude=std::cos(h);
    constexpr float latitude=glm::radians(32.f),inclination=glm::radians(27.f);
    const glm::vec3 solar{east,altitude*std::cos(latitude),altitude*std::sin(latitude)};
    const glm::vec3 lunar{-east,-altitude*std::cos(inclination),-altitude*std::sin(inclination)};
    const float day=glm::smoothstep(-.159f,.161f,solar.y);
    const float warm=glm::smoothstep(-.16f,.01f,solar.y)*(1.f-glm::smoothstep(.07f,.54f,solar.y));
    // Swap the shadow caster at zero direct energy, never interpolate two
    // nearly opposite direction vectors through an unrelated compass bearing.
    const glm::vec3 sunlight=glm::mix(glm::vec3(4.25f,3.82f,3.35f),glm::vec3(5.22f,2.04f,.62f),warm)
        *glm::smoothstep(.0f,.152f,solar.y);
    const auto moonlight=glm::vec3(.073f,.113f,.195f)*glm::smoothstep(0.f,.164f,lunar.y);
    return {solar.y>0?solar:lunar,sunlight+moonlight,day,warm,solar,lunar};
}
}
