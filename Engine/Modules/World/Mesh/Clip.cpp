#include "Modules/World/Mesh/Clip.hpp"

namespace be::world::mesh {
namespace {
// Pieces under a square centimetre are dropped, and points closer than a
// tenth of a millimetre to a line lie on it.
constexpr double Sliver = 1e-4, On = 1e-4;
} // namespace

Polygon leftOf(const Polygon& p, glm::dvec2 a, glm::dvec2 b) {
    Polygon out;
    const glm::dvec2 along = (b - a) / glm::length(b - a);
    const auto side = [&](glm::dvec2 q) { return cross(along, q - a); };
    for (size_t k = 0; k < p.size(); ++k) {
        const glm::dvec2 q = p[k], r = p[(k + 1) % p.size()];
        const double s = side(q), t = side(r);
        if (s >= -On) out.push_back(q);
        if ((s > On && t < -On) || (s < -On && t > On)) out.push_back(q + (r - q) * (s / (s - t)));
    }
    return out.size() >= 3 && area(out) > Sliver ? out : Polygon{};
}

Polygon split(const Polygon& p, const Polygon& by, std::vector<Polygon>& rest) {
    // Nothing is cut unless something lies inside, so polygons that only pass
    // near one another stay whole.
    Polygon in = p;
    for (size_t k = 0; k < by.size() && !in.empty(); ++k) in = leftOf(in, by[k], by[(k + 1) % by.size()]);
    if (in.empty()) {
        rest.push_back(p);
        return {};
    }
    Polygon left = p;
    for (size_t k = 0; k < by.size() && !left.empty(); ++k) {
        const glm::dvec2 a = by[k], b = by[(k + 1) % by.size()];
        if (Polygon out = leftOf(left, b, a); !out.empty()) rest.push_back(std::move(out));
        left = leftOf(left, a, b);
    }
    return in;
}

bool contains(const Polygon& p, glm::dvec2 q) {
    for (size_t k = 0; k < p.size(); ++k)
        if (cross(p[(k + 1) % p.size()] - p[k], q - p[k]) < 0) return false;
    return true;
}

} // namespace be::world::mesh
