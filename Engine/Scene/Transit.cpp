#include "Scene/Transit.hpp"
#include <glm/ext/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace be::scene {
using namespace glm;
Curve::Curve(vec3 a, vec3 b, vec3 c, vec3 d) : points_{a, b, c, d} {
    vec3 prev = a;
    for (int i = 1; i <= segments; ++i) {
        const auto point = at(float(i) / segments);
        distances_[i] = distances_[i - 1] + glm::distance(point, prev);
        prev = point;
    }
    if (!std::isfinite(length())) throw std::invalid_argument("Non-finite curve");
}
vec3 Curve::at(float t) const {
    const auto& p = points_;
    const float u = 1 - t;
    return u * u * u * p[0] + 3 * u * u * t * p[1] + 3 * u * t * t * p[2] + t * t * t * p[3];
}
Pose Curve::sample(float d) const {
    if (length() < 1.e-6f) return {points_[0], {0, 0, 1}};
    d = std::clamp(d, 0.f, length());
    const auto it = std::lower_bound(distances_.begin() + 1, distances_.end(), d);
    const int i = std::clamp(int(it - distances_.begin()), 1, segments);
    const float t =
        d >= length()
            ? 1.f
            : (float(i - 1) + (d - distances_[i - 1]) / std::max(1.e-8f, distances_[i] - distances_[i - 1])) /
                  segments;
    const vec3 dir = at(std::min(1.f, t + .001f)) - at(std::max(0.f, t - .001f));
    return {at(t), dot(dir, dir) > 1.e-14f ? normalize(dir) : vec3(0, 0, 1)};
}
Pose Curve::progress(float unit) const {
    return sample(unit * length());
}
void Curve::ribbon(Mesh& mesh, vec3 color, float width, float dash, float gap, float phase) const {
    if (!(width > 0) || length() < 1.e-6f) return;
    const bool dashed = dash > 0 && gap > 0;
    const float period = dashed ? dash + gap : length();
    if (!(period > 0) || length() / period > 4096) throw std::length_error("Invalid dash interval");
    const float offset = dashed ? std::fmod(std::fmod(phase, period) + period, period) : 0;
    for (int k = dashed ? -1 : 0; k <= int(length() / period); ++k) {
        const float start = k * period + offset;
        const float a = std::max(0.f, start), b = std::min(length(), start + (dashed ? dash : length()));
        if (b <= a) continue;
        const int steps = std::max(1, int(std::ceil((b - a) * segments / length())));
        for (int j = 0; j <= steps; ++j) {
            auto p = sample(std::lerp(a, b, float(j) / steps));
            auto side = cross(p.direction, vec3(0, 1, 0));
            side = dot(side, side) < 1.e-8f ? vec3(1, 0, 0) : normalize(side);
            const auto v = uint32_t(mesh.vertices.size());
            for (float sign : {-1.f, 1.f})
                mesh.vertices.push_back({p.position + side * (sign * width * .5f), {0, 1, 0}, {color, 1}});
            if (j) mesh.indices.insert(mesh.indices.end(), {v - 2, v - 1, v, v, v - 1, v + 1});
        }
    }
}
mat4 JointPose::matrix() const {
    return glm::scale(translate(mat4(1), translation) * mat4_cast(rotation), scale);
}
JointPose blend(const JointPose& a, const JointPose& b, float u) {
    u = std::clamp(u, 0.f, 1.f);
    return {mix(a.translation, b.translation, u), normalize(slerp(a.rotation, b.rotation, u)),
            mix(a.scale, b.scale, u)};
}
size_t Rig::bone(int parent, JointPose rest) {
    if (parent < -1 || parent >= int(parents_.size())) throw std::invalid_argument("Expected parent-first order");
    parents_.push_back(parent);
    rest_.push_back(rest);
    const mat4 base = parent < 0 ? mat4(1) : world_[parent];
    world_.push_back(base * rest.matrix());
    return parents_.size() - 1;
}
void Rig::pose(std::span<const JointPose> local, float weight) {
    if (local.size() != rest_.size()) throw std::invalid_argument("Incomplete joint pose");
    for (size_t i = 0; i < local.size(); ++i) {
        const auto transform = blend(rest_[i], local[i], weight).matrix();
        world_[i] = parents_[i] < 0 ? transform : world_[parents_[i]] * transform;
    }
}
bool Labels::reserve(LabelArea a) {
    if (!(a.w > 0 && a.h > 0) || a.x < screen_.x || a.y < screen_.y || a.x + a.w > screen_.x + screen_.w ||
        a.y + a.h > screen_.y + screen_.h)
        return false;
    for (const auto& b : slots_)
        if (a.x < b.x + b.w && a.y < b.y + b.h && a.x + a.w > b.x && a.y + a.h > b.y) return false;
    slots_.push_back(a);
    return true;
}
std::optional<LabelArea> Labels::place(vec2 p, vec2 size, int rows) {
    for (int j = 0; j <= std::clamp(rows, 0, 32); ++j)
        for (int sign : {-1, 1}) {
            LabelArea r{p.x - size.x * .5f, p.y - size.y * .5f + sign * j * (size.y + 2), size.x, size.y};
            if (reserve(r)) return r;
        }
    return {};
}
} // namespace be::scene
