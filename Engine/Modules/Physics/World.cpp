#include "Modules/Physics/Scene.hpp"
#include "Modules/Physics/Telemetry.hpp"
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>

namespace be::physics {
namespace {
using JPH::BodyID;using JPH::EActivation;using JPH::EMotionType;
using Clock=std::chrono::steady_clock;
constexpr unsigned bit(JPH::ObjectLayer l){return 1u<<l;}
// What each layer touches.
constexpr unsigned touches[]{
    /*level */bit(layer::solid)|bit(layer::loose)|bit(layer::held)|bit(layer::limb),
    /*solid */bit(layer::target)|bit(layer::level)|bit(layer::solid)|bit(layer::leaf)|bit(layer::loose)|bit(layer::held)|bit(layer::limb),
    /*leaf  */bit(layer::solid)|bit(layer::leaf)|bit(layer::loose)|bit(layer::held)|bit(layer::limb),
    /*loose */bit(layer::level)|bit(layer::solid)|bit(layer::leaf)|bit(layer::loose)|bit(layer::held)|bit(layer::walker)|bit(layer::limb),
    /*held  */bit(layer::level)|bit(layer::solid)|bit(layer::leaf)|bit(layer::loose)|bit(layer::held)|bit(layer::limb),
    /*walker*/bit(layer::loose),
    /*anchor*/0,
    /*wade  */bit(layer::level)|bit(layer::solid)|bit(layer::leaf),
    /*limb  */bit(layer::level)|bit(layer::solid)|bit(layer::leaf)|bit(layer::loose)|bit(layer::held)|bit(layer::limb),
    /*target*/bit(layer::solid), // Opt-in knockdown while following an animation.
};
// Broad phase trees: the level, what stops characters, what does not, characters.
constexpr unsigned trees[]{0,1,1,2,2,3,3,1,2,2};
unsigned seenLayers(uint32_t seen){
    unsigned mask=0;
    if(seen&SeeLevel)mask|=bit(layer::level);
    if(seen&SeeSolid)mask|=bit(layer::solid);
    if(seen&SeeLeaf)mask|=bit(layer::leaf);
    if(seen&SeeLoose)mask|=bit(layer::loose)|bit(layer::held);
    if(seen&SeeWalkers)mask|=bit(layer::walker);
    if(seen&SeeLimbs)mask|=bit(layer::limb);
    return mask;
}
struct Sight final : JPH::ObjectLayerFilter,JPH::BroadPhaseLayerFilter {
    unsigned mask,branches=0;
    explicit Sight(uint32_t seen):mask(seenLayers(seen)){
        for(unsigned l=0;l<std::size(trees);++l)if(mask>>l&1)branches|=1u<<trees[l];
    }
    bool ShouldCollide(JPH::ObjectLayer l) const override{return mask>>l&1;}
    bool ShouldCollide(JPH::BroadPhaseLayer l) const override{return branches>>l.GetValue()&1;}
};
struct Apart final : JPH::GroupFilter {
    bool CanCollide(const JPH::CollisionGroup& a,const JPH::CollisionGroup& b) const override{return a.GetGroupID()!=b.GetGroupID();}
};
bool finite(glm::vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool finite(glm::quat q){return std::isfinite(q.x)&&std::isfinite(q.y)&&std::isfinite(q.z)&&std::isfinite(q.w)&&glm::dot(q,q)>1e-6f;}
void need(bool good,const char* what){if(!good)throw std::invalid_argument(what);}
JPH::EMotionQuality quality(CollisionMode mode,const JPH::Shape& shape){
    using enum JPH::EMotionQuality;
    const float radius=shape.GetInnerRadius();
    switch(mode){
        case CollisionMode::Automatic:return radius>0&&radius<.12f?LinearCast:Discrete;
        case CollisionMode::Discrete:return Discrete;
        case CollisionMode::Continuous:
            need(radius>0&&std::isfinite(radius),"Continuous collision needs a positive inner radius");
            return LinearCast;
    }
    throw std::invalid_argument("Invalid collision mode");
}
Pose checked(const Pose& p){
    need(finite(p.position)&&finite(p.rotation),"Invalid pose of a body");
    return {p.position,glm::normalize(p.rotation)};
}
JPH::RefConst<JPH::Shape> outline(float height){
    // Straight sides, so a can in the way is kicked ahead and not stepped on.
    return new JPH::RotatedTranslatedShape(JPH::Vec3(0,height*.5f+.01f,0),JPH::Quat::sIdentity(),
                                           new JPH::CylinderShape(height*.5f-.01f,.27f,.02f));
}
}
JPH::BroadPhaseLayer Layers::GetBroadPhaseLayer(JPH::ObjectLayer l) const {return JPH::BroadPhaseLayer(JPH::uint8(trees[l]));}
bool Layers::ShouldCollide(JPH::ObjectLayer a,JPH::BroadPhaseLayer b) const {
    for(unsigned l=0;l<std::size(touches);++l)if((touches[a]>>l&1)&&trees[l]==b.GetValue())return true;
    return false;
}
bool Layers::ShouldCollide(JPH::ObjectLayer a,JPH::ObjectLayer b) const {return touches[a]>>b&1;}

struct World::Impl final : Scene,JPH::ContactListener {
    // A body made by `add`, by the index of its solver body. Others, such as
    // level collision, have no entry with their own id.
    struct Slot {
        BodyID body;
        Body about;       // Pose, velocities and sleep are those of the solver.
        Pose from,now;    // Before and after the last step it took part in.
        uint64_t moved{}; // That step.
        uint64_t listed{};
        float mass{};
        unsigned joints{};
        Tenant* owner{};
        uint64_t lastImpact{};
        uint32_t factors{};
        bool held{},answered{};
        Pose goal;float force{};
    };
    struct Link {
        JPH::Ref<JPH::HingeConstraint> hinge;
        Hinge about;
        BodyID anchor;       // Holds the hinge where it hangs from the world.
        // The frame of the hinge in both bodies, from their centres of mass.
        // The angle is zero where both `zero` directions meet.
        struct Frame {JPH::Vec3 at=JPH::Vec3::sZero(),axis=JPH::Vec3::sAxisY(),zero=JPH::Vec3::sAxisX();} to,body;
        float zero{};        // The angle at which the solver's own is zero.
        bool swinging{},then{};
        float goal{},thenHold{},torque{};
        float rate{},fastest{},brake{}; // How its speed falls toward the goal: per second, rad/s, rad/s2.
        double left{};       // Seconds until a swing gives up.
    };
    struct Drive {BodyID body;Pose to;bool there{};};
    struct Blow {uint32_t a,b;Impact contact;};
    Options options;
    std::unique_ptr<JPH::JobSystemThreadPool> pool;
    JPH::JobSystemSingleThreaded alone{JPH::cMaxPhysicsJobs};
    JPH::Ref<Apart> apart=new Apart;
    std::vector<Slot> slots;
    std::vector<std::optional<Link>> links;
    std::vector<uint32_t> carried,placed; // Indices of slots.
    std::vector<Drive> drives;
    std::mutex listening;
    std::vector<Blow> blows;
    std::vector<Contact> contacts;
    std::vector<JPH::SubShapeIDPair> approaching,nextApproaching;
    std::vector<Joint> gave;
    std::vector<Id> moved;
    std::vector<Stop> stops;
    std::vector<uint32_t> touched,stirring; // Told of in this update, and moved in the last one.
    std::vector<BodyID> before;
    Stats stats;
    bool stepFull{};
    std::unique_ptr<detail::Telemetry> trace;
    double accumulator{};
    uint64_t count{1},updates{};
    unsigned bodies{};

