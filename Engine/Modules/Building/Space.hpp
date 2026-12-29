#pragma once

#include "Modules/Building/Building.hpp"
#include "Modules/Building/Sizes.hpp"

#include <span>

// Room clearances that furniture placement and the validator share, so both
// judge a plan by exactly the same geometry.
namespace be::building {

// People need a square this wide to pass, and more to do it in a hurry;
// furniture keeps a strip this deep clear on its use side.
inline constexpr int32_t Passage = size::Way;
// Furniture keeps this far from wall centre lines: half a brick wall rounded
// up to the grid, so every box and strip lies on the grid.
inline constexpr int32_t ClearInset = 200;

struct FurnitureSpec {
    int32_t width = 0, depth = 0; // Along the wall it stands against, and out from it.
    int32_t access = Passage;     // Clear strip on the use side.
    bool tall = false;            // Blocks a window behind it.
};
FurnitureSpec spec(FurnitureType);

// Floor area furniture may use: the room inset by `ClearInset` on every side,
// slightly small beside thin partitions, never too big.
Rect clearBox(const Room&);
Rect grow(Rect, int32_t by);
// The strip a person stands in to use the item.
Rect accessStrip(const Furniture&);
// The ground a door needs on the room's side: the leaf's sweep when it swings
// in, else a strip for stepping through.
Rect doorZone(const Floor&, const Door&, int32_t room);
// Whether a single leaf hangs from the end of its door nearer the start of the
// wall. It stands open beside the wall there, unless that would put it before
// another door of the room. Stairwells have their own way.
bool hungFromStart(const Floor&, int32_t door, int32_t room);
// Whether one of the two leaves of a double door stands before another door of
// the room it opens into.
bool standsBefore(const Floor&, int32_t door, int32_t other, int32_t room);
// A window's span across the thickness of its wall.
Rect windowBand(const Floor&, const Window&);
// The span may include the item itself. Other items with identical
// geometry still collide. Check that the item fits its room:
// inside the clear box with its strip, off door zones, shafts, columns and
// other items and their strips, and not tall in front of a window.
bool fits(const Floor&, const Furniture& item, std::span<const Furniture> others, std::span<const Rect> shafts);
// True when the room's doors and the use strips of its furniture all connect
// through space a person fits through. `items` are the room's furniture.
// With `ajar` that holds for doors that stand open as well.
bool passable(const Floor&, int32_t room, std::span<const Furniture> items, std::span<const Rect> shafts, bool ajar = false);

// What a room of this type must hold: one entry per need, each listing the
// furniture that meets it, such as a double or a single bed.
std::vector<std::vector<FurnitureType>> requirements(RoomType);

} // namespace be::building
