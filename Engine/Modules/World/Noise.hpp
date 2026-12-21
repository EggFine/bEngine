#pragma once

#include "Core/Deterministic.hpp"
#include "Modules/World/Coord.hpp"

#include <cstdint>

// Integer value noise. Every step is integer arithmetic on decimetre
// positions, so any machine samples the same value at the same place.
namespace be::world {

// Fixed point with 16 fraction bits: One is 1.0.
inline constexpr int32_t One = 1 << 16;

constexpr int32_t smooth(int32_t t) { // 3t^2 - 2t^3 in fixed point.
    const int64_t t2 = (int64_t(t) * t) >> 16;
    return int32_t((t2 * (3 * int64_t(One) - 2 * int64_t(t))) >> 16);
}
constexpr int32_t lerp(int32_t a, int32_t b, int32_t t) { return a + int32_t((int64_t(b - a) * t) >> 16); }

// A lattice value in [-One, One).
constexpr int32_t lattice(uint64_t seed, int64_t x, int64_t z) {
    return int32_t(det::child(seed, x, z) >> 47) - One;
}

// Smooth noise in [-One, One] with features about `cell` decimetres apart.
constexpr int32_t valueNoise(uint64_t seed, int64_t gx, int64_t gz, int64_t cell) {
    const int64_t ix = floorDiv(gx, cell), iz = floorDiv(gz, cell);
    const int32_t fx = smooth(int32_t((gx - ix * cell) * One / cell));
    const int32_t fz = smooth(int32_t((gz - iz * cell) * One / cell));
    const int32_t a = lerp(lattice(seed, ix, iz), lattice(seed, ix + 1, iz), fx);
    const int32_t b = lerp(lattice(seed, ix, iz + 1), lattice(seed, ix + 1, iz + 1), fx);
    return lerp(a, b, fz);
}

// Octaves of value noise, each half the size and half the weight of the one
// before, normalised back to [-One, One].
constexpr int32_t fractal(uint64_t seed, int64_t gx, int64_t gz, int64_t cell, int octaves) {
    int64_t sum = 0, total = 0, weight = One;
    for (int i = 0; i < octaves && cell > 1; ++i, cell /= 2, weight /= 2) {
        sum += int64_t(valueNoise(det::child(seed, uint64_t(i)), gx, gz, cell)) * weight;
        total += weight;
    }
    return total ? int32_t(sum / total) : 0;
}

constexpr int32_t clampFixed(int64_t v, int64_t low, int64_t high) {
    return int32_t(v < low ? low : v > high ? high : v);
}

} // namespace be::world
