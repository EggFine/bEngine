#pragma once

#include "Core/Deterministic.hpp"
#include "Modules/Building/Building.hpp"
#include "Modules/Building/Sizes.hpp"

#include <algorithm>
#include <span>
#include <utility>

// Helpers the generators share. Not part of the public interface.
namespace be::building {

// Wall thicknesses: a 240 mm brick bearing wall and a 120 mm partition.
inline constexpr int32_t BrickWall = 240, Partition = 120;

// The longest wall piece between two spaces that is at least `minLength`, or -1.
int32_t findWall(const Floor&, int32_t a, int32_t b, int32_t minLength);

enum class DoorAt : uint8_t { Start, Middle, End };
// A door on the longest wall between the spaces. Returns its index, or -1 when no wall fits it.
int32_t addDoor(Floor&, int32_t from, int32_t to, int32_t width, bool leaf, DoorAt at);
// The longest outside wall of the room on one face of the footprint, or -1.
int32_t facadeWall(const Floor&, int32_t room, Side, Rect footprint);
// A door on a given wall, from the outside or between its two spaces. Returns
// its index, or -1 when the wall is too short.
int32_t addDoorOn(Floor&, int32_t wall, int32_t from, int32_t to, int32_t width, bool leaf, DoorAt at);
// An opening without a leaf in the middle of the longest wall between the
// spaces, up to `most` wide. Returns its index, or -1 when no wall fits one.
int32_t addArch(Floor&, int32_t a, int32_t b, int32_t most);
// A balcony `depth` deep along the room's wall on one face of the footprint,
// with a door at one end of that wall. Returns its index, or -1 when the wall
// is too short or the plot too shallow. Call before the room's window.
int32_t addBalcony(Floor&, int32_t room, Side, const Building&, int32_t depth);
// The stretches of a wall between its ends and the columns standing in it,
// each shorter by `margin` at both ends. Columns up to `reach` off the middle
// of the wall count as well.
std::vector<std::pair<int32_t, int32_t>> between(const Floor&, int32_t wall, int32_t margin, int32_t reach = 1);
// A window on the room's longest facade wall. Returns its index, or -1.
int32_t addWindow(Floor&, int32_t room, int32_t width);

// Windows across every facade wall of a room, between its columns: one to a
// gap, or as many as fit when they may be no wider than `most`. None on the
// `blind` sides, given as bits, nor on a wall with a shop front.
void glaze(Floor&, int32_t room, int32_t most, int32_t sill, int32_t height, uint8_t blind);
// A line columns stand on, and what they take up across it.
struct GridLine {
    int32_t from = 0, to = 0;
};
// In the middle of a wall along the line, or flush with its face on the high
// side (`lean` below zero) or the low side (above), filling only one room.
GridLine gridLine(int32_t at, int32_t size, int32_t lean);
// A column on every crossing. None stands where a stair or lift needs the
// room: the walls round those carry the floors.
void raiseColumns(Floor&, std::span<const GridLine> xs, std::span<const GridLine> ys);

// Splits `total` grid cells into `count` parts of at least `least` cells each,
// spreading the rest at random. The caller checks that `count * least <= total`.
std::vector<int32_t> split(det::Rng&, int32_t total, int32_t count, int32_t least);

// Places furniture in every room of a household on the floor; doors, windows
// and shafts must already be in place.
void furnish(Floor&, std::span<const Rect> shafts, std::span<const Household> households);

// Knocks out partitions in a few households on the floor, by household seed:
// an open kitchen, or a north bedroom turned into a dining room open to the
// hall. Runs after doors and windows and before furniture.
void renovate(Floor&, std::span<Household> households);

// Stands an item against a wall of the room where it fits and leaves the room passable, with `ajar` past open doors too.
bool place(Floor&, det::Rng&, int32_t room, FurnitureType, std::vector<Furniture>& placed, std::span<const Rect> shafts, bool ajar = false);
// The same in the middle of the floor.
bool placeFree(Floor&, int32_t room, FurnitureType, std::vector<Furniture>& placed, std::span<const Rect> shafts, bool ajar = false);
// Rows of desks, or a table, stools and shelves by the use of each room of a
// framed building: `furnish` for rooms people work in, shared ones too.
void equip(Floor&, std::span<const Rect> shafts, std::span<const Household> households, uint64_t seed);

// Gives every household its occupants, once all its rooms are laid out.
void settle(Building&);
// Whether nobody rented a firm's rooms when it ended.
bool unlet(const Household&);

// The plot as a generator sees it when `front` is its front edge, with only
// that edge on a street; and the quarter turns that put the finished
// building back on the plot as it lies.
Plot canonical(const Plot&, Side front);
void orient(Building&, Side front, const Plot&);
// Takes the stairs on to the roof, wherever there is room for a door.
void openRoof(Building&, uint8_t streets);
// Which windows are barred, open or broken: as each household left them, but
// with a way in on two sides of the ground floor, and a second way out of
// every home that has a window for one.
void settleWindows(Building&);

// A walk-up plot smaller than this holds no stair unit with flats either
// side; it gets a narrow walk-up with one flat a floor.
inline constexpr int32_t UnitSides = 1000, OwnerFlat = 2 * size::Bay;
inline constexpr int32_t StairUnitWidth = OwnerFlat + size::StairWell + 200 + 7000 + UnitSides, StairUnitDepth = size::South + 1500 + 6400;
// A stair of two runs beside each other in a house, axis to axis, and the
// well it turns round in, also with a shop's taller storey to climb.
inline constexpr int32_t HouseStair = size::StairWell, HouseStairLength = 6100, ShopStairLength = 6400;
// Beside the stair a house has room for a narrow kitchen and a bath.
inline constexpr int32_t HouseWidth = HouseStair + 4100, HouseDepth = size::South + HouseStairLength;
inline constexpr int32_t TenementWidth = HouseWidth, TenementDepth = size::South + size::North;
// The least yard kept behind a house for its back rooms' light.
inline constexpr int32_t YardDepth = 1200;
Building generateTenement(const Request&);
// A shophouse needs the arcade, the shop and a stair behind it. A narrow one
// is deep and climbs along one side; on a shallower plot the stair stands
// across the house, between the shop and the back rooms.
inline constexpr int32_t ShophouseWidth = 4500, ShophouseDepth = 2400 + size::South + ShopStairLength;
inline constexpr int32_t ShallowShophouse = 2400 + size::South + HouseStair + size::North;
inline constexpr int32_t DeepShophouse = 16600;
constexpr bool holdsShophouse(int32_t width, int32_t depth) {
    if (width >= HouseWidth) return depth >= ShophouseDepth;
    return width >= ShophouseWidth && depth >= (width >= ShopStairLength ? ShallowShophouse : DeepShophouse);
}
Building generateShophouse(const Request&);
PlotSize leastTower();
Building generateTower(const Request&);
PlotSize leastOffice();
Building generateOffice(const Request&);
Cladding officeCladding(const Request&);
// A shophouse with courtyards on a narrow deep plot. False when the plot is
// too wide or too shallow for one.
bool generateDeep(const Request&, Building&);

inline Building refuse(Refusal why) {
    Building b;
    b.refusal = why;
    return b;
}

// Covers the rest of the plot round a house with yards, as rooms of the
// ground floor under the open sky, and sets the floor's outline. A yard the
// front gate reaches is shared; one only the house leads to belongs to
// `owner`. Call after the house's rooms and before buildWalls.
void addYards(Building&, Floor& ground, int32_t owner);
// Marks garden walls, the open side between two yards and walls against a
// neighbour, once the walls are cut. For every floor of a house that fills its plot.
void markPlotWalls(const Building&, Floor&, uint8_t streets);
// The gates to the street and the house's back door, from the first of
// `backs` that can take one. Call once the house's own doors are in place.
void openYards(Building&, Floor& ground, uint8_t streets, std::span<const int32_t> backs);

// Opens an arcade to the street along its whole front and through arches to
// the neighbours' arcades, and enters the building's street doors.
void openArcade(Building&, Floor& ground, int32_t arcade);
// What every storey of a house ends with once its doors are in: the rooms go
// to their households and get windows, partitions come out, furniture goes in.
void finishStorey(Building&, Floor&);

// Whether some arrangement of the room holds everything its use requires,
// given the doors it has so far.
bool holdsNeeds(Floor&, int32_t room, std::span<const Rect> shafts);

// A random length in [low, high] on the grid; the least where nothing lies between.
inline int32_t gridRange(det::Rng& rng, int32_t low, int32_t high) {
    return rng.range(low / Grid, std::max(low, high) / Grid) * Grid;
}

} // namespace be::building
