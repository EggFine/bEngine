#pragma once

#include <cstdint>

// Integer-only hashing and random numbers for generated content. Every machine
// must build the same world from the same seed, so nothing here uses floating
// point, the standard library's distributions or behaviour the language leaves
// to the implementation.
namespace be::det {

// The SplitMix64 step: a well-mixed 64-bit hash of one value.
constexpr uint64_t hash(uint64_t x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}
static_assert(hash(0) == 0xe220a8397b1dcdafull);

// Seeds form a tree: a child seed for one numbered part of its parent, so a
// change in one branch never disturbs its siblings.
constexpr uint64_t child(uint64_t seed, uint64_t key) { return hash(seed ^ hash(key)); }
// A child seed for a cell of a grid.
constexpr uint64_t child(uint64_t seed, int64_t x, int64_t z) {
    return child(child(seed, uint64_t(x)), uint64_t(z));
}

// A SplitMix64 sequence.
struct Rng {
    uint64_t state;
    constexpr explicit Rng(uint64_t seed) : state(seed) {}
    constexpr uint64_t next() {
        const uint64_t value = hash(state);
        state += 0x9e3779b97f4a7c15ull;
        return value;
    }
    // Roughly uniform in [0, n), for n above zero. The bias of the multiply
    // and shift is below one part in four billion.
    constexpr uint32_t below(uint32_t n) { return uint32_t(((next() >> 32) * n) >> 32); }
    // Roughly uniform in [low, high], both included.
    constexpr int32_t range(int32_t low, int32_t high) { return low + int32_t(below(uint32_t(high - low) + 1)); }
    // True `numerator` times out of `denominator`.
    constexpr bool chance(uint32_t numerator, uint32_t denominator) { return below(denominator) < numerator; }
};

} // namespace be::det
