#include "Scene/EntityPhysics.hpp"

namespace be::scene {
RigidBody::RigidBody(std::shared_ptr<physics::World> world, const physics::Body& body) : world_(std::move(world)) {
    if (!world_) throw std::invalid_argument("Missing physics world");
    id_ = world_->add(body);
}
RigidBody::~RigidBody() {
    if (world_->contains(id_)) world_->remove(id_);
}
RigidBody& bindBody(Registry& scene, Entity e, std::shared_ptr<physics::World> world, physics::Body body) {
    if (scene.parent(e)) throw std::invalid_argument("A rigid body must be a root");
    const auto t = scene.local(e);
    body.position = t.position;
    body.rotation = t.rotation;
    return scene.emplace<RigidBody>(e, std::move(world), body);
}
void simulate(Registry& scene, physics::World& world, double dt) {
    scene.each<RigidBody>([&](Entity e, RigidBody& link) {
        if (&link.world() != &world) return;
        if (scene.parent(e)) throw std::logic_error("Attached rigid body");
        const auto body = world.get(link.id());
        const auto t = scene.local(e);
        if (body.motion == physics::Motion::Driven) world.drive(link.id(), {t.position, t.rotation});
        if (body.motion == physics::Motion::Fixed && (body.position != t.position || body.rotation != t.rotation))
            world.place(link.id(), {t.position, t.rotation});
    });
    world.update(dt);
    scene.each<RigidBody>([&](Entity e, RigidBody& link) {
        if (&link.world() != &world || world.get(link.id()).motion != physics::Motion::Free) return;
        auto t = scene.local(e);
        const auto pose = world.pose(link.id());
        t.position = pose.position;
        t.rotation = pose.rotation;
        scene.set(e, t);
    });
}
} // namespace be::scene
