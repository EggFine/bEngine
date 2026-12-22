#pragma once

#include "Modules/World/World.hpp"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// What places are called, and the signs that tell the way. All names are made
// up from the seed, in Chinese as UTF-8, and read like names of South China;
// none is meant to be a real city. A place always has the same name, and none
// near it has the same one. Word lists and rules stand in NameLists.cpp.
namespace be::world {

enum class SignKind : uint8_t {
    // Before a junction: where each way leads, and how far. In towns they
    // stand before junctions of arterials and lead to the roads out.
    Directions,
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
    std::string road;           // Number of the road it stands by; empty in a town.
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
    // Every stretch of one street has its name, and no other street of the
    // town has it. Alleys are numbered along the street they start from:
    // "永安路三巷". Lanes of villages and of new estates have no name.
    std::string street(const Street&);
    // "榕江市第三中学", "天后宫".
    std::string landmark(const Landmark&);
    // What is written over the door of a shop, office, mall, works, store,
    // filling station or police station; empty for homes. Schools, hospitals
    // and temples are landmarks.
    std::string shop(const Plot&);

    // Signs whose foot lies in the chunk.
    std::vector<RoadSign> signs(ChunkPos);

private:
    struct Town { std::vector<std::string> streets; }; // One for each street of a superblock.
    struct Road {
        std::string name;
        std::vector<LinkPoint> points;
        std::vector<int64_t> along; // Decimetres from the start to every point.
    };
    struct Stand { int64_t gx = 0, gz = 0, ux = Unit, uz = 0; int32_t height = 0; uint8_t flags = 0; };
    struct Point { int64_t x = 0, z = 0; };
    bool onRoad(Point, const Link& own);
    std::string plain(const Settlement&); // Without the word for its kind.
    const Settlement* find(uint64_t key);
    // A place for a sign in a town: before a junction, on the way in from
    // (ux, uz). Its lines tell the way from the junction itself.
    // The street runs `length` to the next corner that way and `line` in all.
    struct Approach { int64_t gx, gz, ux, uz, length, line; std::vector<SignLine> lines; };
    using Guide = std::unordered_map<uint64_t, std::vector<Approach>>;
    static constexpr int64_t Before = 1600; // How far before its junction such a sign stands at most.
    static Arrow turn(int64_t hx, int64_t hz, int64_t gx, int64_t gz); // For who heads one way and is to go the other.
    const Guide& guide(const Settlement&);
    const std::vector<RoadSign>& outward(const Settlement&, int64_t i, int64_t j);
    const Superblock* owner(int64_t gx, int64_t gz, const std::function<bool(const Superblock&)>& holds);
    std::string through(const Superblock&, const Street&);
    const Town& town(const Superblock&);
    const Road& laid(const Link&);
    Stand at(const Road&, int64_t t) const;
    void post(const Link&, const Road&, int64_t t, int way, SignKind, std::vector<SignLine>, uint64_t key, std::vector<RoadSign>&);
    const std::vector<RoadSign>& along(const Link&);
    const std::vector<RoadSign>& plates(const Superblock&);

    Generator* world_;
    std::unordered_map<uint64_t, Town> towns_;
    std::unordered_map<const Link*, Road> roads_;
    std::unordered_map<const Link*, std::vector<RoadSign>> posted_;
    std::unordered_map<uint64_t, std::vector<RoadSign>> plates_, outward_;
    std::unordered_map<uint64_t, Guide> guides_;
};

} // namespace be::world
