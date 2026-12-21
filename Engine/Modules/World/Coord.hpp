#pragma once

#include <cstdint>

// World positions are a chunk number plus a position inside the chunk, never
// one large floating point number: the world has no edge, and every machine
// must agree on every position to the last unit.
namespace be::world {

// Lengths are whole decimetres. A chunk is 64 m on a side.
inline constexpr int32_t Decimetres = 10;
inline constexpr int32_t ChunkMetres = 64;
inline constexpr int32_t ChunkSize = ChunkMetres * Decimetres;

// Division rounding towards minus infinity, so negative positions fall in the
// chunk to their west or south like positive ones fall to their east.
constexpr int64_t floorDiv(int64_t a, int64_t b) {
    const int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
constexpr int64_t floorMod(int64_t a, int64_t b) { return a - floorDiv(a, b) * b; }

struct ChunkPos {
    int32_t x = 0, z = 0;
    friend constexpr bool operator==(ChunkPos, ChunkPos) = default;
};

// X grows east, Z grows north.
struct WorldPos {
    ChunkPos chunk;
    int32_t x = 0, z = 0; // Decimetres inside the chunk, in [0, ChunkSize).
    friend constexpr bool operator==(const WorldPos&, const WorldPos&) = default;

    // Decimetres from the world origin. Fits 64 bits for any chunk number, so
    // generation can work on it with plain integer arithmetic.
    constexpr int64_t gx() const { return int64_t(chunk.x) * ChunkSize + x; }
    constexpr int64_t gz() const { return int64_t(chunk.z) * ChunkSize + z; }
    static constexpr WorldPos at(int64_t gx, int64_t gz) {
        return {{int32_t(floorDiv(gx, ChunkSize)), int32_t(floorDiv(gz, ChunkSize))},
                int32_t(floorMod(gx, ChunkSize)), int32_t(floorMod(gz, ChunkSize))};
    }
    constexpr WorldPos moved(int64_t dx, int64_t dz) const { return at(gx() + dx, gz() + dz); }
};
static_assert(WorldPos::at(-1, ChunkSize).chunk == ChunkPos{-1, 1});
static_assert(WorldPos::at(-1, 0).x == ChunkSize - 1);

} // namespace be::world
