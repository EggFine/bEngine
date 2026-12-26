#pragma once

#include "Modules/BuildingKit/Kit.hpp"

// Mesh making for the kit's shapes. Not part of the public interface.
namespace be::building::kit {

// A rectangle cut out of a panel, in the panel's own axes.
struct Cut {
    float x0, y0, x1, y1;
};

class Builder {
public:
    // Four corners in order round the visible side; `right` runs along the texture.
    void face(Surface, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 right);
    // As `face`, with a normal for every corner. Two equal last corners make a triangle. Never solid.
    void soft(Surface surface, const std::array<glm::vec3, 4>& corners, const std::array<glm::vec3, 4>& normals, glm::vec3 right) {
        soft(surface, corners, normals, right, {tint, tint, tint, tint});
    }
    void soft(Surface, const std::array<glm::vec3, 4>& corners, const std::array<glm::vec3, 4>& normals, glm::vec3 right,
              const std::array<glm::vec3, 4>& tints, const std::array<glm::vec2, 4>* pattern = nullptr);
    // As `face`, on Surface::Stain, hiding that share of what lies behind it at every corner. Never solid.
    void stain(const std::array<glm::vec3, 4>& corners, const std::array<float, 4>& cover, glm::vec3 right);
    // A rectangle from `corner` along the unit vectors `right` and `up`, seen from right x up.
    void quad(Surface, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height);
    // The same with holes. Below `band` it is made of `low`.
    void panel(Surface, Surface low, float band, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height,
               std::span<const Cut>);
    enum Side : uint32_t { Left = 1, Right = 2, Bottom = 4, Top = 8, Back = 16, Front = 32, All = 63 }; // -X +X -Y +Y -Z +Z
    void box(Surface, glm::vec3 low, glm::vec3 high, uint32_t sides = All);
    // What people bump into instead of all the small parts of a thing: nothing
    // to see, and level where they may stand on it. A slab lies along `down`
    // from its upper edge, `thick` below that face.
    void stop(glm::vec3 low, glm::vec3 high, uint32_t sides = All);
    void stop(glm::vec3 edge, glm::vec3 right, glm::vec3 down, float width, float length, float thick);
    // A rectangular bar about the line from a to b, which is not vertical.
    void bar(Surface, glm::vec3 a, glm::vec3 b, float width, float height);
    // A round bar along the line from a to b, with as many sides; `ends` closes it.
    void rod(Surface, glm::vec3 a, glm::vec3 b, float radius, int sides, bool ends = false);
    // A box with its edges rounded off, shaded as if they were round. Cushions and enamel.
    void pad(Surface, glm::vec3 low, glm::vec3 high, float round);
    // Turned on an upright axis through `at` and stretched along X and Z. The
    // profile gives radii and heights; going up it shows its outside.
    void lathe(Surface, glm::vec3 at, std::span<const glm::vec2> profile, int sides, glm::vec2 oval = {1, 1});
    // Whether what follows is drawn, and whether it is solid.
    bool drawn = true, solid = true;
    glm::vec3 tint{1}; // Times the colour of its material.
    float cover = 1;   // Times its alpha: how much less glass lets through.
    // Everything that follows is turned about the origin and then moved.
    glm::mat3 turn{1};
    glm::vec3 at{};
    void paint(const glm::vec4& colour) { tint = colour, cover = colour.a; }
    // What follows stands in for everything so far from further away, where
    // `error` metres of difference no longer show. Never solid.
    void plainer(float error);
    void same(float error); // A level like the one before it, where only the next is plainer.

    [[nodiscard]] Shape finish() const;

private:
    struct Group {
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
    };
    std::array<std::array<Group, size_t(Surfaces)>, 3> groups_; // By level.
    std::array<float, 3> errors_{};
    std::array<bool, 3> same_{};
    size_t level_ = 0;
    std::vector<glm::vec3> points_;
    std::vector<uint32_t> solid_;
};

} // namespace be::building::kit
