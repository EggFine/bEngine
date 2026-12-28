#pragma once
#include "Modules/Physics/Ragdoll.hpp"
#include <optional>

namespace be::physics {
// Temporary motor targets for a person getting up on a level floor.
struct GetUp {
    struct Bend {
        glm::vec3 pelvis;
        std::array<glm::quat,Human::Count> rotation;
        float enter,leave; // Blend from the fall and into the animation.
    };
    glm::quat heading;
    float drop,scale; // Height above support at the start and size relative to an adult.
    bool prone;
    static std::optional<GetUp> plan(const World&,const Human&,glm::vec3 origin,glm::quat chest,
                                     std::span<const Pose> target);
    bool supported(const World&,const Human&,glm::vec3 origin,const Pose& left,const Pose& right) const;
    Bend sample(const Human&,glm::vec3 origin,const Pose& goal,float progress) const;
};
}
