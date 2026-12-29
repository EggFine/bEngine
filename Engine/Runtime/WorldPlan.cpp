#include "Runtime/WorldRuntime.hpp"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace be {
ledger::Origin worldOrigin(uint64_t seed) {
    return {seed, world::generatorVersion(), building::generatorVersion()};
}

world::ChunkPos worldChunk(glm::dvec3 p) {
    auto axis = [](double metres) {
        const double chunk = std::floor(metres / world::ChunkMetres);
        if (!(chunk >= INT32_MIN && chunk <= INT32_MAX)) throw std::out_of_range("Position outside world");
        return int32_t(chunk);
    };
    if (!std::isfinite(p.y)) throw std::invalid_argument("Invalid altitude");
    return {axis(p.x), axis(-p.z)};
}

std::vector<WorldRequest> planWorld(const WorldOptions& o, glm::dvec3 p, glm::dvec3 velocity) {
    using namespace world::mesh;
    if (!(o.viewDistance > 0 && o.viewDistance <= 32768 && o.interiorDistance >= 0 &&
          o.simulationDistance >= o.interiorDistance && o.detailDistance >= o.simulationDistance &&
          o.mediumDistance >= o.detailDistance && std::isfinite(o.mediumDistance) &&
          o.predictionSeconds >= 0 && o.predictionSeconds <= 60 && o.maxTiles && o.maxTiles <= 65536))
        throw std::invalid_argument("Invalid streaming distances or capacity");
    const auto focus = worldChunk(p);
    const glm::dvec2 here{p.x, -p.z};
    auto lead = glm::dvec2(velocity.x, -velocity.z) * double(o.predictionSeconds);
    const double length = glm::length(lead);
    if (!std::isfinite(length)) throw std::invalid_argument("Invalid streaming velocity");
    if (length > o.viewDistance * .5) lead *= (o.viewDistance * .5 / length);
    const auto ahead = here + lead;
    struct Choice { WorldRequest request; double score; };
    std::vector<Choice> candidates;
    // Tile coordinates are unique, so the tie-break makes this a total
    // order. A discarded candidate can never re-enter the top maxTiles.
    const auto nearer = [](const Choice& a, const Choice& b) {
        const auto& x = a.request.tile;
        const auto& y = b.request.tile;
        return std::tie(a.score, x.level, x.z, x.x) < std::tie(b.score, y.level, y.z, y.x);
    };
    const auto trim = [&] {
        if (candidates.size() <= o.maxTiles) return;
        std::nth_element(candidates.begin(), candidates.begin() + o.maxTiles, candidates.end(), nearer);
        candidates.resize(o.maxTiles);
    };
    const size_t batch = std::max<size_t>(256, 2 * o.maxTiles);
    candidates.reserve(std::min<size_t>(o.maxTiles, 1024));
    const auto visit = [&](auto&& self, Tile tile) -> void {
        const auto c = tile.origin();
        const glm::dvec2 low = glm::dvec2(c.x, c.z) * double(world::ChunkMetres);
        const auto high = low + double(tile.size());
        const auto distance = [&](glm::dvec2 point) { return glm::length(point - glm::clamp(point, low, high)); };
        const double d = distance(here), predicted = distance(ahead);
        if (std::min(d, predicted) > o.viewDistance) return;
        // Subdivide aligned parents as a whole. No overlapping coarse and
        // fine leaves, even at a negative chunk number.
        if (tile.level && std::min(d, predicted) <= (tile.level == 2 ? o.mediumDistance : o.detailDistance)) {
            for (int z = 0; z < 4; ++z)
                for (int x = 0; x < 4; ++x)
                    self(self, {tile.level - 1, tile.x * 4 + x, tile.z * 4 + z});
            return;
        }
        const bool current = tile.level == 0 && c == focus;
        const bool solid = current || (tile.level == 0 && d <= o.simulationDistance);
        const bool inside = solid && o.interiorDistance > 0 && d <= o.interiorDistance;
        const double rank = current ? -1. : solid ? d : o.viewDistance + std::min(d, predicted + 8.);
        candidates.push_back({{tile, solid, inside}, rank});
        if (candidates.size() == batch) trim();
    };
    const auto middle = tileAt(focus, 2);
    const int radius = int(std::ceil(1.5 * o.viewDistance / middle.size()));
    for (int64_t z = int64_t(middle.z) - radius; z <= int64_t(middle.z) + radius; ++z)
        for (int64_t x = int64_t(middle.x) - radius; x <= int64_t(middle.x) + radius; ++x) {
            if (x < INT32_MIN / Span[2] || x > INT32_MAX / Span[2] || z < INT32_MIN / Span[2] || z > INT32_MAX / Span[2]) continue;
            visit(visit, {2, int32_t(x), int32_t(z)});
        }
    trim();
    std::sort(candidates.begin(), candidates.end(), nearer);
    std::vector<WorldRequest> plan;
    plan.reserve(candidates.size());
    for (const auto& choice : candidates) plan.push_back(choice.request);
    return plan;
}
size_t WorldPage::bytes() const {
    size_t lighting = 0;
    for (const auto& room : rooms) lighting += room.words.size() * sizeof(uint32_t) + 64;
    return lighting + vertices.size() * sizeof(Vertex) + (indices.size() + lodIndices.size()) * sizeof(uint32_t) + parts.size() * sizeof(DrawRange);
}
size_t WorldTile::bytes() const {
    size_t n = 0;
    for (const auto& p : pages) n += p.bytes();
    return n;
}
} // namespace be
