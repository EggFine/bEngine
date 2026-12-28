#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

// Everything solid that moves: loose items, furniture, doors, and later limbs,
// rubble and vehicles. Level collision and characters live in the same world,
// see Modules/Character. Metres, kilograms, seconds, Y up, angles in radians.
namespace be::physics {
enum class Id : uint32_t {None=~0u};
enum class Joint : uint32_t {None=~0u};

// What a body is made of. `kind` comes back in contacts, for example to pick a
// sound. The kinds below are the engine's; a game may add its own from 32 on.
struct Material {float density{600},friction{.6f},bounce{.1f};uint32_t kind{};};
enum Kind : uint32_t {Stone,Wood,Metal,Plastic,Glass,Rubber,Paper,Cloth,Flesh,Earth};
namespace materials {
inline constexpr Material stone{2300,.72f,.05f,Stone},wood{620,.55f,.18f,Wood},metal{7800,.45f,.16f,Metal},
    plastic{950,.42f,.28f,Plastic},glass{2500,.38f,.12f,Glass},rubber{1100,.95f,.55f,Rubber},paper{700,.58f,.05f,Paper},
    cloth{300,.75f,.02f,Cloth},flesh{1010,.65f,.03f,Flesh},earth{1500,.85f,.02f,Earth};
}
struct Pose {glm::vec3 position{};glm::quat rotation{1,0,0,0};};

// The outline of a body, in the frame of the model it is drawn with. Copies
// share the data. Shapes may be made on any thread.
class Shape final {
    struct Impl;
    std::shared_ptr<const Impl> impl;
    friend class World;
    friend struct Access;
public:
    struct Part;
    Shape()=default;
    static Shape box(glm::vec3 half);
    static Shape sphere(float radius);
    static Shape capsule(float radius,float half);  // Along Y. `half` leaves out the round ends.
    static Shape cylinder(float radius,float half); // Along Y.
    // The hull around points such as a model's vertices, with at most `corners`
    // of them, picked as the farthest ones in evenly spread directions.
    static Shape hull(std::span<const glm::vec3> points,unsigned corners=48);
    static Shape compound(std::span<const Part>);
    Shape at(glm::vec3 position,glm::quat rotation={1,0,0,0}) const; // The same outline, moved.
    Shape scaled(float) const; // The same outline, larger or smaller about its origin.
    explicit operator bool() const {return bool(impl);}
    float volume() const;
    glm::vec3 low() const,high() const; // Its box, in its own frame.
};
struct Shape::Part {Shape shape;glm::vec3 position{};glm::quat rotation{1,0,0,0};};

enum class Motion : uint8_t {
    Fixed,  // Never moves.
    Driven, // Goes where the game sends it and pushes everything out of the way.
    Free    // Falls, tumbles, comes to rest and falls asleep.
};
// How a free body tests its path during a step. Fixed and driven bodies
// remember the setting for when they become free.
enum class CollisionMode : uint8_t {
    Automatic,  // Continuous for shapes with an inner radius in (0, 0.12 m).
    Discrete,   // Cheapest. Fast bodies can cross a wall between steps.
    Continuous  // Sweep fast translations. Needs a positive inner radius. Does not sweep rotation.
};
// How a body meets characters and the level.
enum class Role : uint8_t {
    Solid, // Stands in the way of characters, who push it with their own strength.
    Loose, // Too small to stop anyone. Characters kick it aside.
    Leaf,  // A door or gate. As Solid, but it swings freely inside its frame in the level.
    Limb   // Part of a figure, see Ragdoll.hpp. Characters step through it, and `take` leaves it to its owner.
};
// A body and its state. What `get` returns can be stored and given to `add`
// again later, which continues where it was left, asleep or in the middle of a fall.
struct Body {
    Shape shape;
    Material material=materials::wood;
    float fill=1; // Share of the outline that is matter. A steel drum has about .02.
    float mass=0; // In kg. Zero takes it from volume, density and fill.
    Motion motion=Motion::Free;
    Role role=Role::Solid;
    uint32_t group=0; // Bodies of one group pass through each other, such as the limbs of one figure. Zero is none.
    uint64_t tag=0;   // For the game. Not looked at.
    glm::vec3 position{};
    glm::quat rotation{1,0,0,0};
    glm::vec3 velocity{},spin{}; // Of its centre of mass.
    float drag=.05f,damping=.15f; // Share of velocity and of spin lost per second.
    bool asleep=false;
    CollisionMode collision=CollisionMode::Automatic;
};
// Holds two bodies together so they only turn around one axis. The angle grows
// anticlockwise when looking against the axis.
struct Hinge {
    Id body=Id::None,to=Id::None; // Without `to` it hangs from the world.
    glm::vec3 at{},axis{0,1,0};   // In the world, where the bodies are when joined.
    float low=-3.14159265f,high=3.14159265f; // The farthest it turns. Zero lies between them.
    float angle=0;    // Where it stands when joined.
    float friction=0; // Torque in Nm that slows it and lets it stand still half way.
    bool locked=false;
    float hold=0;     // Torque in Nm at which a lock gives way. Zero never does.
};
struct Contact {
    Id a=Id::None,b=Id::None; // Level collision and characters have none.
    uint64_t tagA{},tagB{};   // Characters carry Walker and their number, see Motor.
    uint32_t kindA{},kindB{}; // Of their materials.
    glm::vec3 point{},normal{0,1,0}; // From a to b.
    float speed{};   // How fast they closed in, in m/s.
    float impulse{}; // Estimate of what passed between them, in Ns.
};
// A hinge that ran into its end, such as a door that slams.
struct Stop {Joint joint=Joint::None;float speed{};}; // In rad/s.
inline constexpr uint64_t Walker=1ull<<63; // In the tag of a character: the player is Walker, agent n is Walker+1+n.

// Which bodies a query sees.
enum Seen : uint32_t {
    SeeLevel=1,SeeSolid=2,SeeLoose=4,SeeLeaf=8,SeeWalkers=16,SeeLimbs=32,
    SeeObstacles=SeeLevel|SeeSolid|SeeLeaf,     // What stops a character.
    SeeEverything=SeeObstacles|SeeLoose         // What stops a bullet. Characters are for the game to test.
};
struct Hit {
    float fraction=1; // Of the way. One when nothing was hit.
    Id body=Id::None; // None for level collision.
    uint64_t tag{};
    uint32_t kind{};
    glm::vec3 point{},normal{0,1,0};
    explicit operator bool() const {return fraction<1;}
};
// What stood in an area, taken out of the world. Holds shapes, so a game that
// writes it to disk stores the tag instead and looks the shape up again.
struct Parcel {
    struct Link {uint32_t body{},to=~0u;Hinge hinge;}; // Indices into bodies. The hinge's own ids mean nothing here.
    std::vector<Body> bodies;
    std::vector<Link> links;
};
struct Options {
    int threads=-1;        // Beside the calling one. Negative takes a quarter of the processor, at most 4.
    unsigned together=48;  // With fewer bodies awake than this, waking the threads costs more than they save.
    double step=1./60;     // Fixed, whatever the frame rate.
    int most=4;            // Steps in one update. Beyond that the world runs slower than the clock.
    glm::vec3 gravity{0,-9.81f,0};
    unsigned bodies=16384; // Including level collision.
    float faint=.35f;      // Contacts slower than this, in m/s, are not reported.
};
struct Stats {
    unsigned bodies{},awake{};    // Awake ones took part in the last step.
    unsigned steps{};             // In the last update.
    float milliseconds{},worst{}; // All of them, and the longest.
    bool full{};                  // Ran out of room for contacts since the world was made. Some were ignored.
};

// Attribution flags. A measured change in momentum under a constraint, for
// example, cannot in general be assigned to one particular contact.
enum StepFactor : uint32_t {
    OtherContact=1, JointConstraint=2, HeldControl=4, DrivenControl=8,
    LimbControl=16, ExternalImpulse=32, GravityLoad=64, DampingLoss=128,
    ContactFriction=256, Unresolved=512
};
struct StepBody {
    Id id=Id::None;
    uint64_t tag{};
    float mass{};
    uint32_t factors{};
    glm::vec3 velocityBefore{},velocitySolved{},velocityAfter{};
    glm::vec3 spinBefore{},spinSolved{},spinAfter{};
    glm::vec3 steering{},gravity{},netImpulse{}; // Velocity changes times mass, gravity is an estimate.
    glm::vec3 force{},torque{}; // Accumulated on entry to the solver, excluding gravity.
    double before{},solved{},after{}; // Measured kinetic energies (J) of free bodies.
    bool created{},removed{};
};
struct StepJoint {
    Joint joint=Joint::None;
    Id body=Id::None,to=Id::None;
    glm::vec3 impulse{}; // Linear impulse of the hinge point constraint (Ns).
    glm::vec2 swing{};   // Angular impulses in the two constrained axes (Nms).
    float limit{},motor{};
    bool locked{},active{};
};
struct StepContact : Contact {
    glm::vec3 beforeA{},beforeB{},afterA{},afterB{}; // Velocities at the contact point.
    uint32_t factors{};
    bool reported{}; // Selected for the strongest-per-pair result of this fixed step.
};
struct StepCorrection {
    Id striker=Id::None,released=Id::None;
    glm::vec3 point{},normal{}; // Normal from striker to released body.
    float estimated{},returned{},transferred{}; // Estimate, then actual applied impulses in Ns.
    double before{},after{},momentumError{};
    uint32_t factors{};
    bool isolated{},exceeded{}; // Only check conservation for isolated impacts.
};
struct StepImpulse {
    Id body=Id::None;
    glm::vec3 point{},impulse{};
    double work{}; // Measured change in kinetic energy at application.
    bool prior{};  // Already in the start state, issued between updates.
};
struct StepFracture {
    uint64_t building{};
    int32_t floor{},source{};
    uint16_t sourceCell=0xffff;
    std::vector<uint16_t> broken,damaged;
    std::vector<uint64_t> released;
    unsigned detached{},pending{};
    bool failed{},deferred{};
};
struct StepTrace {
    uint64_t step{};
    double before{},solved{},after{}; // Before steering, after the solver and after tenant responses.
    glm::dvec3 momentumBefore{},momentumAfter{};
    bool full{};
    std::vector<StepBody> bodies;
    std::vector<StepContact> contacts;
    std::vector<StepCorrection> corrections;
    std::vector<StepImpulse> external;
    std::vector<StepFracture> fractures;
    std::vector<StepJoint> joints;
};

// One thread at a time may use a world. The same calls in the same order give
// the same result to the last bit, whatever the number of threads.
class World final {
    struct Impl;
    std::unique_ptr<Impl> impl;
    friend struct Access; // For engine modules that build on the solver, see Scene.hpp.
public:
    explicit World(const Options& = {});
    ~World();
    World(const World&)=delete;
    World& operator=(const World&)=delete;
    const Options& options() const;

