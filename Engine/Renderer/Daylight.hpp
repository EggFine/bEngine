#pragma once
#include <glm/glm.hpp>

namespace be {
struct Daylight {
    glm::vec3 direction;
    glm::vec3 radiance;
    float day;
    float sunset;
    glm::vec3 solar, lunar;
};
Daylight daylight(float hour);

} // namespace be
