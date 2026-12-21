#pragma once

#include "Modules/Building/Plan.hpp"

// Flat layouts the walk-up units share: a flat is three rows across its
// width, south rooms, a hall and north rooms. Not part of the public interface.
namespace be::building {

inline constexpr int32_t ShaftSize = 400;

struct NorthRoom {
    RoomType type;
    int32_t width;
};

// One flat's plan in three rows: south rooms, the hall, north rooms. Each
// flat has its own row depths, because the stair ties the two flats of a
// landing to different constraints.
struct FlatDesign {
    int32_t width = 0;
    int32_t south = 0, hallEnd = 0; // Depths from the front facade.
    std::vector<int32_t> southBays;  // From the gable inwards.
    std::vector<NorthRoom> north;
    int32_t livingBay = 0;           // Which south bay is the living room, in a flat that has one there.
    int32_t eat = 0;                 // Width of a dining room at the gable end of the hall row, or minus that of a store room.
    bool offLiving = false;          // The bedroom beside the living room opens off it.
};

struct Flat {
    int32_t household = 0, hall = -1, dining = -1, living = -1, store = -1;
    bool offLiving = false;
    std::vector<int32_t> south, north;
    Rect shaft;
};

std::vector<NorthRoom> northRooms(det::Rng&, int32_t width, int32_t depth);
std::vector<int32_t> bays(det::Rng&, int32_t width, int32_t count, int32_t least);
// Row depths for a flat whose hall meets the strip before the stair (`owner`)
// or runs past the floor landing to the front door.
void rows(det::Rng&, FlatDesign&, int32_t depth, int32_t landing, bool owner);
int32_t addRoom(Floor&, RoomType, int32_t household, Rect box);
// Lays a flat across [x0, x0 + width) with bays listed from the gable inwards.
Flat flat(Floor&, int32_t depth, const FlatDesign&, int32_t household, int32_t x0, bool gableLeft, bool living,
          int32_t oy);
// Kitchen, bath and what is left of the width in a row across `box`. Without
// kitchens their places become bedrooms or store rooms. Sets the pipe shaft
// between kitchen and bath, at the back wall.
std::vector<int32_t> wetRow(Floor&, const std::vector<NorthRoom>&, int32_t household, Rect box, bool kitchens, Rect& shaft);
inline Rect mirrored(Rect r, int32_t ox, int32_t width) { return {2 * ox + width - r.x1, r.y0, 2 * ox + width - r.x0, r.y1}; }
int32_t doorWidth(RoomType);
int32_t windowWidth(RoomType);
// What a room becomes when no wall of it can take a window.
RoomType unlit(RoomType);
// Picks the variations of a flat once its rows and rooms are known: where the
// living room is, a dining room beside the hall, a bedroom off the living room.
void vary(det::Rng&, FlatDesign&, bool living);
// Doors from the hall or the dining room beside it into every room of the
// flat; living and dining rooms get open arches.
void connect(Floor&, det::Rng&, const Flat&);

} // namespace be::building
