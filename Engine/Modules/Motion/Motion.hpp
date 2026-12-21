#pragma once

#include "Modules/Motion/Math.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Character motion from recorded clips: a compact clip library, transitions
// without pops, and matching that picks the frame which best continues the
// current pose towards where the character is going.
namespace be::motion {

// Raised whenever the file format of a clip library changes.
inline constexpr uint32_t LibraryVersion = 1;
uint32_t libraryVersion();

inline constexpr int MaxJoints = 64;

// Joints come after their parents, and joint 0 is the pelvis. Every joint's
// axes are the character's own axes in the rest pose, so a rest pose is all
// identity rotations and only the offsets carry the body's proportions.
struct Joint {
    std::string name;
    int parent = -1;
    Vec3 offset; // From the parent joint in the rest pose. For the pelvis, from the ground.
};
struct Skeleton {
    std::vector<Joint> joints;
    int find(std::string_view name) const; // -1 when missing.
    size_t size() const { return joints.size(); }
};

// Rotations relative to the parent, and the pelvis relative to the
// character's frame: the point on the ground below it, turned to its heading.
struct Pose {
    Vec3 pelvis;
    std::array<Quat, MaxJoints> rotation{};
};

// Position and rotation of every joint in the character's frame.
struct Placement {
    std::array<Vec3, MaxJoints> position{};
    std::array<Quat, MaxJoints> rotation{};
};
void place(const Skeleton&, const Pose&, Placement&);

// Where a character stands on the ground.
struct Root {
    float x = 0, z = 0, yaw = 0;
    Vec3 toWorld(Vec3 local) const { return rotate(yawRotation(yaw), local) + Vec3{x, 0, z}; }
    Vec3 toLocal(Vec3 world) const { return rotate(yawRotation(-yaw), world - Vec3{x, 0, z}); }
};
Root blend(Root a, Root b, float t);

enum Contact : uint8_t { LeftFoot = 1, RightFoot = 2 };

// A frame before packing, as an importer produces it.
struct Frame {
    Root root;
    Pose pose;
    uint8_t contacts = 0;
};
struct Clip {
    std::string name;
    uint32_t first = 0, count = 0; // Frames in the library.
    uint32_t tags = 0;             // What the clip shows, as bits the game defines.
    bool loop = false;             // The last frame leads into the first.
};

// Every frame takes the same number of bytes, so any frame can be read without
// its neighbours, on the CPU or the GPU. A joint takes 48 bits. Joints that
// never leave the rest pose, such as unrecorded fingers, take nothing.
class Library {
public:
    explicit Library(Skeleton skeleton = {}, float framesPerSecond = 30);
    static Library parse(std::string_view bytes); // Throws on a damaged file.
    std::string bytes() const;

    // Appends a recording. Unpacked frames are kept until `pack`, which must be
    // called once after the last clip and before sampling.
    void add(std::string name, std::span<const Frame> frames, uint32_t tags = 0, bool loop = false);
    void pack();

    const Skeleton& skeleton() const { return body; }
    std::span<const Clip> clips() const { return list; }
    float rate() const { return fps; }
    uint32_t frames() const { return count; }
    size_t frameBytes() const { return stride; }
    int animatedJoints() const { return int(animated.size()); }
    int clipOf(uint32_t frame) const;

    Frame frame(uint32_t index) const;
    // Between two frames of a clip, in seconds from its start. Loops wrap,
    // other clips hold their ends.
    Frame sample(int clip, float seconds) const;
    // The matrix palette of a frame as rows of 3x4, in the character's frame:
    // skinned vertices in the rest pose go straight in. For playing crowds
    // from a texture or buffer on the GPU.
    void matrices(uint32_t frame, std::span<std::array<float, 12>> palette) const;

private:
    Skeleton body;
    std::vector<Clip> list;
    std::vector<int> animated;      // Joints stored per frame, in order.
    std::vector<Frame> pending;
    std::vector<uint8_t> packed;
    float fps = 30;
    uint32_t count = 0;
    size_t stride = 0;
};

} // namespace be::motion
