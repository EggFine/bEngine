#include "Modules/Character/OrbitCamera.hpp"
#include <array>
#include <cmath>
#include <cstdio>
using namespace be::character;
namespace {
int failed=0;
void check(bool success,const char* name,float value=0){
    std::printf("%s  %s (%.4f)\n",success?"PASS":"FAIL",name,double(value));
    failed+=!success;
}
const Box ground{{0,-.1f,0},{30,.1f,30}};
// The view stands where it is asked to, in proportion to the body.
void testDistance(){
    Motor m;
    m.load(1,std::array{ground});
    const auto settle=[&](OrbitCamera& cam,Drive d={}){
        m.reset({});
        for(int i=0;i<90;++i){m.update(1./60,d);cam.update(m,{},1.f/60,i==0);}
        return cam.eye-m.state().feet;
    };
    OrbitCamera usual,near;
    usual.pitch=near.pitch=0;
    near.framing.distance=2.8f;near.framing.shoulder=.46f;near.framing.height=1.44f;near.framing.crouched=.69f;
    const auto a=settle(usual),b=settle(near);
    check(glm::distance(a,glm::vec3(.54f,1.52f,3.04f))<.01f,"the usual place of the view",a.z);
    check(glm::distance(b,glm::vec3(.46f,1.44f,2.8f))<.01f,"another distance, shoulder and height",b.z);
    Drive low;low.crouch=true;
    const auto c=settle(near,low);
    check(std::abs(c.z-2.11f)<.02f&&std::abs(c.y-.83f)<.02f,"nearer when crouched",c.z);
    near.aim=1;
    const auto d=settle(near);
    check(std::abs(d.z-1.4f)<.02f,"half the distance when aiming",d.z);
}
}
int main(){
    testDistance();
    return failed!=0;
}
