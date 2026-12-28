#pragma once
// For engine modules that build on the solver itself: characters, ragdolls and
// later vehicles. Games include World.hpp, which needs no Jolt headers.
#include "Modules/Physics/World.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyID.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

namespace be::physics {
inline JPH::Vec3 j(glm::vec3 v){return {v.x,v.y,v.z};}
inline JPH::Quat j(glm::quat q){return {q.x,q.y,q.z,q.w};}
inline glm::vec3 g(JPH::Vec3Arg v){return {v.GetX(),v.GetY(),v.GetZ()};}
inline glm::quat g(JPH::QuatArg q){return {q.GetW(),q.GetX(),q.GetY(),q.GetZ()};}
// Before the first use of a Jolt type, from any thread.
void startJolt();

// Who touches whom. A walker is the outline by which a character moves loose
// things; what stops the character is asked of the world with `wade`.
namespace layer {
inline constexpr JPH::ObjectLayer level=0,solid=1,leaf=2,loose=3,held=4,walker=5,anchor=6,wade=7,limb=8,target=9;
}
struct Layers final : JPH::BroadPhaseLayerInterface,JPH::ObjectVsBroadPhaseLayerFilter,JPH::ObjectLayerPairFilter {
    JPH::uint GetNumBroadPhaseLayers() const override{return 4;}
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer) const override;
    bool ShouldCollide(JPH::ObjectLayer,JPH::BroadPhaseLayer) const override;
    bool ShouldCollide(JPH::ObjectLayer,JPH::ObjectLayer) const override;
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override{return "";}
#endif
};
// Only the solver's clients need these pre-solve quantities. Public contacts
// remain estimates against the shapes that existed at the start of the step.
struct Impact : Contact {
    float incoming{}; // Normal speed contributed by an incoming solid, for a limb.
    float energy=-1;  // Kinetic energy of an isolated striker against a partition.
};
// Something made of bodies that has a say in every step of the world.
struct Tenant {
    std::vector<Impact> impacts; // Only pairs touching a body owned by this tenant.
    virtual void before(float h,int left)=0; // `left` counts the steps of the update still to go, this one included.
    virtual void begin() {}
    virtual void after(float h,uint64_t step)=0;
    virtual void shift(glm::vec3 by)=0;      // The world has moved its origin.
protected:
    ~Tenant()=default;
};
struct Scene {
    Layers layers;
    JPH::TempAllocatorImplWithMallocFallback temp{12<<20};
    JPH::PhysicsSystem system;
    std::vector<Tenant*> tenants; // In the order they came.
    // The outline of a character. Its feet go where the character went.
    int addWalker(float height,glm::vec3 feet,uint64_t tag);
    void moveWalker(int,glm::vec3 feet,float height);
    void removeWalker(int);
protected:
    struct Walker {JPH::BodyID body;glm::vec3 feet{},goal{};float height{};bool moving{};};
    std::vector<Walker> walkers;
};
struct Fracture;
struct Access {
    static Scene& scene(World&);
    static void reserveForOwner(World&,Id,Tenant&); // Route impacts and exclude the body from World::take.
    static void transfer(World&,const Impact&,Id striker,Id released);
    static void fracture(World&,const Fracture&);
    static bool restrained(const World&,Id);
    static const JPH::Shape* shape(const Shape&);
    static JPH::BodyID body(Id id){return JPH::BodyID(uint32_t(id));}
};
}
