#pragma once

#include "Modules/World/World.hpp"

#include <vector>

namespace be::world {

// The cheapest line from one point to another over the terrain: least-cost
// search on a lattice fixed to the world, with costs for length, climbing,
// grades over the limit and water. Integer costs and fixed tie-breaking, so
// every machine finds the same line.
std::vector<LinkPoint> route(Generator&, LinkKind, int64_t ax, int64_t az, int64_t bx, int64_t bz);

// Straightens a lattice path where the ground allows and rounds its bends.
std::vector<LinkPoint> smooth(Generator&, LinkKind, std::vector<LinkPoint> path);

// Surface heights within the grade limit, bridges over water and tunnels
// under high ground for a line of points.
std::vector<LinkPoint> profile(Generator&, LinkKind, std::vector<LinkPoint> points);

} // namespace be::world
