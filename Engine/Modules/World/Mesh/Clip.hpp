#pragma once

#include <glm/glm.hpp>

#include <vector>

// Cutting convex polygons in the plane, counter-clockwise, x east and y north
// in metres. Not part of the public interface.
namespace be::world::mesh {

using Polygon = std::vector<glm::dvec2>;

inline double cross(glm::dvec2 a, glm::dvec2 b) { return a.x * b.y - a.y * b.x; }
inline double area(const Polygon& p) {
    double twice = 0;
    for (size_t k = 0; k < p.size(); ++k) twice += cross(p[k], p[(k + 1) % p.size()]);
    return twice / 2;
}

// The part of a polygon to the left of the line from a to b.
Polygon leftOf(const Polygon&, glm::dvec2 a, glm::dvec2 b);
// Splits a polygon by a convex one: what lies inside comes back, what lies
// outside is added to `rest` in convex pieces.
Polygon split(const Polygon&, const Polygon& by, std::vector<Polygon>& rest);
bool contains(const Polygon&, glm::dvec2);

} // namespace be::world::mesh
