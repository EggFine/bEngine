#pragma once

#include <cstdint>

// Character motion from recorded clips: a compact clip library, transitions
// without pops, and matching that picks the frame which best continues the
// current pose towards where the character is going.
namespace be::motion {

// Raised whenever the file format of a clip library changes.
inline constexpr uint32_t LibraryVersion = 0;
uint32_t libraryVersion();

} // namespace be::motion
