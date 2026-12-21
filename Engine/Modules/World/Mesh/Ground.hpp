#pragma once

#include "Modules/World/Mesh/Mesh.hpp"

// The shape of the ground on a grid fixed to the world. Not part of the
// public interface.
namespace be::world::mesh {

// The ground under one tile: heights at its grid points and one more all
// round, for normals that agree with the neighbours. Point (i, j) counts from
// the south-west corner, east and north; cell (i, j) has it as its corner.
struct Patch {
    static constexpr int Cells = 32, Points = Cells + 1, Stride = Points + 2;
    int64_t ox = 0, oz = 0; // South-west corner, decimetres.
    int64_t step = 0;       // Between points, decimetres.
    std::vector<int32_t> heights; // Centimetres.

    static size_t index(int i, int j) { return size_t((j + 1) * Stride + i + 1); }
    float height(int i, int j) const { return float(heights[index(i, j)]) / 100.0f; }
    glm::vec3 normal(int i, int j) const;
    glm::vec3 position(int i, int j) const {
        const float metres = float(step) / 10.0f;
        return {float(i) * metres, height(i, j), -float(j) * metres};
    }
    // Height of the two triangles of the cell that holds a point, metres from
    // the corner. Every cell is cut from its south-west to its north-east corner.
    float at(float east, float north) const;
};

Patch patch(Generator&, Tile);

// Height of the shaped ground at one grid point, centimetres.
int32_t shaped(Generator&, int64_t gx, int64_t gz);

} // namespace be::world::mesh
