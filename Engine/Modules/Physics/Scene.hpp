#pragma once
// For engine modules that build on the solver itself: characters, and later
// ragdolls and vehicles. Games include World.hpp, which needs no Jolt headers.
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
inline constexpr JPH::ObjectLayer level=0,solid=1,leaf=2,loose=3,held=4,walker=5,anchor=6,wade=7;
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
struct Scene {
    Layers layers;
    JPH::TempAllocatorImplWithMallocFallback temp{12<<20};
    JPH::PhysicsSystem system;
    // The outline of a character. Its feet go where the character went.
    int addWalker(float height,glm::vec3 feet,uint64_t tag);
    void moveWalker(int,glm::vec3 feet,float height);
    void removeWalker(int);
protected:
    struct Walker {JPH::BodyID body;glm::vec3 feet{},goal{};float height{};bool moving{};};
    std::vector<Walker> walkers;
};
struct Access {
    static Scene& scene(World&);
    static const JPH::Shape* shape(const Shape&);
    static JPH::BodyID body(Id id){return JPH::BodyID(uint32_t(id));}
};
}
