#pragma once

#include "Modules/World/Mesh/Features.hpp"

// The shape of the ground on a grid fixed to the world. Not part of the
// public interface.
namespace be::world::mesh {

// The ground of one tile: heights at its grid points and one more all round,
// for normals that agree with the neighbours, and what lies on it. Point
// (i, j) counts from the south-west corner, east and north; cell (i, j) has
// it as its corner. Inside, positions are metres east and north.
struct Patch {
    static constexpr int Cells = 32, Points = Cells + 1, Stride = Points + 2;
    int level = 0;
    int64_t ox = 0, oz = 0; // South-west corner, decimetres.
    int64_t step = 0;       // Between points, decimetres.
    std::vector<int32_t> heights; // Centimetres.
    std::vector<int32_t> still;   // Level of the lake or sea at a point, centimetres, or INT32_MIN.
    Features features;
    std::vector<std::vector<uint16_t>> over; // Areas that cover part of a cell, in order.
    bool levelled = false; // Whether the plots have their pads.

    static size_t index(int i, int j) { return size_t((j + 1) * Stride + i + 1); }
    double metres() const { return double(step) / 10; }
    float height(int i, int j) const { return float(heights[index(i, j)]) / 100.0f; }
    glm::vec3 normal(int i, int j) const;
    glm::vec3 position(int i, int j) const { return {float(i * metres()), height(i, j), -float(j * metres())}; }

    // Height of the triangle of the grid that holds a point. Every cell is
    // cut from its south-west to its north-east corner.
    double bare(glm::dvec2) const;
    glm::vec3 slope(glm::dvec2) const; // The normal, smooth between grid points.
    // The area on top at a point, or null for bare ground.
    const Area* area(glm::dvec2) const;
    double lie(const Area* a, glm::dvec2 p) const { return a && a->pad ? a->level : bare(p) + (a ? a->lift : 0); }
    double at(glm::dvec2 p) const { return lie(area(p), p); }
};

inline constexpr double PondDepth = 1.2; // From the water of a pond to its bed.
// A bank built where the ground does not hold a pond, metres: how far it stands
// above the water, and its width. Ponds lie further than that from any plot,
// street or other pond.
inline constexpr double BankHeight = 0.3, BankWidth = 2;
// The mouth of a tunnel, metres: clearance beside the road, how far in it is
// built, its height, and how far beside the road the roof reaches, which
// covers the ground that is cut away there.
inline constexpr double PortalGap = 0.8, PortalDepth = 14, PortalHeight = 5.6, PortalRoof = 5;

// The ground of a tile with its roads. Plots wait for `place`, because their
// height is that of the street at their door, which may lie in another tile.
Patch patch(Generator&, Tile);
// Finds the cells the areas lie in; again after adding any.
void sort(Patch&);

} // namespace be::world::mesh
