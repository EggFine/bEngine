#include "Modules/BuildingKit/Builder.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace be::building::kit {
namespace {
constexpr float Least = 1e-5f; // Metres. Anything thinner is no surface.
bool panelEdges(Surface s) {
    return s == Surface::Timber || s == Surface::Board || s == Surface::DoorWood ||
           s == Surface::Appliance || s == Surface::Steel || s == Surface::DoorSteel ||
           s == Surface::Railing || s == Surface::Pipe || s == Surface::Shutter || s == Surface::Grille;
}
}

void Builder::face(Surface surface, glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, glm::vec3 right) {
    const glm::vec3 cross = glm::cross(c - a, d - b);
    if (glm::length(cross) < Least * Least) return;
    right = turn * right;
    const glm::vec3 normal = turn * glm::normalize(cross), up = glm::cross(normal, right);
    const glm::vec3 corners[] = {at + turn * a, at + turn * b, at + turn * c, at + turn * d};
    if (drawn) {
        Group& g = groups_[level_][size_t(surface)];
        const auto base = uint32_t(g.vertices.size());
        for (const glm::vec3& p : corners) {
            Vertex v{p, normal, glm::vec4(tint, cover)};
            v.uv = {glm::dot(p, right), -glm::dot(p, up)};
            v.tangent = glm::vec4(right, 1);
            v.uv1 = panelEdges(surface) || surface == Surface::Textile ? glm::vec2(-1) : v.uv;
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

void Builder::stain(const std::array<glm::vec3, 4>& c, const std::array<float, 4>& cover, glm::vec3 right) {
    auto& all = groups_[level_][size_t(Surface::Stain)].vertices;
    const size_t first = all.size();
    const bool stopped = std::exchange(solid, false);
    face(Surface::Stain, c[0], c[1], c[2], c[3], right);
    solid = stopped;
    for (size_t k = first; k < all.size(); ++k) all[k].color.a = cover[k - first];
}

void Builder::quad(Surface surface, glm::vec3 corner, glm::vec3 right, glm::vec3 up, float width, float height) {
    if (width < Least || height < Least) return;
    auto& vertices = groups_[level_][size_t(surface)].vertices;
    const auto first = vertices.size();
    face(surface, corner, corner + right * width, corner + right * width + up * height, corner + up * height, right);
    if (panelEdges(surface) && vertices.size() == first + 4) {
        static constexpr glm::vec2 corners[] = {{0,0}, {1,0}, {1,1}, {0,1}};
        for (size_t i = 0; i < 4; ++i) vertices[first+i].uv1 = corners[i];
    }
}

void Builder::stop(glm::vec3 low, glm::vec3 high, uint32_t sides) {
    const bool drew = std::exchange(drawn, false), stopped = std::exchange(solid, true);
    box(Surface::Concrete, low, high, sides);
    drawn = drew, solid = stopped;
}

void Builder::stop(glm::vec3 edge, glm::vec3 right, glm::vec3 down, float width, float length, float thick) {
    const bool drew = std::exchange(drawn, false), stopped = std::exchange(solid, true);
    const glm::vec3 x = right * width, z = down * length, y = glm::cross(right, down) * thick; // y leads into the slab.
    const auto side = [&](glm::vec3 corner, glm::vec3 across, glm::vec3 up) {
        face(Surface::Concrete, corner, corner + across, corner + across + up, corner + up, glm::normalize(across));
    };
    side(edge + z, x, -z);
    side(edge + y, x, z);
    side(edge + z + y, x, -y);
    side(edge + x + y, -x, -y);
    side(edge + y, z, -y);
    side(edge + x + z + y, -z, -y);
    drawn = drew, solid = stopped;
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

void Builder::soft(Surface surface, const std::array<glm::vec3, 4>& p, const std::array<glm::vec3, 4>& n, glm::vec3 right,
                   const std::array<glm::vec3, 4>& tints, const std::array<glm::vec2, 4>* pattern) {
    const glm::vec3 cross = glm::cross(p[2] - p[0], p[3] - p[1]);
    if (!drawn || glm::length(cross) < Least * Least) return;
    Group& g = groups_[level_][size_t(surface)];
    const auto base = uint32_t(g.vertices.size());
    const glm::vec3 up = glm::cross(glm::normalize(cross), right);
    const size_t corners = p[2] == p[3] ? 3 : 4;
    for (size_t k = 0; k < corners; ++k) {
        Vertex v{at + turn * p[k], turn * n[k], glm::vec4(tints[k], 1)};
        v.uv = {glm::dot(p[k], right), -glm::dot(p[k], up)};
        const glm::vec3 level = right - n[k] * glm::dot(right, n[k]);
        v.tangent = glm::vec4(turn * (glm::length(level) > .01f ? glm::normalize(level) : up), 1);
        v.uv1 = panelEdges(surface) || surface == Surface::Textile ? glm::vec2(-1) : v.uv;
        if (pattern) v.uv1 = (*pattern)[k];
        g.vertices.push_back(v);
    }
    for (const uint32_t k : {0u, 1u, 2u}) g.indices.push_back(base + k);
    if (corners == 4)
        for (const uint32_t k : {0u, 2u, 3u}) g.indices.push_back(base + k);
}

void Builder::pad(Surface surface, glm::vec3 low, glm::vec3 high, float round) {
    const glm::vec3 size = high - low, middle = (low + high) * .5f;
    const float r = std::min(round, std::min({size.x, size.y, size.z}) * .49f);
    const glm::vec3 half = size * .5f;
    static constexpr glm::vec3 axes[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    // On the face across axis `a`, its corner towards the signs given.
    const auto at = [&](int a, glm::vec3 sign) { return middle + sign * (half - glm::vec3(r)) + axes[a] * sign * r; };
    const auto emit = [&](std::array<glm::vec3, 4> p, std::array<glm::vec3, 4> n, glm::vec3 out, glm::vec3 right) {
        if (glm::dot(glm::cross(p[2] - p[0], p[3] - p[1]), out) < 0) {
            const size_t other = p[2] == p[3] ? 0 : 3;
            std::swap(p[1], p[other]);
            std::swap(n[1], n[other]);
        }
        soft(surface, p, n, right);
    };
    for (int a = 0; a < 3; ++a) {
        const int u = (a + 1) % 3, v = (a + 2) % 3;
        for (const float s : {-1.f, 1.f}) {
            const glm::vec3 n = axes[a] * s;
            const auto corner = [&](float x, float y) { return at(a, n + axes[u] * x + axes[v] * y); };
            emit({corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, 1)}, {n, n, n, n}, n, a == 1 ? axes[0] : glm::cross(axes[1], n));
            // The rounding between this face and the next, along the third axis.
            for (const float t : {-1.f, 1.f}) {
                const glm::vec3 m = axes[u] * t, i = n + m - axes[v], j = n + m + axes[v];
                emit({at(a, i), at(u, i), at(u, j), at(a, j)}, {n, m, m, n}, n + m, axes[v]);
            }
        }
    }
    for (int k = 0; k < 8; ++k) {
        const glm::vec3 s(k & 1 ? 1 : -1, k & 2 ? 1 : -1, k & 4 ? 1 : -1);
        emit({at(0, s), at(1, s), at(2, s), at(2, s)}, {axes[0] * s, axes[1] * s, axes[2] * s, axes[2] * s}, s,
             glm::normalize(glm::cross(axes[1], s)));
    }
}

void Builder::lathe(Surface surface, glm::vec3 centre, std::span<const glm::vec2> profile, int sides, glm::vec2 oval) {
    // Its outside where the profile goes up.
    const auto normal = [&](size_t segment) {
        const glm::vec2 along = profile[segment + 1] - profile[segment];
        return glm::normalize(glm::vec2(along.y, -along.x));
    };
    // Smooth where the profile bends little, sharp where it turns a corner.
    const auto blended = [&](size_t segment, bool end) {
        const glm::vec2 own = normal(segment);
        if (end ? segment + 2 >= profile.size() : segment == 0) return own;
        const glm::vec2 next = normal(end ? segment + 1 : segment - 1);
        return glm::dot(own, next) > .55f ? glm::normalize(own + next) : own;
    };
    const auto way = [&](int k) {
        const float t = float(k % sides) * 6.2831853f / float(sides);
        return glm::vec2(std::cos(t), -std::sin(t));
    };
    for (size_t i = 0; i + 1 < profile.size(); ++i) {
        const glm::vec2 p = profile[i], q = profile[i + 1], n = blended(i, false), m = blended(i, true);
        for (int k = 0; k < sides; ++k) {
            const glm::vec2 a = way(k), b = way(k + 1), c = glm::normalize(a + b);
            const auto point = [&](glm::vec2 w, glm::vec2 r) { return centre + glm::vec3(w.x * r.x * oval.x, r.y, w.y * r.x * oval.y); };
            const auto out = [&](glm::vec2 w, glm::vec2 l) { return glm::normalize(glm::vec3(w.x * l.x / oval.x, l.y, w.y * l.x / oval.y)); };
            const glm::vec3 right(c.y, 0, -c.x);
            if (q.x < Least) soft(surface, {point(a, p), point(b, p), point(b, q), point(b, q)}, {out(a, n), out(b, n), out(c, m), out(c, m)}, right);
            else if (p.x < Least) soft(surface, {point(a, p), point(b, q), point(a, q), point(a, q)}, {out(c, n), out(b, m), out(a, m), out(a, m)}, right);
            else soft(surface, {point(a, p), point(b, p), point(b, q), point(a, q)}, {out(a, n), out(b, n), out(b, m), out(a, m)}, right);
        }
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
