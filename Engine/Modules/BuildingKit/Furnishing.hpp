#pragma once

#include "Modules/BuildingKit/Kit.hpp"

#include <functional>

// What stands in the rooms: cupboards, beds, stoves and the rest, made in code
// to the size of their boxes. A household's seed picks how each of its things
// looks, and neighbours with things alike share the shapes. Doors, lids and
// drawers are parts of their own, so a game can open them.
namespace be::building::kit {

// How a part moves when someone opens it.
enum class Opens : uint8_t { Not, Turns, Slides };

// Furniture has a frame of its own: the origin on the floor in the middle of
// its back, X along the wall and +Z towards whoever uses it. Metres.
struct FurniturePart {
    uint32_t shape = 0;
    glm::vec3 position{}; // Of the shape's origin when shut. A door turns about it.
    Opens opens = Opens::Not;
    float turn = 0;       // Radians about +Y when wide open.
    glm::vec3 slide{};    // How far it moves when wide open.
};
struct FurnitureModel {
    std::vector<FurniturePart> parts; // The first is the body, the only one that is ever solid.
    float height = 0; // Metres, of what is solid. Whoever climbs lands on it.
    bool holds = false; // Things are kept in it or on it.
};

// What a piece of furniture is made from. Equal specifications give the same
// shapes, in any building.
struct FurnitureMake {
    FurnitureType type = FurnitureType::Bed;
    int32_t width = 0, depth = 0; // Millimetres, along the wall and out from it.
    RoomType room = RoomType::Living;
    uint64_t seed = 0;     // Of this one piece.
    bool window = false;   // Behind it, so nothing hangs on the wall above.
};
inline constexpr int FurnitureLooks = 3; // At least so many for every type.
FurnitureModel furniture(Library&, const FurnitureMake&);
// The piece at that place in the floor's list.
FurnitureMake furnitureMake(const Building&, int32_t floor, int32_t index);
// Where its frame stands in the building frame, pushed back against its wall.
Frame furnitureFrame(const Building&, int32_t floor, int32_t index);

// How far open a part is, from 0 to 1.
using Openness = std::function<float(int32_t floor, int32_t index, int32_t part)>;
// Every piece of the storeys asked for. Instance::furniture and part tell which
// one an instance is; to move one, replace it by `opened` of its part.
std::vector<Instance> furnish(Library&, const Building&, const Options& = {}, const Openness& = {});
Instance opened(const Building&, int32_t floor, int32_t index, const FurniturePart&, int32_t part, float open);
// As someone in a hurry left it who went through the whole home: most doors
// stand open and most drawers hang out. For Openness.
float rummaged(const Building&, int32_t floor, int32_t index, int32_t part);

} // namespace be::building::kit
