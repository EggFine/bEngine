#pragma once
#include "Modules/Physics/World.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

// Figures whose limbs give way: a blow shows where it lands, and a body that
// falls ends up lying on whatever is below it. For people, animals and
// anything else that hangs together by joints and is drawn from a skeleton.
namespace be::physics {
// One limb, in the pose the figure is described in, such as that of its skin
// before it is posed. Wherever this module speaks of the pose of a limb, it is
// the way from there to where the limb is now, the same as a skinning matrix.
struct Limb {
    Shape shape;
    float mass=1;
    int parent=-1;             // An earlier one. Only the first has none.
    glm::vec3 at{};            // The joint with the parent.
    glm::vec3 along{0,-1,0};   // From the joint down the limb, which twists about this.
    glm::vec3 middle{0,-1,0};  // Where `along` would point half way between the ends of its range.
    glm::vec3 across{1,0,0};   // What it bends about.
    float bend=.5f,spread=.5f; // How far it gets from the middle that way and to the sides. A knee has no spread.
    float twistLow=-.2f,twistHigh=.2f;
    float stiff=2;             // Torque in Nm that slows the joint when it is limp.
    float holds=0;             // On top of that, with which it stays as it is while there is strength in it.
    float unfolds=0;           // With which it comes straight again once the figure is down.
};
// How a joint gives way when its figure falls.
struct Give {
    float hold=.35f; // Seconds until there is no strength left in it.
    float bent=.3f;  // Radians it may stay bent on the ground, if it unfolds at all.
};
// A figure's limbs. Made once and shared by all who are built alike. May be made on any thread.
class Anatomy final {
    struct Impl;
    std::unique_ptr<Impl> impl;
    friend struct Human;
    friend class Ragdoll;
public:
    explicit Anatomy(std::vector<Limb>); // At most 32. Those a finger or more apart in this pose never pass through each other.
    ~Anatomy();
    std::span<const Limb> limbs() const;
    float mass() const;
    struct Hit {int limb=-1;float fraction=1;explicit operator bool() const {return limb>=0;}};
    // The first limb a ray meets. Needs no world.
    Hit cast(std::span<const Pose>,glm::vec3 from,glm::vec3 to) const;
};
// A person, from a few measures of their skeleton and how thick they are about
// it. They stand with x to their left, y up and z ahead, arms anywhere below
// the shoulders and elbows bent at least a little.
struct Human {
    enum Limbs {Pelvis,Waist,Chest,Head,LeftArm,LeftForearm,LeftHand,RightArm,RightForearm,RightHand,
                LeftThigh,LeftCalf,LeftFoot,RightThigh,RightCalf,RightFoot,Count};
    struct Block {glm::vec3 low{},high{};}; // Rounded.
    struct Side {
        glm::vec3 shoulder{},elbow{},wrist{},fingers{},hip{},knee{},ankle{};
        Block foot;
    };
    glm::vec3 waist{},chest{},neck{}; // Where each of them turns on the one below, the head on the neck.
    Block pelvis,belly,ribs,head;
    std::array<Side,2> sides;         // Left and right.
    float arm=.06f,forearm=.045f,hand=.035f,thigh=.08f,calf=.055f; // Radii.
    float mass=75;
    static Human adult(); // Reference 1.785 m figure for games and tests.
    std::shared_ptr<const Anatomy> build() const; // Limbs in the order above.
    // How somebody goes down who was hit in that limb. Arms and neck let go first. Hit in the
    // head they drop at once, and in a leg to that side. `seed` makes each fall its own.
    static std::array<Give,Count> slump(int limb,uint32_t seed);
};

// Optional obstacle-aware recovery for a grounded Human. Reported after each
// fixed step. An unavailable support can have no blocker, e.g. a gap.
enum class RisePhase { None,Waiting,Rolling,Bracing,Rising,Standing };
enum class RiseBlock { None,Pinned,Clearance,Footing,Handhold,Impact,Unsettled };
struct RiseStatus {
    RisePhase phase{};
    RiseBlock reason{};
    Id blocker=Id::None;
    uint64_t tag{};
    int limb=-1;
    glm::vec3 offset{}; // Selected stance minus the requested one, in world axes.
    unsigned attempts{};
    bool operator==(const RiseStatus&) const = default;
};
struct RiseEvent {
    uint64_t step{};
    RiseStatus status{};
};
struct RiseOptions {
    float pushMass=8.f;  // Kilograms. Light debris can move under the limbs.
    float sideStep=.65f; // Metres to either side of the requested stance. Zero disables rolling.
    float retry=.2f;     // Seconds between attempts.
};

// One figure in a world. While it lives its limbs follow an animation, each by
// a pull of its own that a blow takes away for a moment. Released, it falls.
// The world must outlive it. Limbs do not stand in the way of characters.
class Ragdoll final {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    // `before` is where the limbs were `seconds` ago, so that motion carries on. Empty for a figure at rest,
    // which lies there asleep if it is released at once.
    Ragdoll(World&,std::shared_ptr<const Anatomy>,std::span<const Pose> now,std::span<const Pose> before={},
            float seconds=0,uint64_t tag=0);
    ~Ragdoll();
    Ragdoll(Ragdoll&&) noexcept;
    Ragdoll& operator=(Ragdoll&&) noexcept;
    const Anatomy& anatomy() const;

