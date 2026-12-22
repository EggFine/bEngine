#pragma once

#include "Modules/World/World.hpp"

#include <string>
#include <unordered_map>

// What places are called, and the signs that tell the way. All names are made
// up from the seed, in Chinese as UTF-8, and read like names of South China;
// none is meant to be a real city. A place always has the same name, and none
// near it has the same one. Word lists and rules stand in NameLists.cpp.
namespace be::world {

enum class SignKind : uint8_t {
    Directions, // Before a junction: where each way leads, and how far.
    Place,      // Where a road comes into a settlement: its name.
    Distance,   // Along a road: the next places and how far they are.
    Street,     // At a corner in town: the name of the street.
};
inline constexpr int SignKindCount = 4;
std::string_view name(SignKind);

// Which way to go, for somebody who reads the sign.
enum class Arrow : uint8_t { None, Ahead, Left, Right };

// One line of a sign. The distance is what one walks: along the roads as they
// are laid, from the sign to where the streets of the place begin.
struct SignLine {
    std::string text;
    Arrow arrow = Arrow::None;
    int32_t metres = 0;      // Zero where it says none.
    uint64_t settlement = 0; // Key of the place; zero for a street.
    std::string road;        // Number of the road to take, if it has one.
    friend bool operator==(const SignLine&, const SignLine&) = default;
};

// A sign beside a road. As with a plot, `dir` runs along its face from left to
// right as one reads it, length `Unit`; it faces (dirZ, -dirX), towards those
// it is meant for.
struct RoadSign {
    SignKind kind = SignKind::Directions;
    int64_t gx = 0, gz = 0;     // Foot of the post, decimetres.
    int32_t height = 0;         // Centimetres: the ground there, or the road beside it on a bank.
    int32_t dirX = Unit, dirZ = 0;
    std::vector<SignLine> lines; // From the top.
    std::string road;           // Number of the road it stands by.
    uint64_t key = 0;           // Unique in the world, the same every time; never zero.
    friend bool operator==(const RoadSign&, const RoadSign&) = default;
};

// Reads the generator it is given and caches what it has worked out. Like the
// generator it is not thread safe, and its answers do not depend on what was
// asked before.
class Names {
public:
    explicit Names(Generator& world) : world_(&world) {}

    // "石桥村", "临溪镇", "榕江市": with the word for its kind.
    std::string settlement(const Settlement&);
    // By key, as links refer to them. Empty for a key that is no settlement's.
    std::string settlement(uint64_t key);
    // The number of a road: "S" and three digits for highways, "X" and three
    // for country roads. Railways have a name: "榕临线".
    std::string road(const Link&);
    // Every stretch of one street has its name. Alleys have one in towns;
    // lanes and paths of villages have none.
    std::string street(const Street&);
    // "榕江市第三中学", "天后宫".
    std::string landmark(const Landmark&);
    // The board over a shop, mall, filling station or works; empty for homes.
    std::string shop(const Plot&);

    // Signs whose foot lies in the chunk.
    std::vector<RoadSign> signs(ChunkPos);

private:
    Generator* world_;
};

} // namespace be::world
