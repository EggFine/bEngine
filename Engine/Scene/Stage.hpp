#pragma once
#include "Renderer/Layer3D.hpp"
#include <optional>
#include <vector>
#include <array>

namespace be::scene {
// Right handed, Y up. Viewport xy is the top left in logical canvas units.
struct Lens {
    glm::vec3 target{};
    float yaw{}, elevation = .84f, halfHeight = 10;
};
struct Ray {
    glm::vec3 origin, direction;
    std::optional<float> box(glm::mat4 world, glm::vec3 half) const;
    std::optional<glm::vec3> plane(float y) const;
};
struct View {
    glm::vec4 viewport;
    glm::vec3 eye, focus;
    glm::mat4 vp;
    glm::vec3 project(glm::vec3 world) const;
    Ray ray(glm::vec2 screen) const;
};
class Orbit {
  public:
    Lens current, goal;
    void update(float dt, float response = 7);
    void pan(glm::vec2 pixels, float viewHeight);
    View view(glm::vec4 viewport, float distance = 48) const;
};

struct Pose {
    glm::vec3 position, direction;
};
// Distance along the polyline in world units. Loops include the closing edge.
Pose along(std::span<const glm::vec3> points, float distance, bool loop = true);
struct Particle {
    glm::vec3 origin, velocity, acceleration;
    float born, life;
    std::optional<glm::vec3> at(float time) const;
};
// Project onto the horizontal receiver, retaining a small depth bias.
glm::mat4 groundShadow(glm::mat4 world, glm::vec3 toLight, float floorY);

using Node = uint32_t;
inline constexpr Node root = 0;
class Stage {
  public:
    // Mesh references stay with the caller until the submitted layer is drawn.
    Node add(const Mesh* mesh, glm::mat4 local = glm::mat4(1), Node parent = root, glm::vec3 tint = glm::vec3(1),
             Surface3D surface = {}, uint32_t layers = ~0u);
    void move(Node, glm::mat4 local);
    void remove(Node); // Remove the subtree. Handles are never recycled.
    void clear();
    glm::mat4 world(Node) const;
    // Nodes are kept in parent-first order. Group instances only for opaque layers.
    std::span<const Model3D> models(bool group = false, uint32_t visible = ~0u);

  private:
    struct Entry {
        Node id, parent;
        Model3D local;
        glm::mat4 global;
        uint32_t layers;
    };
    std::vector<Entry> entries_;
    std::vector<Model3D> draws_;
    Node next_ = 1;
    size_t lookup(Node) const;
};
} // namespace be::scene
