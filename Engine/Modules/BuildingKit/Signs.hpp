#pragma once

#include "Modules/BuildingKit/Streetworks.hpp"

// Signs by the road and on houses, blank: `plates` says where the writing goes,
// line by line. Modules/Lettering has a way to write on them. Metres. The frame
// has its origin on the ground, or on the wall, and the sign is read from +Z
// with X from left to right.
namespace be::building::kit {

enum class SignType : uint8_t {
    Road,   // A panel beside the road. On one post, or on two if it is wide.
    Street, // The name of a street, between two posts; on one post, sticking out.
    Stone,  // The name of a village: a boulder; a slab on a plinth.
    House,  // A number by a door.
    Count
};
inline constexpr int SignTypes = int(SignType::Count);
int signLooks(SignType);

struct SignMake {
    SignType type = SignType::Road;
    uint8_t look = 0;
    uint8_t paint = 0;   // Blue, green, brown, white. Stones: which stone.
    StreetWear wear = StreetWear::Sound;
    uint8_t lines = 1;   // Of the same height.
    int32_t width = 0, height = 0; // Of the panel, in millimetres, rounded to decimetres. Zero: as is usual.
};
uint32_t signShape(Library&, const SignMake&);
float signReach(const SignMake&);
// One for every line, from the top, then those of the back if it has one.
std::vector<Plate> plates(const SignMake&);
glm::vec3 ink(const SignMake&); // The colour to write in, linear.

// Where to write on the boards over a building's shops, in the building frame.
struct ShopBoard {
    int32_t floor = 0, source = 0; // As in its Fitting.
    Plate plate;
    glm::vec3 ink{};
};
std::vector<ShopBoard> shopBoards(std::span<const Fitting>);

} // namespace be::building::kit
