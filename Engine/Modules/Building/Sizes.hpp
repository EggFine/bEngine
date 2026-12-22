#pragma once

#include <cstdint>

// How large the insides are built, all in one place, in millimetres. Rooms,
// halls, doors and stairs are larger than life on purpose: a camera follows
// behind a person's shoulder here, and there must be space to dodge two or
// three of the dead. Steps, sills, railings and furniture keep their real
// size, or everything would only look like a small house seen from nearby.
//
// Lengths of rooms and halls run between the middles of their walls, so a
// person has 180 to 240 less.
namespace be::building::size {

// Floor to floor.
inline constexpr int32_t HomeStorey = 3300, ShopStorey = 3800;
// Openings. From DoubleDoor on a door has two leaves.
inline constexpr int32_t RoomDoor = 1100, RoomDoorHeight = 2300;     // Inside a home.
inline constexpr int32_t HomeDoor = 1200, HomeDoorHeight = 2400;     // From a shared space or the open air.
inline constexpr int32_t UnitDoor = 1300, DoubleDoor = 1300;         // The street door of a stair.
inline constexpr int32_t BalconyDoor = 1600;                         // Two panes that slide.
inline constexpr int32_t Arch = 2000, WideArch = 4200, ArchHeight = 2600; // Without a leaf; the wide ones join two rooms.
// Windows rise with the storey, over sills of the usual height. People climb
// through those of any room but a bath.
inline constexpr int32_t Window = 1900, KitchenWindow = 1600;
inline constexpr int32_t ClimbWidth = 1200, ClimbHeight = 1300, ClimbSill = 1100; // The smallest and the highest of them.

// Halls and passages.
inline constexpr int32_t Hall = 2400, WideHall = 2600;
// The least of each room, and the most a plan gives it.
inline constexpr int32_t Bay = 3200, Bedroom = 2900, Dining = 2300, Living = 3600;
inline constexpr int64_t BedroomArea = 8'500'000;
inline constexpr int32_t Kitchen = 2500, WideKitchen = 3200, Bath = 2000, WideBath = 2500;
// Rows of a flat from its sunny side: south rooms, the hall, north rooms.
inline constexpr int32_t South = 3900, DeepSouth = 6000, DeepHall = 3400, North = 2900, DeepNorth = 5200;

// Stairs. A run is clear between wall and railing, and its landings are as
// deep, so that a person can pass one of the dead who stands in the middle.
// A straight flight in a narrow house may be a little less.
inline constexpr int32_t Run = 1800, RunGap = 60, Landing = 1800, StraightRun = 1500;
inline constexpr int32_t StairWell = 2 * Run + RunGap + 240; // Two runs side by side in brick walls.

// The clear way furniture leaves through a room, and to reach it.
inline constexpr int32_t Way = 800;

} // namespace be::building::size