    void follow(std::span<const Pose>); // Where the animation has the limbs by the end of the next update.
    // Opt in to falling on solid-body hits while following or getting up.
    // During a get-up, only the incoming solid's share counts. Zero disables it.
    // Positive values are a minimum estimated contact impulse in Ns.
    void fallOnImpact(float minimum);
    // A blow in Ns at a point of the world. `daze` from 0 to 1 is how much of
    // its strength the limb loses, and those around it less and less.
    void strike(int limb,glm::vec3 impulse,glm::vec3 at,float daze=1);
    // Lets go of the animation over this time. After that each joint gives way in its own.
    void release(float seconds=.15f,std::span<const Give> ={});
    // Wake a released figure and ease back to a nearby animation without replacing its bodies.
    // Pick a clear target. Keep existing contacts until the animation takes over.
    // For a grounded Human returning to standing, allow at least 1.9 s
    // from the back or 2.1 s from the front. Both feet must have support.
    // Positive seconds. Short requests may be extended to respect limb speed limits.
    // False if following or if the planned step lacks support, a clear path or headroom.
    // Keep calling follow() for a moving target. Losing clearance or support, or
    // abruptly moving the stance, returns a grounded get-up to released().
    bool recover(std::span<const Pose> animation,float seconds=.65f);
    bool recovering() const; // Regaining control. After this, idle() reports when all sway is gone.
    // Request once after release(). Retry a blocked or interrupted get-up
    // while the world advances. Keep supplying the original, unshifted
    // animation to follow() and pose() until the request is cancelled.
    void requestRise(std::span<const Pose> standing,const RiseOptions& options={});
    RiseStatus riseStatus() const;
    // Phase, obstruction and stance changes across all fixed steps of the
    // latest update. Retry counters alone do not produce events.
    std::span<const RiseEvent> riseEvents() const;
    // An active get-up is released. When standing, adopt the selected
    // offset in the caller's animation before dropping the request.
    void cancelRise();
    void rest();                        // Stops where it is and falls asleep.
    bool released() const;
    bool idle() const;    // Follows, and has got over every blow: no different from the animation any more.
    bool resting() const; // Released, and lies still.
    float still() const;  // Seconds it has been resting. Of too many bodies, the one longest at rest can go first.
    // Where to draw the limbs now. While it follows, blows are added to the
    // animation given, which may be ahead of what `follow` was told.
    // During recovery draw the body itself, even if the target changes.
    void pose(std::span<const Pose> animation,std::span<Pose> out) const;
    int limb(Id) const; // Which of its limbs a body of the world is, or -1.
    glm::vec3 centre() const; // Of the first limb.
};

// A pose in few bytes: 6, and 4 for each limb. Joints hold the limbs together,
// so only the first needs a place, within 32 m of `origin`.
struct Lying {
    std::array<int16_t,3> at{};
    std::vector<uint32_t> turns;
};
Lying pack(const Anatomy&,std::span<const Pose>,glm::vec3 origin);
void unpack(const Anatomy&,const Lying&,glm::vec3 origin,std::span<Pose> out);
}