    Id add(const Body&);
    void remove(Id); // Its joints go with it.
    bool contains(Id) const;
    Body get(Id) const;   // As of the last step.
    Pose pose(Id) const;  // Now, between the last two steps. This is what to draw.
    float mass(Id) const;
    bool awake(Id) const;
    void wake(Id);

    void place(Id,const Pose&);     // Puts it there at once.
    void drive(Id,const Pose&);     // A driven body moves there during the next update.
    void setMotion(Id,Motion);      // For example when a piece of a wall comes loose.
    void setCollision(Id,CollisionMode); // Changes detection without waking the body.
    void setRole(Id,Role);
    void setVelocity(Id,glm::vec3 velocity,glm::vec3 spin={});
    void push(Id,glm::vec3 impulse);              // In Ns, at the centre of mass.
    void push(Id,glm::vec3 impulse,glm::vec3 at); // At a point in the world, which also turns it.
    // Pulls a free body toward a pose with at most `force` newtons, as when it
    // is carried. It still collides with everything but characters. Call again
    // to move the pose; `drop` ends it and leaves the body its velocity.
    void hold(Id,const Pose&,float force);
    void drop(Id);

    Joint join(const Hinge&);
    void part(Joint);
    Hinge hinge(Joint) const; // With its angle and lock as they are now.
    void lock(Joint,float hold=0); // Where it stands.
    void unlock(Joint);
    // Turns it to an angle in about `seconds`, unlocking it first, or slower
    // where `torque` is too little for that. Whatever is in the way stops it.
    // Locks there if asked.
    void swing(Joint,float angle,float seconds,float torque,bool lock=false,float hold=0);