    explicit Impl(const Options& o):options(o){
        need(o.step>0&&o.most>0&&o.bodies>0,"Invalid physics options");
        const int cores=int(std::max(1u,std::thread::hardware_concurrency()));
        options.threads=o.threads<0?std::min(cores/4,4):std::min(o.threads,cores);
        if(options.threads)pool=std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs,JPH::cMaxPhysicsBarriers,options.threads);
        // A compound can create many contacts with one other body. A small
        // body budget for debris must not also starve the contact solver.
        const auto capacity=std::max(256u,o.bodies);
        system.Init(o.bodies,0,capacity*2,capacity,layers,layers,layers);
        auto settings=system.GetPhysicsSettings();
        settings.mPenetrationSlop=.005f; // A can must not sink into the floor by a third of itself.
        system.SetPhysicsSettings(settings);
        system.SetGravity(j(o.gravity));
        system.SetContactListener(this);
    }
    ~Impl() override {
        for(auto& l:links)if(l)system.RemoveConstraint(l->hinge);
        links.clear();
        JPH::BodyIDVector all;
        system.GetBodies(all);
        auto& api=system.GetBodyInterface();
        for(auto id:all){if(api.IsAdded(id))api.RemoveBody(id);api.DestroyBody(id);}
    }
    Slot* find(BodyID id){
        if(id.IsInvalid()||id.GetIndex()>=slots.size())return nullptr;
        auto& s=slots[id.GetIndex()];
        return s.body==id?&s:nullptr;
    }
    const Slot* find(BodyID id) const {return const_cast<Impl*>(this)->find(id);}
    Slot& at(Id id){
        if(auto* s=find(Access::body(id)))return *s;
        throw std::out_of_range("No such body");
    }
    const Slot& at(Id id) const {return const_cast<Impl*>(this)->at(id);}
    Link& at(Joint id){
        if(size_t(id)<links.size()&&links[size_t(id)])return *links[size_t(id)];
        throw std::out_of_range("No such joint");
    }
    const Link& at(Joint id) const {return const_cast<Impl*>(this)->at(id);}
    static JPH::ObjectLayer layerOf(const Body& b,bool held){
        if(held)return layer::held;
        if(b.role==Role::Leaf)return layer::leaf;
        if(b.role==Role::Limb)return layer::limb;
        return b.motion==Motion::Fixed?layer::level:b.role==Role::Solid?layer::solid:layer::loose;
    }
    static EMotionType motionOf(Motion m){
        return m==Motion::Fixed?EMotionType::Static:m==Motion::Driven?EMotionType::Kinematic:EMotionType::Dynamic;
    }
    void relayer(Slot& s){system.GetBodyInterface().SetObjectLayer(s.body,layerOf(s.about,s.held));}

    Id add(const Body& b){
        need(bool(b.shape),"A body needs a shape");
        const auto pose=checked({b.position,b.rotation});
        need(finite(b.velocity)&&finite(b.spin),"Invalid velocity of a body");
        const float mass=b.mass>0?b.mass:b.shape.volume()*b.material.density*b.fill;
        need(mass>0&&std::isfinite(mass),"Invalid mass of a body");
        const auto* shape=Access::shape(b.shape);
        JPH::BodyCreationSettings cfg(shape,j(pose.position),j(pose.rotation),motionOf(b.motion),layerOf(b,false));
        cfg.mAllowDynamicOrKinematic=true;
        cfg.mOverrideMassProperties=JPH::EOverrideMassProperties::CalculateInertia;
        cfg.mMassPropertiesOverride.mMass=mass;
        cfg.mFriction=b.material.friction;
        cfg.mRestitution=b.material.bounce;
        cfg.mLinearDamping=b.drag;
        cfg.mAngularDamping=b.damping;
        cfg.mUserData=b.tag;
        cfg.mMotionQuality=quality(b.collision,*shape);
        if(b.group)cfg.mCollisionGroup=JPH::CollisionGroup(apart,b.group,0);
        if(b.motion!=Motion::Fixed){cfg.mLinearVelocity=j(b.velocity);cfg.mAngularVelocity=j(b.spin);}
        const bool rest=b.asleep||b.motion!=Motion::Free;
        const auto id=system.GetBodyInterface().CreateAndAddBody(cfg,rest?EActivation::DontActivate:EActivation::Activate);
        if(id.IsInvalid())throw std::runtime_error("Out of physics bodies");
        if(slots.size()<=id.GetIndex())slots.resize(size_t(id.GetIndex())+1);
        auto& s=slots[id.GetIndex()];
        s={};
        s.body=id;s.about=b;s.mass=mass;s.now=s.from=pose;
        placed.push_back(id.GetIndex());
        ++bodies;
        return Id(id.GetIndexAndSequenceNumber());
    }
    void push(Id id,glm::vec3 impulse,const glm::vec3* point){
        auto& s=at(id);
        if(s.about.motion!=Motion::Free)return;
        auto& api=system.GetBodyInterface();
        const auto* body=trace?system.GetBodyLockInterfaceNoLock().TryGetBody(s.body):nullptr;
        const float before=body?detail::kinetic(*body):0;
        s.factors|=ExternalImpulse;
        if(point)api.AddImpulse(s.body,j(impulse),j(*point));
        else api.AddImpulse(s.body,j(impulse));
        if(body)trace->impulse(id,point?*point:g(body->GetCenterOfMassPosition()),impulse,
                              double(detail::kinetic(*body))-before);
    }
    void remove(Id id){
        auto& s=at(id);
        if(s.joints)for(size_t i=0;i<links.size();++i)if(links[i]&&(links[i]->about.body==id||links[i]->about.to==id))part(Joint(i));
        std::erase(carried,s.body.GetIndex());
        auto& api=system.GetBodyInterface();
        api.RemoveBody(s.body);api.DestroyBody(s.body);
        s={};
        --bodies;
    }
    Body get(const Slot& s) const {
        auto b=s.about;
        b.position=s.now.position;b.rotation=s.now.rotation;
        const auto& api=system.GetBodyInterface();
        if(b.motion!=Motion::Fixed){
            JPH::Vec3 v,w;
            api.GetLinearAndAngularVelocity(s.body,v,w);
            b.velocity=g(v);b.spin=g(w);
        }
        b.asleep=!api.IsActive(s.body);
        return b;
    }
    Pose pose(const Slot& s) const {
        if(s.moved!=count)return s.now;
        const float t=float(accumulator/options.step);
        return {glm::mix(s.from.position,s.now.position,t),glm::slerp(s.from.rotation,s.now.rotation,t)};
    }
    void place(Slot& s,const Pose& p){
        s.now=s.from=checked(p);
        system.GetBodyInterface().SetPositionAndRotation(s.body,j(s.now.position),j(s.now.rotation),
            s.about.motion==Motion::Free?EActivation::Activate:EActivation::DontActivate);
        placed.push_back(s.body.GetIndex());
    }

