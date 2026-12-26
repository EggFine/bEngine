#pragma once
#include "Modules/BuildingKit/Furnishing.hpp"
#include <optional>

namespace be::building::kit {
enum class Display : uint8_t { General, Fabric, Food, Print, Repairs, Pharmacy };
enum class TableSetting : uint8_t { Cleared, Interrupted, Used, Scattered };

// Additional scenery in the furniture's local frame. Kept separate from the
// moving parts so an opened drawer cannot take the things on the top with it.
std::optional<uint32_t> roomDetail(Library&, const FurnitureMake&, TableSetting, Display);
}
