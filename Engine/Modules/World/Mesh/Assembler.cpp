#include "Modules/World/Mesh/Assembler.hpp"

#include <algorithm>

namespace be::world::mesh {

uint32_t Assembler::loose(Surface s, bool solid, const Vertex& v) {
    Group& g = group(s, solid);
    g.vertices.push_back(v);
    return uint32_t(g.vertices.size() - 1);
}

void Assembler::triangle(Surface s, bool solid, uint32_t a, uint32_t b, uint32_t c) {
    Group& g = group(s, solid);
    g.indices.insert(g.indices.end(), {a, b, c});
}

void Assembler::face(Surface s, bool solid, std::span<const glm::vec3> corners) {
    if (corners.size() < 3) return;
    // Over all the corners: a wall that starts from nothing has two in one place.
    glm::vec3 across(0);
    for (size_t k = 2; k < corners.size(); ++k) across += glm::cross(corners[k - 1] - corners[0], corners[k] - corners[0]);
    const float area = glm::length(across);
    if (area < 1e-6f) return;
    const glm::vec3 normal = across / area;
    // Upright faces map along themselves and downwards, level ones as the ground does.
    const bool upright = std::abs(normal.y) < 0.7f;
    const glm::vec3 right = upright ? glm::normalize(glm::vec3(normal.z, 0, -normal.x)) : glm::vec3(1, 0, 0);
    uint32_t first = 0;
    for (size_t k = 0; k < corners.size(); ++k) {
        const glm::vec3& p = corners[k];
        Vertex v{p, normal, glm::vec4(1)};
        v.uv = upright ? glm::vec2(glm::dot(p, right), -p.y) : glm::vec2(p.x, p.z);
        v.tangent = glm::vec4(right, 1);
        const uint32_t n = loose(s, solid, v);
        if (k == 0) first = n;
        if (k >= 2 && glm::length(glm::cross(corners[k - 1] - corners[0], p - corners[0])) > 1e-7f) triangle(s, solid, first, n - 1, n);
    }
}

void Assembler::finish(TileMesh& out) const {
    size_t vertices = 0, indices = 0, ranges = 0;
    for (const auto& g : groups_) {
        if (g.indices.empty()) continue;
        vertices += g.vertices.size();
        indices += g.indices.size();
        ++ranges;
    }
    out.vertices.reserve(out.vertices.size() + vertices);
    out.indices.reserve(out.indices.size() + indices);
    out.ranges.reserve(out.ranges.size() + ranges);
    out.minimum = glm::vec3(1e30f), out.maximum = glm::vec3(-1e30f);
    for (size_t k = 0; k < groups_.size(); ++k) {
        const Group& g = groups_[k];
        if (g.indices.empty()) continue;
        Range r;
        r.surface = Surface(k / 2), r.solid = k % 2 == 1;
        r.firstIndex = uint32_t(out.indices.size()), r.indexCount = uint32_t(g.indices.size());
        const uint32_t base = uint32_t(out.vertices.size());
        glm::vec3 low(1e30f), high(-1e30f);
        for (const Vertex& v : g.vertices) low = glm::min(low, v.position), high = glm::max(high, v.position);
        r.centre = (low + high) * 0.5f;
        for (const Vertex& v : g.vertices) r.radius = std::max(r.radius, glm::distance(v.position, r.centre));
        out.vertices.insert(out.vertices.end(), g.vertices.begin(), g.vertices.end());
        for (const uint32_t i : g.indices) out.indices.push_back(base + i);
        out.minimum = glm::min(out.minimum, low), out.maximum = glm::max(out.maximum, high);
        out.ranges.push_back(r);
    }
    if (out.ranges.empty()) out.minimum = out.maximum = glm::vec3(0);
}

} // namespace be::world::mesh