    // Joints. The solver only knows limits around its own zero, so a lock at
    // some angle is a hinge whose zero lies there and that cannot turn at all.
    void build(Link& l,float zero,float low,float high){
        if(l.hinge)system.RemoveConstraint(l.hinge);
        JPH::HingeConstraintSettings cfg;
        cfg.mSpace=JPH::EConstraintSpace::LocalToBodyCOM;
        cfg.mPoint1=l.to.at;cfg.mHingeAxis1=l.to.axis;
        cfg.mNormalAxis1=(JPH::Quat::sRotation(l.to.axis,zero)*l.to.zero).Normalized();
        cfg.mPoint2=l.body.at;cfg.mHingeAxis2=l.body.axis;cfg.mNormalAxis2=l.body.zero;
        cfg.mLimitsMin=std::clamp(low-zero,-JPH::JPH_PI,0.f);cfg.mLimitsMax=std::clamp(high-zero,0.f,JPH::JPH_PI);
        cfg.mMaxFrictionTorque=l.about.friction;
        cfg.mMotorSettings.SetTorqueLimit(l.torque);
        const auto to=l.about.to==Id::None?l.anchor:Access::body(l.about.to);
        l.hinge=static_cast<JPH::HingeConstraint*>(system.GetBodyInterface().CreateConstraint(&cfg,to,Access::body(l.about.body)));
        l.zero=zero;
        system.AddConstraint(l.hinge);
    }
    float angle(const Link& l) const {return l.zero+l.hinge->GetCurrentAngle();}
    Joint join(const Hinge& h){
        need(finite(h.at)&&finite(h.axis)&&glm::length(h.axis)>1e-4f&&h.low<=0&&h.high>=0&&h.low>=-3.1416f&&h.high<=3.1416f
             &&h.friction>=0&&h.hold>=0&&std::isfinite(h.angle)&&h.to!=h.body,"Invalid hinge");
        ++at(h.body).joints;
        if(h.to!=Id::None)++at(h.to).joints;
        auto& api=system.GetBodyInterface();
        Link l;
        l.about=h;l.about.axis=glm::normalize(h.axis);
        if(h.to==Id::None){
            const JPH::BodyCreationSettings cfg(new JPH::EmptyShape,j(h.at),JPH::Quat::sIdentity(),EMotionType::Static,layer::anchor);
            l.anchor=api.CreateAndAddBody(cfg,EActivation::DontActivate);
            if(l.anchor.IsInvalid())throw std::runtime_error("Out of physics bodies");
        }
        const auto axis=j(l.about.axis),zero=axis.GetNormalizedPerpendicular();
        const auto frame=[&](BodyID id,float turned){
            const auto inverse=api.GetCenterOfMassTransform(id).InversedRotationTranslation();
            return Link::Frame{inverse*j(h.at),inverse.Multiply3x3(axis).Normalized(),
                               inverse.Multiply3x3(JPH::Quat::sRotation(axis,turned)*zero).Normalized()};
        };
        l.to=frame(h.to==Id::None?l.anchor:Access::body(h.to),0);
        l.body=frame(Access::body(h.body),h.angle);
        if(h.locked)build(l,h.angle,h.angle,h.angle);
        else build(l,0,h.low,h.high);
        for(size_t i=0;i<links.size();++i)if(!links[i]){links[i]=std::move(l);return Joint(i);}
        links.push_back(std::move(l));
        return Joint(links.size()-1);
    }
    void part(Joint id){
        auto& l=at(id);
        system.RemoveConstraint(l.hinge);
        rouse(l);
        for(auto end:{l.about.body,l.about.to})if(end!=Id::None)--at(end).joints;
        if(!l.anchor.IsInvalid()){
            auto& api=system.GetBodyInterface();
            api.RemoveBody(l.anchor);api.DestroyBody(l.anchor);
        }
        links[size_t(id)].reset();
    }
    Hinge hinge(const Link& l) const {
        auto h=l.about;
        const auto to=system.GetBodyInterface().GetCenterOfMassTransform(h.to==Id::None?l.anchor:Access::body(h.to));
        h.at=g(to*l.to.at);h.axis=g(to.Multiply3x3(l.to.axis));
        h.angle=angle(l);
        return h;
    }
    void rouse(const Link& l){
        for(auto end:{l.about.body,l.about.to})if(end!=Id::None)
            if(const auto& s=at(end);s.about.motion==Motion::Free)system.GetBodyInterface().ActivateBody(s.body);
    }
    void settle(Link& l){l.swinging=false;l.hinge->SetMotorState(JPH::EMotorState::Off);}
    float turning(const Link& l,glm::vec3 axis) const {
        const auto& api=system.GetBodyInterface();
        glm::vec3 spin=g(api.GetAngularVelocity(Access::body(l.about.body)));
        if(l.about.to!=Id::None)spin-=g(api.GetAngularVelocity(Access::body(l.about.to)));
        return glm::dot(spin,axis);
    }
    // Changes how fast a body turns on its hinge.
    void twist(const Link& l,const Hinge& now,float by){
        auto& api=system.GetBodyInterface();
        const auto body=Access::body(l.about.body);
        const auto spin=now.axis*by;
        api.AddLinearAndAngularVelocity(body,j(glm::cross(spin,g(api.GetCenterOfMassPosition(body))-now.at)),j(spin));
    }
    // The solver sees an end only once a body has turned past it, so a door
    // slammed hard would be drawn inside its frame. This stops it at the end.
    void halt(float h){
        for(size_t i=0;i<links.size();++i){
            if(!links[i]||links[i]->about.locked||links[i]->about.to!=Id::None)continue;
            auto& l=*links[i];
            if(!system.GetBodyInterface().IsActive(Access::body(l.about.body)))continue;
            const auto now=hinge(l);
            const float speed=turning(l,now.axis);
            const float room=(speed>0?now.high:now.low)-now.angle;
            if(std::abs(speed)*h<=std::abs(room)&&speed*room>=0)continue;
            if(speed*room<0&&std::abs(speed)<.05f)continue; // Already past it and being put right.
            if(std::abs(speed)>.8f)stops.push_back({Joint(i),std::abs(speed)});
            twist(l,now,(speed*room>0?room/h:0)-speed);
        }
    }
    void lock(Link& l,float at,float hold){
        settle(l);
        l.about.locked=true;l.about.hold=hold;
        build(l,at,at,at);
    }
    void unlock(Link& l){
        if(!l.about.locked)return;
        l.about.locked=false;
        build(l,0,l.about.low,l.about.high);
    }
    void tend(double h){
        const auto& api=system.GetBodyInterface();
        for(size_t i=0;i<links.size();++i){
            if(!links[i])continue;
            auto& l=*links[i];
            const auto body=Access::body(l.about.body);
            if(l.about.locked){
                if(l.about.hold>0&&api.IsActive(body)&&std::abs(l.hinge->GetTotalLambdaRotationLimits())>l.about.hold*float(h)){
                    unlock(l);gave.push_back(Joint(i));
                }
            }else if(l.swinging){
                l.left-=h;
                const auto now=hinge(l);
                const float spin=turning(l,now.axis);
                if(std::abs(now.angle-l.goal)<.015f&&std::abs(spin)<.12f){
                    twist(l,now,-spin);
                    if(l.then)lock(l,l.goal,l.thenHold);else settle(l);
                }else if(l.left<=0||!api.IsActive(body))settle(l); // Something stands in the way.
            }
        }
    }

