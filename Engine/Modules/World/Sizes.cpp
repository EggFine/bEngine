#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

// Every size a town or a village is laid out with, in one place: what a
// building needs of its plot, and the blocks and lanes that have to hold
// those. Decimetres. Change these together, or rows come out short.
namespace be::world::urban {

const Style& style(Region r) {
    // Widths: arterial, local street, alley. New towns are planned on wide
    // straight streets; old quarters are dense with crooked lanes.
    static const Style newCity{400, 2600, 900, 150, {360, 160, 60}, fixed(1, 20)};
    static const Style oldCity{900, 1100, 450, 150, {240, 100, 40}, fixed(3, 20)};
    static const Style town{700, 1400, 500, 150, {200, 100, 40}, fixed(1, 10)};
    static const Style suburb{600, 3000, 600, 150, {260, 120, 50}, fixed(1, 10)};
    switch (r) {
    case Region::NewCity: return newCity;
    case Region::OldCity: return oldCity;
    case Region::Town: return town;
    default: return suburb;
    }
}

Size sizeOf(BuildingType b) {
    switch (b) {
    // A stair with a flat on either side needs about 16 m of front.
    case BuildingType::WalkUp: return {180, 300, 140, 200, 100, 60, false};
    // Depth includes the arcade over the pavement; under 10 m there is no
    // room for the arcade, the shop and a stair.
    case BuildingType::Shophouse: return {45, 80, 160, 240, 100, 0, false};
    case BuildingType::SelfBuilt: return {80, 140, 100, 160, 90, 20, false};
    case BuildingType::Tower: return {260, 340, 220, 280, 200, 220, false};
    case BuildingType::Office: return {300, 500, 250, 400, 180, 120, false};
    case BuildingType::Warehouse: return {400, 800, 300, 500, 200, 80, false};
    case BuildingType::Factory: return {600, 1100, 500, 900, 300, 120, false}; // One works with its yard.
    case BuildingType::Mall: return {700, 1100, 500, 800, 400, 200, false};
    case BuildingType::GasStation: return {360, 460, 400, 500, 360, 100, false};
    default: return {0, 0, 0, 0, 0, 0, true}; // Schools, hospitals, temples, parks: the whole block.
    }
}

const VillageStyle& villageStyle() {
    static const VillageStyle village{
        .mainWidth = 60,
        .laneWidth = 40,
        .houseWidth = {85, 150},
        .houseDepth = {140, 210},
        .shallowDepth = {100, 130},
        .leastWidth = 80,
        .leastDepth = 100,
        .passage = 15,
        .giveUp = 45,
        .hallWidth = {140, 180},
        .hallDepth = {180, 240},
        .yardWidth = {220, 300},
        .yardDepth = {140, 190},
        .floorWidth = {240, 340},
        .floorDepth = {160, 220},
        .pondLength = {260, 360},
        .pondDepth = {160, 230},
    };
    return village;
}

} // namespace be::world::urban