    // The first thing a ball of this radius touches on its way. Zero is a ray.
    Hit cast(glm::vec3 from,glm::vec3 to,float radius=0,uint32_t seen=SeeEverything,Id except=Id::None) const;
    // Everything but the level, characters and limbs whose box comes this near, in order of id.
    std::vector<Id> around(glm::vec3 centre,float radius) const;

    // Runs as many steps as the time asks for, or none.
    void update(double seconds);
    float ahead() const; // Share of a step by which now is past the last one.
    const Stats& stats() const;
    // Off by default. Records every fixed step of the latest update.
    void setTracing(bool);
    std::span<const StepTrace> traces() const;
    // Since the last update began, in an order that repeats:
    std::span<const Contact> contacts() const; // One for a pair that touched anew, with the hardest of its blows.
    std::span<const Joint> gave() const;       // Locks that gave way.
    std::span<const Stop> stops() const;       // Hinges hung from the world that hit an end.
    std::span<const Id> moved() const;         // Bodies whose pose changed, once more when they come to rest.

    // Unowned bodies (excluding level collision, limbs and walls) inside the
    // box. Bodies joined together go together, by the position of the first.
    // Take movable things out before the level below them goes.
    Parcel take(glm::vec3 low,glm::vec3 high);
    struct Placed {std::vector<Id> bodies;std::vector<Joint> joints;}; // In the order of the parcel.
    Placed put(const Parcel&,glm::vec3 offset={});
    // Moves the origin: everything in the world is `by` further on afterwards,
    // level and characters' outlines included. Motions, sleep and contacts stay.
    // A Motor in this world has to be shifted along, see Motor::shift.
    void shift(glm::vec3 by);
};
}