    // How fast a swinging hinge should turn now: never faster than its torque
    // can stop before the goal.
    void swing(){
        for(auto& l:links)if(l&&l->swinging){
            const float off=l->goal-angle(*l),room=std::abs(off);
            l->hinge->SetTargetAngularVelocity(std::copysign(std::min({room*l->rate,l->fastest,std::sqrt(1.5f*l->brake*room)}),off));
        }
    }
    void swing(Link& l,float goal,float seconds,float torque,bool lock,float hold){
        l.about.locked=false;
        l.goal=std::clamp(goal,l.about.low,l.about.high);l.then=lock;l.thenHold=hold;l.torque=torque;
        const auto now=hinge(l);
        l.rate=6/seconds;l.fastest=1.6f*std::max(.2f,std::abs(l.goal-now.angle))/seconds;
        // Its inertia about the hinge.
        const auto id=Access::body(l.about.body);
        const auto& s=at(l.about.body);
        const auto& api=system.GetBodyInterface();
        const auto axis=j(now.axis);
        const float ease=s.about.motion==Motion::Free?axis.Dot(api.GetInverseInertia(id).Multiply3x3(axis)):0;
        const auto arm=glm::cross(now.axis,g(api.GetCenterOfMassPosition(id))-now.at);
        l.brake=torque/std::max(1e-4f,(ease>0?1/ease:0)+s.mass*glm::dot(arm,arm));
        build(l,0,l.about.low,l.about.high);
        l.hinge->SetMotorState(JPH::EMotorState::Velocity);
        l.swinging=true;l.left=3*seconds+2;
        rouse(l);
    }

    // Effective inverse mass including the moment arm of a point impulse.
    static float give(const JPH::Body& body,JPH::RVec3Arg point,JPH::Vec3Arg normal){
        if(!body.IsDynamic())return 0;
        const auto arm=JPH::Vec3(point-body.GetCenterOfMassPosition()).Cross(normal);
        return body.GetMotionProperties()->GetInverseMass()+arm.Dot(body.GetInverseInertia().Multiply3x3(arm));
    }
    // Record the constraints while they still exist: breaking a wall can
    // remove its hinges before the owner asks us to reconcile the impact.
    // Called under listening. The union is independent of callback order.
    void touch(Slot* s,const JPH::Body& other,bool friction){
        if(!s||s->about.motion!=Motion::Free)return;
        if(s->lastImpact!=count-1){
            s->lastImpact=count-1;s->factors=0;s->answered=false;
            if(s->joints)s->factors|=JointConstraint;
            if(s->held)s->factors|=HeldControl;
            if(s->about.role==Role::Limb)s->factors|=LimbControl;
        }else s->factors|=OtherContact;
        if(other.IsKinematic())s->factors|=DrivenControl;
        if(friction)s->factors|=ContactFriction;
    }

    // Near a coplanar hull/box contact the support faces can be clipped
    // against the far side of the box. The reported depth is still small,
    // but the position solver uses the distance between the two points.
    // Only reject an inverted convex pair when that distance also exceeds
    // both the reported depth and an upper bound on the translation needed
    // to separate their world bounds. Compound centres need not be inside.
    static bool inverted(const JPH::Body& a,const JPH::Body& b,const JPH::ContactManifold& m){
        if(m.mRelativeContactPointsOn1.empty()||m.mRelativeContactPointsOn2.empty())return false;
        const auto delta=m.mRelativeContactPointsOn1[0]-m.mRelativeContactPointsOn2[0];
        const float depth=delta.Dot(m.mWorldSpaceNormal);
        constexpr float margin=.025f; // Also allow for speculative contacts and face clipping.
        if(depth<=std::max(0.f,m.mPenetrationDepth)+margin)return false;
        if(a.GetShape()->GetType()!=JPH::EShapeType::Convex||b.GetShape()->GetType()!=JPH::EShapeType::Convex)return false;
        const auto centres=JPH::Vec3(b.GetCenterOfMassPosition()-a.GetCenterOfMassPosition());
        if(centres.Dot(m.mWorldSpaceNormal)>=0)return false;
        const auto& x=a.GetWorldSpaceBounds();
        const auto& y=b.GetWorldSpaceBounds();
        const float bound=JPH::Vec3::sMin(x.mMax-y.mMin,y.mMax-x.mMin).ReduceMin();
        return depth>bound+margin;
    }

