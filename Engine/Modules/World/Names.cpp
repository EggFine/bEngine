#include "Modules/World/Names.hpp"

namespace be::world {

std::string_view name(SignKind k) {
    static constexpr std::string_view names[SignKindCount] = {"directions", "place", "distance", "street"};
    return names[size_t(k)];
}

// The interface comes first, for those who build signs on it: until the lists
// are written every name is empty and no sign stands.
std::string Names::settlement(const Settlement&) { return {}; }
std::string Names::settlement(uint64_t) { return {}; }
std::string Names::road(const Link&) { return {}; }
std::string Names::street(const Street&) { return {}; }
std::string Names::landmark(const Landmark&) { return {}; }
std::string Names::shop(const Plot&) { return {}; }
std::vector<RoadSign> Names::signs(ChunkPos) { return {}; }

} // namespace be::world
