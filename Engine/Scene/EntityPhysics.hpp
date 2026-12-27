#pragma once
#include "Scene/Entities.hpp"
#include "Modules/Physics/World.hpp"

namespace be::scene {

// The shape is the collider. The link owns its Jolt body until the component
// or entity is removed. Attach visual children to the body root.
class RigidBody {
public:
    RigidBody(std::shared_ptr<physics::World>, const physics::Body&);
    ~RigidBody();
    RigidBody(const RigidBody&) = delete;
    RigidBody& operator=(const RigidBody&) = delete;
    physics::Id id() const { return id_; }
    physics::World& world() const { return *world_; }
private:
    std::shared_ptr<physics::World> world_;
    physics::Id id_;
};
RigidBody& bindBody(Registry&, Entity, std::shared_ptr<physics::World>, physics::Body);
// Once per frame, after advancing character motors. Driven and fixed bodies
// follow their entities. Free bodies publish interpolated render poses.
void simulate(Registry&, physics::World&, double dt);
} // namespace be::scene