    // Called from worker threads. Jolt can create a manifold up to 2 cm
    // before the shapes touch. Revisit only these speculative pairs until
    // they can close the gap in this step. A near miss simply expires.
    void contact(const JPH::Body& a,const JPH::Body& b,const JPH::ContactManifold& m,JPH::ContactSettings& settings,bool persisted){
        // Let a walker pass loose props pinched against a wall.
        if((a.GetObjectLayer()==layer::walker||b.GetObjectLayer()==layer::walker)&&m.mPenetrationDepth>.07f)settings.mIsSensor=true;
        if(settings.mIsSensor)return;
        if(inverted(a,b,m)){
            settings.mIsSensor=true;
            return;
        }
        const JPH::SubShapeIDPair pair(a.GetID(),m.mSubShapeID1,b.GetID(),m.mSubShapeID2);
        const bool quiet=persisted&&!std::binary_search(approaching.begin(),approaching.end(),pair);
        const bool track=trace||!tenants.empty();
        const auto note=[&](Slot* sa,Slot* sb){
            touch(sa,b,settings.mCombinedFriction>0);
            touch(sb,a,settings.mCombinedFriction>0);
        };
        if(quiet&&!track)return;
        const bool supported=m.mPenetrationDepth>=-system.GetPhysicsSettings().mPenetrationSlop;
        if(quiet&&supported&&!trace){
            // A rolling/sliding or resting contact can still change what
            // the solver does to a striker. It is not another new blow.
            const std::lock_guard lock(listening);
            note(find(a.GetID()),find(b.GetID()));
            return;
        }
        JPH::Vec3 point=JPH::Vec3::sZero();
        for(auto p:m.mRelativeContactPointsOn1)point+=p;
        const auto where=m.mBaseOffset+point/float(std::max<JPH::uint>(1,JPH::uint(m.mRelativeContactPointsOn1.size())));
        const auto n=m.mWorldSpaceNormal;
        const float va=a.GetPointVelocity(where).Dot(n),vb=-b.GetPointVelocity(where).Dot(n);
        const float speed=va+vb;
        if(!(quiet&&supported)&&m.mPenetrationDepth+std::max(0.f,speed)*float(options.step)<-1e-5f){
            if(quiet)return;
            const std::lock_guard lock(listening);
            nextApproaching.push_back(pair);
            return;
        }
        const bool report=!quiet&&speed>=options.faint;
        if(!report&&!trace){
            if(track){
                const std::lock_guard lock(listening);
                note(find(a.GetID()),find(b.GetID()));
            }
            return;
        }
        const float ease=give(a,where,n)+give(b,where,n);
        Blow blow{a.GetID().GetIndexAndSequenceNumber(),b.GetID().GetIndexAndSequenceNumber(),{}};
        auto& c=blow.contact;
        auto* sa=find(a.GetID());
        auto* sb=find(b.GetID());
        if(sa){c.a=Id(blow.a);c.kindA=sa->about.material.kind;}
        if(sb){c.b=Id(blow.b);c.kindB=sb->about.material.kind;}
        if(a.GetObjectLayer()==layer::solid)c.incoming=va;
        if(b.GetObjectLayer()==layer::solid)c.incoming=vb;
        if(sa&&sb){
            if(sa->owner&&a.IsStatic()&&b.IsDynamic())c.energy=detail::kinetic(b);
            if(sb->owner&&b.IsStatic()&&a.IsDynamic())c.energy=detail::kinetic(a);
        }
        if(a.GetObjectLayer()==layer::walker)c.kindA=Flesh;
        if(b.GetObjectLayer()==layer::walker)c.kindB=Flesh;
        c.tagA=a.GetUserData();c.tagB=b.GetUserData();
        c.point=g(where);c.normal=g(n);c.speed=speed;
        const float bounce=speed>system.GetPhysicsSettings().mMinVelocityForRestitution?settings.mCombinedRestitution:0;
        c.impulse=ease>0?(1+bounce)*std::max(speed,0.f)/ease:0;
        const std::lock_guard lock(listening);
        if(track)note(sa,sb);
        if(report)blows.push_back(blow);
        if(trace){
            auto& t=trace->pairs.emplace_back(blow.a,blow.b,StepContact{}).contact;
            static_cast<Contact&>(t)=c;
            t.beforeA=g(a.GetPointVelocity(where));t.beforeB=g(b.GetPointVelocity(where));
            t.reported=report;
        }
    }
    void OnContactAdded(const JPH::Body& a,const JPH::Body& b,const JPH::ContactManifold& m,JPH::ContactSettings& s) override {
        contact(a,b,m,s,false);
    }
    void OnContactPersisted(const JPH::Body& a,const JPH::Body& b,const JPH::ContactManifold& m,JPH::ContactSettings& s) override {
        contact(a,b,m,s,true);
    }

