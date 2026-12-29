#pragma once
#include "Modules/Physics/Scene.hpp"
#include "Modules/Physics/Fracture.hpp"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace be::physics::detail {
inline float kinetic(const JPH::Body& body){
    if(!body.IsDynamic())return 0;
    const auto& p=*body.GetMotionProperties();
    const auto w=(body.GetRotation()*p.GetInertiaRotation()).Conjugated()*body.GetAngularVelocity();
    const auto inv=p.GetInverseInertiaDiagonal();
    if(inv.ReduceMin()<=0||p.GetInverseMass()<=0)return -1;
    return .5f*(body.GetLinearVelocity().LengthSq()/p.GetInverseMass()+w.Dot(w/inv));
}

// Allocated only on request. The main thread samples state at the step
// boundaries. Jolt workers only append point velocities under the contact lock.
struct Telemetry {
    struct Pair {uint32_t a,b;StepContact contact;};
    std::vector<Pair> pairs;
    std::vector<StepTrace> steps;
    std::vector<StepImpulse> pending;
    std::vector<size_t> indices;
    StepTrace* current{};

    StepBody* find(Id id){
        if(id==Id::None)return nullptr;
        const auto i=Access::body(id).GetIndex();
        if(i>=indices.size()||indices[i]==0)return nullptr;
        auto& b=current->bodies[indices[i]-1];
        return b.id==id?&b:nullptr;
    }
    StepBody& add(const auto& s){
        auto& b=current->bodies.emplace_back();
        b.id=Id(s.body.GetIndexAndSequenceNumber());
        b.mass=s.mass;b.tag=s.about.tag;
        indices[s.body.GetIndex()]=current->bodies.size();
        if(s.joints)b.factors|=JointConstraint;
        if(s.held)b.factors|=HeldControl;
        if(s.about.motion==Motion::Driven)b.factors|=DrivenControl;
        if(s.about.role==Role::Limb)b.factors|=LimbControl;
        return b;
    }
    void begin(uint64_t step,const Scene& scene,const auto& slots,size_t live){
        pairs.clear();
        current=&steps.emplace_back();
        current->step=step;
        current->bodies.reserve(live);
        current->external.swap(pending);
        indices.assign(slots.size(),0);
        const auto& bodies=scene.system.GetBodyLockInterfaceNoLock();
        for(const auto& s:slots)if(!s.body.IsInvalid()){
            auto& b=add(s);
            const auto& a=*bodies.TryGetBody(s.body);
            b.velocityBefore=g(a.GetLinearVelocity());
            b.spinBefore=g(a.GetAngularVelocity());
            b.before=kinetic(a);
            if(b.before<0)b.factors|=Unresolved;
            else current->before+=b.before;
            if(a.IsDynamic())current->momentumBefore+=glm::dvec3(b.velocityBefore)*double(s.mass);
        }
        for(const auto& p:current->external)if(auto* b=find(p.body))b->factors|=ExternalImpulse;
    }
    void steered(const Scene& scene,float h){
        const auto& bodies=scene.system.GetBodyLockInterfaceNoLock();
        for(auto& b:current->bodies){
            const auto* a=bodies.TryGetBody(Access::body(b.id));
            if(!a||!a->IsDynamic())continue;
            b.steering=b.mass*(g(a->GetLinearVelocity())-b.velocityBefore);
            const auto& p=*a->GetMotionProperties();
            if(a->IsActive()){
                b.gravity=g(scene.system.GetGravity())*(h*b.mass*p.GetGravityFactor());
                if(b.gravity!=glm::vec3(0))b.factors|=GravityLoad;
                if((p.GetLinearDamping()>0&&a->GetLinearVelocity().LengthSq()>0)||
                   (p.GetAngularDamping()>0&&a->GetAngularVelocity().LengthSq()>0))b.factors|=DampingLoss;
                b.force=g(a->GetAccumulatedForce());
                b.torque=g(a->GetAccumulatedTorque());
                if(b.force!=glm::vec3(0)||b.torque!=glm::vec3(0))b.factors|=ExternalImpulse;
            }
        }
    }
    void solved(const Scene& scene,const auto& slots,const auto& links){
        // Read before locks are rebuilt by tend() or a fracture removes a hinge.
        for(size_t i=0;i<links.size();++i)if(links[i]){
            const auto& l=*links[i];
            auto& j=current->joints.emplace_back();
            j.joint=Joint(i);j.body=l.about.body;j.to=l.about.to;
            j.locked=l.about.locked;j.active=l.hinge->IsActive();
            if(!j.active)continue;
            j.impulse=g(l.hinge->GetTotalLambdaPosition());
            const auto rotation=l.hinge->GetTotalLambdaRotation();
            j.swing={rotation[0],rotation[1]};
            j.limit=l.hinge->GetTotalLambdaRotationLimits();
            j.motor=l.hinge->GetTotalLambdaMotor();
        }
        const auto& bodies=scene.system.GetBodyLockInterfaceNoLock();
        for(auto& b:current->bodies){
            const auto* a=bodies.TryGetBody(Access::body(b.id));
            if(!a)continue;
            b.velocitySolved=g(a->GetLinearVelocity());
            b.spinSolved=g(a->GetAngularVelocity());
            b.solved=kinetic(*a);
            if(b.solved<0)b.factors|=Unresolved;
            else current->solved+=b.solved;
            const auto& s=slots[a->GetID().GetIndex()];
            if(s.lastImpact==current->step)b.factors|=s.factors;
        }
        // The first reportable manifold for a pair wins, matching contacts().
        std::ranges::sort(pairs,{},[](const Pair& p){
            const auto& c=p.contact;
            return std::tuple(p.a,p.b,!c.reported,-c.impulse,-c.speed,c.point.x,c.point.y,c.point.z,
                              c.normal.x,c.normal.y,c.normal.z);
        });
        current->contacts.reserve(pairs.size());
        for(size_t i=0;i<pairs.size();++i){
            auto& c=pairs[i].contact;
            if(i&&pairs[i].a==pairs[i-1].a&&pairs[i].b==pairs[i-1].b)c.reported=false;
            if(auto* a=find(c.a))c.factors|=a->factors;
            if(auto* b=find(c.b))c.factors|=b->factors;
            if(const auto* a=bodies.TryGetBody(JPH::BodyID(pairs[i].a)))c.afterA=g(a->GetPointVelocity(j(c.point)));
            if(const auto* b=bodies.TryGetBody(JPH::BodyID(pairs[i].b)))c.afterB=g(b->GetPointVelocity(j(c.point)));
            current->contacts.push_back(c);
        }
    }
    void finish(const Scene& scene,const auto& slots){
        indices.resize(slots.size());
        const auto& bodies=scene.system.GetBodyLockInterfaceNoLock();
        for(auto& b:current->bodies)b.removed=true;
        for(const auto& s:slots)if(!s.body.IsInvalid()){
            auto* b=find(Id(s.body.GetIndexAndSequenceNumber()));
            if(!b){b=&add(s);b->created=true;}
            b->removed=false;
            const auto& a=*bodies.TryGetBody(s.body);
            b->velocityAfter=g(a.GetLinearVelocity());
            b->spinAfter=g(a.GetAngularVelocity());
            b->after=kinetic(a);
            if(b->after<0)b->factors|=Unresolved;
            else current->after+=b->after;
            if(a.IsDynamic()){
                current->momentumAfter+=glm::dvec3(b->velocityAfter)*double(s.mass);
                b->netImpulse=(b->velocityAfter-b->velocityBefore)*s.mass;
            }
        }
        for(const auto& p:current->external)if(auto* b=find(p.body))b->factors|=ExternalImpulse;
        current=nullptr;
    }
    void fracture(const Fracture& f){
        if(!current)return;
        current->fractures.push_back({f.wall.building,f.wall.floor,f.wall.source,f.source,f.broken,f.damaged,
                                     f.released,unsigned(f.detached.size()),f.pending,!f.error.empty()&&!f.deferred,f.deferred});
    }
    void impulse(Id id,glm::vec3 point,glm::vec3 value,double work){
        (current?current->external:pending).push_back({id,point,value,work,!current});
    }
    // Compare the incoming striker and the released mass immediately around
    // reconciliation. Later explicit gameplay impulses have separate records.
    void correction(StepCorrection c,const JPH::Body& striker,const JPH::Body& released,
                    glm::vec3 oldVelocity,float oldEnergy){
        if(!current)return;
        const auto* initial=find(c.striker);
        if(!initial){
            c.factors|=Unresolved;
            current->corrections.push_back(c);
            return;
        }
        c.factors|=initial->factors;
        c.before=initial->before+oldEnergy;
        c.after=double(kinetic(striker))+kinetic(released);
        const auto deltaA=glm::dvec3(g(striker.GetLinearVelocity()))-glm::dvec3(initial->velocityBefore);
        const auto deltaB=glm::dvec3(g(released.GetLinearVelocity()))-glm::dvec3(oldVelocity);
        c.momentumError=glm::length(deltaA*double(initial->mass)+deltaB/double(released.GetMotionProperties()->GetInverseMass()));
        c.isolated=!c.factors&&!current->full;
        c.exceeded=c.isolated&&(!std::isfinite(c.after)||!std::isfinite(c.momentumError)||
                                 c.after>c.before*1.001||c.momentumError>=.05);
        current->corrections.push_back(c);
    }
};
} // namespace be::physics::detail
