#pragma once
#include "Modules/Physics/Ragdoll.hpp"
#include <optional>

namespace be::physics {
// Temporary motor targets for a person getting up on a level floor.
struct GetUp {
    struct Bend {
        glm::vec3 pelvis;
        std::array<glm::quat,Human::Count> rotation; // Pelvis in world space, the rest relative to the parent.
        float enter,leave; // Blend from the fall and into the animation.
    };
    struct Stance {
        const Pose &pelvis,&head,&left,&right;
    };
    glm::quat heading;
    float turn; // Signed yaw from heading, continuous across a half turn.
    float drop,scale; // Height above support at the start and size relative to an adult.
    bool prone;
    static std::optional<GetUp> plan(const World&,const Human&,glm::vec3 origin,glm::quat chest,
                                     std::span<const Pose> target);
    bool supported(const World&,const Human&,glm::vec3 origin,Stance) const;
    Bend sample(const Human&,glm::vec3 origin,const Pose& goal,float progress);
};
}