    // Stepping. `left` counts the steps of this update still to go, this one
    // included. What is sent somewhere spreads its way over them, or the first
    // step would kick twice as hard.
    void steer(float h,int left){
        auto& api=system.GetBodyInterface();
        swing();
        halt(h);
        for(auto* t:tenants)t->before(h,left);
        for(auto& w:walkers){
            if(w.body.IsInvalid())continue;
            if(w.feet==w.goal){
                if(w.moving){api.SetLinearVelocity(w.body,JPH::Vec3::sZero());w.moving=false;}
            }else if(glm::distance(w.feet,w.goal)>2.f){ // Sent somewhere else.
                api.SetPosition(w.body,j(w.goal),EActivation::DontActivate);
                api.SetLinearVelocity(w.body,JPH::Vec3::sZero());
                w.feet=w.goal;w.moving=false;
            }else{
                w.feet=left==1?w.goal:w.feet+(w.goal-w.feet)/float(left);
                api.MoveKinematic(w.body,j(w.feet),JPH::Quat::sIdentity(),h);
                w.moving=true;
            }
        }
        for(auto& d:drives)if(const auto* s=find(d.body);s&&s->about.motion==Motion::Driven){
            if(d.there)api.SetLinearAndAngularVelocity(d.body,JPH::Vec3::sZero(),JPH::Vec3::sZero());
            else api.MoveKinematic(d.body,j(d.to.position),j(d.to.rotation),h*float(left));
        }
        std::erase_if(drives,[](const Drive& d){return d.there;});
        for(auto i:carried){
            auto& s=slots[i];
            const auto turn=api.GetRotation(s.body);
            const auto centre=api.GetCenterOfMassPosition(s.body);
            const auto local=turn.Conjugated()*(centre-api.GetPosition(s.body));
            const auto limit=[](JPH::Vec3 v,float most){const float l=v.Length();return l>most?v*(most/l):v;};
            const auto wanted=limit((j(s.goal.position)+j(s.goal.rotation)*local-centre)*(.7f/h),9);
            const auto speed=api.GetLinearVelocity(s.body);
            auto off=j(s.goal.rotation)*turn.Conjugated();
            if(off.GetW()<0)off=-off;
            JPH::Vec3 axis;float by;
            off.GetAxisAngle(axis,by);
            const auto spin=api.GetAngularVelocity(s.body);
            api.SetLinearAndAngularVelocity(s.body,speed+limit(wanted-speed,s.force/s.mass*h),
                                            spin+(axis*std::min(by*.4f/h,10.f)-spin)*.6f);
        }
    }
    void follow(BodyID id){
        auto* s=find(id);
        if(!s||s->moved==count)return;
        s->moved=count;
        s->from=s->now;
        // The solver workers have finished. Read the pose and velocities
        // directly under the same single-threaded ownership as the damping.
        auto* b=system.GetBodyLockInterfaceNoLock().TryGetBody(id);
        s->now={g(b->GetPosition()),g(b->GetRotation())};
        // Nothing rolls for ever on a real floor.
        if(s->about.motion==Motion::Free&&s->about.role!=Role::Leaf&&!s->held){
            if(b->IsActive()&&b->GetLinearVelocity().LengthSq()<.16f){
                const float keep=1-2*float(options.step);
                b->SetLinearVelocity(b->GetLinearVelocity()*keep);
                b->SetAngularVelocity(b->GetAngularVelocity()*keep);
            }
        }
        if(s->listed!=updates){s->listed=updates;touched.push_back(id.GetIndex());}
    }
    void step(int left){
        const float h=float(options.step);
        stepFull=false;
        if(trace)trace->begin(count,*this,slots,bodies);
        steer(h,left);
        if(trace)trace->steered(*this,h);
        ++count;
        const auto awake=system.GetNumActiveBodies(JPH::EBodyType::RigidBody);
        if(!awake){
            approaching.clear();
            if(trace)trace->solved(*this,slots,links);
            for(auto* t:tenants)t->after(h,count-1);
            if(trace)trace->finish(*this,slots);
            return;
        }
        const size_t first=blows.size();
        const auto* active=system.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
        before.assign(active,active+awake);
        JPH::JobSystem* jobs=&alone;
        if(pool&&awake>=options.together)jobs=pool.get();
        if(system.Update(h,1,&temp,jobs)!=JPH::EPhysicsUpdateError::None){
            stepFull=stats.full=true;
            if(trace)trace->current->full=true;
        }
        if(trace)trace->solved(*this,slots,links);
        approaching.swap(nextApproaching);
        nextApproaching.clear();
        std::sort(approaching.begin(),approaching.end());
        for(auto id:before)follow(id);
        active=system.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody); // Some were hit while asleep.
        for(JPH::uint32 i=0,n=system.GetNumActiveBodies(JPH::EBodyType::RigidBody);i<n;++i)follow(active[i]);
        tend(options.step);
        if(!tenants.empty()){
            collect(first,true,stats.steps==1);
            for(auto* t:tenants){
                t->after(h,count-1);
                t->impacts.clear();
            }
        }
        if(trace)trace->finish(*this,slots);
    }
    void update(double seconds){
        ++updates;
        if(trace)trace->steps.clear();
        for(auto* t:tenants)t->begin();
        blows.clear();contacts.clear();gave.clear();stops.clear();touched.clear();
        accumulator+=std::max(0.,seconds);
        int steps=int(std::min(1e6,(accumulator+1e-9)/options.step));
        if(steps>options.most){steps=options.most;accumulator=options.step*steps;}
        stats.steps=unsigned(steps);stats.milliseconds=stats.worst=0;
        for(int left=steps;left>0;--left){
            const auto start=Clock::now();
            step(left);
            accumulator=std::max(0.,accumulator-options.step);
            const float took=std::chrono::duration<float,std::milli>(Clock::now()-start).count();
            stats.milliseconds+=took;stats.worst=std::max(stats.worst,took);
        }
        if(steps){
            for(auto& d:drives)d.there=true;
            // Whoever moved before is told of once more: it has come to rest now.
            const auto active=touched.size();
            for(auto i:stirring)if(slots[i].listed!=updates){slots[i].listed=updates;touched.push_back(i);}
            stirring.assign(touched.begin(),touched.begin()+active);
            moved.clear();
        }
        for(auto i:placed)if(!slots[i].body.IsInvalid()&&slots[i].listed!=updates){slots[i].listed=updates;touched.push_back(i);}
        placed.clear();
        for(auto i:touched)moved.push_back(Id(slots[i].body.GetIndexAndSequenceNumber()));
        std::erase_if(moved,[&](Id id){return !find(Access::body(id));});
        std::ranges::sort(moved);
        moved.erase(std::unique(moved.begin(),moved.end()),moved.end());
        if(steps>1||tenants.empty())collect(0,false,true);
        stats.bodies=bodies;stats.awake=0;
        const auto* active=system.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
        for(JPH::uint32 i=0,n=system.GetNumActiveBodies(JPH::EBodyType::RigidBody);i<n;++i)stats.awake+=find(active[i])!=nullptr;
    }
    // Threads report in any order. Keep the strongest hit per body pair
    // both within a fixed step and, for World::contacts(), across the frame.
    Tenant* recipient(Id id){
        auto* s=find(Access::body(id));
        return s?s->owner:nullptr;
    }
    void collect(size_t first,bool dispatch,bool publish){
        const auto key=[](const Blow& b){
            const auto& c=b.contact;
            return std::tuple(b.a,b.b,-c.impulse,-c.speed,c.point.x,c.point.y,c.point.z,c.normal.x,c.normal.y,c.normal.z);
        };
        std::ranges::sort(std::span(blows).subspan(first),[&](const Blow& x,const Blow& y){
            if(x.a!=y.a)return x.a<y.a;
            if(x.b!=y.b)return x.b<y.b;
            return key(x)<key(y);
        });
        for(size_t i=first;i<blows.size();++i){
            if(i!=first&&blows[i].a==blows[i-1].a&&blows[i].b==blows[i-1].b)continue;
            const auto& c=blows[i].contact;
            if(publish)contacts.push_back(c);
            if(dispatch){
                auto* a=recipient(c.a);
                auto* b=recipient(c.b);
                if(a)a->impacts.push_back(c);
                if(b&&a!=b)b->impacts.push_back(c);
            }
        }
    }

