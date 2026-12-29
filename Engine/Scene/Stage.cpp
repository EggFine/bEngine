#include "Scene/Stage.hpp"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace be::scene {
using namespace glm;
std::optional<float> Ray::box(mat4 world, vec3 half) const {
    if (std::abs(determinant(mat3(world))) < 1.e-12f || any(lessThan(half, vec3(0)))) return {};
    const auto model = inverse(world);
    const auto a = vec3(model * vec4(origin, 1)), d = vec3(model * vec4(direction, 0));
    float first = 0, last = std::numeric_limits<float>::max();
    for (int i = 0; i < 3; ++i) {
        if (std::abs(d[i]) < 1.e-7f) {
            if (std::abs(a[i]) > half[i]) return {};
            continue;
        }
        float x = (-half[i] - a[i]) / d[i], y = (half[i] - a[i]) / d[i];
        first = std::max(first, std::min(x, y));
        last = std::min(last, std::max(x, y));
        if (first > last) return {};
    }
    return first;
}
std::optional<vec3> Ray::plane(float y) const {
    if (std::abs(direction.y) < 1.e-7f) return {};
    const float t = (y - origin.y) / direction.y;
    if (t < 0) return {};
    return origin + direction * t;
}
vec3 View::project(vec3 point) const {
    const auto clip = vp * vec4(point, 1);
    return {viewport.x + (.5f + .5f * clip.x / clip.w) * viewport.z,
            viewport.y + (.5f - .5f * clip.y / clip.w) * viewport.w, clip.z / clip.w};
}
Ray View::ray(vec2 screen) const {
    const auto xy = (screen - vec2(viewport)) / vec2(viewport.z, viewport.w) * vec2(2, -2) + vec2(-1, 1);
    const auto m = inverse(vp);
    const auto a = m * vec4(xy, 0, 1), b = m * vec4(xy, 1, 1);
    return {vec3(a) / a.w, normalize(vec3(b) / b.w - vec3(a) / a.w)};
}
void Orbit::update(float dt, float response) {
    const float u = 1 - std::exp(-std::max(dt, 0.f) * std::max(response, 0.f));
    current.target = mix(current.target, goal.target, u);
    current.yaw = std::remainder(current.yaw + std::remainder(goal.yaw - current.yaw, two_pi<float>()) * u,
                                 two_pi<float>());
    current.elevation = mix(current.elevation, std::clamp(goal.elevation, .08f, 1.557f), u);
    current.halfHeight = mix(current.halfHeight, std::max(goal.halfHeight, .01f), u);
}
void Orbit::pan(vec2 delta, float h) {
    if (h <= 0) return;
    const float c = std::cos(current.yaw), s = std::sin(current.yaw);
    goal.target -=
        (vec3(c, 0, -s) * delta.x + vec3(s, 0, c) * delta.y / std::max(.05f, std::sin(current.elevation))) *
        (2 * current.halfHeight / h);
}
View Orbit::view(vec4 rect, float distance) const {
    if (rect.z <= 0 || rect.w <= 0 || current.halfHeight <= 0 || distance <= .1f)
        throw std::invalid_argument("Invalid camera viewport");
    const float y = current.yaw, p = std::clamp(current.elevation, .08f, 1.557f), r = std::cos(p);
    const vec3 eye = current.target + distance * vec3(std::sin(y) * r, std::sin(p), std::cos(y) * r);
    const float h = current.halfHeight, w = h * rect.z / rect.w;
    return {rect, eye, current.target,
            orthoRH_ZO(-w, w, -h, h, .05f, 2 * distance) * lookAtRH(eye, current.target, vec3(0, 1, 0))};
}
Pose along(std::span<const vec3> points, float distance, bool loop) {
    if (points.size() < 2) throw std::invalid_argument("A path needs two points");
    const size_t edges = points.size() - (loop ? 0 : 1);
    const auto edge = [&](size_t i) { return points[(i + 1) % points.size()] - points[i]; };
    float total = 0;
    for (size_t i = 0; i < edges; ++i) total += length(edge(i));
    if (!(total > 0)) return {points[0], vec3(0, 0, 1)};
    distance = loop ? std::fmod(distance, total) : std::clamp(distance, 0.f, total);
    if (distance < 0) distance += total;
    Pose result{};
    for (size_t i = 0; i < edges; ++i) {
        const auto d = edge(i);
        const float n = length(d);
        if (n <= 0) continue;
        result = {points[i] + d, d / n};
        if (distance < n) return {points[i] + distance * result.direction, result.direction};
        distance -= n;
    }
    return result;
}
std::optional<vec3> Particle::at(float time) const {
    const float s = time - born;
    if (s < 0 || s >= life) return {};
    return origin + velocity * s + acceleration * (.5f * s * s);
}
mat4 groundShadow(mat4 world, vec3 light, float y) {
    const float h = std::max(.1f, light.y);
    mat4 project(1);
    project[1] = vec4(-light.x / h, .0001f, -light.z / h, 0);
    project[3] = vec4(light.x * y / h, y + .002f, light.z * y / h, 1);
    return project * world;
}
size_t Stage::lookup(Node id) const {
    auto it = std::ranges::lower_bound(entries_, id, {}, &Entry::id);
    if (it == entries_.end() || it->id != id) throw std::out_of_range("Invalid scene node");
    return size_t(it - entries_.begin());
}
Node Stage::add(const Mesh* mesh, mat4 local, Node parent, vec3 tint, Surface3D surface, uint32_t layers) {
    if (!next_) throw std::overflow_error("Scene node IDs exhausted");
    const auto matrix = world(parent) * local;
    if (parent != root) layers &= entries_[lookup(parent)].layers;
    entries_.push_back({next_, parent, {mesh, local, tint, surface}, matrix, layers});
    return next_++;
}
mat4 Stage::world(Node id) const {
    return id == root ? mat4(1) : entries_[lookup(id)].global;
}
void Stage::move(Node id, mat4 local) {
    const auto start = lookup(id);
    entries_[start].local.transform = local;
    for (size_t i = start; i < entries_.size(); ++i) {
        auto& e = entries_[i];
        e.global = world(e.parent) * e.local.transform;
    }
}
void Stage::remove(Node id) {
    if (id == root) {
        clear();
        return;
    }
    std::unordered_set<Node> erased{id};
    for (const auto& e : entries_)
        if (erased.contains(e.parent)) erased.insert(e.id);
    std::erase_if(entries_, [&](const auto& e) { return erased.contains(e.id); });
}
void Stage::clear() {
    entries_.clear();
    draws_.clear();
}
std::span<const Model3D> Stage::models(bool group, uint32_t visible) {
    draws_.clear();
    for (const auto& e : entries_)
        if (e.local.mesh && (e.layers & visible))
            draws_.push_back({e.local.mesh, e.global, e.local.tint, e.local.surface});
    if (group)
        std::stable_sort(draws_.begin(), draws_.end(),
                         [](auto& a, auto& b) { return std::less<const Mesh*>{}(a.mesh, b.mesh); });
    return draws_;
}
} // namespace be::scene
