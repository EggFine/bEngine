#pragma once

#include "Modules/Motion/Math.hpp"

// Fits a recorded pose to the place it is played in: feet that hold the ground,
// limbs that reach a point, a body that leans into its own acceleration and a
// head that looks somewhere.
namespace be::motion {

// Places a limb of two bones. `end` is where the hand or foot should go, and is
// pulled back to what the bones can reach. The joint between bends towards
// `pole`, a direction. Returns that joint's position.
Vec3 bend(Vec3 base, Vec3& end, float upper, float lower, Vec3 pole);

// Holds a foot to the spot where it came down for as long as the recording
// says it stands, and lets go without a jump. Works in world space, along the
// ground only: heights belong to the terrain.
struct FootLockSettings {
    float release = .22f;  // Metres the recording may drift from the spot before letting go.
    float halfLife = .06f; // Of the way back to the recorded path.
};
class FootLock {
public:
    void reset(Vec3 at);
    // `recorded` is where the recording puts the foot. Returns where to show it.
    Vec3 update(Vec3 recorded, bool stands, float dt, const FootLockSettings& = {});
    bool locked() const { return held; }
    Vec3 spot() const { return point; }

private:
    Vec3 shown, point, before, offset, offsetSpeed;
    bool held = false, stood = false, started = false;
};

// A heading or pitch that follows a goal with weight behind it, never past
// `limit` either way.
struct Turn {
    float angle = 0, speed = 0;
    void update(float goal, float limit, float halfLife, float dt);
};

// How far a body tips to balance an acceleration: the ground's push points
// through the centre of mass. `share` is how much of that is shown. Returns a
// rotation in the character's frame, for an acceleration in the same frame.
Quat lean(Vec3 acceleration, float share, float limit);

} // namespace be::motion
