#pragma once

#include <cstdint>

// World layout: regions, terrain, settlements, roads, rail and rivers of an
// unbounded world, generated from a seed at several scales. Any tile can be
// generated alone and still meets its neighbours. Pure logic with integer
// decisions, so every machine generates the same world.
namespace be::world {

// Raised whenever the same seed would generate a different world. Saved
// worlds store changes against generated content and depend on it.
inline constexpr uint32_t GeneratorVersion = 0;
uint32_t generatorVersion();

} // namespace be::world
