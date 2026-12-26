#pragma once

#include "Modules/Motion/Motion.hpp"

// Playback that never pops and always heads the right way. `Database` holds a
// short description of every frame: where the feet are, how they move, and the
// path over the next second. `Player` looks for the frame that best continues
// the current one along the path the character is about to take, and hides each
// jump by letting the difference between the two poses die away.
namespace be::motion {

inline constexpr int PathPoints = 3;
inline constexpr std::array<float, PathPoints> PathTimes{.33f, .67f, 1.f}; // Seconds ahead.
inline constexpr int FeatureCount = 15 + 4 * PathPoints;
using Feature = std::array<float, FeatureCount>;

// The path ahead in the character's frame now.
struct Path {
    Vec3 velocity; // The character's own, now. A clip that stands does not fit one that moves.
    std::array<Vec3, PathPoints> position{};
    std::array<float, PathPoints> yaw{}; // Heading relative to the heading now.
};
// Where a character that eases from its velocity to the wanted one will be.
// Both velocities are in the character's frame. Half-lives are how long it
// takes to make up half the difference.
Path predict(Vec3 velocity, Vec3 wanted, float turn, float speedHalfLife, float turnHalfLife);

struct Weights {
    float feet = .75f, feetVelocity = 1, pelvisVelocity = 1, path = 1, facing = 1.5f;
};

class Database {
public:
    Database() = default;
    // `feet` are the joints at the balls of the feet, or the ankles.
    Database(const Library&, std::array<int, 2> feet, const Weights& = {});

    // The closest frame among clips with any of `tags`, skipping the last
    // second of clips that do not loop: nothing is known about what follows.
    // `best` starts as the cost to beat. Returns -1 when nothing beats it.
    // With `travelling`, only frames that get somewhere count.
    int search(const Feature& query, uint32_t tags, float& best, bool travelling = false) const;
    // The frame that goes `path` best, whatever its pose: for a body with nothing to go on from.
    int begin(const Path& path, uint32_t tags, bool travelling = false) const;
    int searchAll(const Feature& query, uint32_t tags, float& best, bool travelling = false) const; // Every frame in turn, for checking.
    bool travels(uint32_t frame) const { return length(leads[frame]) > .15f; }
    float cost(const Feature& query, uint32_t frame) const;
    // The current frame's feet, on a character with this velocity and path.
    Feature query(uint32_t frame, const Path& path) const;
    // Metres per second in the character's frame, and radians per second.
    Vec3 velocity(uint32_t frame) const { return speeds[frame]; }
    float turnRate(uint32_t frame) const { return turns[frame]; }
    size_t bytes() const;

private:
    static constexpr uint32_t Small = 16, Large = 64; // Frames per bounding box.
    struct Range {
        uint32_t first, count, tags; // Frames that may be chosen.
        bool travels;
    };
    struct Box {
        Feature low, high;
    };
    std::vector<Feature> features; // Scaled so that a plain squared distance is the cost.
    std::vector<Range> ranges;
    std::vector<Box> small, large;
    std::vector<Vec3> speeds;
    std::vector<Vec3> leads; // Where the character is two thirds of a second later.
    std::vector<float> turns;
    Feature mean{}, scale{};
};

// The gap between what was shown and the clip now playing, dying away.
class Inertializer {
public:
    void reset() { *this = {}; }
    // Takes over the difference in pose and speed, so that adding it to the
    // new clip continues the old motion exactly.
    void start(size_t joints, const Pose& shown, const Pose& shownBefore, const Pose& next, const Pose& nextBefore, float dt);
    void apply(size_t joints, Pose& pose, float halfLife, float dt);

private:
    Vec3 pelvis, pelvisSpeed;
    std::array<Vec3, MaxJoints> turn{}, turnSpeed{};
};

struct PlayerSettings {
    float interval = .1f;       // Seconds between searches.
    float halfLife = .09f;      // Of the difference after a jump.
    float loyalty = .12f;       // A jump must be cheaper than staying by this share,
    float worth = 0;            // and by this much. Where the clip fits well, some other frame always fits a little better.
    float forgiving = 0;        // 0 to 1: how much of what the pace makes up for does not count as a difference.
    float minimumStay = .2f;    // Seconds to stay after a jump unless the path changes abruptly.
    float slowest = .8f, fastest = 1.25f; // Limits of matching the clip's pace to the real one.
};

class Player {
public:
    // `speed` is the character's true ground speed, which sets the pace.
    void update(const Library&, const Database&, const Path&, uint32_t tags, float speed, float dt,
                const PlayerSettings& = {});
    void reset() { *this = {}; }
    const Pose& pose() const { return shown; }
    uint8_t contacts() const { return feet; }
    int clip() const { return playing; }
    float seconds() const { return time; }
    uint32_t frame() const { return current; }
    Vec3 clipVelocity() const { return ground; } // What the playing clip covers, at the pace it plays.
    unsigned jumps() const { return changes; }
    float pace() const { return tempo; }

private:
    int playing = -1;
    float time = 0, sinceSearch = 1e9f, sinceJump = 1e9f, tempo = 1;
    uint32_t current = 0, wanted = 0;
    unsigned changes = 0;
    uint8_t feet = 0;
    Vec3 ground;
    Pose shown, shownBefore;
    float lastStep = 0;
    Inertializer gap;
};

} // namespace be::motion
