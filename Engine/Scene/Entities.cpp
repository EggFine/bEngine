#include "Scene/Entities.hpp"
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace be::scene {
namespace {
std::atomic<uint64_t> serial{};
int32_t coordinate(double metres) {
    const auto n = std::floor(metres / world::ChunkMetres);
    if (!(n >= INT32_MIN && n <= INT32_MAX)) throw std::out_of_range("Position outside world");
    return int32_t(n);
}
} // namespace
glm::mat4 Transform::matrix() const {
    return glm::scale(glm::translate(glm::mat4(1), position) * glm::mat4_cast(rotation), scale);
}
bool Registry::alive(Entity e) const {
    return e && e.slot < rows_.size() && rows_[e.slot].id == e;
}
const Registry::Row& Registry::row(Entity e) const {
    if (!alive(e)) throw std::out_of_range("Expired entity");
    return rows_[e.slot];
}
Entity Registry::find(PersistentId id) const {
    const auto it = keys_.find(id);
    return it == keys_.end() ? Entity{} : it->second;
}
Entity Registry::create(PersistentId key, Transform local, Entity parent) {
    if (key && find(key)) throw std::invalid_argument("Duplicate persistent id");
    if (parent) row(parent);
    if (free_.empty()) {
        if (rows_.size() == UINT32_MAX) throw std::length_error("Entity capacity");
        free_.push_back(uint32_t(rows_.size()));
        rows_.emplace_back();
    }
    const Entity e{free_.back(), ++serial};
    free_.pop_back();
    auto& entry = rows_[e.slot];
    entry.id = e;
    entry.key = key;
    entry.local = local;
    if (key) keys_.emplace(key, e);
    if (parent) attach(e, parent);
    reordered_ = dirty_ = true;
    return e;
}
void Registry::unlink(Entity e) {
    if (const Entity p = row(e).parent) std::erase(rows_[p.slot].children, e);
}
void Registry::attach(Entity e, Entity parent) {
    if (row(e).parent == parent) return;
    for (Entity p = parent; p; p = row(p).parent)
        if (p == e) throw std::invalid_argument("Entity attachment cycle");
    if (parent) rows_[parent.slot].children.push_back(e);
    unlink(e);
    rows_[e.slot].parent = parent;
    reordered_ = dirty_ = true;
}
void Registry::destroy(Entity e) {
    unlink(e);
    std::vector<Entity> branch{e};
    for (size_t i = 0; i < branch.size(); ++i) {
        const auto& children = row(branch[i]).children;
        branch.insert(branch.end(), children.begin(), children.end());
    }
    while (!branch.empty()) {
        const auto slot = branch.back().slot;
        auto& entry = rows_[slot];
        for (const auto& [type, storage] : components_) storage->erase(slot);
        if (entry.key) keys_.erase(entry.key);
        entry = {};
        free_.push_back(slot);
        branch.pop_back();
    }
    reordered_ = dirty_ = true;
}
void Registry::update() {
    if (!dirty_) return;
    if (reordered_) {
        if (order_.use_count() > 1) order_ = std::make_shared<std::vector<Entity>>();
        auto& order = *order_;
        order.clear();
        if (!order.capacity()) order.reserve(size());
        for (const auto& r : rows_) if (r.id && !r.parent) order.push_back(r.id);
        for (size_t i = 0; i < order.size(); ++i) {
            const auto& children = rows_[order[i].slot].children;
            order.insert(order.end(), children.begin(), children.end());
        }
        reordered_ = false;
    }
    for (const auto e : *order_) {
        auto& r = rows_[e.slot];
        r.global = r.local.matrix();
        if (r.parent) r.global = rows_[r.parent.slot].global * r.global;
    }
    dirty_ = false;
}
void Registry::set(Entity e, Transform t) {
    row(e);
    rows_[e.slot].local = t;
    dirty_ = true;
}
glm::mat4 Registry::worldMatrix(Entity e) {
    update();
    return row(e).global;
}
void Registry::shift(glm::vec3 by) {
    for (auto& r : rows_) if (r.id && !r.parent) r.local.position += by;
    dirty_ = true;
}
void Registry::locate(glm::dvec3 origin) {
    update();
    for (auto e : *order_) {
        auto& r = rows_[e.slot];
        const auto p = origin + glm::dvec3(r.global[3]);
        r.chunk = r.parent ? rows_[r.parent.slot].chunk : world::ChunkPos{coordinate(p.x), coordinate(-p.z)};
    }
}
std::vector<Entity> Registry::roots(world::ChunkPos chunk) const {
    std::vector<Entity> result;
    for (const auto& r : rows_) if (r.id && !r.parent && r.chunk == chunk) result.push_back(r.id);
    return result;
}
void Registry::animate(double dt) {
    each<Animator>([&](Entity e, Animator& a) {
        if (a.paused) return;
        a.time += a.speed * dt;
        if (a.sample) {
            auto t = local(e);
            a.sample(a.time, t);
            set(e, t);
        }
    });
}
void Registry::gather(DrawList& list) {
    list.models.clear();
    list.leases.clear();
    list.lights.clear();
    each<MeshRenderer>([&](Entity e, MeshRenderer& r) {
        if (!r.visible) return;
        if (auto mesh = r.mesh.snapshot()) {
            list.leases.push_back(mesh);
            list.models.push_back({mesh.get(), worldMatrix(e), r.tint});
        }
    });
    each<Light>([&](Entity e, Light& light) {
        list.lights.push_back({{glm::vec3(worldMatrix(e)[3]), light.radius}, {light.color, light.intensity}});
    });
}
} // namespace be::scene
