#include "Modules/BuildingKit/Pieces.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace be::building::kit {
namespace {

// Whether a shell lacks a range of the whole building.
bool lacking(const Instance& i, const Range& r) {
    if (i.furniture >= 0) return true;
    if (i.role == Role::Filled) return r.surface == Surface::Glass;
    if (i.role == Role::Both) return r.surface == Surface::Ceiling; // Under a roof.
    // A shell has the outer faces of every wall.
    return r.surface != Surface::Facade && r.surface != Surface::Plinth;
}

// The storey a range is seen on. A ceiling belongs to the one below its slab,
// and what a stairwell shows, with the highest ceilings over it, to all.
int32_t seenOn(const Building& b, const Instance& i, const Range& r) {
    if (i.well || r.surface == Surface::StairWall) return Wells;
    if (r.surface != Surface::Ceiling) return i.floor;
    const float under = i.position.y - metres(SlabThickness) - .05f;
    int32_t storey = -1;
    for (int32_t k = 0; k < int32_t(b.floors.size()); ++k)
        if (metres(b.floors[size_t(k)].elevation) < under) storey = k;
    return storey + 1 == int32_t(b.floors.size()) ? Wells : storey;
}

// One range of one piece, as it stands in the building.
struct Part {
    const Instance* instance;
    const Range* range;
    glm::vec3 centre;
};

struct Baker {
    const Library& library;
    Interior out;
    std::vector<uint32_t> moved; // Where each vertex of a shape went, for one of its ranges.

    static uint32_t triangles(std::span<const Part> parts) {
        uint32_t n = 0;
        for (const Part& p : parts) n += p.range->indexCount / 3;
        return n;
    }

    // Puts one half of the parts, by where they lie, before the other, and says how many; 0 if all lie in one spot.
    static size_t halves(std::span<Part> parts) {
        glm::vec3 low(std::numeric_limits<float>::max()), high(-low);
        for (const Part& p : parts) low = glm::min(low, p.centre), high = glm::max(high, p.centre);
        const glm::vec3 size = high - low, middle = (low + high) * .5f;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.z >= size.y ? 2 : 1;
        if (size[axis] < .01f) return 0;
        return size_t(std::ranges::stable_partition(parts, [&](const Part& p) { return p.centre[axis] < middle[axis]; }).begin() - parts.begin());
    }

    void append(const Part& p, glm::vec3& low, glm::vec3& high) {
        const Shape& shape = library.shapes()[p.instance->shape];
        const glm::vec2 turn = p.instance->turn;
        moved.assign(shape.vertices.size(), UINT32_MAX);
        for (uint32_t k = p.range->firstIndex; k < p.range->firstIndex + p.range->indexCount; ++k) {
            uint32_t& to = moved[shape.indices[k]];
            if (to == UINT32_MAX) {
                to = uint32_t(out.vertices.size());
                Vertex v = shape.vertices[shape.indices[k]];
                v.position = p.instance->position + rotate(turn, v.position);
                v.normal = rotate(turn, v.normal);
                v.tangent = glm::vec4(rotate(turn, glm::vec3(v.tangent)), v.tangent.w);
                low = glm::min(low, v.position), high = glm::max(high, v.position);
                out.vertices.push_back(v);
            }
            out.indices.push_back(to);
        }
    }

    // Neighbours follow each other, so a renderer that culls short runs of
    // triangles finds each run in one place.
    void lay(std::span<Part> parts, glm::vec3& low, glm::vec3& high) {
        const size_t n = triangles(parts) > RunTriangles ? halves(parts) : 0;
        if (!n) {
            for (const Part& p : parts) append(p, low, high);
            return;
        }
        lay(parts.first(n), low, high);
        lay(parts.subspan(n), low, high);
    }

    void bake(Surface surface, std::span<Part> parts) {
        glm::vec3 from(std::numeric_limits<float>::max()), to(-from);
        for (const Part& p : parts) from = glm::min(from, p.centre), to = glm::max(to, p.centre);
        const glm::vec3 size = to - from;
        if (std::max({size.x, size.y, size.z}) > Interior::Span || triangles(parts) > Interior::Triangles)
            if (const size_t n = halves(parts)) {
                bake(surface, parts.first(n));
                bake(surface, parts.subspan(n));
                return;
            }
        Range r;
        r.surface = surface;
        r.firstIndex = uint32_t(out.indices.size());
        glm::vec3 low(std::numeric_limits<float>::max()), high(-low);
        const size_t first = out.vertices.size();
        lay(parts, low, high);
        r.indexCount = uint32_t(out.indices.size()) - r.firstIndex;
        r.centre = (low + high) * .5f;
        for (size_t k = first; k < out.vertices.size(); ++k) r.radius = std::max(r.radius, glm::length(out.vertices[k].position - r.centre));
        r.height = high.y - low.y;
        out.ranges.push_back(r);
    }

    static constexpr uint32_t RunTriangles = 128;
};

} // namespace

Interior interior(const Library& library, const Building& building, std::span<const Instance> whole, int32_t storey) {
    std::array<std::vector<Part>, size_t(Surfaces)> parts;
    for (const Instance& i : whole)
        for (const Range& r : library.shapes()[i.shape].ranges)
            if (lacking(i, r) && seenOn(building, i, r) == storey)
                parts[size_t(r.surface)].push_back({&i, &r, i.position + rotate(i.turn, r.centre)});
    Baker baker{library, {}, {}};
    for (size_t s = 0; s < parts.size(); ++s)
        if (!parts[s].empty()) baker.bake(Surface(s), parts[s]);
    return std::move(baker.out);
}

Solid solid(const Library& library, std::span<const Instance> pieces, int32_t storey) {
    Solid out;
    for (const Instance& i : pieces) {
        if (i.floor != storey) continue;
        const Shape& shape = library.shapes()[i.shape];
        const auto first = uint32_t(out.points.size());
        for (const glm::vec3& p : shape.points) out.points.push_back(i.position + rotate(i.turn, p));
        for (const uint32_t k : shape.solid) out.triangles.push_back(first + k);
    }
    return out;
}

} // namespace be::building::kit
