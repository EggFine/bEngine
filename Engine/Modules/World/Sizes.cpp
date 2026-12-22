#include "Modules/World/Noise.hpp"
#include "Modules/World/UrbanDetail.hpp"

// Every size a town or a village is laid out with, in one place: what a
// building needs of its plot, and the blocks and lanes that have to hold
// those. Decimetres. Change these together, or rows come out short.
namespace be::world::urban {

const Style& style(Region r) {
    // Widths: arterial, local street, alley. New towns are planned on wide
    // straight streets; old quarters are dense with crooked lanes.
    static const Style newCity{400, 3000, 1000, 200, {360, 160, 60}, fixed(1, 20)};
    static const Style oldCity{900, 1260, 530, 190, {240, 100, 40}, fixed(3, 20)};
    static const Style town{700, 1620, 590, 190, {200, 100, 40}, fixed(1, 10)};
    static const Style suburb{600, 3400, 680, 190, {260, 120, 50}, fixed(1, 10)};
    switch (r) {
    case Region::NewCity: return newCity;
    case Region::OldCity: return oldCity;
    case Region::Town: return town;
    default: return suburb;
    }
}

Size sizeOf(BuildingType b) {
    switch (b) {
    // A stair with a flat on either side; room for the sun between two rows.
    case BuildingType::WalkUp: return {185, 290, 140, 180, 118, 60, 100, false};
    // Depth includes the arcade over the pavement.
    case BuildingType::Shophouse: return {45, 80, 190, 240, 127, 0, 20, false};
    // With a yard before and behind.
    case BuildingType::SelfBuilt: return {80, 125, 130, 160, 100, 20, 20, false};
    case BuildingType::Tower: return {245, 340, 200, 240, 151, 130, 250, false};
    case BuildingType::Office: return {320, 500, 190, 320, 166, 120, 90, false};
    case BuildingType::Warehouse: return {400, 800, 300, 500, 200, 80, 40, false};
    case BuildingType::Factory: return {600, 1100, 500, 900, 300, 120, 40, false}; // One works with its yard.
    case BuildingType::Mall: return {700, 1100, 500, 800, 400, 200, 40, false};
    case BuildingType::GasStation: return {360, 460, 400, 500, 360, 100, 40, false};
    default: return {80, 0, 0, 0, 100, 0, 0, true}; // Schools, hospitals, temples, parks: the whole block.
    }
}

// The stair of a narrow shophouse lies behind the shop, that of a wide one
// beside it, so the narrower the front the deeper the plot has to be.
int32_t shallowest(BuildingType b, int64_t width) {
    if (b != BuildingType::Shophouse) return sizeOf(b).least;
    return width >= 80 ? 127 : width >= 64 ? 131 : 166;
}
int32_t narrowest(BuildingType b, int64_t depth) {
    if (depth < sizeOf(b).least) return INT32_MAX;
    if (b != BuildingType::Shophouse) return sizeOf(b).minWidth;
    return depth >= 166 ? 45 : depth >= 131 ? 64 : 80;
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
