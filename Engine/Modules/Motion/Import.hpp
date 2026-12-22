#pragma once

#include "Modules/Motion/Motion.hpp"

// Turns recorded motion into library frames, offline: reads BVH, moves it onto
// another skeleton, and works out where the character stands and which feet
// carry it.
namespace be::motion {

// A recording as captured. The pelvis is in world space here.
struct Recording {
    Skeleton skeleton;
    std::vector<Pose> poses;
    float rate = 60;
};
// `metres` is the length of one unit in the file. The end of a chain becomes a
// joint too, called after its parent with "End" added. Throws on malformed text.
Recording readBvh(std::string_view text, float metres);

// Which source joint drives a target joint. With `aim`, the limb is first
// turned from the target's rest direction, towards its joint `aim`, onto the
// source's rest direction towards `sourceAim`: that is what reconciles an
// A-pose body with a T-pose recording. `side` and `sourceSide`, axes in the two
// rest poses such as the hinge of an elbow, also settle the limb's roll. Without
// `aim` the two rest poses are taken to mean the same posture. Target joints
// left out keep their rest rotation. `stance` is how the source joint is turned
// when the source stands the way the target rests: a person's spine is curved,
// and a recording that rests in a straight line has that curve in every frame.
struct BonePair {
    std::string target, source;
    std::string aim, sourceAim;
    Vec3 side, sourceSide;
    Quat stance;
};
// The average turn of a joint between two times, seen from straight ahead of
// the first joint. For `stance`, over seconds in which the person just stands.
Quat averageTurn(const Recording&, std::string_view joint, float begin, float end);

class Retarget {
public:
    Retarget(const Skeleton& source, const Skeleton& target, std::span<const BonePair> pairs);
    Pose apply(const Pose& source) const;
    float scale() const { return ratio; } // Target leg length over source leg length.

private:
    struct Link {
        int source = -1;
        Quat align;
    };
    const Skeleton from, to;
    std::vector<Link> links;
    float ratio = 1;
};

struct ConvertSettings {
    float rate = 30;                        // Frames per second to store.
    float turn = 0;                         // Radians from the source's forward to +Z.
    std::string leftFoot, rightFoot;        // Target joints at the ankles.
    std::string leftToe, rightToe;          // Target joints at the balls of the feet.
    float contactSpeed = .25f;              // Metres per second below which a low foot stands.
    float contactHeight = .06f;             // Metres above its lowest ordinary height.
    float smoothing = .2f;                  // Seconds over which the path under the pelvis is smoothed.
    float begin = 0, end = 1e9f;            // Seconds of the recording to keep.
    bool mirror = false;                    // Swap left and right: joints ending in _l and _r.
};
// The recording on the target skeleton, stood on the ground at height zero.
std::vector<Frame> convert(const Recording&, const Skeleton& target, const Retarget&, const ConvertSettings&);

} // namespace be::motion
