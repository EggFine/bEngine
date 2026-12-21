#pragma once

#include "Scene/Mesh.hpp"
#include <span>
#include <vector>

namespace be {

// Placed parts baked into geometry of their own, one part for each material
// and draw state: a distant shell of a block of buildings, say, uploaded with
// Renderer::addChunk. Vertices are transformed the way placed parts are
// drawn, then stored relative to the shell's centre, which becomes the pivot
// of every part, so precision does not depend on where in the world it is.
// Parts without bounds are left out. Each part bakes its LOD `level`, or the
// finest one it has below it; zero is full detail. A positive `error`, in
// metres, then simplifies each merged part as far as that error allows,
// across the borders between the source parts and dropping pieces smaller
// than it: a shell seen from far away needs no more. Ranges index `indices`.
struct MergedGeometry {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<DrawRange> parts;
};
MergedGeometry mergePlaced(const Mesh& source, std::span<const DrawRange> parts, uint32_t level, float drawDistance,
                           float error = 0);

} // namespace be
