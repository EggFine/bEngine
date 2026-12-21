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
    // A rectangle from `corner` along the unit vectors `right` and `up`, seen from right x up.
    void quad(Surface, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height);
    // The same with holes. Below `band` it is made of `low`.
    void panel(Surface, Surface low, float band, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height,
               std::span<const Cut>);
    enum Side : uint32_t { Left = 1, Right = 2, Bottom = 4, Top = 8, Back = 16, Front = 32, All = 63 }; // -X +X -Y +Y -Z +Z
    void box(Surface, glm::vec3 low, glm::vec3 high, uint32_t sides = All);
    // A rectangular bar about the line from a to b, which is not vertical.
    void bar(Surface, glm::vec3 a, glm::vec3 b, float width, float height);
    // Whether what follows is drawn, and whether it is solid.
    bool drawn = true, solid = true;

    [[nodiscard]] Shape finish() const;

private:
    struct Group {
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
    };
    std::array<Group, size_t(Surfaces)> groups_;
    std::vector<glm::vec3> points_;
    std::vector<uint32_t> solid_;
};

} // namespace be::building::kit
