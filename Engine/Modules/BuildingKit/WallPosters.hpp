#pragma once
#include "Modules/BuildingKit/Streetworks.hpp"
#include "Modules/Building/Exterior.hpp"
#include <array>
#include <optional>

namespace be::building::kit {
// A weathered sheet and the writing areas on it, in building space.
// No collision. The caller provides the text, as for shop boards.
struct WallPoster {
    Instance sheet;
    std::array<Plate, 4> lines; // Heading first.
};
std::optional<WallPoster> wallPoster(Library&, const Building&, std::span<const Fitting>, uint64_t seed, unsigned ink);
}
