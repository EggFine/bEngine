#include "Modules/Character/Motor.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace be::character {
namespace {
using namespace JPH;
Vec3 j(glm::vec3 v){return {v.x,v.y,v.z};}
Quat j(glm::quat q){return {q.x,q.y,q.z,q.w};}
glm::vec3 g(Vec3Arg v){return {v.GetX(),v.GetY(),v.GetZ()};}
glm::quat g(QuatArg q){return {q.GetW(),q.GetX(),q.GetY(),q.GetZ()};}
struct Runtime {
    Runtime(){
        RegisterDefaultAllocator();
        Factory::sInstance=new Factory;
        RegisterTypes();
    }
    ~Runtime(){UnregisterTypes();delete Factory::sInstance;Factory::sInstance=nullptr;}
};
constexpr ObjectLayer structure=0,movable=1;
struct Layers final : BroadPhaseLayerInterface,ObjectVsBroadPhaseLayerFilter,ObjectLayerPairFilter {
    uint GetNumBroadPhaseLayers() const override{return 2;}
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer l) const override{return BroadPhaseLayer(uint8(l));}
    bool ShouldCollide(ObjectLayer a,BroadPhaseLayer b) const override{return a==movable||b==BroadPhaseLayer(1);}
    bool ShouldCollide(ObjectLayer a,ObjectLayer b) const override{return a==movable||b==movable;}
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(BroadPhaseLayer l) const override{return l==BroadPhaseLayer(0)?"Structure":"Moving";}
#endif
};
constexpr float radius=.285f;
RefConst<Shape> capsule(float height){
    return new RotatedTranslatedShape(Vec3(0,height*.5f,0),Quat::sIdentity(),
                                        new CapsuleShape(height*.5f-radius,radius));
}
constexpr double tick=1./120.;
struct Piece {
    Box box;
    BodyID id;
    float damage{};
    bool loose{};
};
}
struct Motor::Impl {
    Layers layers;
    TempAllocatorImpl temp{12<<20};
    JobSystemSingleThreaded jobs{1024};
    PhysicsSystem scene;
    RefConst<Shape> high=capsule(1.78f),low=capsule(1.13f);
    float stature=1.f;
    Ref<CharacterVirtual> pawn;
    std::unordered_map<uint32_t,std::vector<Piece>> regions;
    Motion state;
    glm::vec2 horizontal{};
    double accumulator{};
    float jumpBuffer{},windup{},coyote{},climbSeconds{},climbHeading{};
    float footing{}; // Feet height at the last ground contact. Limits ledges reached mid-air.
    bool requestClimb{},pressed{}; // Pressed: a new jump press, checked for a ledge on the next tick only.
    bool clearBody(glm::vec3 from,glm::vec3 to) const {
        if(glm::distance(from,to)<.0001f)return true;
        const float half=.89f*stature;
        CapsuleShape shape(half-radius,radius-.022f);
        shape.SetEmbedded();
        RShapeCast cast(&shape,Vec3::sReplicate(1.f),
            RMat44::sTranslation(j(from)+Vec3(0,half+.017f,0)),j(to-from));
        ClosestHitCollisionCollector<CastShapeCollector> hit;
        scene.GetNarrowPhaseQuery().CastShape(cast,ShapeCastSettings{},RVec3::sZero(),hit);
        return !hit.HadHit();
    }
    Sweep sweep(glm::vec3 from,glm::vec3 to,float r) const {
        const auto delta=to-from;
        const float length=glm::length(delta);
        if(length<.0001f)return {1,to};
        SphereShape sphere(r);
        sphere.SetEmbedded();
        RShapeCast cast(&sphere,Vec3::sReplicate(1.f),RMat44::sTranslation(j(from)),j(delta));
        ClosestHitCollisionCollector<CastShapeCollector> hit;
        scene.GetNarrowPhaseQuery().CastShape(cast,ShapeCastSettings{},RVec3::sZero(),hit);
        if(!hit.HadHit())return {1,to};
        const auto n=-hit.mHit.mPenetrationAxis.NormalizedOr(Vec3(0,-1,0));
        return {std::max(0.f,hit.mHit.mFraction-.025f/length),g(hit.mHit.mContactPointOn2),g(n)};
    }
    // Starts a mantle onto a flat top facing the given heading. The top must lie
    // within one standing reach of `floor`. In the air the probe starts at the
    // feet, so a jump that falls short of a ledge still mounts it.
    bool mount(float heading,float floor,bool airborne){
        auto& p=state;
        const glm::vec3 up{0,1,0},forward{std::sin(heading),0,-std::cos(heading)};
        const float ceiling=floor+1.73f*stature;
        const float lowest=p.feet.y+(airborne?.08f:.365f);
        if(ceiling<lowest)return false;
        const glm::vec3 base=p.feet+up*(airborne?.06f:.342f);
        const auto wall=sweep(base,base+forward*(.88f*stature+.17f),.054f);
        if(wall.fraction>=1||std::abs(wall.normal.y)>.32f||glm::dot(forward,wall.normal)>-.63f)return false;
        auto inward=-wall.normal;inward.y=0;inward=glm::normalize(inward);
        const float bottom=p.feet.y+(airborne?.02f:.237f);
        auto support=[&](glm::vec3 at){
            at.y=ceiling+.12f;
            return sweep(at,{at.x,bottom,at.z},.045f);
        };
        const auto lip=support(wall.point+inward*.10f);
        if(lip.fraction>=1||lip.normal.y<.85f||lip.point.y>ceiling||lip.point.y<lowest)return false;
        const auto goal=support(wall.point+inward*(radius+.105f));
        if(goal.fraction>=1||goal.normal.y<.85f||std::abs(goal.point.y-lip.point.y)>.09f)return false;
        const auto lateral=glm::cross(inward,up);
        for(float k:{-.18f,.18f}){
            auto side=support(goal.point+lateral*k);
            if(side.fraction>=1||std::abs(side.point.y-goal.point.y)>.096f)return false;
        }
        const auto dest=goal.point+up*.008f;
        auto start=wall.point-inward*(radius+.045f);
        start.y=p.feet.y;
        const auto above=glm::vec3(start.x,dest.y+.022f,start.z);
        if(!clearBody(p.feet,start)||!clearBody(start,above)||!clearBody(above,dest+up*.022f)
           ||!clearBody(dest+up*.022f,dest))return false;
        p.climbBase=start;
        p.climbStart=p.feet;p.climbGoal=dest;
        p.ledge=lip.point-inward*.074f;
        p.climbing=true;p.climbProgress=0;p.grounded=false;p.speed=0;p.velocity={};p.landing=0;p.takeoff=0;
        climbHeading=std::atan2(inward.x,-inward.z);
        climbSeconds=.536f+.427f*(dest.y-p.feet.y)/stature;
        horizontal={};coyote=jumpBuffer=windup=0;pressed=false;
        pawn->SetLinearVelocity(Vec3::sZero());
        return true;
    }
    Impl(){scene.Init(16384,0,32768,16384,layers,layers,layers);}
    ~Impl(){
        pawn=nullptr;
        while(!regions.empty())remove(regions.begin()->first);
    }
    bool remove(uint32_t key){
        const auto it=regions.find(key);
        if(it==regions.end())return false;
        auto& api=scene.GetBodyInterface();
        for(auto& part:it->second){api.RemoveBody(part.id);api.DestroyBody(part.id);}
        regions.erase(it);
        return true;
    }
    void step(const Drive& drive){
        constexpr float dt=float(tick);
        auto& p=state;
        p.landing=std::max(0.f,p.landing-dt*3.95f);
        if(p.climbing){
            const float f=std::min(1.f,p.climbProgress+dt/climbSeconds);
            const auto crest=glm::vec3(p.climbBase.x,p.climbGoal.y+.022f,p.climbBase.z);
            auto next=glm::mix(p.climbStart,p.climbBase,glm::smoothstep(.0f,.145f,f));
            next=glm::mix(next,crest,glm::smoothstep(.145f,.637f,f));
            next=glm::mix(next,p.climbGoal+glm::vec3(0,.022f,0),glm::smoothstep(.637f,.944f,f));
            next.y-=.022f*glm::smoothstep(.944f,1.f,f);
            p.facing+=std::clamp(std::remainder(climbHeading-p.facing,6.2831853f),-dt*13.f,dt*13.f);
            if(!clearBody(p.feet,next)){
                p.climbing=false;p.climbProgress=0;p.velocity={};
            }else{
                p.velocity=(next-p.feet)/dt;p.feet=next;
                pawn->SetPosition(j(next));pawn->SetLinearVelocity(Vec3::sZero());
                p.climbProgress=f;
                if(f>=1){
                    p.climbing=false;p.velocity={};p.landing=.55f;
                    pawn->RefreshContacts(scene.GetDefaultBroadPhaseLayerFilter(movable),scene.GetDefaultLayerFilter(movable),{},{},temp);
                    p.grounded=pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
                    footing=p.feet.y;
                }
            }
            if(scene.GetNumActiveBodies(EBodyType::RigidBody))scene.Update(dt,1,&temp,&jobs);
            return;
        }
        const auto broad=scene.GetDefaultBroadPhaseLayerFilter(movable);
        const auto filter=scene.GetDefaultLayerFilter(movable);
        if(p.crouched!=drive.crouch && pawn->SetShape(drive.crouch?low:high,
           1.5f*scene.GetPhysicsSettings().mPenetrationSlop,broad,filter,{},{},temp))p.crouched=drive.crouch;
        p.blocked=p.crouched&&!drive.crouch;
        p.stance+=glm::clamp(float(p.crouched)-p.stance,-dt*4.8f,dt*6.2f);
        const float c=std::cos(drive.heading),s=std::sin(drive.heading);
        const auto input=stick(drive.movement,0);
        const glm::vec2 dir{input.x*c+input.y*s,input.x*s-input.y*c};
        const float speed=p.crouched?1.47f:(drive.sprint?5.22f:2.35f);
        const auto delta=dir*speed-horizontal;
        const float accel=!p.grounded?4.8f:(glm::dot(dir,horizontal)<=0?18.5f:12.6f);
        horizontal+=delta*std::min(1.f,accel*dt/std::max(.0001f,glm::length(delta)));
        if(drive.face)p.facing+=glm::clamp(std::remainder(drive.heading-p.facing,6.2831853f),-dt*14.f,dt*14.f);
        else if(glm::length(dir)>.05f){
            const float angle=std::atan2(dir.x,-dir.y);
            p.facing+=glm::clamp(std::remainder(angle-p.facing,6.2831853f),-dt*9.6f,dt*9.6f);
        }
        if(p.grounded)coyote=.083f;
        else coyote=std::max(0.f,coyote-dt);
        // Jump doubles as the climb button, checked once per press. Standing still,
        // it reaches ahead of the body, then toward the view within a quarter turn.
        // In the air a second press mounts a ledge within the standing reach.
        if(pressed){
            pressed=false;
            const bool moving=glm::length(dir)>.3f;
            const float travel=moving?std::atan2(dir.x,-dir.y):p.facing;
            const bool airborne=!p.grounded;
            const float floor=airborne?std::min(p.feet.y,footing):p.feet.y;
            if(windup==0 && !p.crouched && (!airborne||pawn->GetLinearVelocity().GetY()>-4.5f)){
                bool mounted=mount(travel,floor,airborne);
                if(!mounted&&!moving&&std::abs(std::remainder(drive.heading-p.facing,6.2831853f))<1.5708f)
                    mounted=mount(drive.heading,floor,airborne);
                if(mounted)return;
            }
        }
        if(jumpBuffer>0 && coyote>0 && windup==0 && !p.crouched){
            windup=.089f;jumpBuffer=0;
        }
        jumpBuffer=std::max(0.f,jumpBuffer-dt);
        float vy=p.grounded?0.f:std::max(-45.f,pawn->GetLinearVelocity().GetY());
        const bool wasGrounded=p.grounded;
        if(windup>0){
            windup=std::max(0.f,windup-dt);
            p.takeoff=1-windup/.089f;
            if(windup==0){
                if(!p.crouched)vy=4.06f*std::sqrt(stature);
                p.takeoff=0;coyote=0;
            }
        }
        pawn->SetLinearVelocity(Vec3(horizontal.x,vy+scene.GetGravity().GetY()*dt,horizontal.y));
        CharacterVirtual::ExtendedUpdateSettings stairs;
        stairs.mWalkStairsStepUp=Vec3(0,vy>0?0.f:.325f,0);
        stairs.mStickToFloorStepDown=Vec3(0,vy>0?0.f:-.345f,0);
        pawn->ExtendedUpdate(dt,scene.GetGravity(),stairs,broad,filter,{},{},temp);
        const auto next=g(pawn->GetPosition());
        p.velocity=(next-p.feet)/dt;
        p.feet=next;
        p.grounded=vy<=0&&pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
        if(p.grounded)footing=p.feet.y;
        if(!wasGrounded&&p.grounded&&vy<-.8f)p.landing=std::clamp(-vy/4.25f,.22f,1.f);
        const glm::vec2 actual{p.velocity.x,p.velocity.z};
        p.speed=glm::length(actual);
        p.distance+=p.speed*dt;
        // Keep desired speed separate from displacement projected onto a slope.
        if(p.grounded && glm::length(input)<.01f && p.speed<.01f)horizontal={};
        if(scene.GetNumActiveBodies(EBodyType::RigidBody)>0)
            scene.Update(dt,1,&temp,&jobs);
    }
};
Motor::Motor(){
    static Runtime runtime;
    impl=std::make_unique<Impl>();
    reset({});
}
Motor::~Motor()=default;
void Motor::load(uint32_t key,std::span<const Box> boxes){
    auto& x=*impl;
    if(x.regions.contains(key))throw std::logic_error("Duplicate physics region");
    for(auto& box:boxes)if(glm::any(glm::lessThanEqual(box.half,glm::vec3(.001f))))
        throw std::invalid_argument("Invalid collision box");
    auto& parts=x.regions[key];
    try {
        parts.reserve(boxes.size());
        auto& api=x.scene.GetBodyInterface();
        for(const auto& b:boxes){
            auto half=b.half;
            const float edge=std::min({.012f,half.x*.4f,half.y*.4f,half.z*.4f});
            BodyCreationSettings cfg(new BoxShape(j(half),edge),j(b.center),j(b.rotation),EMotionType::Static,structure);
            cfg.mAllowDynamicOrKinematic=b.toughness>0;
            if(cfg.mAllowDynamicOrKinematic){
                cfg.mOverrideMassProperties=EOverrideMassProperties::CalculateInertia;
                cfg.mMassPropertiesOverride.mMass=8.f*half.x*half.y*half.z*470.f;
            }
            cfg.mFriction=.72f;
            const auto id=api.CreateAndAddBody(cfg,EActivation::DontActivate);
            if(id.IsInvalid())throw std::runtime_error("Out of physics bodies");
            parts.push_back({b,id});
        }
    } catch(...){x.remove(key);throw;}
}
bool Motor::unload(uint32_t key){return impl->remove(key);}
void Motor::reset(glm::vec3 feet,float facing){
    auto& x=*impl;
    x.accumulator=0;x.state={};x.horizontal={};x.state.feet=feet;x.state.facing=facing;
    x.jumpBuffer=x.coyote=x.windup=0;x.requestClimb=x.pressed=false;x.footing=feet.y;
    CharacterVirtualSettings settings;
    settings.mShape=x.high;
    settings.mMaxSlopeAngle=glm::radians(44.f);
    settings.mSupportingVolume=Plane(Vec3::sAxisY(),-radius);
    settings.mEnhancedInternalEdgeRemoval=true;
    x.pawn=new CharacterVirtual(&settings,j(feet),Quat::sIdentity(),&x.scene);
    x.pawn->RefreshContacts(x.scene.GetDefaultBroadPhaseLayerFilter(movable),x.scene.GetDefaultLayerFilter(movable),{},{},x.temp);
    x.state.grounded=x.pawn->GetGroundState()==CharacterBase::EGroundState::OnGround;
}
bool Motor::setStature(float scale){
    if(!(scale>=.65f && scale<=1.4f))throw std::invalid_argument("Character stature outside supported range");
    auto& x=*impl;
    if(x.stature==scale)return true;
    auto high=capsule(1.78f*scale),low=capsule(1.13f*scale);
    const auto fit=[&](const Shape* shape){
        return x.pawn->SetShape(shape,1.5f*x.scene.GetPhysicsSettings().mPenetrationSlop,
            x.scene.GetDefaultBroadPhaseLayerFilter(movable),x.scene.GetDefaultLayerFilter(movable),{},{},x.temp);
    };
    if(!x.state.crouched&&fit(high)){
        x.state.blocked=false;
    }else{
        if(!fit(low))return false;
        x.state.blocked=!x.state.crouched||x.state.blocked;
        x.state.crouched=true;x.state.stance=1;
    }
    x.high=high;x.low=low;x.stature=scale;
    return true;
}
bool Motor::beginClimb(float heading){
    auto& x=*impl;auto& p=x.state;
    if(!p.grounded||p.crouched||p.climbing||x.windup>0)return false;
    return x.mount(heading,p.feet.y,false);
}
void Motor::update(double dt,const Drive& drive){
    auto& x=*impl;
    if(!x.state.climbing){
        if(drive.jump){x.jumpBuffer=.15f;x.pressed=true;}
        x.requestClimb|=drive.climb;
    }
    x.accumulator+=std::clamp(dt,0.,.1);
    while(x.accumulator+1e-10>=tick){
        if(x.requestClimb){x.requestClimb=false;beginClimb(drive.heading);}
        x.step(drive);x.accumulator-=tick;
    }
}
const Motion& Motor::state() const{return impl->state;}
Sweep Motor::sweep(glm::vec3 from,glm::vec3 to,float r) const {return impl->sweep(from,to,r);}
unsigned Motor::impact(uint32_t key,glm::vec3 point,glm::vec3 direction,float reach,float energy){
    if(reach<=0||energy<=0||glm::length(direction)<1e-5f)return 0;
    auto& api=impl->scene.GetBodyInterface();
    unsigned count=0;
    for(auto& part:impl->regions.at(key)){
        const auto& b=part.box;
        if(b.toughness<=0||part.loose)continue;
        const auto local=glm::inverse(b.rotation)*(point-b.center);
        const auto nearest=glm::clamp(local,-b.half,b.half);
        const float weight=1-glm::distance(local,nearest)/reach;
        if(weight<=0)continue;
        part.damage=std::min(1.f,part.damage+energy*weight*weight/b.toughness);
        if(part.damage<1)continue;
        part.loose=true;++count;
        api.SetObjectLayer(part.id,movable);
        api.SetMotionType(part.id,EMotionType::Dynamic,EActivation::Activate);
        // Off-centre impulses drive both translation and spin through the solver.
        api.AddImpulse(part.id,j(glm::normalize(direction)*std::min(26.f,energy*weight*.22f)),j(b.center+b.rotation*nearest));
    }
    return count;
}
Fragment Motor::fragment(uint32_t key,size_t index) const {
    const auto& p=impl->regions.at(key).at(index);
    const auto& api=impl->scene.GetBodyInterface();
    return {g(api.GetPosition(p.id)),g(api.GetRotation(p.id)),p.damage,p.loose};
}
}
