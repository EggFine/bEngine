#pragma once

#include "Modules/World/World.hpp"

#include <vector>

namespace be::world {

// The cheapest line from one point to another over the terrain: least-cost
// search on a lattice fixed to the world, with costs for length, climbing,
// grades over the limit and water. Integer costs and fixed tie-breaking, so
// every machine finds the same line.
// `keyA` and `keyB` are the settlements it joins: it may cross their
// districts, and goes round those of every other town.
std::vector<LinkPoint> route(Generator&, LinkKind, int64_t ax, int64_t az, int64_t bx, int64_t bz, uint64_t keyA, uint64_t keyB);

// Straightens a lattice path where the ground allows and rounds its bends.
std::vector<LinkPoint> smooth(Generator&, LinkKind, std::vector<LinkPoint> path, uint64_t keyA, uint64_t keyB);

// Surface heights within the grade limit, bridges over water and tunnels
// under high ground for a line of points. Stretches flagged Streets stay so.
std::vector<LinkPoint> profile(Generator&, LinkKind, std::vector<LinkPoint> points);

// How deep below the ground a line may run before it is a tunnel, and how
// high a bridge deck stands over the water. Centimetres.
inline constexpr int32_t TunnelDepth = 1500, BridgeClearance = 300;

// Whether a straight stretch meets water: Culvert for a small stream only,
// Bridge for any bigger water, 0 for none.
uint8_t overWater(Generator&, const LinkPoint& a, const LinkPoint& b);

} // namespace be::world
