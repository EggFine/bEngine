#pragma once

#include "Modules/World/Mesh/Mesh.hpp"

#include <span>
#include <unordered_map>

// Collects triangles by surface and lays them out as one tile. Not part of
// the public interface.
namespace be::world::mesh {

class Assembler {
public:
    // A vertex that several triangles of a surface share, under a key the
    // caller chooses; grid points use their number.
    template<class MakeVertex> uint32_t shared(Surface s, bool solid, uint64_t key, MakeVertex make) {
        auto& g = group(s, solid);
        const auto [it, added] = g.known.try_emplace(key, uint32_t(g.vertices.size()));
        if (added) g.vertices.push_back(make());
        return it->second;
    }
    uint32_t loose(Surface, bool solid, const Vertex&);
    // Counter-clockwise seen from the visible side.
    void triangle(Surface, bool solid, uint32_t a, uint32_t b, uint32_t c);
    // A flat face with its own vertices and a normal of its own.
    void face(Surface, bool solid, std::span<const glm::vec3> corners);

    void finish(TileMesh&) const;

private:
    struct Group {
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
        std::unordered_map<uint64_t, uint32_t> known;
    };
    Group& group(Surface s, bool solid) { return groups_[size_t(s) * 2 + (solid ? 1 : 0)]; }
    std::array<Group, size_t(Surfaces) * 2> groups_;
};

} // namespace be::world::mesh
