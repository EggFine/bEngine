#include "Modules/BuildingKit/Builder.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace be::building::kit {
namespace {
constexpr float Least = 1e-5f; // Metres. Anything thinner is no surface.
}

void Builder::face(Surface surface, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 right) {
    const glm::vec3 cross = glm::cross(c - a, d - b);
    if (glm::length(cross) < Least * Least) return;
    const glm::vec3 normal = glm::normalize(cross), up = glm::cross(normal, right);
    const glm::vec3 corners[] = {a, b, c, d};
    if (drawn) {
        Group& g = groups_[level_][size_t(surface)];
        const auto base = uint32_t(g.vertices.size());
        for (const glm::vec3& p : corners) {
            Vertex v{p, normal, glm::vec4(tint, 1)};
            v.uv = {glm::dot(p, right), -glm::dot(p, up)};
            v.tangent = glm::vec4(right, 1);
            v.uv1 = v.uv;
            g.vertices.push_back(v);
        }
        for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) g.indices.push_back(base + k);
    }
    if (solid && !level_) {
        const auto base = uint32_t(points_.size());
        points_.insert(points_.end(), std::begin(corners), std::end(corners));
        for (const uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) solid_.push_back(base + k);
    }
}

void Builder::quad(Surface surface, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height) {
    if (width < Least || height < Least) return;
    face(surface, corner, corner + right * width, corner + right * width + up * height, corner + up * height, right);
}

void Builder::panel(Surface surface, Surface low, float band, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width,
                    float height, std::span<const Cut> cuts) {
    // Every edge of every hole cuts the whole panel, so no corner meets the
    // middle of an edge and no seam can open.
    std::vector<float> xs{0, width}, ys{0, height};
    if (band > Least && band < height - Least) ys.push_back(band);
    for (const Cut& c : cuts) {
        for (const float x : {c.x0, c.x1}) xs.push_back(std::clamp(x, 0.f, width));
        for (const float y : {c.y0, c.y1}) ys.push_back(std::clamp(y, 0.f, height));
    }
    for (auto* v : {&xs, &ys}) {
        std::ranges::sort(*v);
        v->erase(std::unique(v->begin(), v->end(), [](float a, float b) { return b - a < 1e-4f; }), v->end());
    }
    for (size_t i = 0; i + 1 < xs.size(); ++i)
        for (size_t j = 0; j + 1 < ys.size(); ++j) {
            const float x = (xs[i] + xs[i + 1]) * .5f, y = (ys[j] + ys[j + 1]) * .5f;
            if (std::ranges::any_of(cuts, [&](const Cut& c) { return x > c.x0 && x < c.x1 && y > c.y0 && y < c.y1; })) continue;
            const glm::vec3 a = corner + right * xs[i] + up * ys[j], b = corner + right * xs[i + 1] + up * ys[j];
            const glm::vec3 c = corner + right * xs[i + 1] + up * ys[j + 1], d = corner + right * xs[i] + up * ys[j + 1];
            face(y < band ? low : surface, a, b, c, d, right);
        }
}

void Builder::box(Surface surface, glm::vec3 low, glm::vec3 high, uint32_t sides) {
    const glm::vec3 size = high - low, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    if (sides & Front) quad(surface, {low.x, low.y, high.z}, x, y, size.x, size.y);
    if (sides & Back) quad(surface, {high.x, low.y, low.z}, -x, y, size.x, size.y);
    if (sides & Right) quad(surface, {high.x, low.y, high.z}, -z, y, size.z, size.y);
    if (sides & Left) quad(surface, low, z, y, size.z, size.y);
    if (sides & Top) quad(surface, {low.x, high.y, high.z}, x, -z, size.x, size.z);
    if (sides & Bottom) quad(surface, low, x, z, size.x, size.z);
}

