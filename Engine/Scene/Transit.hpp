#pragma once
#include "Scene/Stage.hpp"
#include <glm/gtc/quaternion.hpp>
#include <string_view>

namespace be::scene {
// Cubic, sampled by world distance rather than parameter. Handles may coincide.
class Curve {
  public:
    Curve(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d);
    float length() const { return distances_.back(); }
    Pose sample(float distance) const;
    Pose progress(float unit) const;
    // Append a horizontal ribbon. A zero gap makes a solid line.
    void ribbon(Mesh&, glm::vec3 linear, float width, float dash = 0, float gap = 0, float phase = 0) const;

  private:
    static constexpr int segments = 32;
    std::array<float, segments + 1> distances_{};
    std::array<glm::vec3, 4> points_;
    glm::vec3 at(float t) const;
};
// Blend local bones first, then propagate in parent-first order.
struct JointPose {
    glm::vec3 translation{};
    glm::quat rotation{1, 0, 0, 0};
    glm::vec3 scale{1};
    glm::mat4 matrix() const;
};
JointPose blend(const JointPose&, const JointPose&, float weight);
class Rig {
  public:
    size_t bone(int parent, JointPose rest = {});
    void pose(std::span<const JointPose> local, float weight = 1);
    const glm::mat4& world(size_t id) const { return world_.at(id); }

  private:
    std::vector<int> parents_;
    std::vector<JointPose> rest_;
    std::vector<glm::mat4> world_;
};
struct LabelArea {
    float x, y, w, h;
};
class Labels {
  public:
    explicit Labels(LabelArea screen) : screen_(screen) {}
    bool reserve(LabelArea area);
    std::optional<LabelArea> place(glm::vec2 point, glm::vec2 size, int rows = 2);

  private:
    LabelArea screen_;
    std::vector<LabelArea> slots_;
};
} // namespace be::scene
