#pragma once

#include <algorithm>
#include <cmath>

// The few vector operations motion needs, so that the module stays free of
// dependencies. Metres, seconds, Y up. A character at yaw zero faces +Z and
// its left is +X; yaw turns about +Y from +Z towards +X.
namespace be::motion {

inline constexpr float Pi = 3.14159265358979f;

struct Vec3 {
    float x = 0, y = 0, z = 0;
    friend Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
    friend Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
    friend Vec3 operator*(float s, Vec3 a) { return a * s; }
    Vec3& operator+=(Vec3 b) { return *this = *this + b; }
    Vec3& operator-=(Vec3 b) { return *this = *this - b; }
    Vec3& operator*=(float s) { return *this = *this * s; }
};
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
inline Vec3 normalize(Vec3 a, Vec3 fallback = {0, 1, 0}) {
    const float l = length(a);
    return l > 1e-8f ? a * (1 / l) : fallback;
}

// A rotation, w last. Products apply the right operand first.
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
    friend Quat operator*(Quat a, Quat b) {
        return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }
};
inline float dot(Quat a, Quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline Quat inverse(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat normalize(Quat q) {
    const float l = std::sqrt(dot(q, q));
    if (l < 1e-8f) return {};
    const float s = 1 / l;
    return {q.x * s, q.y * s, q.z * s, q.w * s};
}
inline Vec3 rotate(Quat q, Vec3 v) {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.f;
    return v + t * q.w + cross(u, t);
}
inline Quat axisAngle(Vec3 unitAxis, float radians) {
    const float s = std::sin(radians * .5f);
    return {unitAxis.x * s, unitAxis.y * s, unitAxis.z * s, std::cos(radians * .5f)};
}
inline Quat yawRotation(float radians) { return axisAngle({0, 1, 0}, radians); }
// The heading of a direction on the ground.
inline float yawOf(Vec3 direction) { return std::atan2(direction.x, direction.z); }
inline float wrapAngle(float radians) { return std::remainder(radians, 2 * Pi); }

// The shorter of the two representations relative to `near`.
inline Quat nearest(Quat q, Quat near) { return dot(q, near) < 0 ? Quat{-q.x, -q.y, -q.z, -q.w} : q; }
// Rotation vector: axis times angle, the shorter way round.
inline Vec3 toVector(Quat q) {
    q = nearest(q, {});
    const float s = length({q.x, q.y, q.z});
    if (s < 1e-6f) return Vec3{q.x, q.y, q.z} * 2.f;
    return Vec3{q.x, q.y, q.z} * (2 * std::atan2(s, q.w) / s);
}
inline Quat fromVector(Vec3 v) {
    const float angle = length(v);
    if (angle < 1e-6f) return normalize(Quat{v.x * .5f, v.y * .5f, v.z * .5f, 1});
    return axisAngle(v * (1 / angle), angle);
}
// Interpolates along the chord and renormalises: monotonic, and within a
// fraction of a degree of the arc for neighbouring frames.
inline Quat blend(Quat a, Quat b, float t) {
    b = nearest(b, a);
    return normalize(Quat{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
}
// The shortest rotation taking one direction onto another.
inline Quat between(Vec3 from, Vec3 to) {
    from = normalize(from);
    to = normalize(to);
    const float w = 1 + dot(from, to);
    if (w < 1e-5f) {
        const Vec3 side = std::abs(from.x) < .8f ? Vec3{1, 0, 0} : Vec3{0, 0, 1};
        return axisAngle(normalize(cross(from, side)), Pi);
    }
    const Vec3 c = cross(from, to);
    return normalize(Quat{c.x, c.y, c.z, w});
}
// The part of a rotation about a unit axis.
inline Quat twist(Quat q, Vec3 unitAxis) {
    const float along = dot(Vec3{q.x, q.y, q.z}, unitAxis);
    return normalize(Quat{unitAxis.x * along, unitAxis.y * along, unitAxis.z * along, q.w});
}
inline float smoothstep(float a, float b, float t) {
    t = std::clamp((t - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// Critically damped decay of an offset and its velocity towards zero. The
// offset halves about every `halfLife` seconds. Exact for any time step.
template <class T> void decay(T& offset, T& velocity, float halfLife, float dt) {
    const float y = 2 * .69314718f / std::max(halfLife, 1e-5f);
    const T j = velocity + offset * y;
    const float e = std::exp(-y * dt);
    offset = (offset + j * dt) * e;
    velocity = (velocity - j * (y * dt)) * e;
}
// A value that follows a goal like a critically damped spring.
template <class T> void follow(T& value, T& velocity, T goal, float halfLife, float dt) {
    T offset = value - goal;
    decay(offset, velocity, halfLife, dt);
    value = offset + goal;
}

} // namespace be::motion