void Builder::bar(Surface surface, glm::vec3 a, glm::vec3 b, float width, float height) {
    const glm::vec3 along = glm::normalize(b - a), side = glm::normalize(glm::cross(along, glm::vec3(0, 1, 0)));
    const glm::vec3 up = glm::cross(side, along);
    const float length = glm::length(b - a), w = width * .5f, h = height * .5f;
    quad(surface, a + side * w - up * h, along, up, length, height);
    quad(surface, b - side * w - up * h, -along, up, length, height);
    quad(surface, a + side * w + up * h, along, -side, length, width);
    quad(surface, a - side * w - up * h, along, side, length, width);
    quad(surface, a - side * w - up * h, side, up, width, height);
    quad(surface, b + side * w - up * h, -side, up, width, height);
}

void Builder::rod(Surface surface, glm::vec3 a, glm::vec3 b, float radius, int sides, bool ends) {
    const glm::vec3 along = glm::normalize(b - a);
    const glm::vec3 side = glm::normalize(glm::cross(along, std::abs(along.y) > .9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0)));
    const glm::vec3 up = glm::cross(side, along);
    // Turned by half a side, so a square rod shows flat sides.
    const auto at = [&](int k) {
        const float t = (float(k) + .5f) * 6.2831853f / float(sides);
        return side * (std::cos(t) * radius) + up * (std::sin(t) * radius);
    };
    for (int k = 0; k < sides; ++k) face(surface, a + at(k), b + at(k), b + at(k + 1), a + at(k + 1), along);
    if (!ends) return;
    for (int k = 1; k + 1 < sides; k += 2) {
        const int last = std::min(k + 2, sides - 1);
        face(surface, b + at(0), b + at(last), b + at(k + 1), b + at(k), side);
        face(surface, a + at(0), a + at(k), a + at(k + 1), a + at(last), side);
    }
}

void Builder::plainer(float error) {
    if (level_ + 1 < groups_.size()) errors_[++level_] = error;
}
void Builder::same(float error) {
    plainer(error);
    same_[level_] = true;
}

Shape Builder::finish() const {
    Shape out;
    for (int s = 0; s < Surfaces; ++s) {
        const Group& g = groups_[0][size_t(s)];
        if (g.indices.empty()) continue;
        const auto base = uint32_t(out.vertices.size());
        Range r{Surface(s), uint32_t(out.indices.size()), uint32_t(g.indices.size())};
        // Its bounds hold every level.
        glm::vec3 low(std::numeric_limits<float>::max()), high(-low);
        for (size_t k = 0; k <= level_; ++k)
            for (const Vertex& v : groups_[k][size_t(s)].vertices) low = glm::min(low, v.position), high = glm::max(high, v.position);
        r.centre = (low + high) * .5f;
        for (size_t k = 0; k <= level_; ++k)
            for (const Vertex& v : groups_[k][size_t(s)].vertices) r.radius = std::max(r.radius, glm::length(v.position - r.centre));
        r.height = high.y - low.y;
        out.vertices.insert(out.vertices.end(), g.vertices.begin(), g.vertices.end());
        for (const uint32_t i : g.indices) out.indices.push_back(base + i);
        for (size_t k = 1; k <= level_; ++k) {
            const Group& plain = groups_[k][size_t(s)];
            LodRange& l = r.lods[k - 1];
            if (same_[k]) {
                // The same vertices once more: only the first level needs indices of its own.
                if (k > 1) l = r.lods[k - 2];
                else {
                    l = {uint32_t(out.lodIndices.size()), uint32_t(g.indices.size())};
                    for (const uint32_t i : g.indices) out.lodIndices.push_back(base + i);
                }
                l.error = errors_[k];
                continue;
            }
            l = {uint32_t(out.lodIndices.size()), uint32_t(plain.indices.size()), errors_[k]};
            const auto first = uint32_t(out.vertices.size());
            out.vertices.insert(out.vertices.end(), plain.vertices.begin(), plain.vertices.end());
            for (const uint32_t i : plain.indices) out.lodIndices.push_back(first + i);
            // A surface that does not show from there leaves one empty triangle,
            // since a level without any would mean there is no such level.
            if (!l.indexCount) l.indexCount = 3, out.lodIndices.insert(out.lodIndices.end(), 3, base);
        }
        out.ranges.push_back(r);
    }
    out.points = points_;
    out.solid = solid_;
    return out;
}

} // namespace be::building::kit
