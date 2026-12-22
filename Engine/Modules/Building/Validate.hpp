#pragma once

#include "Modules/Building/Exterior.hpp"

#include <array>
#include <span>
#include <string>

// Hard rules every generated building must pass. The tests run them over many
// thousands of households; a plan that breaks one is a generator bug.
namespace be::building {

enum class Rule : uint8_t {
    Reach,   // Every room of a flat can be reached from its entrance door.
    Window,  // Bedrooms, living rooms and offices have a window on an outside wall.
    Overlap, // Rooms on a floor do not overlap.
    Tiling,  // A floor's rooms cover its outline exactly, inside the plot.
    Door,    // A door sits on a wall between the two spaces it connects.
    Storey,  // Every floor and every flat's front door can be reached from the street by stairs.
    Bearing, // Outside walls bear, or columns do; walls stand on bearing walls below, columns on columns.
    Wet,     // Kitchens, baths and restrooms touch a pipe shaft.
    Size,    // Rooms meet the least area and width of their type.
    Furniture, // Furniture stands inside its room, off doors, shafts, windows and other pieces.
    Passage, // Every door and every piece's use strip in a room connect through 600 mm of space.
    Fitted,  // Rooms hold what their use needs: a bed, a sofa, a stove and sink, a toilet and basin.
    Removal, // Only partitions inside one household are knocked out, and the gap is left open.
    Egress,  // A stair or the street within 15 m of every front door; tall buildings have two stairs and two lifts.
             // A public building always has two stairs, and one of them within 30 m.
    Stairs,  // People fit: headroom over every step and landing, and width on the runs and where they turn.
    Balcony, // Balconies stand outside the footprint, inside the plot, against their room's facade and its door.
    Bounds,  // What hangs outside stays inside the plot, or lies flat on a wall on its edge.
    Clear,   // It blocks no window, door, balcony or way round the house, and runs into no wall and nothing else that hangs there.
    Held,    // It touches the wall, window, door, balcony or roof that carries it.
    Count
};
inline constexpr int Rules = int(Rule::Count);
const char* name(Rule);

struct Report {
    std::array<int32_t, Rules> violations{};
    std::string first; // The first violation found, for the test log.
    std::array<std::string, Rules> example{}; // The first violation of each rule.
    int32_t total() const;
    void add(Rule, std::string what);
};

// Least axis width and area of a room type, in millimetres and square millimetres.
struct Least {
    int32_t width = 0;
    int64_t area = 0;
};
Least least(RoomType);

Report validate(const Building&); // And of its exterior(), once the plan itself is sound.
// The rules for the exterior alone.
void checkExterior(const Building&, std::span<const Fitting>, Report&);

} // namespace be::building
