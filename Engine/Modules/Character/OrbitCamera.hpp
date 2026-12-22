#pragma once
#include "Modules/Character/Motor.hpp"
namespace be::character {
struct OrbitCamera {
    // Where the view is held, in metres behind and beside an adult.
    struct Framing {
        float distance=3.04f,shoulder=.54f,height=1.52f; // The height above the feet, standing.
        float crouched=.75f; // Nearer by this much when crouched.
        float lift=0;        // Higher by this much where a wall holds the view near, to keep the head in the picture.
    } framing;
    glm::vec3 eye{};
    float yaw{}, pitch=-.10f, shoulder=1, boom=2.5f;
    float stature=1.f; // Shoulder aim and camera distance relative to the adult rig.
    float aim{};       // 0 to 1. Aiming eases the camera in closer over the shoulder.
    void swap(){side=-side;}
    void update(const Motor&,glm::vec2 radians,float dt,bool cut=false);
    glm::vec3 forward() const;
private:
    float side=1,height{},closeness{},lifted{};
    bool ready=false;
};
}
