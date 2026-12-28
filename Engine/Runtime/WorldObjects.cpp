#include "Runtime/WorldObjects.hpp"
#include <bit>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace be::world {
namespace {
constexpr int32_t kind = 0x42454f31; // BEO1, reserved for runtime objects.
ledger::Key location(ChunkPos c, scene::PersistentId id) {
    return {{c, 0, 0}, kind, std::bit_cast<int32_t>(uint32_t(id)), std::bit_cast<int32_t>(uint32_t(id >> 32)), 0};
}
scene::PersistentId identity(const ledger::Key& key) {
    return (uint64_t(uint32_t(key.b)) << 32) | uint32_t(key.a);
}
} // namespace

std::string Objects::encode(const State& s) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    // Keep the original record for objects using the default collision policy.
    if (s.object.collision == physics::CollisionMode::Automatic) out << "1";
    else out << "2 " << int(s.object.collision);
    auto vector = [&](auto v) { out << ' ' << v.x << ' ' << v.y << ' ' << v.z; };
    vector(s.position);
    vector(s.rotation);
    out << ' ' << s.rotation.w;
    vector(s.scale);
    vector(s.velocity);
    vector(s.spin);
    vector(s.object.halfExtent);
    out << ' ' << s.asleep << ' ' << int(s.object.motion) << ' ' << s.object.mass << ' '
        << std::quoted(s.object.prefab) << ' ' << std::quoted(s.object.data);
    if (!out) throw std::runtime_error("Cannot serialize world object");
    return out.str();
}
Objects::State Objects::decode(const std::string& bytes) {
    State s;
    std::istringstream in(bytes);
    in.imbue(std::locale::classic());
    int version{}, motion{};
    in >> version;
    if (version == 2) {
        int mode{};
        in >> mode;
        if (!in || mode < 0 || mode > int(physics::CollisionMode::Continuous))
            throw std::runtime_error("Invalid world object collision mode");
        s.object.collision = physics::CollisionMode(mode);
    } else if (version != 1) throw std::runtime_error("Unsupported world object version");
    auto vector = [&](auto& v) { in >> v.x >> v.y >> v.z; };
    vector(s.position);
    vector(s.rotation);
    in >> s.rotation.w;
    vector(s.scale);
    vector(s.velocity);
    vector(s.spin);
    vector(s.object.halfExtent);
    in >> s.asleep >> motion >> s.object.mass >> std::quoted(s.object.prefab) >> std::quoted(s.object.data);
    if (!in || motion < 0 || motion > int(physics::Motion::Free) || in.peek() != EOF)
        throw std::runtime_error("Invalid world object record");
    s.object.motion = physics::Motion(motion);
    return s;
}

