#pragma once

#include <cstdint>

// Procedural buildings: structure, floor plans and components generated from a
// seed, with a semantic model that navigation, AI, narrative and collapse
// share. Pure logic with integer decisions, so every machine generates the
// same building.
namespace be::building {

// Raised whenever the same seed would generate a different building. Saved
// worlds store changes against generated content and depend on it.
inline constexpr uint32_t GeneratorVersion = 0;
uint32_t generatorVersion();

} // namespace be::building
