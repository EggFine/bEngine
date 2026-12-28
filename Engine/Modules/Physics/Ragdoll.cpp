#include "Modules/Physics/Ragdoll.hpp"
#include "Modules/Physics/Scene.hpp"
#include "Modules/Physics/GetUp.hpp"
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace be::physics {
namespace {
using JPH::BodyID;
void need(bool good,const char* what){if(!good)throw std::invalid_argument(what);}
bool finite(glm::vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
struct Kin final : JPH::GroupFilter {
    std::vector<uint32_t> through; // By limb, those it passes through.
    bool CanCollide(const JPH::CollisionGroup& a,const JPH::CollisionGroup& b) const override {
        if(a.GetGroupID()!=b.GetGroupID())return true;
        return a.GetSubGroupID()<through.size()&&b.GetSubGroupID()<32&&!(through[a.GetSubGroupID()]>>b.GetSubGroupID()&1);
    }
};
// The shortest way to turn, as an axis times an angle.
glm::vec3 turning(glm::quat q){
    if(q.w<0)q=-q;
    const glm::vec3 v{q.x,q.y,q.z};
    const float s=glm::length(v);
    return s<1e-6f?2.f*v:v*(2*std::atan2(s,q.w)/s);
}
glm::quat turned(glm::vec3 by){
    const float a=glm::length(by);
    return a<1e-6f?glm::normalize(glm::quat(1,.5f*by.x,.5f*by.y,.5f*by.z)):glm::angleAxis(a,by/a);
}
Pose between(const Pose& a,const Pose& b,float t){return {glm::mix(a.position,b.position,t),glm::slerp(a.rotation,b.rotation,t)};}
glm::vec3 on(const Pose& p,glm::vec3 v){return p.position+p.rotation*v;}
}
struct Anatomy::Impl {
    std::vector<Limb> limbs;
    std::unique_ptr<const Human> human;
    std::vector<glm::vec3> centres; // Of mass.
    JPH::Ref<Kin> kin=new Kin;
    float mass{};
};
Anatomy::Anatomy(std::vector<Limb> limbs){
    startJolt();
    need(!limbs.empty()&&limbs.size()<=32,"A figure has 1 to 32 limbs");
    auto made=std::make_unique<Impl>();
    for(size_t i=0;i<limbs.size();++i){
        auto& l=limbs[i];
        need(bool(l.shape)&&l.mass>0&&(i?l.parent>=0&&l.parent<int(i):l.parent<0),"Invalid limb");
        need(finite(l.at)&&glm::length(l.along)>1e-4f&&glm::length(l.middle)>1e-4f&&l.bend>=0&&l.spread>=0&&l.twistLow<=l.twistHigh&&l.stiff>=0,
             "Invalid joint of a limb");
        l.along=glm::normalize(l.along);l.middle=glm::normalize(l.middle);
        l.across-=l.along*glm::dot(l.along,l.across);
        need(glm::length(l.across)>1e-4f,"A limb cannot bend about itself");
        l.across=glm::normalize(l.across);
        made->centres.push_back(g(Access::shape(l.shape)->GetCenterOfMass()));
        made->mass+=l.mass;
    }
    // Limbs that touch as described would push each other apart for ever.
    auto& through=made->kin->through;
    through.assign(limbs.size(),0);
    JPH::CollideShapeSettings near;
    near.mMaxSeparationDistance=.015f;
    for(size_t a=0;a<limbs.size();++a){
        through[a]|=1u<<a;
        for(size_t b=a+1;b<limbs.size();++b){
            bool pass=limbs[b].parent==int(a);
            if(!pass){
                JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> hit;
                JPH::CollisionDispatch::sCollideShapeVsShape(Access::shape(limbs[a].shape),Access::shape(limbs[b].shape),
                    JPH::Vec3::sReplicate(1),JPH::Vec3::sReplicate(1),JPH::Mat44::sTranslation(j(made->centres[a])),
                    JPH::Mat44::sTranslation(j(made->centres[b])),{},{},near,hit);
                pass=hit.HadHit();
            }
            if(pass){through[a]|=1u<<b;through[b]|=1u<<a;}
        }
    }
    made->limbs=std::move(limbs);
    impl=std::move(made);
}
Anatomy::~Anatomy()=default;
std::span<const Limb> Anatomy::limbs() const {return impl->limbs;}
float Anatomy::mass() const {return impl->mass;}
Anatomy::Hit Anatomy::cast(std::span<const Pose> poses,glm::vec3 from,glm::vec3 to) const {
    need(poses.size()>=impl->limbs.size(),"Too few poses");
    Hit out;
    for(size_t i=0;i<impl->limbs.size();++i){
        const auto back=glm::conjugate(poses[i].rotation);
        const JPH::RayCast ray{j(back*(from-poses[i].position)-impl->centres[i]),j(back*(to-from))};
        JPH::RayCastResult hit;
        if(Access::shape(impl->limbs[i].shape)->CastRay(ray,{},hit)&&hit.mFraction<out.fraction)out={int(i),hit.mFraction};
    }
    return out;
}

// People. Shares of the mass after de Leva, 1996. Angles are what a body
// allows without any will of its own, in degrees.
Human Human::adult(){
    Human h;
    h.waist={0,1.05f,-.03f};h.chest={0,1.17f,-.035f};h.neck={0,1.51f,.004f};
    h.pelvis={{-.175f,.84f,-.125f},{.175f,1.05f,.13f}};h.belly={{-.165f,1.f,-.125f},{.165f,1.19f,.14f}};
    h.ribs={{-.185f,1.17f,-.13f},{.185f,1.5f,.145f}};h.head={{-.083f,1.55f,-.065f},{.083f,1.785f,.145f}};
    for(int i=0;i<2;++i){
        const float s=i?-1.f:1.f;
        h.sides[size_t(i)]={{.19f*s,1.404f,.011f},{.359f*s,1.211f,.008f},{.494f*s,1.084f,.199f},{.553f*s,.99f,.32f},
                            {.11f*s,.938f,-.016f},{.155f*s,.51f,.019f},{.195f*s,.089f,.009f},
                            {i?glm::vec3(-.245f,0,-.05f):glm::vec3(.15f,0,-.05f),i?glm::vec3(-.15f,.09f,.2f):glm::vec3(.245f,.09f,.2f)}};
    }
    return h;
}
std::shared_ptr<const Anatomy> Human::build() const {
    using glm::vec3;using glm::radians;
    const auto rounded=[](const Block& b){
        const vec3 m=.5f*(b.low+b.high),h=.5f*(b.high-b.low);
        std::vector<vec3> points;
        for(const auto ring:{glm::vec2(-1,.74f),glm::vec2(0,1),glm::vec2(1,.74f)})for(int i=0;i<8;++i){
            const float a=(float(i)+.5f)*.78539816f,c=std::cos(a),s=std::sin(a);
            // Between an ellipse and a box.
            points.push_back(m+h*vec3(ring.y*std::copysign(std::pow(std::abs(c),.75f),c),ring.x,
                                      ring.y*std::copysign(std::pow(std::abs(s),.75f),s)));
        }
        return Shape::hull(points,24);
    };
    const auto rod=[](vec3 a,vec3 b,float r){
        const vec3 way=b-a;
        const float l=glm::length(way);
        need(l>1e-3f&&r>0,"Invalid measures of a person");
        const vec3 turn=glm::cross(vec3(0,1,0),way/l);
        const float s=glm::length(turn),c=way.y/l;
        const auto q=s<1e-5f?glm::angleAxis(c<0?3.1415927f:0.f,vec3(1,0,0)):glm::angleAxis(std::atan2(s,c),turn/s);
        return Shape::capsule(r,std::max(.01f,.5f*l-.35f*r)).at(.5f*(a+b),q);
    };
    const auto rotated=[](vec3 v,float degrees,vec3 axis){return glm::angleAxis(radians(degrees),glm::normalize(axis))*v;};
    const vec3 x{1,0,0},up{0,1,0},ahead{0,0,1};
    std::vector<Limb> l(Count);
    struct Range {float bend,spread,twistLow,twistHigh;};
    const auto set=[&](int i,int parent,Shape shape,float share,vec3 at,vec3 along,vec3 middle,vec3 across,Range r,float stiff,float holds=0,float unfolds=0){
        l[size_t(i)]={std::move(shape),mass*share,parent,at,along,middle,across,radians(r.bend),radians(r.spread),
                      radians(r.twistLow),radians(r.twistHigh),stiff*mass/75,holds*mass/75,unfolds*mass/75};
    };
    set(Pelvis,-1,rounded(pelvis),.142f,.5f*(pelvis.low+pelvis.high),up,up,x,{},0);
    set(Waist,Pelvis,rounded(belly),.139f,waist,up,rotated(up,8,x),x,{24,14,-12,12},6,155);
    set(Chest,Waist,rounded(ribs),.216f,chest,up,rotated(up,8,x),x,{24,14,-16,16},6,155);
    set(Head,Chest,rounded(head),.081f,neck,up,up,x,{42,32,-55,55},1.2f,8);
    for(int side=0;side<2;++side){
        const auto& s=sides[size_t(side)];
        const float out=side?-1.f:1.f;
        const int arms=side?RightArm:LeftArm,legs=side?RightThigh:LeftThigh;
        const vec3 upper=glm::normalize(s.elbow-s.shoulder),lower=glm::normalize(s.wrist-s.elbow),palm=glm::normalize(s.fingers-s.wrist);
        const vec3 bent=glm::cross(upper,lower);
        const vec3 elbow=glm::normalize(glm::length(bent)>.05f?bent:glm::cross(upper,ahead)); // The way it bends.
        set(arms,Chest,rod(s.shoulder,s.elbow,arm),.028f,s.shoulder,upper,vec3(.62f*out,-.42f,.62f),elbow,{84,84,-65,65},.8f,8);
        set(arms+1,arms,rod(s.elbow,s.wrist,forearm),.016f,s.elbow,lower,rotated(upper,70,elbow),elbow,{70,0,-55,55},.4f,4);
        set(arms+2,arms+1,rod(s.wrist,s.fingers,hand),.006f,s.wrist,palm,palm,elbow,{45,22,-8,8},.2f,1);
        const vec3 femur=glm::normalize(s.knee-s.hip),shin=glm::normalize(s.ankle-s.knee);
        set(legs,Pelvis,rod(s.hip,s.knee,thigh),.1f,s.hip,femur,rotated(rotated(femur,-42,x),6*out,ahead),x,{62,26,-28,28},2.5f,210,30);
        set(legs+1,legs,rod(s.knee,s.ankle,calf),.0465f,s.knee,shin,rotated(femur,68,x),x,{68,0,-6,6},1.5f,155,25);
        set(legs+2,legs+1,rounded(s.foot),.0145f,s.ankle,shin,rotated(shin,10,x),x,{32,14,-10,10},.8f,80);
    }
    auto body=std::make_shared<Anatomy>(std::move(l));
    body->impl->human=std::make_unique<Human>(*this);
    return body;
}
std::array<Give,Human::Count> Human::slump(int limb,uint32_t seed){
    const auto any=[&](float low,float high){
        seed=seed*747796405u+2891336453u;
        const uint32_t word=((seed>>((seed>>28)+4))^seed)*277803737u;
        return low+(high-low)*float((word>>22)^word)/4294967296.f;
    };
    std::array<Give,Count> out;
    const bool head=limb==Head,leg=limb>=LeftThigh;
    // Ankles that still held would keep them on their feet.
    for(const int i:{int(Waist),int(Chest)})out[size_t(i)].hold=head?any(.07f,.27f):leg?any(.4f,.7f):any(.75f,1.1f);
    for(int i=Head;i<LeftThigh;++i)out[size_t(i)].hold=head?0:any(.03f,.12f);
    for(const int i:{int(LeftThigh),int(RightThigh)}){
        const bool hit=limb>=i&&limb<i+3;
        out[size_t(i)]={hit?0.f:head?any(.07f,.24f):leg?any(.4f,.7f):any(.7f,1.1f),any(.05f,.4f)};
        out[size_t(i+1)]={hit?0.f:head?any(.07f,.24f):leg?any(.35f,.7f):any(.4f,.9f),any(.05f,.6f)};
        out[size_t(i+2)].hold=0;
    }
    return out;
}

namespace {
constexpr float Firm=26,Dazed=6;        // How fast a pull brings a limb back, per second.
constexpr float Recovery=.55f,Fade=.2f; // Seconds from a blow to full strength, and until nothing is left of it.
constexpr float HandOver=.12f;          // Seconds from the animation to the fall in what is drawn.
constexpr float Down=.55f,Flat=2.8f;    // Seconds after the release between which limbs unfold.
constexpr float Slide=1.5f;             // How fast at most, in radians a second.
constexpr float Long=10;                // Seconds that one who starts asleep counts as having lain there.
constexpr float MaxSpeed=14,MaxSpin=22; // Limits of a limb, in m/s and radians/s.
constexpr float StanceSpeed=4,StanceSpin=glm::two_pi<float>(); // Faster target changes interrupt a grounded step.
}
struct Ragdoll::Impl final : Tenant {
    struct Part {
        Id id=Id::None;BodyID body;
        JPH::Ref<JPH::SwingTwistConstraint> joint;
        Pose goal,last,now; // Of the animation: at the end of the update, and before and after the last step.
        float daze{};
        Give give;
        bool through{};     // On the far side of a wall when released, until it is back.
    };
    World& world;
    Scene& scene;
    std::shared_ptr<const Anatomy> made;
    const Anatomy::Impl& about;
    std::vector<Part> parts;
    bool loose=false,asleep=false;
    bool roused=false;          // Woken, but nothing has moved it much yet.
    float knockdown{};
    float shown=0;              // How much of the blows is drawn while it follows.
    float letting=0;            // Seconds over which it lets go.
    float age=0,calm=0,slept=0; // Seconds since released, since it nearly stopped, and since it came to rest.
    float alignment=0; // Weight of the end-effector fit, advanced only at fixed steps.
    float spent=0;              // The clock of the joints. Once it has come to rest they are limp for good, whatever wakes it.
    struct Rise {
        glm::quat local; // Initial rotation relative to the parent.
        Pose driven;     // Spring target at the last step.
    };
    std::vector<Rise> rising;
    std::optional<GetUp> getUp;
    struct Request {
        std::array<Pose,Human::Count> target;
        RiseOptions options;
        RiseStatus status{RisePhase::Waiting,RiseBlock::Unsettled};
        RiseStatus reported;
        std::vector<RiseEvent> events;
        float wait=0;
        void report(uint64_t step){
            if(status.phase==reported.phase&&status.reason==reported.reason&&status.blocker==reported.blocker&&
               status.tag==reported.tag&&status.limb==reported.limb&&status.offset==reported.offset)return;
            reported=status;
            events.push_back({step,status});
        }
    };
    std::unique_ptr<Request> request;
    glm::vec3 riseOrigin{};
    float elapsed=0,duration=0;
    bool relaxed=false;
    bool interrupted=false; // Already drawing the body when control was released.

    Impl(World& w,std::shared_ptr<const Anatomy> a,std::span<const Pose> now,std::span<const Pose> before,float seconds,uint64_t tag)
        :world(w),scene(Access::scene(w)),made(std::move(a)),about(*made->impl){
        const size_t n=about.limbs.size();
        need(now.size()>=n&&(before.empty()||(before.size()>=n&&seconds>0)),"Too few poses");
        parts.resize(n);
        try{
            for(size_t i=0;i<n;++i){
                const auto& l=about.limbs[i];
                auto& p=parts[i];
                p.goal=p.last=p.now={now[i].position,glm::normalize(now[i].rotation)};
                Body b;
                b.shape=l.shape;b.material=materials::flesh;b.mass=l.mass;b.role=Role::Limb;b.tag=tag;
                b.position=p.now.position;b.rotation=p.now.rotation;
                b.drag=.1f;b.damping=.6f;b.asleep=before.empty();
                if(!before.empty()){
                    const Pose old{before[i].position,glm::normalize(before[i].rotation)};
                    b.velocity=(on(p.now,about.centres[i])-on(old,about.centres[i]))/seconds;
                    b.spin=turning(p.now.rotation*glm::conjugate(old.rotation))/seconds;
                }
                p.id=world.add(b);p.body=Access::body(p.id);
                Access::reserveForOwner(world,p.id,*this);
                auto& api=scene.system.GetBodyInterface();
                api.SetCollisionGroup(p.body,JPH::CollisionGroup(about.kin,0x80000000u|parts[0].body.GetIndex(),JPH::uint32(i)));
                api.SetMaxLinearVelocity(p.body,MaxSpeed);api.SetMaxAngularVelocity(p.body,MaxSpin);
                // A thin rod spins about itself at a touch, which the joints then have to stop.
                auto* motion=body(p).GetMotionProperties();
                const auto ease=motion->GetInverseInertiaDiagonal();
                motion->SetInverseInertia(JPH::Vec3::sMin(ease,JPH::Vec3::sReplicate(2.2f*ease.ReduceMin())),motion->GetInertiaRotation());
                if(i)join(i);
            }
            relayer(layer::anchor);
            scene.tenants.push_back(this);
        }catch(...){leave();throw;}
    }
    ~Impl() {leave();}
    void leave(){
        std::erase(scene.tenants,static_cast<Tenant*>(this));
        for(auto& p:parts)if(p.joint){scene.system.RemoveConstraint(p.joint);p.joint=nullptr;}
        for(auto& p:parts)if(p.id!=Id::None&&world.contains(p.id))world.remove(p.id);
    }
    void join(size_t i){
        const auto& l=about.limbs[i];
        const auto parent=size_t(l.parent);
        // From where the limb points as described to the middle of its range.
        const auto turn=glm::cross(l.along,l.middle);
        const float s=glm::length(turn),c=glm::dot(l.along,l.middle);
        const auto q=s<1e-5f?glm::quat(1,0,0,0):glm::angleAxis(std::atan2(s,c),turn/s);
        JPH::SwingTwistConstraintSettings cfg;
        cfg.mSpace=JPH::EConstraintSpace::LocalToBodyCOM;
        cfg.mPosition1=j(l.at-about.centres[parent]);cfg.mTwistAxis1=j(q*l.along);cfg.mPlaneAxis1=j(q*l.across);
        cfg.mPosition2=j(l.at-about.centres[i]);cfg.mTwistAxis2=j(l.along);cfg.mPlaneAxis2=j(l.across);
        cfg.mNormalHalfConeAngle=l.bend;cfg.mPlaneHalfConeAngle=l.spread; // About the plane axis, and about the other one.
        cfg.mTwistMinAngle=l.twistLow;cfg.mTwistMaxAngle=l.twistHigh;
        cfg.mMaxFrictionTorque=l.stiff;
        cfg.mConstraintPriority=JPH::uint32(about.limbs.size()-i); // Those near the middle of the body last, as they carry the most.
        parts[i].joint=static_cast<JPH::SwingTwistConstraint*>(
            scene.system.GetBodyInterface().CreateConstraint(&cfg,parts[parent].body,parts[i].body));
        scene.system.AddConstraint(parts[i].joint);
    }
    void relayer(JPH::ObjectLayer l){
        for(auto& p:parts)scene.system.GetBodyInterface().SetObjectLayer(p.body,p.through?layer::anchor:l);
    }
    JPH::Body& body(const Part& p) const {return *scene.system.GetBodyLockInterfaceNoLock().TryGetBody(p.body);}
    static Pose now(const JPH::Body& b){return {g(b.GetPosition()),g(b.GetRotation())};}

    void wake(){
        for(auto& p:parts)scene.system.GetBodyInterface().ActivateBody(p.body);
        asleep=false;roused=true;slept=0;
    }
    void strike(int limb,glm::vec3 impulse,glm::vec3 at,float daze){
        need(limb>=0&&size_t(limb)<parts.size()&&finite(impulse)&&finite(at),"Invalid blow");
        // What is joined to the limb gives way as well, less with every joint on the way.
        std::vector<float> far(parts.size(),0.f);
        far[size_t(limb)]=std::clamp(daze,0.f,1.f);
        for(int up=limb;up>0;up=about.limbs[size_t(up)].parent){
            auto& next=far[size_t(about.limbs[size_t(up)].parent)];
            next=std::max(next,far[size_t(up)]*.55f);
        }
        for(size_t i=1;i<parts.size();++i)far[i]=std::max(far[i],far[size_t(about.limbs[i].parent)]*.6f);
        for(size_t i=0;i<parts.size();++i)parts[i].daze=std::max(parts[i].daze,far[i]);
        shown=1;
        wake();calm=0;
        world.push(parts[size_t(limb)].id,impulse,at);
    }
    void release(float seconds,std::span<const Give> give){
        if(loose)return;
        need(give.empty()||give.size()>=parts.size(),"Too few joints");
        for(size_t i=0;i<give.size()&&i<parts.size();++i){
            parts[i].give=give[i];
            if(give[i].hold<.15f)parts[i].daze=1; // Not even the animation holds it.
        }
        // An assisted stance may be to one side of the caller's animation.
        // Once released, draw the body at its actual location.
        interrupted=!rising.empty()||bool(request);
        if(rising.empty())alignment=0;
        loose=true;relaxed=false;letting=std::max(seconds,0.f);age=calm=slept=spent=0;
        // An arm that reached through a wall would stay in it for good.
        const auto from=on(now(body(parts[0])),about.centres[0]);
        for(size_t i=1;i<parts.size();++i)
            parts[i].through=bool(world.cast(from,on(now(body(parts[i])),about.centres[i]),0,SeeObstacles));
        relayer(layer::limb);
        asleep=!body(parts[0]).IsActive();
        if(asleep){age=std::max(letting,Long);spent=Flat;alignment=1;}
    }
    void checkTarget(std::span<const Pose> target) const {
        need(target.size()>=parts.size(),"Too few recovery poses");
        // Check the whole pose before waking anyone or changing a joint.
        for(size_t i=0;i<parts.size();++i){
            const auto length=glm::length(target[i].rotation);
            need(finite(target[i].position)&&length>1e-6f&&std::isfinite(length),"Invalid recovery pose");
        }
    }
    bool recover(std::span<const Pose> target,float seconds,std::optional<GetUp> plan={}){
        if(!loose)return false;
        need(seconds>0&&std::isfinite(seconds),"Invalid recovery duration");
        checkTarget(target);
        const auto start=on(now(body(parts[0])),about.limbs[0].at);
        if(!plan&&about.human){
            plan=GetUp::plan(world,*about.human,start,now(body(parts[Human::Chest])).rotation,target);
            const GetUp::Stance stance{target[Human::Pelvis],target[Human::Head],target[Human::LeftFoot],target[Human::RightFoot]};
            if(plan&&!plan->supported(world,*about.human,start,stance))return false;
        }
        rising.resize(parts.size());
        riseOrigin=start;getUp=plan;
        elapsed=0;duration=seconds;
        if(getUp)duration=std::max(duration,(getUp->prone?2.1f:1.9f)+getUp->rollTime());
        for(size_t i=0;i<parts.size();++i){
            auto& p=parts[i];
            const auto& l=about.limbs[i];
            const auto at=now(body(p));
            rising[i]={i?glm::conjugate(rising[size_t(l.parent)].driven.rotation)*at.rotation:at.rotation,at};
            p.goal=p.last=p.now={target[i].position,glm::normalize(target[i].rotation)};
            // The peak speed of smoothstep is 1.5 times its mean. Give even a
            // very short request enough time to cover the distance and turn.
            const auto c=about.centres[i];
            const float distance=glm::distance(on(at,c),on(p.now,c));
            const float angle=glm::length(turning(p.now.rotation*glm::conjugate(at.rotation)));
            duration=std::max(duration,1.5f*std::max(distance/MaxSpeed,angle/MaxSpin));
            // Limbs temporarily hidden behind a wall stay non-colliding until
            // the animation takes over. release() checks the wall anew.
            p.through=false;p.daze=0;p.give={};
            if(p.joint){
                p.joint->SetSwingMotorState(JPH::EMotorState::Off);
                // The drive supplies damping. Dry friction would leave a
                // wrist or ankle stuck at the angle at which it landed.
                p.joint->SetMaxFrictionTorque(0.f);
            }
        }
        wake();
        loose=roused=false;
        relaxed=true;
        letting=age=calm=slept=spent=0;
        shown=1;
        return true;
    }
    // Impact reports alone cannot see a settled beam. Check the actual
    // torso shapes even while asleep. A downward load touches the upper
    // surface and pushes the other body upward, unlike floor support.
    RiseStatus pressure() const {
        struct Obstacles final : JPH::ObjectLayerFilter {
            bool ShouldCollide(JPH::ObjectLayer l) const override {
                return l==layer::solid||l==layer::leaf||l==layer::loose||l==layer::held;
            }
        } obstacles;
        JPH::CollideShapeSettings cfg;
        cfg.mMaxSeparationDistance=.012f;
        RiseStatus result;
        for(int limb:{Human::Chest,Human::Waist,Human::Pelvis}){
            const auto& b=body(parts[size_t(limb)]);
            JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> hits;
            scene.system.GetNarrowPhaseQuery().CollideShape(b.GetShape(),JPH::Vec3::sReplicate(1),
                b.GetCenterOfMassTransform(),cfg,b.GetCenterOfMassPosition(),hits,{},obstacles);
            for(const auto& hit:hits.mHits){
                const auto axis=hit.mPenetrationAxis;
                if(axis.GetY()<=.5f*axis.Length()||hit.mContactPointOn1.GetY()<0)continue;
                const Id id=Id(hit.mBodyID2.GetIndexAndSequenceNumber());
                if(!world.contains(id)||world.mass(id)<=request->options.pushMass||id>=result.blocker)continue;
                const auto other=world.get(id);
                if(other.motion==Motion::Free)result={RisePhase::Waiting,RiseBlock::Pinned,id,other.tag,limb};
            }
            if(result.reason==RiseBlock::Pinned)break;
        }
        return result;
    }
    void defer(RiseStatus failure){
        failure.phase=RisePhase::Waiting;
        failure.attempts=request->status.attempts;
        request->status=failure;
        request->wait=request->options.retry;
    }
    void tryRise(float h){
        auto& r=*request;
        r.wait-=h;
        if(r.wait>1.e-6f)return;
        ++r.status.attempts;
        if(auto pin=pressure();pin.reason==RiseBlock::Pinned)return defer(pin);
        const auto& human=*about.human;
        const auto& pelvis=body(parts[Human::Pelvis]);
        const auto& chest=body(parts[Human::Chest]);
        if(pelvis.GetLinearVelocity().LengthSq()>1||chest.GetLinearVelocity().LengthSq()>1||
           chest.GetAngularVelocity().LengthSq()>4||std::abs((g(chest.GetRotation())*glm::vec3(0,1,0)).y)>.72f)
            return defer({RisePhase::Waiting,RiseBlock::Unsettled});
        const auto origin=on(now(pelvis),about.limbs[Human::Pelvis].at);
        const auto initial=GetUp::plan(world,human,origin,g(chest.GetRotation()),r.target);
        if(!initial)return defer({RisePhase::Waiting,RiseBlock::Footing,Id::None,0,Human::Pelvis});
        RiseStatus first;
        for(int side:{0,1,-1}){
            if(side&&r.options.sideStep==0)break;
            auto plan=*initial;
            auto goal=r.target;
            const auto offset=plan.heading*glm::vec3(float(side)*r.options.sideStep,0,0);
            for(auto& p:goal)p.position+=offset;
            GetUp::Stance stance{goal[Human::Pelvis],goal[Human::Head],goal[Human::LeftFoot],goal[Human::RightFoot]};
            RiseStatus failure;
            if(!plan.prepare(world,human,origin,stance,r.options,side,failure)){
                if(!side)first=failure;
                continue;
            }
            recover(goal,.65f,plan);
            r.status={side?RisePhase::Rolling:RisePhase::Bracing,RiseBlock::None,Id::None,0,-1,offset,r.status.attempts};
            return;
        }
        defer(first);
    }
    // Blend about joints, not model origins. Children follow their parent's
    // rotation even when getting up facing a different direction.
    Pose rise(size_t i,float t,const GetUp::Bend* bend) const {
        const auto& l=about.limbs[i];
        const auto& goal=parts[i].now;
        const size_t parent=i?size_t(l.parent):0;
        auto q=rising[i].local;
        auto at=riseOrigin;
        if(bend){
            const auto& mid=bend->rotation[i];
            q=bend->enter<1?glm::slerp(q,mid,bend->enter):mid;
            if(!i)at=glm::mix(at,bend->pelvis,bend->enter);
            t=bend->leave;
        }
        if(t>0){
            const auto local=i?glm::conjugate(parts[parent].now.rotation)*goal.rotation:goal.rotation;
            q=glm::slerp(q,local,t);
        }
        if(i){
            const auto& up=rising[parent].driven;
            at=on(up,l.at);
            q=up.rotation*q;
        }else at=glm::mix(at,on(goal,l.at),t);
        q=glm::normalize(q);
        return {at-q*l.at,q};
    }
    void rest(){
        std::vector<BodyID> all;
        for(auto& p:parts){
            auto& b=body(p);
            b.SetLinearVelocity(JPH::Vec3::sZero());b.SetAngularVelocity(JPH::Vec3::sZero());
            all.push_back(p.body);
        }
        scene.system.GetBodyInterface().DeactivateBodies(all.data(),int(all.size()));
        asleep=true;spent=std::max(spent,Flat);
    }

    void begin() override {if(request)request->events.clear();}
    void before(float h,int left) override {
        if(loose&&request)tryRise(h);
        if(loose&&std::ranges::none_of(parts,[&](const Part& p){return body(p).IsActive();})){asleep=true;slept+=h;spent=std::max(spent,Flat);return;}
        if(loose&&asleep)wake(); // Something ran into it.
        float hold=!loose?1.f:letting>0?std::max(0.f,1-age/letting):0.f;
        // The footing must match this step, including intermediate steps of a slow frame.
        if(hold>0)for(auto& p:parts){
            p.last=p.now;
            // Mixing identical poses at fractional weights can round the
            // target by an ulp. The drive turns that error into velocity.
            if(left==1)p.now=p.goal;
            else if(p.now.position!=p.goal.position||p.now.rotation!=p.goal.rotation)
                p.now=between(p.now,p.goal,1/float(left));
        }
        if(!loose&&getUp){
            // Do not feed a teleport's velocity to the springs.
            const auto& root=parts[Human::Pelvis];
            const auto hip=about.limbs[Human::Pelvis].at;
            const GetUp::Stance stance{root.now,parts[Human::Head].now,parts[Human::LeftFoot].now,parts[Human::RightFoot].now};
            const float roll=getUp->rollTime();
            const bool rolling=elapsed<roll;
            const bool bracing=elapsed<roll+(duration-roll)*getUp->bracedUntil();
            RiseStatus failure{RisePhase::Waiting,RiseBlock::Unsettled};
            if(request)request->status.phase=rolling?RisePhase::Rolling:bracing?RisePhase::Bracing:RisePhase::Rising;
            if(glm::distance(on(root.last,hip),on(root.now,hip))>StanceSpeed*getUp->scale*h||
               std::abs(glm::dot(root.last.rotation,root.now.rotation))<std::cos(.5f*StanceSpin*h)||
               !getUp->supported(world,*about.human,riseOrigin,stance,&failure,request&&bracing,rolling)){
                release(0,{});
                if(request)defer(failure);
                hold=0;
            }
        }
        if(!rising.empty()){
            elapsed+=h;
            if(!loose)alignment=std::min(alignment,std::max(0.f,2*(1-elapsed/duration)));
        }
        const float progress=rising.empty()?0.f:glm::smoothstep(0.f,duration,elapsed);
        std::optional<GetUp::Bend> bend;
        if(hold>0)for(size_t i=0;i<parts.size();++i){
            auto& p=parts[i];
            auto& b=body(p);
            if(!b.IsActive())scene.system.GetBodyInterface().ActivateBody(p.body);
            // A spring that is solved for the end of the step, so it cannot swing up however stiff it is.
            const float slack=glm::smoothstep(0.f,1.f,p.daze);
            const float w=glm::mix(Firm,Dazed,slack)*hold,damp=glm::mix(1.f,.65f,slack);
            const float under=1/(1+2*damp*w*h+w*w*h*h);
            const auto pull=[&](glm::vec3 speed,glm::vec3 wanted,glm::vec3 off){return wanted+(speed-wanted+off*(w*w*h))*under;};
            const auto at=now(b);
            // Keep the animation samples intact for pose(). A new release
            // fades the pull from here, without aiming at the final pose.
            const auto& last=rising.empty()?p.last:rising[i].driven;
            if(i==0&&!rising.empty()&&getUp){
                const float roll=getUp->rollTime();
                bend=getUp->sample(*about.human,riseOrigin,p.now,
                    std::clamp((elapsed-roll)/(duration-roll),0.f,1.f),roll>0?std::min(elapsed/roll,1.f):1.f);
            }
            const auto aim=rising.empty()?p.now:rise(i,progress,bend?&*bend:nullptr);
            const auto was=on(last,about.centres[i]);
            b.SetLinearVelocityClamped(j(pull(g(b.GetLinearVelocity()),(on(aim,about.centres[i])-was)/h,was-on(at,about.centres[i]))));
            b.SetAngularVelocityClamped(j(pull(g(b.GetAngularVelocity()),turning(aim.rotation*glm::conjugate(last.rotation))/h,
                                               turning(last.rotation*glm::conjugate(at.rotation)))));
            if(!rising.empty())rising[i].driven=aim;
            if(!loose)b.AddForce(-scene.system.GetGravity()*about.limbs[i].mass*(1-.5f*slack)); // It carries itself.
            p.daze=std::max(0.f,p.daze-h/Recovery);
        }
        if(!rising.empty()&&(elapsed>=duration||hold<=0)){
            rising.clear();getUp.reset();
            // Keep the limbs colliding as they rise so that turning hips
            // cannot swing the feet through the floor.
            if(!loose)relayer(knockdown>0?layer::target:layer::anchor);
        }
        if(!loose){
            if(rising.empty()&&std::ranges::none_of(parts,[](const Part& p){return p.daze>0;}))shown=std::max(0.f,shown-h/Fade);
            if(relaxed&&shown==0){
                for(size_t i=1;i<parts.size();++i)parts[i].joint->SetMaxFrictionTorque(about.limbs[i].stiff);
                relaxed=false;
                if(request)request->status.phase=RisePhase::Standing;
            }
            return;
        }
        // Somebody who is shot does not fold up like a puppet. They topple, and go limp on the way. Once they
        // are down, limbs that ended up under the body slide out, or it would stay there on its knees.
        const float slide=glm::smoothstep(Down,Down+.3f,spent)*(1-glm::smoothstep(Flat-.5f,Flat,spent));
        for(size_t i=1;i<parts.size()&&spent<Flat+h;++i){
            auto& p=parts[i];
            const auto& l=about.limbs[i];
            const float strength=p.give.hold>0?1-glm::smoothstep(.35f*p.give.hold,p.give.hold,spent):0.f;
            p.joint->SetMaxFrictionTorque(l.stiff+l.holds*strength);
            if(l.unfolds<=0)continue;
            const auto up=body(parts[size_t(l.parent)]).GetRotation(),own=body(p).GetRotation();
            const auto straight=up*j(l.along),is=own*j(l.along);
            const float bent=std::atan2(straight.Cross(is).Dot(up*j(l.across)),straight.Dot(is)),over=std::abs(bent)-p.give.bent;
            const bool moves=slide>0&&over>0;
            p.joint->SetSwingMotorState(moves?JPH::EMotorState::Velocity:JPH::EMotorState::Off);
            if(!moves)continue;
            p.joint->GetSwingMotorSettings().SetTorqueLimit(l.unfolds*slide);
            // Z is what the joint bends about, see `join`.
            p.joint->SetTargetAngularVelocityCS({0,0,-std::copysign(Slide*glm::smoothstep(0.f,.4f,over),bent)});
        }
        age+=h;spent+=h;
        for(size_t i=1;i<parts.size();++i)if(parts[i].through){
            auto& p=parts[i];
            auto& b=body(p);
            const auto from=on(now(body(parts[0])),about.centres[0]),to=g(b.GetCenterOfMassPosition());
            if(age>1||!world.cast(from,to,0,SeeObstacles)){
                p.through=false;
                scene.system.GetBodyInterface().SetObjectLayer(p.body,layer::limb);
            }else b.SetLinearVelocityClamped(b.GetLinearVelocity()*.7f+j(glm::normalize(from-to)*1.1f));
        }
    }
    void after(float h,uint64_t step) override {
        bool knocked=false;
        if(!loose&&knockdown>0){
            const Impact* strongest=nullptr;
            for(const auto& c:impacts){
                // During a get-up the limbs also touch the floor and push
                // against props. Count only the incoming solid's share.
                if(c.impulse<knockdown)continue;
                if(!rising.empty()&&(c.incoming<=0||c.impulse*c.incoming<c.speed*knockdown))continue;
                if(!strongest||c.impulse>strongest->impulse)strongest=&c;
            }
            if(strongest){
                const auto hit=std::ranges::find_if(parts,[&](const Part& p){return p.id==strongest->a||p.id==strongest->b;});
                // Jolt already transferred the impulse.
                if(about.human)release(0,Human::slump(int(hit-parts.begin()),uint32_t(step)));
                else release(0,{});
                if(request){
                    knocked=true;
                    const bool first=hit!=parts.end()&&hit->id==strongest->a;
                    defer({RisePhase::Waiting,RiseBlock::Impact,first?strongest->b:strongest->a,
                           first?strongest->tagB:strongest->tagA,int(hit-parts.begin())});
                }
            }
        }
        // Keep the impact visible on its own step. A persistent pin will
        // be reported independently of subsequent contact callbacks.
        if(request&&!knocked&&(loose||!rising.empty())){
            if(auto pin=pressure();pin.reason==RiseBlock::Pinned){
                if(!loose)release(0,{});
                defer(pin);
            }else if(request->status.reason==RiseBlock::Pinned){
                request->status={RisePhase::Waiting,RiseBlock::Unsettled,Id::None,0,-1,{},request->status.attempts};
                request->wait=0;
            }
        }
        if(request)request->report(step);
        if(!loose)return;
        if(asleep){
            if(std::ranges::none_of(parts,[&](const Part& p){return body(p).IsActive();}))return;
            // Touched by something in this very step. Unless that moves it, it sleeps on at once: two
            // bodies that lie on each other would otherwise wake one another for ever.
            asleep=false;roused=true;slept=0;
        }
        // The longer it lies there, the less it takes to stop it.
        const float tired=std::clamp((age-1.8f)*2.5f,0.f,9.f);
        float fastest=0;
        for(auto& p:parts){
            auto& b=body(p);
            if(!b.IsActive())continue;
            const float speed=b.GetLinearVelocity().Length()+.12f*b.GetAngularVelocity().Length();
            fastest=std::max(fastest,speed);
            if(speed<.7f&&tired>0){
                const float keep=std::max(0.f,1-tired*h*(1-speed/.7f));
                b.SetLinearVelocity(b.GetLinearVelocity()*keep);b.SetAngularVelocity(b.GetAngularVelocity()*keep);
            }
        }
        if(roused&&fastest>.7f){roused=false;age=std::min(age,1.2f);} // Pushed for real. It has to settle anew.
        // Near full extension a small endpoint displacement can produce
        // a large change of bend angle. Keep the solver's own rotations
        // through fast impacts and blend in the fit once motion subsides.
        alignment=std::clamp(alignment+(fastest<.7f?h:-h)/.2f,0.f,1.f);
        calm=fastest<(age>5?.35f:.12f)?calm+h:0;
        if(calm>.4f&&age>1.2f)rest();
    }
    void shift(glm::vec3 by) override {
        for(auto& p:parts)for(auto* q:{&p.goal,&p.last,&p.now})q->position+=by;
        riseOrigin+=by;
        for(auto& r:rising)r.driven.position+=by;
        if(request)for(auto& p:request->target)p.position+=by;
    }

    // Solving a pile of bodies can leave a few millimetres of separation
    // at each joint. Forward kinematics alone adds those errors up at the
    // hands and feet, even when the colliders rest correctly on a surface.
    // Solve the two bone lengths against the actual wrist or ankle, using
    // the simulated bend plane and retaining each segment's twist.
    void fitLimb(std::span<Pose> out,size_t upper,float weight) const {
        using glm::vec3;
        const auto& a=about.limbs[upper];
        const auto& b=about.limbs[upper+1];
        const auto& c=about.limbs[upper+2];
        auto& first=out[upper];
        auto& second=out[upper+1];
        auto& tip=out[upper+2];
        const auto start=on(first,a.at);
        const auto end=on(world.pose(parts[upper+2].id),c.at);
        const float l=glm::length(b.at-a.at),r=glm::length(c.at-b.at);
        const float distance=glm::length(end-start);
        if(distance<1e-5f||glm::distance(on(tip,c.at),end)<1e-6f)return;
        const auto axis=(end-start)/distance;
        const float reach=std::clamp(distance,std::abs(l-r)+1e-6f,l+r);
        const float along=(l*l-r*r+reach*reach)/(2*reach);
        const auto arm=first.rotation*(b.at-a.at);
        auto plane=arm-axis*glm::dot(axis,arm);
        // A straight chain has no preferred plane. Use the hinge axis
        // near extension so solver noise cannot flip the knee or elbow.
        const auto hinge=glm::cross(axis,first.rotation*b.across);
        plane+=hinge*std::max(0.f,.04f*l-glm::length(plane));
        if(glm::length(plane)<1.e-6f)return;
        const auto bend=axis*along+glm::normalize(plane)*std::sqrt(std::max(0.f,l*l-along*along));
        const auto aim=[&](Pose& p,vec3 pivot,vec3 local,vec3 from,vec3 to){
            const auto normal=glm::cross(from,to);
            const float sine=glm::length(normal);
            if(sine>1.e-8f){
                // An unreachable goal must not snap a straight limb round.
                const float angle=std::min(.32f,std::atan2(sine,glm::dot(from,to)));
                p.rotation=glm::normalize(glm::angleAxis(weight*angle,normal/sine)*p.rotation);
            }
            p.position=pivot-p.rotation*local;
        };
        aim(first,start,a.at,arm,bend);
        const auto middle=on(first,b.at);
        aim(second,middle,b.at,second.rotation*(c.at-b.at),end-middle);
        tip.position=on(second,c.at)-tip.rotation*c.at;
    }

    void pose(std::span<const Pose> animation,std::span<Pose> out) const {
        need(out.size()>=parts.size(),"Too few poses");
        // Joints stay together: only the first limb is where it is, the others hang from it. The solver
        // lets them come apart for a moment, such as when a body drops onto its own feet.
        const float t=world.ahead(),share=loose?1.f:shown;
        // The recovering body is already visible. Adding the next animation
        // delta here would draw a moving target twice, even on an aborted step.
        const bool physical=animation.empty()||!rising.empty()||(loose&&interrupted);
        const float drawn=physical?1.f:loose?glm::smoothstep(0.f,HandOver,age):0.f;
        need(drawn>=1||animation.size()>=parts.size(),"Too few poses");
        for(size_t i=0;i<parts.size();++i){
            const auto& p=parts[i];
            const auto& l=about.limbs[i];
            const auto at=world.pose(p.id);
            auto place=on(at,l.at);
            auto turn=at.rotation;
            if(drawn<1){
                const auto meant=between(p.last,p.now,t);
                auto a=animation[i];
                if(request)a.position+=request->status.offset;
                const auto swayed=glm::normalize(turned(share*turning(at.rotation*glm::conjugate(meant.rotation)))*a.rotation);
                place=glm::mix(on(a,l.at)+share*(place-on(meant,l.at)),place,drawn);
                turn=glm::slerp(swayed,at.rotation,drawn);
            }
            if(i)place=on(out[size_t(l.parent)],l.at);
            out[i]={place-turn*l.at,turn};
        }
        if(about.human&&(loose||!rising.empty())){
            const float weight=glm::smoothstep(0.f,1.f,alignment)*glm::smoothstep(.8f,1.f,drawn);
            if(weight>0)for(auto i:{Human::LeftArm,Human::RightArm,Human::LeftThigh,Human::RightThigh})
                fitLimb(out,size_t(i),weight);
        }
    }
};
Ragdoll::Ragdoll(World& w,std::shared_ptr<const Anatomy> a,std::span<const Pose> now,std::span<const Pose> before,float seconds,uint64_t tag){
    need(bool(a),"A figure needs an anatomy");
    impl=std::make_unique<Impl>(w,std::move(a),now,before,seconds,tag);
}
Ragdoll::~Ragdoll()=default;
Ragdoll::Ragdoll(Ragdoll&&) noexcept=default;
Ragdoll& Ragdoll::operator=(Ragdoll&&) noexcept=default;
const Anatomy& Ragdoll::anatomy() const {return *impl->made;}
void Ragdoll::follow(std::span<const Pose> p){
    need(p.size()>=impl->parts.size(),"Too few poses");
    if(impl->request)impl->checkTarget(p);
    for(size_t i=0;i<impl->parts.size();++i){
        Pose goal{p[i].position,glm::normalize(p[i].rotation)};
        if(auto& r=impl->request){
            r->target[i]=goal;
            if(impl->loose)continue;
            goal.position+=r->status.offset;
        }
        impl->parts[i].goal=goal;
    }
}
void Ragdoll::fallOnImpact(float minimum){
    need(std::isfinite(minimum)&&minimum>=0,"Invalid fall threshold");
    impl->knockdown=minimum;
    if(!released()&&!recovering())impl->relayer(minimum>0?layer::target:layer::anchor);
}
void Ragdoll::strike(int limb,glm::vec3 impulse,glm::vec3 at,float daze){impl->strike(limb,impulse,at,daze);}
void Ragdoll::release(float seconds,std::span<const Give> give){
    if(released())return;
    impl->release(seconds,give);
    if(impl->request)impl->defer({RisePhase::Waiting,RiseBlock::Unsettled});
}
bool Ragdoll::recover(std::span<const Pose> animation,float seconds){
    if(!impl->recover(animation,seconds))return false;
    impl->request.reset();
    return true;
}
bool Ragdoll::recovering() const {return !impl->loose&&!impl->rising.empty();}
void Ragdoll::requestRise(std::span<const Pose> standing,const RiseOptions& options){
    need(impl->about.human&&released(),"A released human is required");
    need(options.pushMass>=0&&std::isfinite(options.pushMass)&&options.sideStep>=0&&std::isfinite(options.sideStep)&&
         options.retry>=0&&std::isfinite(options.retry),"Invalid rise options");
    impl->checkTarget(standing);
    auto r=std::make_unique<Impl::Request>();
    r->options=options;
    for(size_t i=0;i<r->target.size();++i)r->target[i]={standing[i].position,glm::normalize(standing[i].rotation)};
    impl->interrupted=true; // A fresh target is no longer the animation we released from.
    impl->request=std::move(r);
}
RiseStatus Ragdoll::riseStatus() const {return impl->request?impl->request->status:RiseStatus{};}
std::span<const RiseEvent> Ragdoll::riseEvents() const {
    if(!impl->request)return {};
    return impl->request->events;
}
void Ragdoll::cancelRise(){
    if(impl->request&&impl->request->status.phase!=RisePhase::Standing)impl->release(0,{});
    impl->request.reset();
}
void Ragdoll::rest(){impl->rest();}
bool Ragdoll::released() const {return impl->loose;}
bool Ragdoll::idle() const {return !impl->loose&&impl->shown<=0;}
bool Ragdoll::resting() const {return impl->loose&&impl->asleep;}
float Ragdoll::still() const {return resting()?impl->slept:0;}
void Ragdoll::pose(std::span<const Pose> animation,std::span<Pose> out) const {impl->pose(animation,out);}
int Ragdoll::limb(Id id) const {
    for(size_t i=0;i<impl->parts.size();++i)if(impl->parts[i].id==id)return int(i);
    return -1;
}
glm::vec3 Ragdoll::centre() const {return on(impl->world.pose(impl->parts[0].id),impl->about.centres[0]);}

// Three of the four numbers of a rotation in 10 bits each, and which one is left out.
Lying pack(const Anatomy& a,std::span<const Pose> poses,glm::vec3 origin){
    const auto limbs=a.limbs();
    need(poses.size()>=limbs.size(),"Too few poses");
    Lying out;
    const auto at=glm::clamp(glm::round((on(poses[0],limbs[0].at)-origin)*1000.f),-32767.f,32767.f);
    for(int i=0;i<3;++i)out.at[size_t(i)]=int16_t(at[i]);
    for(size_t i=0;i<limbs.size();++i){
        const auto q=glm::normalize(poses[i].rotation);
        const std::array<float,4> v{q.x,q.y,q.z,q.w};
        size_t most=0;
        for(size_t k=1;k<4;++k)if(std::abs(v[k])>std::abs(v[most]))most=k;
        uint32_t word=uint32_t(most);
        for(size_t k=0;k<4;++k)if(k!=most)
            word=word<<10|uint32_t(std::clamp(std::lround((v[k]*(v[most]<0?-1.f:1.f)*1.41421356f+1)*511.5f),0l,1023l));
        out.turns.push_back(word);
    }
    return out;
}
void unpack(const Anatomy& a,const Lying& lying,glm::vec3 origin,std::span<Pose> out){
    const auto limbs=a.limbs();
    need(out.size()>=limbs.size()&&lying.turns.size()==limbs.size(),"A pose of another figure");
    for(size_t i=0;i<limbs.size();++i){
        auto word=lying.turns[i];
        const size_t most=word>>30;
        std::array<float,4> v{};
        float rest=1;
        for(size_t k=4;k-->0;)if(k!=most){
            v[k]=(float(word&1023)/511.5f-1)*.70710678f;
            rest-=v[k]*v[k];word>>=10;
        }
        v[most]=std::sqrt(std::max(0.f,rest));
        const auto q=glm::normalize(glm::quat(v[3],v[0],v[1],v[2]));
        const auto joint=i?on(out[size_t(limbs[i].parent)],limbs[i].at):origin+glm::vec3(lying.at[0],lying.at[1],lying.at[2])*.001f;
        out[i]={joint-q*limbs[i].at,q};
    }
}
}