    // Areas.
    Parcel take(glm::vec3 low,glm::vec3 high){
        std::vector<uint32_t> first(slots.size()); // Of the bodies joined together.
        for(uint32_t i=0;i<first.size();++i)first[i]=i;
        const auto root=[&](uint32_t i){while(first[i]!=i)i=first[i]=first[first[i]];return i;};
        const auto index=[](Id id){return Access::body(id).GetIndex();};
        for(const auto& l:links)if(l&&l->about.to!=Id::None){
            const auto a=root(index(l->about.body)),b=root(index(l->about.to));
            first[std::max(a,b)]=std::min(a,b);
        }
        // Keep a connected assembly intact if any member has its own owner.
        std::vector<bool> retained(slots.size());
        for(uint32_t i=0;i<slots.size();++i)
            if(slots[i].owner||slots[i].about.role==Role::Limb)retained[root(i)]=true;
        Parcel out;
        std::vector<uint32_t> place(slots.size(),~0u);
        std::vector<Id> gone;
        for(uint32_t i=0;i<slots.size();++i){
            if(slots[i].body.IsInvalid()||retained[root(i)])continue;
            const auto p=slots[root(i)].now.position;
            if(glm::any(glm::lessThan(p,low))||glm::any(glm::greaterThanEqual(p,high)))continue;
            place[i]=uint32_t(out.bodies.size());
            out.bodies.push_back(get(slots[i]));
            gone.push_back(Id(slots[i].body.GetIndexAndSequenceNumber()));
        }
        for(const auto& l:links)if(l&&place[index(l->about.body)]!=~0u)
            out.links.push_back({place[index(l->about.body)],l->about.to==Id::None?~0u:place[index(l->about.to)],hinge(*l)});
        for(auto id:gone)remove(id);
        return out;
    }
    void shift(glm::vec3 by){
        need(finite(by),"Invalid shift");
        auto& api=system.GetBodyInterface();
        JPH::BodyIDVector all;
        system.GetBodies(all);
        for(auto id:all)api.SetPosition(id,api.GetPosition(id)+j(by),EActivation::DontActivate);
        system.OptimizeBroadPhase();
        for(auto& s:slots){
            s.from.position+=by;s.goal.position+=by;
            if(!s.body.IsInvalid())s.now.position=g(api.GetPosition(s.body));
        }
        for(auto& w:walkers){w.feet+=by;w.goal+=by;}
        for(auto& d:drives)d.to.position+=by;
        if(trace)for(auto& p:trace->pending)p.point+=by;
        for(auto* t:tenants)t->shift(by);
    }
    Hit cast(glm::vec3 from,glm::vec3 to,float radius,uint32_t seen,Id except) const {
        Hit out;
        const auto way=to-from;
        out.point=to;
        if(!finite(from)||!finite(to)||glm::length(way)<1e-5f)return out;
        const Sight sight(seen);
        const JPH::IgnoreSingleBodyFilter skip(Access::body(except));
        const auto& query=system.GetNarrowPhaseQuery();
        BodyID body;
        // Level meshes are often single sheets, so both sides count.
        if(radius<=0){
            JPH::RayCastSettings settings;
            settings.mBackFaceModeTriangles=JPH::EBackFaceMode::CollideWithBackFaces;
            const JPH::RRayCast ray(j(from),j(way));
            JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> hit;
            query.CastRay(ray,settings,hit,sight,sight,skip);
            if(!hit.HadHit())return out;
            out.fraction=std::min(hit.mHit.mFraction,.999999f);
            body=hit.mHit.mBodyID;
            const auto point=ray.GetPointOnRay(hit.mHit.mFraction);
            out.point=g(point);
            const JPH::BodyLockRead lock(system.GetBodyLockInterface(),body);
            if(lock.Succeeded())out.normal=g(lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mHit.mSubShapeID2,point));
        }else{
            JPH::ShapeCastSettings settings;
            settings.mBackFaceModeTriangles=JPH::EBackFaceMode::CollideWithBackFaces;
            JPH::SphereShape ball(radius);
            ball.SetEmbedded();
            const JPH::RShapeCast cast(&ball,JPH::Vec3::sReplicate(1),JPH::RMat44::sTranslation(j(from)),j(way));
            JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> hit;
            query.CastShape(cast,settings,JPH::RVec3::sZero(),hit,sight,sight,skip);
            if(!hit.HadHit())return out;
            out.fraction=std::clamp(hit.mHit.mFraction,0.f,.999999f);
            body=hit.mHit.mBodyID2;
            out.point=g(hit.mHit.mContactPointOn2);
            out.normal=g(-hit.mHit.mPenetrationAxis.NormalizedOr(JPH::Vec3(0,-1,0)));
        }
        if(glm::dot(out.normal,way)>0)out.normal=-out.normal;
        out.tag=system.GetBodyInterface().GetUserData(body);
        if(const auto* s=find(body)){out.body=Id(body.GetIndexAndSequenceNumber());out.kind=s->about.material.kind;}
        return out;
    }
    std::vector<Id> around(glm::vec3 centre,float radius) const {
        JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> hits;
        const Sight sight(SeeSolid|SeeLoose|SeeLeaf);
        system.GetBroadPhaseQuery().CollideSphere(j(centre),radius,hits,sight,sight);
        std::vector<Id> out;
        for(auto id:hits.mHits)if(find(id))out.push_back(Id(id.GetIndexAndSequenceNumber()));
        std::ranges::sort(out);
        return out;
    }
};

// Characters.
int Scene::addWalker(float height,glm::vec3 feet,uint64_t tag){
    JPH::BodyCreationSettings cfg(outline(height),j(feet),JPH::Quat::sIdentity(),EMotionType::Kinematic,layer::walker);
    cfg.mFriction=.4f;cfg.mUserData=tag;
    Walker w;
    w.body=system.GetBodyInterface().CreateAndAddBody(cfg,EActivation::DontActivate);
    if(w.body.IsInvalid())throw std::runtime_error("Out of physics bodies");
    w.feet=w.goal=feet;w.height=height;
    for(size_t i=0;i<walkers.size();++i)if(walkers[i].body.IsInvalid()){walkers[i]=w;return int(i);}
    walkers.push_back(w);
    return int(walkers.size()-1);
}
void Scene::moveWalker(int id,glm::vec3 feet,float height){
    auto& w=walkers.at(size_t(id));
    w.goal=feet;
    if(std::abs(w.height-height)>.02f){
        w.height=height;
        system.GetBodyInterface().SetShape(w.body,outline(height),false,EActivation::DontActivate);
    }
}
void Scene::removeWalker(int id){
    auto& w=walkers.at(size_t(id));
    auto& api=system.GetBodyInterface();
    api.RemoveBody(w.body);api.DestroyBody(w.body);
    w={};
}
Scene& Access::scene(World& w){return *w.impl;}

