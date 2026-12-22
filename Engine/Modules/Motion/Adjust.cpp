#include "Modules/Motion/Adjust.hpp"

namespace be::motion {

Vec3 bend(Vec3 base, Vec3& end, float upper, float lower, Vec3 pole) {
    const Vec3 delta = end - base;
    const Vec3 along = normalize(delta, {0, -1, 0});
    const float distance = std::clamp(length(delta), std::abs(upper - lower) + .001f, upper + lower - .0001f);
    const float reach = (upper * upper - lower * lower + distance * distance) / (2 * distance);
    Vec3 side = pole - along * dot(pole, along);
    if (length(side) < .001f) side = cross(along, std::abs(along.x) < .8f ? Vec3{1, 0, 0} : Vec3{0, 0, 1});
    end = base + along * distance;
    return base + along * reach + normalize(side) * std::sqrt(std::max(0.f, upper * upper - reach * reach));
}

void FootLock::reset(Vec3 at) {
    *this = {};
    shown = point = before = at;
    started = true;
}

Vec3 FootLock::update(Vec3 recorded, bool stands, float dt, const FootLockSettings& settings) {
    recorded.y = 0;
    if (!started) reset(recorded);
    if (dt <= 0) return shown;
    const Vec3 speed = (recorded - before) * (1 / dt);
    before = recorded;
    decay(offset, offsetSpeed, settings.halfLife, dt);
    shown = (held ? point : recorded) + offset;
    const bool strayed = held && length(point - recorded) > settings.release;
    // Pulled off its spot, a foot that still stands takes a new one once it has caught up.
    const bool caughtUp = !held && length(offset) < .1f * settings.release;
    if (stands && (!stood || caughtUp)) {
        // Down: stay where the foot is shown now, easing out what speed it had.
        const Vec3 moving = held ? Vec3{} : speed + offsetSpeed;
        held = true;
        point = shown;
        offset = {};
        offsetSpeed = moving;
        // A foot that lands fast would skid on; a step's landing slides a centimetre at most.
        if (const float s = length(offsetSpeed); s > .2f) offsetSpeed *= .2f / s;
    } else if (held && (!stands || strayed)) {
        held = false;
        offset = shown - recorded;
        offsetSpeed = -speed;
    }
    stood = stands;
    return shown;
}

void Turn::update(float goal, float limit, float halfLife, float dt) {
    follow(angle, speed, std::clamp(goal, -limit, limit), halfLife, dt);
}

Quat lean(Vec3 acceleration, float share, float limit) {
    acceleration.y = 0;
    const float size = length(acceleration);
    if (size < 1e-4f) return {};
    const float angle = std::min(limit, std::atan(size / 9.81f) * share);
    // Tip the top of the body the way it accelerates.
    return axisAngle(normalize(cross({0, 1, 0}, acceleration)), angle);
}

} // namespace be::motion
