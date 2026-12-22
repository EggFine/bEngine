#pragma once
#include <cstdint>
#include <span>
namespace be {
inline constexpr uint32_t CloudFieldSize=128,CloudFieldLevels=8;
// RGBA8 volume. Red is gradient fBm, GBA are inverted Worley octaves.
// Values are sampled at texel centres and tile independently on each axis.
// All mip levels, the largest first.
std::span<const uint8_t> cloudFieldTexels();
}
