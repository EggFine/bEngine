#pragma once

#include "Core/Deterministic.hpp"
#include "Modules/World/Coord.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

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

constexpr int64_t Metre = Decimetres;
constexpr int32_t fixed(int numerator, int denominator) { return int32_t(int64_t(One) * numerator / denominator); }

constexpr uint64_t cellKey(int64_t x, int64_t z) { return (uint64_t(uint32_t(x)) << 32) | uint32_t(z); }

// The whole part of a square root. At run time the processor's square root is
// only the first guess: integers correct it, so the result is exact and the
// same on every machine.
constexpr uint64_t isqrt(uint64_t v) {
    if (!std::is_constant_evaluated()) {
        constexpr uint64_t most = 0xFFFFFFFF;
        uint64_t r = std::min(uint64_t(std::sqrt(double(v))), most);
        while (r * r > v) --r;
        while (r < most && (r + 1) * (r + 1) <= v) ++r;
        return r;
    }
    uint64_t r = 0, bit = uint64_t(1) << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return r;
}
static_assert(isqrt(99) == 9 && isqrt(100) == 10);

// A direction as a vector of length `Unit`, true to one part in ten thousand
// even for sides a few metres long: the length is taken in 256ths.
constexpr void direction(int64_t dx, int64_t dz, int64_t& ux, int64_t& uz) {
    const int64_t len = int64_t(isqrt(uint64_t(dx * dx + dz * dz) << 16));
    ux = len ? dx * 256 * (1 << 14) / len : 1 << 14, uz = len ? dz * 256 * (1 << 14) / len : 0;
}

// The radius of the town whose site lies in a region cell, decimetres.
int32_t townRadius(uint64_t seed, int64_t cellX, int64_t cellZ);

// Coarse terrain fields that several layers read.
int32_t continent(uint64_t seed, int64_t gx, int64_t gz);
int32_t mountainMask(uint64_t seed, int64_t gx, int64_t gz);
int32_t valleyNoise(uint64_t seed, int64_t gx, int64_t gz); // Zero along the floors of the broad valleys.

// The height of the ground before water shapes it is, in centimetres,
//   baseHeight + valleyHeight + (hillHeight * ruggedness >> 16).
// The second is never negative and the third no less than LowestHill, so a
// lower bound is known early.
inline constexpr int64_t LowestHill = -2000;
int64_t baseHeight(uint64_t seed, int64_t gx, int64_t gz);
int64_t valleyHeight(uint64_t seed, int64_t gx, int64_t gz, int32_t rugged, int32_t& valley); // Also Sample::valley.
int64_t hillHeight(uint64_t seed, int64_t gx, int64_t gz, int64_t mask);                      // By the mountain mask.

constexpr int32_t clampFixed(int64_t v, int64_t low, int64_t high) {
    return int32_t(v < low ? low : v > high ? high : v);
}

} // namespace be::world