scene::Entity Objects::create(scene::PersistentId id, const State& s, glm::dvec3 origin) {
    if (!id || live_.contains(id)) throw std::invalid_argument("Missing or duplicate persistent id");
    if (s.object.collision > physics::CollisionMode::Continuous) throw std::invalid_argument("Invalid collision mode");
    const auto key = location(worldChunk(s.position), id);
    const auto e = scene.create(id, {glm::vec3(s.position - origin), s.rotation, s.scale});
    try {
        scene.emplace<WorldObject>(e, s.object);
        if (s.object.halfExtent != glm::vec3(0)) {
            if (!glm::all(glm::greaterThan(s.object.halfExtent, glm::vec3(0)))) throw std::invalid_argument("Invalid box dimensions");
            physics::Body b;
            b.shape = physics::Shape::box(s.object.halfExtent);
            b.mass = s.object.mass;
            b.motion = s.object.motion;
            b.collision = s.object.collision;
            b.tag = id;
            b.velocity = s.velocity;
            b.spin = s.spin;
            b.asleep = s.asleep;
            scene::bindBody(scene, e, physics_, b);
        }
        if (options_.instantiate) options_.instantiate(scene, e, s.object);
        if (auto* body = scene.get<scene::RigidBody>(e); body && s.object.halfExtent == glm::vec3(0)) {
            if (&body->world() != physics_.get()) throw std::invalid_argument("Wrong world for prefab");
            const auto current = physics_->get(body->id());
            if (current.collision != s.object.collision) physics_->setCollision(body->id(), s.object.collision);
            if (current.motion == physics::Motion::Free)
                physics_->setVelocity(body->id(), s.velocity, s.spin);
        }
        live_.emplace(id, Tracked{e, key});
    } catch (...) {
        if (scene.alive(e)) scene.destroy(e);
        throw;
    }
    return e;
}
scene::Entity Objects::spawn(scene::PersistentId id, glm::dvec3 p, WorldObject object, glm::dvec3 origin) {
    const auto key = location(worldChunk(p), id);
    if (ledger_ ? ledger_->find(key) != nullptr : memory_.contains(key)) throw std::invalid_argument("Persistent id already stored");
    return create(id, State{std::move(object), p}, origin);
}
void Objects::forget(const ledger::Key& key) {
    if (ledger_) ledger_->erase(key);
    else memory_.erase(key);
}
void Objects::erase(scene::Entity e) {
    const auto it = live_.find(scene.persistent(e));
    if (it == live_.end() || it->second.entity != e) throw std::invalid_argument("Unmanaged entity");
    forget(it->second.key);
    scene.destroy(e);
    live_.erase(it);
}
void Objects::activate(ChunkPos c, glm::dvec3 origin) {
    std::vector<std::pair<scene::PersistentId, State>> pending;
    const auto read = [&](const ledger::Key& key, const std::string& bytes) {
        const auto id = identity(key);
        if (live_.contains(id)) return;
        auto state = decode(bytes);
        if (worldChunk(state.position) != c) throw std::runtime_error("Wrong world object chunk");
        pending.emplace_back(id, std::move(state));
    };
    if (ledger_) {
        ledger_->each(c, kind, [&](const ledger::Key& key, const ledger::Record& r) { read(key, r.data); });
    } else {
        for (auto it = memory_.lower_bound({{c, 0, 0}, kind, INT32_MIN, INT32_MIN, 0});
             it != memory_.end() && it->first.at.chunk == c; ++it) read(it->first, it->second);
    }
    size_t created = 0;
    try {
        for (const auto& [id, state] : pending) {
            create(id, state, origin);
            ++created;
        }
    } catch (...) {
        while (created) {
            const auto id = pending[--created].first;
            scene.destroy(live_.at(id).entity);
            live_.erase(id);
        }
        throw;
    }
}

void Objects::sync(const Chunks& keep, glm::dvec3 origin, int64_t time, bool saving) {
    scene.locate(origin);
    for (auto it = live_.begin(); it != live_.end();) {
        auto& [id, tracked] = *it;
        const auto e = tracked.entity;
        if (!scene.alive(e)) {
            forget(tracked.key);
            it = live_.erase(it);
            continue;
        }
        const auto* object = scene.get<WorldObject>(e);
        if (!object || scene.parent(e)) throw std::logic_error("A streamed object must remain a managed root");
        const auto transform = scene.local(e);
        auto position = transform.position;
        auto rotation = transform.rotation;
        physics::Body body;
        if (const auto* link = scene.get<scene::RigidBody>(e)) {
            body = physics_->get(link->id());
            // Never write an interpolated render pose into a physics save.
            if (body.motion == physics::Motion::Free) {
                position = body.position;
                rotation = body.rotation;
            }
        }
        const auto absolute = origin + glm::dvec3(position);
        const auto c = worldChunk(absolute);
        const bool leaving = !keep.contains(c);
        if (saving || leaving || tracked.key.at.chunk != c) {
            const auto next = location(c, id);
            auto saved = *object;
            if (scene.get<scene::RigidBody>(e)) {
                saved.motion = body.motion;
                saved.collision = body.collision;
            }
            const auto bytes = encode({std::move(saved), absolute, rotation, transform.scale, body.velocity, body.spin, body.asleep});
            if (ledger_) ledger_->put(next, bytes, time);
            else memory_[next] = bytes;
            if (tracked.key != next) forget(tracked.key);
            tracked.key = next;
        }
        if (leaving && !saving) {
            scene.destroy(e);
            it = live_.erase(it);
        } else ++it;
    }
}
} // namespace be::world
