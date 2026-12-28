#include "Modules/Physics/GetUp.hpp"
#include <algorithm>
#include <cmath>

namespace be::physics {
namespace {
using glm::vec3;
using glm::quat;
constexpr vec3 up{0,1,0},ahead{0,0,1},across{1,0,0};
quat pitch(float degrees){return glm::angleAxis(glm::radians(degrees),across);}
float yaw(vec3 direction){return std::atan2(direction.x,direction.z);}
float relativeYaw(quat heading,quat target){
    return yaw(glm::conjugate(heading)*(target*ahead));
}
vec3 middle(const Human::Block& block){return .5f*(block.low+block.high);}
vec3 on(const Pose& p,vec3 v){return p.position+glm::normalize(p.rotation)*v;}
float angle(float a,float b,float c){
    return std::acos(std::clamp((a*a+b*b-c*c)/(2*a*b),-1.f,1.f));
}
// Solve in the plane in which the knee bends. Keep the offsets in the
// bind pose, including an already bent knee and the height of the heel.
void leg(quat* rotation,const Human::Side& s,vec3 hip,float ankleZ,float toe,float kneel,float radius){
    const auto planar=[](vec3 v){return glm::vec2(v.y,v.z);};
    const auto bearing=[](glm::vec2 v){return std::atan2(-v.y,-v.x);};
    const auto thigh=planar(s.knee-s.hip),calf=planar(s.ankle-s.knee);
    const float a=std::max(glm::length(thigh),1.e-4f),b=std::max(glm::length(calf),1.e-4f);
    const auto foot=pitch(toe);
    const auto pivot=vec3(s.ankle.x,s.foot.low.y,toe>0?s.foot.high.z:s.foot.low.z)-s.ankle;
    const auto edge=foot*pivot;
    // While kneeling, work backwards from the floor under the knee.
    // As the foot comes through, pivot about the front of the sole.
    const auto reach=[](float length,float drop){return std::sqrt(std::max(0.f,length*length-drop*drop));};
    const float behind=hip.z-reach(a,hip.y-radius)-reach(b,-edge.y-radius);
    const float roll=(pivot.z-edge.z)*(1-glm::smoothstep(12.f,42.f,std::abs(toe)));
    const auto to=glm::vec2(-edge.y-hip.y,glm::mix(ankleZ+roll,behind,kneel)-hip.z);
    const float d=std::max(1.e-4f,glm::length(to));
    const float femur=bearing(to)-angle(a,d,b);
    const float shin=bearing(to)+angle(b,d,a);
    rotation[0]=glm::angleAxis(femur-bearing(thigh),across);
    rotation[1]=glm::angleAxis(shin-bearing(calf),across);
    rotation[2]=foot;
}
// Place the wrist, with the elbow bending out and back. The hinge axis
// follows both bones so that aiming the hand does not twist the elbow.
void arm(quat* rotation,const Human::Side& s,vec3 shoulder,vec3 wrist,float side){
    const auto frame=[](vec3 v,vec3 normal){
        const auto x=glm::normalize(v);
        auto z=glm::cross(x,normal);
        if(glm::dot(z,z)<1.e-6f)z=glm::cross(x,std::abs(x.z)<.9f?ahead:up);
        z=glm::normalize(z);
        return glm::mat3(x,glm::cross(z,x),z);
    };
    const vec3 upper=s.elbow-s.shoulder,lower=s.wrist-s.elbow;
    const float a=glm::length(upper),b=glm::length(lower);
    const auto reach=wrist-shoulder;
    const float d=glm::clamp(glm::length(reach),.38f*(a+b),.992f*(a+b));
    const auto plane=frame(glm::length(reach)>1.e-5f?reach:-up,{side*.63f,-.36f,-1});
    const auto elbow=glm::angleAxis(angle(a,d,b),plane[2])*plane[0];
    const auto fore=glm::angleAxis(-angle(b,d,a),plane[2])*plane[0];
    rotation[0]=glm::normalize(glm::quat_cast(frame(elbow,-fore)*glm::transpose(frame(upper,-lower))));
    rotation[1]=glm::normalize(glm::quat_cast(frame(fore,elbow)*glm::transpose(frame(lower,upper))));
    const auto hand=rotation[1]*glm::normalize(s.fingers-s.wrist);
    const auto palm=glm::normalize(vec3(.32f*side,-.66f,.74f));
    const auto axis=glm::cross(hand,palm);
    const float length=glm::length(axis);
    rotation[2]=length<1.e-5f?rotation[1]:
        glm::angleAxis(std::min(.73f,std::atan2(length,glm::dot(hand,palm))),axis/length)*rotation[1];
}
}
std::optional<GetUp> GetUp::plan(const World& world,const Human& human,vec3 origin,quat chest,
                                 std::span<const Pose> target){
    const auto hip=middle(human.pelvis);
    const float height=hip.y-.5f*(human.sides[0].foot.low.y+human.sides[1].foot.low.y);
    if(height<=0||std::abs((chest*up).y)>.72f||(glm::normalize(target[0].rotation)*up).y<.85f)return {};
    const auto floor=world.cast(origin+up*(.1f*height),origin-up*(.38f*height),0,SeeObstacles);
    if(!floor||floor.normal.y<.94f||std::abs(on(target[0],hip).y-floor.point.y-height)>.12f*height)return {};
    const bool down=(chest*ahead).y<0;
    const auto heading=glm::angleAxis(yaw(chest*(down?up:-up)),up);
    return GetUp{heading,relativeYaw(heading,glm::normalize(target[0].rotation)),origin.y-floor.point.y,height/.945f,down};
}

// Recheck the landing area while the arms and knees are carrying weight.
// The ground can disappear or the caller can move the destination.
bool GetUp::supported(const World& world,const Human& human,vec3 origin,Stance goal) const {
    const float floor=origin.y-drop;
    const auto ray=up*(.10f*scale);
    for(size_t i=0;i<2;++i){
        const auto& foot=human.sides[i].foot;
        // Include the heel and ball. The centre alone can rest on a ledge.
        for(float t:{.15f,.5f,.85f}){
            const auto sole=on(i?goal.right:goal.left,{middle(foot).x,foot.low.y,glm::mix(foot.low.z,foot.high.z,t)});
            const auto ground=world.cast(sole+ray,sole-ray,0,SeeObstacles);
            if(!ground||ground.normal.y<.94f||std::abs(ground.point.y-floor)>.04f*scale)return false;
        }
    }
    // Sweep the route to the stance low, then the space up to the crown.
    const float radius=.13f*scale;
    auto base=on(goal.pelvis,middle(human.pelvis));
    origin.y=base.y=floor+radius+.06f*scale;
    auto crown=middle(human.head);
    crown.y=human.head.high.y;
    return !world.cast(origin,base,radius,SeeObstacles)&&
           !world.cast(base,on(goal.head,crown)-up*radius,radius,SeeObstacles);
}

GetUp::Bend GetUp::sample(const Human& human,vec3 origin,const Pose& goal,float t) {
    using H=Human;
    const auto s=[&](float a,float b){return glm::smoothstep(a,b,t);};
    const auto centre=middle(human.pelvis);
    // A target drifting through 180 degrees must not reverse the turn in mid-step.
    turn+=std::remainder(relativeYaw(heading,goal.rotation)-turn,glm::two_pi<float>());
    const auto facing=heading*glm::angleAxis(turn*s(.10f,.52f),up);
    auto base=glm::mix(origin,on(goal,centre),s(.14f,.52f));
    base.y=origin.y-drop;
    // Height and fore-aft shift in metres for a 0.945 m standing pelvis,
    // then sagittal joint angles in degrees. Overlap the movements:
    // the chest leads off the ground, the legs finish the extension.
    float y,z,pelvis,waist,chest,neck;
    if(prone){
        // Push up, bring one knee through, then step the other foot under.
        y=.135f+.36f*s(.10f,.455f)+.055f*s(.44f,.66f)+.395f*s(.61f,.965f);
        z=-.125f*s(.18f,.484f)-.037f*s(.45f,.59f)+.162f*s(.61f,.965f);
        pelvis=90-37*s(.115f,.345f)-44*s(.33f,.605f)+3*s(.54f,.77f)-12*s(.73f,.99f);
        waist=-6*s(0,.16f)+35*s(.205f,.465f)-29*s(.565f,.90f);
        chest=-8*s(0,.12f)+38*s(.18f,.475f)-30*s(.525f,.88f);
        neck=-30*s(0,.15f)+30*s(.65f,.94f);
    }else{
        // Chin and knees tuck first. Brace behind the hips before moving
        // the chest over the ankles and lifting the pelvis.
        y=.13f+.028f*s(.07f,.34f)+.20f*s(.34f,.605f)+.36f*s(.475f,.785f)+.227f*s(.645f,.965f);
        z=-.26f*s(.09f,.435f)+.11f*s(.414f,.67f)+.15f*s(.615f,.972f);
        pelvis=-90+54*s(.08f,.42f)+40*s(.34f,.67f)+8*s(.54f,.77f)-12*s(.73f,.99f);
        waist=29*s(0,.26f)-29*s(.61f,.93f);
        chest=30*s(0,.18f)-30*s(.535f,.86f);
        neck=29*s(0,.11f)-60*s(.14f,.56f)+31*s(.65f,.92f);
    }
    Bend pose;
    pose.enter=s(0,.18f);pose.leave=s(.79f,1);
    const vec3 root=scale*vec3(0,y,z);
    pose.pelvis=base+facing*root;
    auto& q=pose.rotation;
    q[H::Pelvis]=pitch(pelvis);
    q[H::Waist]=pitch(pelvis+waist);
    q[H::Chest]=pitch(pelvis+waist+chest);
    q[H::Head]=pitch(neck);
    const auto spine=root+q[H::Pelvis]*(human.waist-centre)+q[H::Waist]*(human.chest-human.waist);
    for(int i=0;i<2;++i){
        const auto& side=human.sides[size_t(i)];
        const float sign=i?-1.f:1.f,lag=i?.15f:0.f;
        const auto hip=root+q[H::Pelvis]*(side.hip-centre);
        const auto shoulder=spine+q[H::Chest]*(side.shoulder-human.chest);
        float offset,tilt,kneel=0;
        vec3 brace;
        if(prone){
            offset=0;
            kneel=1-s(.295f+lag,.55f+lag);
            tilt=90-80*s(.34f+lag,.57f+lag)-10*s(.72f,.86f);
            brace={.28f*sign,.132f,.374f};
        }else{
            const float f=i?.035f:0;
            offset=.82f*(1-s(.012f+f,.54f+f));
            tilt=-84+61*s(.03f+f,.33f+f)+23*s(.18f+f,.52f+f)+9*(s(.55f,.68f)-s(.68f,.835f));
            brace={.30f*sign,.12f,-.26f};
        }
        leg(&q[i?H::RightThigh:H::LeftThigh],side,hip,side.ankle.z-centre.z+scale*offset,tilt,kneel,human.thigh*.87f);
        const auto reach=shoulder+scale*vec3(.08f*sign,-.20f,.375f);
        const auto wrist=glm::mix(scale*brace,reach,prone?s(.47f,.72f):s(i?.355f:.448f,i?.60f:.67f));
        arm(&q[i?H::RightArm:H::LeftArm],side,shoulder,wrist,sign);

        // The IK solves in the plane facing forward. Convert each chain
        // from its tip inwards, before applying the turn to the pelvis.
        const auto local=[&](size_t first,size_t parent){
            q[first+2]=glm::conjugate(q[first+1])*q[first+2];
            q[first+1]=glm::conjugate(q[first])*q[first+1];
            q[first]=glm::conjugate(q[parent])*q[first];
        };
        local(i?H::RightThigh:H::LeftThigh,H::Pelvis);
        local(i?H::RightArm:H::LeftArm,H::Chest);
    }
    q[H::Chest]=pitch(chest);
    q[H::Waist]=pitch(waist);
    q[H::Pelvis]=facing*q[H::Pelvis];
    return pose;
}
}
