#pragma once

#include "Modules/World/Coord.hpp"

#include <array>
#include <cstdint>
#include <string_view>
#include <unordered_map>

// World layout: regions, terrain, settlements, roads, rail and rivers of an
// unbounded world, generated from a seed at several scales. Any tile can be
// generated alone and still meets its neighbours. Pure logic with integer
// decisions, so every machine generates the same world.
namespace be::world {

// Raised whenever the same seed would generate a different world. Saved
// worlds store changes against generated content and depend on it.
inline constexpr uint32_t GeneratorVersion = 1;
uint32_t generatorVersion();

enum class Region : uint8_t { Sea, NewCity, OldCity, Town, Suburb, Wasteland, Jungle };
inline constexpr int RegionCount = 7;
std::string_view name(Region);

// The coarsest layer: one site per region cell, a few kilometres apart. Each
// point belongs to the region of its nearest site.
inline constexpr int64_t RegionCell = 3072 * Decimetres;

struct Site {
    int64_t gx = 0, gz = 0; // Decimetres from the origin.
    Region region = Region::Sea;
    int32_t urban = 0;      // How built-up the area is, fixed point in [-One, One].
};

// Heights are whole centimetres above sea level.
inline constexpr int32_t SampleSpacing = 4 * Decimetres;
inline constexpr int32_t ChunkSamples = ChunkSize / SampleSpacing + 1; // Edges are shared with neighbours.

struct ChunkTerrain {
    ChunkPos pos;
    std::array<int32_t, ChunkSamples * ChunkSamples> height{};
    std::array<Region, ChunkSamples * ChunkSamples> region{};
    int32_t at(int x, int z) const { return height[size_t(z * ChunkSamples + x)]; }
    friend bool operator==(const ChunkTerrain&, const ChunkTerrain&) = default;
};

// What a point of the world looks like at the coarse scale.
struct Sample {
    Region region = Region::Sea;
    int32_t height = 0;  // Centimetres.
    int32_t rugged = 0;  // Fixed point weight of hills and mountains, low in towns.
    int64_t edge = 0;    // Decimetres to the nearest region boundary.
};

// Generates the world of one seed. Caches what it has computed, so asking for
// a place twice is cheap, but the result never depends on what was asked
// before. Not thread safe: give each thread its own generator.
class Generator {
public:
    explicit Generator(uint64_t seed) : seed_(seed) {}
    uint64_t seed() const { return seed_; }

    const Site& site(int64_t cellX, int64_t cellZ);
    Sample sample(int64_t gx, int64_t gz);
    Sample sample(const WorldPos& p) { return sample(p.gx(), p.gz()); }
    ChunkTerrain terrain(ChunkPos);

private:
    uint64_t seed_;
    std::unordered_map<uint64_t, Site> sites_;
};

} // namespace be::world