World::World(const Options& o){startJolt();impl=std::make_unique<Impl>(o);}
World::~World()=default;
const Options& World::options() const {return impl->options;}
Id World::add(const Body& b){return impl->add(b);}
void World::remove(Id id){impl->remove(id);}
bool World::contains(Id id) const {return impl->find(Access::body(id))!=nullptr;}
Body World::get(Id id) const {return impl->get(impl->at(id));}
Pose World::pose(Id id) const {return impl->pose(impl->at(id));}
float World::mass(Id id) const {return impl->at(id).mass;}
bool World::awake(Id id) const {return impl->system.GetBodyInterface().IsActive(impl->at(id).body);}
void World::wake(Id id){if(auto& s=impl->at(id);s.about.motion==Motion::Free)impl->system.GetBodyInterface().ActivateBody(s.body);}
void World::place(Id id,const Pose& p){impl->place(impl->at(id),p);}
void World::drive(Id id,const Pose& p){
    auto& s=impl->at(id);
    if(s.about.motion!=Motion::Driven)throw std::logic_error("Only a driven body can be driven");
    std::erase_if(impl->drives,[&](const auto& d){return d.body==s.body;});
    impl->drives.push_back({s.body,checked(p)});
}
void World::setMotion(Id id,Motion m){
    auto& s=impl->at(id);
    if(s.about.motion==m)return;
    if(m!=Motion::Free)drop(id);
    auto& api=impl->system.GetBodyInterface();
    if(m==Motion::Fixed){
        api.SetLinearAndAngularVelocity(s.body,JPH::Vec3::sZero(),JPH::Vec3::sZero());
        api.DeactivateBody(s.body);
    }
    s.about.motion=m;
    api.SetMotionType(s.body,Impl::motionOf(m),m==Motion::Free?EActivation::Activate:EActivation::DontActivate);
    impl->relayer(s);
}
void World::setCollision(Id id,CollisionMode mode){
    auto& s=impl->at(id);
    const auto value=quality(mode,*Access::shape(s.about.shape));
    // All slots retain motion properties across changes of motion type.
    // Let the body manager update its active CCD count when already awake.
    impl->system.GetBodyInterface().SetMotionQuality(s.body,value);
    s.about.collision=mode;
}
void World::setRole(Id id,Role r){auto& s=impl->at(id);s.about.role=r;impl->relayer(s);}
void World::setVelocity(Id id,glm::vec3 v,glm::vec3 w){
    need(finite(v)&&finite(w),"Invalid velocity");
    if(auto& s=impl->at(id);s.about.motion==Motion::Free){
        auto& api=impl->system.GetBodyInterface();
        api.ActivateBody(s.body);
        api.SetLinearAndAngularVelocity(s.body,j(v),j(w));
    }
}
void Access::reserveForOwner(World& w,Id id,Tenant& owner){w.impl->at(id).owner=&owner;}
bool Access::restrained(const World& w,Id id){
    const auto& s=w.impl->at(id);
    return s.held||s.joints||s.about.motion!=Motion::Free;
}
void Access::fracture(World& w,const Fracture& f){
    if(auto* trace=w.impl->trace.get())trace->fracture(f);
}
// The solver hit a fixed wall. Replace that normal response with a contact
// against the newly freed mass. Tangential friction stays with the wall.
void Access::transfer(World& w,const Impact& c,Id striker,Id released){
    auto* s=w.impl->find(body(striker));
    if(!s||s->about.motion!=Motion::Free||!(c.impulse>0))return;
    const auto& locks=w.impl->system.GetBodyLockInterfaceNoLock();
    const auto& a=*locks.TryGetBody(s->body);
    const auto& b=*locks.TryGetBody(body(released));
    const auto point=j(c.point),n=j(c.a==striker?c.normal:-c.normal);
    const float ka=World::Impl::give(a,point,n),kb=World::Impl::give(b,point,n);
    if(ka<=0||kb<=0)return;
    const float u=a.GetPointVelocity(point).Dot(n),v=b.GetPointVelocity(point).Dot(n);
    float undo=0;
    uint32_t factors=s->factors;
    if(c.energy<0||s->answered||w.impl->stepFull||s->lastImpact!=w.impl->count-1)factors|=Unresolved;
    s->answered=true;
    if(!(factors&(OtherContact|JointConstraint|HeldControl|DrivenControl|LimbControl|ExternalImpulse|Unresolved))){
        // A partial stop or rebound may already have happened. Only replace
        // the speed actually lost. Cap the work u*J + ka*J*J/2 by the loss
        // of kinetic energy, even for a spinning, off-centre striker.
        const float loss=std::max(0.f,c.energy-detail::kinetic(a));
        const float restored=std::min(c.speed,std::sqrt(u*u+2*ka*loss));
        undo=std::clamp((restored-u)/ka,0.f,c.impulse);
    }
    // For simultaneous contacts and constrained strikers the solver's
    // impulse cannot be isolated. Only resolve any remaining approach.
    const float closing=std::max(0.f,u+ka*undo-v);
    const float rebound=std::clamp(-u,0.f,closing);
    const float impulse=(closing+rebound)/(ka+kb);
    auto& api=w.impl->system.GetBodyInterface();
    const auto oldVelocity=g(b.GetLinearVelocity());
    const float oldEnergy=w.impl->trace?detail::kinetic(b):0;
    if(undo!=impulse)api.AddImpulse(s->body,n*(undo-impulse),point);
    if(impulse>0)api.AddImpulse(body(released),n*impulse,point);
    if(auto* t=w.impl->trace.get()){
        StepCorrection response{striker,released,c.point,g(n),c.impulse,undo,impulse};
        response.factors=factors;
        t->correction(response,a,b,oldVelocity,oldEnergy);
    }
}
void World::push(Id id,glm::vec3 impulse){
    need(finite(impulse),"Invalid impulse");
    impl->push(id,impulse,nullptr);
}
void World::push(Id id,glm::vec3 impulse,glm::vec3 at){
    need(finite(impulse)&&finite(at),"Invalid impulse");
    impl->push(id,impulse,&at);
}
void World::hold(Id id,const Pose& p,float force){
    auto& s=impl->at(id);
    if(s.about.motion!=Motion::Free)throw std::logic_error("Only a free body can be held");
    need(force>0,"Invalid hold");
    s.goal=checked(p);s.force=force;
    auto& api=impl->system.GetBodyInterface();
    if(!s.held){
        s.held=true;
        impl->carried.push_back(s.body.GetIndex());
        std::ranges::sort(impl->carried);
        impl->relayer(s);
        api.SetGravityFactor(s.body,0);
    }
    api.ActivateBody(s.body);
}
void World::drop(Id id){
    auto& s=impl->at(id);
    if(!s.held)return;
    s.held=false;
    std::erase(impl->carried,s.body.GetIndex());
    impl->relayer(s);
    auto& api=impl->system.GetBodyInterface();
    api.SetGravityFactor(s.body,1);
    api.ActivateBody(s.body);
}
Joint World::join(const Hinge& h){return impl->join(h);}
void World::part(Joint id){impl->part(id);}
Hinge World::hinge(Joint id) const {return impl->hinge(impl->at(id));}
void World::lock(Joint id,float hold){auto& l=impl->at(id);impl->lock(l,impl->angle(l),hold);}
void World::unlock(Joint id){auto& l=impl->at(id);impl->unlock(l);impl->rouse(l);}
void World::swing(Joint id,float angle,float seconds,float torque,bool lock,float hold){
    need(seconds>0&&torque>0&&hold>=0&&std::isfinite(angle),"Invalid swing");
    impl->swing(impl->at(id),angle,seconds,torque,lock,hold);
}
Hit World::cast(glm::vec3 from,glm::vec3 to,float radius,uint32_t seen,Id except) const {return impl->cast(from,to,radius,seen,except);}
std::vector<Id> World::around(glm::vec3 centre,float radius) const {return impl->around(centre,radius);}
void World::update(double seconds){impl->update(seconds);}
float World::ahead() const {return float(impl->accumulator/impl->options.step);}
const Stats& World::stats() const {return impl->stats;}
void World::setTracing(bool on){
    if(on&&!impl->trace)impl->trace=std::make_unique<detail::Telemetry>();
    if(!on)impl->trace.reset();
}
std::span<const StepTrace> World::traces() const {
    if(!impl->trace)return {};
    return impl->trace->steps;
}
std::span<const Contact> World::contacts() const {return impl->contacts;}
std::span<const Joint> World::gave() const {return impl->gave;}
std::span<const Stop> World::stops() const {return impl->stops;}
std::span<const Id> World::moved() const {return impl->moved;}
Parcel World::take(glm::vec3 low,glm::vec3 high){return impl->take(low,high);}
World::Placed World::put(const Parcel& parcel,glm::vec3 offset){
    Placed out;
    for(auto b:parcel.bodies){b.position+=offset;out.bodies.push_back(impl->add(b));}
    for(const auto& l:parcel.links){
        auto h=l.hinge;
        h.body=out.bodies.at(l.body);h.to=l.to==~0u?Id::None:out.bodies.at(l.to);h.at+=offset;
        out.joints.push_back(impl->join(h));
    }
    return out;
}
void World::shift(glm::vec3 by){impl->shift(by);}
}
