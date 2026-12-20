#pragma once
#include "Modules/Character/Motor.hpp"
namespace be::character {
struct OrbitCamera {
    glm::vec3 eye{};
    float yaw{}, pitch=-.10f, shoulder=1, boom=2.5f;
    float stature=1.f; // Shoulder aim and camera distance relative to the adult rig.
    void swap(){side=-side;}
    void update(const Motor&,glm::vec2 radians,float dt,bool cut=false);
    glm::vec3 forward() const;
private:
    float side=1,height{};
    bool ready=false;
};
}
