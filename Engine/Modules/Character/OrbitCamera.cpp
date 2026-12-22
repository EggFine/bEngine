#include "Modules/Character/OrbitCamera.hpp"
#include <algorithm>
#include <cmath>
namespace be::character {
glm::vec3 OrbitCamera::forward() const {
    return {std::sin(yaw)*std::cos(pitch),std::sin(pitch),-std::cos(yaw)*std::cos(pitch)};
}
void OrbitCamera::update(const Motor& world,glm::vec2 radians,float dt,bool cut) {
    const auto& p=world.state();
    yaw=std::remainder(yaw+radians.x,6.2831853f);
    pitch=std::clamp(pitch+radians.y,-1.17f,1.04f);
    const bool snap=cut||!ready;
    ready=true;
    const auto damp=[&](float a,float b,float k){return snap?b:b+(a-b)*std::exp(-k*dt);};
    shoulder=damp(shoulder,side,12.f);
    closeness=damp(closeness,std::clamp(aim,0.f,1.f),10.f);
    const float level=p.feet.y+(framing.height-.61f*p.stance)*stature;
    height=std::clamp(damp(height,level,p.grounded?15.f:25.f),level-.18f,level+.14f);
    glm::vec3 center{p.feet.x,height,p.feet.z};
    const glm::vec3 offset=glm::vec3(std::cos(yaw),0,std::sin(yaw))*((framing.shoulder+.1f*closeness)*shoulder);
    constexpr float r=.135f;
    const float size=.4f+.6f*stature,desired=(framing.distance-framing.crouched*p.stance)*size*(1.f-.5f*closeness);
    const glm::vec3 back=-forward();
    glm::vec3 anchor;
    float limit;
    const auto place=[&]{
        anchor=center+offset*world.sweep(center,center+offset,r).fraction;
        limit=desired*world.sweep(anchor,anchor+back*desired,r).fraction;
    };
    place();
    if(framing.lift>0){
        // Told from the usual height, or what is seen from higher up would bring the view down again.
        lifted=damp(lifted,1.f-glm::smoothstep(.95f,1.3f,limit/size),7.f);
        if(lifted>.001f){
            const glm::vec3 up{0,framing.lift*stature*lifted,0};
            center+=up*world.sweep(center,center+up,r).fraction;
            place();
        }
    }
    boom=std::min(limit,damp(boom,limit,6.3f));
    // Clip the diagonal too when a corner lies between the shoulder and the spine.
    const auto delta=anchor+back*boom-center;
    eye=center+delta*world.sweep(center,center+delta,r).fraction;
}
}
