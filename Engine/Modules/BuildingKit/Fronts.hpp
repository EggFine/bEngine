#pragma once
#include "Modules/BuildingKit/Streetworks.hpp"
#include <optional>

namespace be::building::kit {
// Visual traces use the same attributes as the standing building. No new
// gameplay state, no colliders or changes to its door and window openings.
struct FrontHistory {
    uint8_t battered{};       // Bits of Side.
    float water{};            // Highest historical mark above street level, in metres.
    bool searched{};
    int firstBurnt{},lastBurnt=-1;
    bool burnt(int floor) const {return floor>=firstBurnt && floor<=lastBurnt;}
};
struct BladeSign {
    std::array<Plate,2> faces; // Vertical panels, in the building frame.
    glm::vec3 ink;
};
// Append once to the shell, or once to a standalone assembly. The returned
// panels can be lettered after the game has resolved the shop's name.
std::optional<BladeSign> frontDetails(Library&,const Building&,std::span<const Fitting>,
                                     const FrontHistory&,std::vector<Instance>&);
}
