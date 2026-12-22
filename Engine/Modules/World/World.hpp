#pragma once

#include "Modules/World/Coord.hpp"
#include "Modules/World/Urban.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_map>
#include <vector>

// World layout: regions, terrain, settlements, roads, rail and rivers of an
// unbounded world, generated from a seed at several scales. Any tile can be
// generated alone and still meets its neighbours. Pure logic with integer
// decisions, so every machine generates the same world.
namespace be::world {

// Raised whenever the same seed would lay out other ground, plots, streets or
// roads. Saved worlds store changes against those and depend on it.
inline constexpr uint32_t GeneratorVersion = 26;
uint32_t generatorVersion();
// Raised whenever other things would stand along the streets, or places would
// be called otherwise: Streetscape.hpp and Names.hpp. Saves do not depend on it
// and must not refer to anything it covers.
inline constexpr uint32_t StreetscapeVersion = 2;
uint32_t streetscapeVersion();

// Values are only ever added at the end: saves and maps store them.
// Farmland appears only in `Generator::surface`, never as a region cell.
enum class Region : uint8_t { Sea, NewCity, OldCity, Town, Suburb, Wasteland, Jungle, Farmland };
inline constexpr int RegionCount = 8;

// What grew on farmland. Every field is fallow a year and a half after the
// outbreak: paddies are reed beds, fields are weeds, ponds are green water.
enum class Crop : uint8_t { None, Paddy, Field, FishPond, Orchard };
inline constexpr int CropCount = 5;
std::string_view name(Crop);
std::string_view name(Region);

// The coarsest layer: one site per region cell, a few kilometres apart. Each
// point belongs to the region of its nearest site.
inline constexpr int64_t RegionCell = 3072 * Decimetres;

struct Site {
    int64_t gx = 0, gz = 0; // Decimetres from the origin.
    Region region = Region::Sea;
    int32_t urban = 0;      // How built-up the area is, fixed point in [-One, One].
};

// Heights are whole centimetres above sea level.
inline constexpr int32_t SampleSpacing = 4 * Decimetres;
inline constexpr int32_t ChunkSamples = ChunkSize / SampleSpacing + 1; // Edges are shared with neighbours.

struct ChunkTerrain {
    ChunkPos pos;
    std::array<int32_t, ChunkSamples * ChunkSamples> height{};
    std::array<Region, ChunkSamples * ChunkSamples> region{};
    int32_t at(int x, int z) const { return height[size_t(z * ChunkSamples + x)]; }
    friend bool operator==(const ChunkTerrain&, const ChunkTerrain&) = default;
};

// What a point of the world looks like at the coarse scale.
struct Sample {
    Region region = Region::Sea;
    int32_t height = 0;  // Centimetres.
    int32_t rugged = 0;  // Fixed point weight of hills and mountains, low in towns.
    int64_t edge = 0;    // Decimetres to the nearest region boundary.
    bool water = false;  // Sea, lake or river.
    int32_t level = 0;   // Centimetres: the water surface where `water` is set.
    int32_t drain = 0;   // Centimetres: the broad shape of the land, without hills, that water follows.
    int32_t stream = 0;  // Flow of the river channel here, 0 outside one.
    bool still = false;  // Sea or lake rather than a river.
    // Water a road can cross on a culvert rather than a bridge.
    bool culvertable() const;
    Crop crop = Crop::None; // Set by `Generator::surface` on farmland.
    // Fixed point: 0 on the floor of a broad valley, up to One on the land between.
    int32_t valley = 0;
    // The region cell the point belongs to and what its site is. `region`
    // differs where a town does not fill its cell.
    Region cell = Region::Sea;
    int64_t cellX = 0, cellZ = 0;
};

// Rivers run between nodes of a lattice, each node draining to its lowest
// neighbour, so streams merge and never split. Flow counts the sources
// upstream of a node.
inline constexpr int64_t RiverCell = 1024 * Decimetres;
// Streams smaller than this run in culverts under city streets.
inline constexpr int32_t CulvertFlow = 6;
// Roads cross streams smaller than this, about 5 m wide, on culverts.
inline constexpr int32_t RoadCulvertFlow = 4;
inline bool Sample::culvertable() const { return water && !still && stream > 0 && stream < RoadCulvertFlow; }

struct RiverSegment {
    int64_t ax = 0, az = 0, bx = 0, bz = 0; // Downstream from a to b, decimetres.
    int32_t levelA = 0, levelB = 0;         // Water surface in centimetres, never higher at b.
    int32_t width = 0;                      // Decimetres.
    int32_t flow = 0;
    uint8_t mouth = 0;                      // At b: 0 river goes on, 1 sea, 2 lake, 3 soaks away.
};

enum class SettlementKind : uint8_t { City, Town, Village };

// A place where people lived. Cities and towns grow around their region's
// site; villages sit in the countryside between them.
struct Settlement {
    int64_t gx = 0, gz = 0;
    SettlementKind kind = SettlementKind::Village;
    int32_t radius = 0;     // Decimetres from the centre to the built-up edge.
    uint32_t id = 0;        // Unique within the region cell, for seeds and names.
    int64_t cellX = 0, cellZ = 0; // The region cell that owns it.
    // Unique in the world: links and seeds refer to settlements by it.
    uint64_t key() const { return (uint64_t(uint32_t(cellX)) << 36) ^ (uint64_t(uint32_t(cellZ)) << 8) ^ id; }
};

// Roads between settlements and railway lines between cities.
enum class LinkKind : uint8_t { Highway, Rural, Rail };
inline constexpr int LinkKindCount = 3;

enum LinkFlag : uint8_t { Bridge = 1, Tunnel = 2, Culvert = 4, Streets = 8, Shared = 16 };

// A vertex of a link. The flags describe the stretch from this point to the
// next: a bridge where it crosses water, a culvert where it crosses only a
// small stream, a tunnel where the line runs deep under the ground, and
// streets where it passes through a town, which has no road of its own there.
// `Shared` is only found on roads as laid: there a bigger road carries it.
struct LinkPoint {
    int64_t gx = 0, gz = 0;
    int32_t height = 0; // Centimetres: the road or track surface, after cuts and fills.
    uint8_t flags = 0;
    friend bool operator==(const LinkPoint&, const LinkPoint&) = default;
};

struct Link {
    LinkKind kind = LinkKind::Rural;
    uint64_t from = 0, to = 0; // Settlement keys, from < to.
    std::vector<LinkPoint> points;
    int64_t minX = 0, minZ = 0, maxX = 0, maxZ = 0; // Bounding box of the points.
    friend bool operator==(const Link&, const Link&) = default;
};

// Road widths by kind of link, decimetres: two lanes with hard shoulders, a
// concrete country road, a single track.
inline constexpr int32_t LinkWidth[LinkKindCount] = {120, 60, 60};

// Steepest grade each kind of link may have, in parts per thousand.
inline constexpr int32_t MaxGrade[LinkKindCount] = {60, 90, 25};

// Generates the world of one seed. Caches what it has computed, so asking for
// a place twice is cheap, but the result never depends on what was asked
// before. Not thread safe: give each thread its own generator.
class Generator {
public:
    explicit Generator(uint64_t seed) : seed_(seed) {}
    uint64_t seed() const { return seed_; }

    const Site& site(int64_t cellX, int64_t cellZ);
    Sample sample(int64_t gx, int64_t gz);
    Sample sample(const WorldPos& p) { return sample(p.gx(), p.gz()); }
    // The sample with land use on top: farmland around the settlements. The
    // layers that place settlements, roads and towns read `sample`; maps,
    // chunk terrain and vegetation read this.
    Sample surface(int64_t gx, int64_t gz);
    // Whether a point of farmland lies on the bank between two fields. Banks
    // follow the valleys, about 35 m apart, with cross banks every 75 m or so.
    bool fieldBank(int64_t gx, int64_t gz);
    // The fish ponds whose ground lies in a cell of the arterial lattice as
    // it would be without jitter; none reaches out of it.
    const std::vector<Pond>& ponds(int64_t i, int64_t j);
    ChunkTerrain terrain(ChunkPos);
    // Settlements owned by one region cell.
    const std::vector<Settlement>& settlements(int64_t cellX, int64_t cellZ);
    // Links whose first settlement belongs to this region cell.
    std::vector<const Link*> links(int64_t cellX, int64_t cellZ);
    // Links that pass through a chunk.
    std::vector<const Link*> links(ChunkPos);
    // Links whose bounding box touches a rectangle of decimetres.
    std::vector<const Link*> linksNear(int64_t x0, int64_t z0, int64_t x1, int64_t z1);
    // Highways and country roads that start or end at a settlement. Far
    // cheaper than `linksNear`, which has to look at whatever may pass by.
    std::vector<const Link*> roadsOf(const Settlement&);
    // Vertex i of a link as it is built, and the stretch from there to the
    // next. The points of a link are its own route and grade; where links run
    // together or cross, the lesser one joins the bigger one, and those are
    // the places and heights to build on. The link must be one of this
    // generator's own. Neighbouring stretches flagged Shared need no road.
    LinkPoint laid(const Link&, size_t i);
    // Which of two different links the other one gives way to.
    static bool leads(const Link& a, const Link& b);
    // River segments leaving lattice nodes in [x0, x1] by [z0, z1], river cell units.
    std::vector<RiverSegment> rivers(int64_t x0, int64_t z0, int64_t x1, int64_t z1);
    // The centre line of a river segment: five points, ends on the nodes.
    void riverLine(const RiverSegment&, int64_t (&x)[5], int64_t (&z)[5]) const;

    // Corner (i, j) of the arterial lattice, in decimetres.
    void latticeNode(int64_t i, int64_t j, int64_t& x, int64_t& z);
    // The streets, blocks and plots of one lattice cell; empty outside towns.
    const Superblock& superblock(int64_t i, int64_t j);
    // Whether a point lies in a standing block of a city or town, out to the
    // middle of the streets around it; `foreign` leaves out two settlements.
    bool built(int64_t gx, int64_t gz);
    bool foreign(int64_t gx, int64_t gz, uint64_t a, uint64_t b);
    // Moves a point to the nearest street of a town, alleys left out. False
    // when none is near.
    bool nearestStreet(int64_t& gx, int64_t& gz, uint64_t settlement);
    const VillageCore& villageCore(const Settlement&);
    // The lanes and houses of a village, in the same form as a superblock.
    const Superblock& village(const Settlement&);
    // Villages whose lanes and houses may reach into a rectangle of decimetres.
    std::vector<const Superblock*> villagesNear(int64_t x0, int64_t z0, int64_t x1, int64_t z1);
    // Plots whose centre lies in the chunk, and streets that touch it,
    // from towns and villages alike.
    std::vector<const Plot*> plots(ChunkPos);
    std::vector<const Street*> streets(ChunkPos);

private:
    friend struct VillageBuilder;
    friend class Names; // Reads which road joins which.
    // The ground before rivers carve it.
    Sample relief(int64_t gx, int64_t gz);
    Region countryside(int64_t gx, int64_t gz);
    // Where a point lies among the regions, and how rugged that makes the land.
    struct Lie {
        const Site* site;
        int64_t cellX, cellZ;
        int32_t rugged;
        int64_t edge; // Decimetres to the nearest other region cell.
    };
    Lie lie(int64_t gx, int64_t gz);
    int32_t drain(int64_t gx, int64_t gz); // Sample::drain alone.
    // Whether land is farmed, by the settlements around it and its lie;
    // `here` is then the height of its relief.
    bool farmed(const Sample&, int64_t gx, int64_t gz, int32_t& here);
    int32_t slope(int64_t gx, int64_t gz, int32_t here, int64_t over);
    const Pond* pondAt(int64_t gx, int64_t gz);
    struct CityCentre { int64_t cellX, cellZ; int32_t radius; };
    const CityCentre& cityCentre(int64_t cellX, int64_t cellZ);
    // down: direction, -1 a hollow with no way out, -2 sea, -3 a hollow
    // that fills and spills over its lowest rim.
    struct RiverNode { int32_t level; int32_t flow; int8_t down; };
    struct Basin {
        bool spills = false;
        int64_t ox = 0, oz = 0; // Outlet node.
        int32_t level = 0;      // Lake surface, centimetres.
        int32_t hops = 0;       // Lattice steps from the hollow to the outlet.
        std::vector<uint64_t> members; // Sorted node keys under the lake.
    };
    const Basin& basin(int64_t ix, int64_t iz);
    // What water follows at the river nodes, kept in squares. A node that
    // nobody asked for yet is Unknown.
    static constexpr int64_t ReliefSide = 16;
    static constexpr int32_t Unknown = INT32_MIN;
    struct ReliefSquare {
        std::array<int32_t, size_t(ReliefSide * ReliefSide)> at;
        ReliefSquare() { at.fill(Unknown); }
        void learn(const ReliefSquare& other) {
            for (size_t k = 0; k < at.size(); ++k)
                if (at[k] == Unknown) at[k] = other.at[k];
        }
    };
    int32_t nodeRelief(int64_t ix, int64_t iz);
    int8_t downhill(int64_t ix, int64_t iz);
    int32_t flowAt(int64_t ix, int64_t iz);
    int32_t lakeAt(int64_t ix, int64_t iz);
    RiverNode riverNode(int64_t ix, int64_t iz);
    const std::vector<int32_t>& flowBlock(int64_t bx, int64_t bz);
    bool riverSegment(int64_t ix, int64_t iz, RiverSegment&);
    struct RiverInfo {
        bool flows = false;
        RiverSegment segment;
        int64_t x[5]{}, z[5]{};
        int64_t minX = 0, minZ = 0, maxX = 0, maxZ = 0; // Bounds of the course.
        int32_t lake = INT32_MIN; // Water level of a lake around the node.
        // Never more than the distance from a point to the course.
        int64_t atLeast(int64_t gx, int64_t gz) const { return std::max({minX - gx, gx - maxX, minZ - gz, gz - maxZ, int64_t(0)}); }
    };
    const RiverInfo& riverInfo(int64_t ix, int64_t iz);
    // The nodes that matter to a point in a river cell, and the sites that
    // matter to one in a region cell, as last asked for: neighbouring points
    // ask for the same ones over and over. A copy of the generator starts
    // without them, as they point into the original's caches.
    template <class T, size_t N> struct Around {
        int64_t x = INT64_MIN, z = INT64_MIN;
        std::array<const T*, N> all{};
        Around() = default;
        Around(const Around&) {}
        Around& operator=(const Around&) { return x = z = INT64_MIN, *this; }
        void set(int64_t cx, int64_t cz, const std::array<const T*, N>& found) { x = cx, z = cz, all = found; }
    };
    const std::array<const RiverInfo*, 16>& riversAround(int64_t ix, int64_t iz);
    const std::array<const Site*, 25>& sitesAround(int64_t cx, int64_t cz);
    // Decimetres to the edge of the nearest river of at least a flow, negative
    // on it. INT32_MAX a kilometre or more away.
    int32_t riverBank(int64_t gx, int64_t gz, int32_t flow);
    bool stillWater(int64_t gx, int64_t gz); // Sample::still, without the rest where that is quick to tell.

    struct Town {
        Settlement at;
        Region region = Region::Town;
        int32_t height = 0;
        std::vector<std::array<int64_t, 2>> roads; // Unit directions to the places it is linked with.
    };
    const Town& town(const Settlement&);
    const Town* urbanAt(int64_t gx, int64_t gz, Region&);
    // Which town a lattice cell belongs to. Told far sooner than its blocks.
    struct Ward {
        bool owned = false;
        Region region = Region::Suburb;
        uint64_t settlement = 0;
        int64_t cx = 0, cz = 0;
        int32_t radius = 0;
        std::array<int64_t, 4> x{}, z{};
        bool holds(int64_t gx, int64_t gz) const;
    };
    const Ward& ward(int64_t i, int64_t j);
    // The cell that holds a point; false if none does.
    bool wardAt(int64_t gx, int64_t gz, int64_t& i, int64_t& j);
    // One lattice cell of a town before and after blocks cut off from the
    // rest of it are given up.
    struct Plan {
        Region region = Region::Suburb;         // Sets the street pattern.
        uint64_t settlement = 0;
        int64_t cx = 0, cz = 0;                 // The settlement's centre.
        int32_t radius = 0;
        std::array<int64_t, 4> x{}, z{};        // Corners, counter-clockwise from the south-west.
        std::vector<Block> blocks;              // Before alleys divide them.
        std::vector<Region> regions;            // One per block.
        std::vector<std::array<int64_t, 4>> cuts; // Lines of the local streets.
        std::vector<int> group;                 // Of blocks that touch, one per block.
        int groups = 0;
    };
    // A stretch of a line with blocks along it, and streets that join such
    // stretches. Owners tell whose blocks they are.
    struct Stretch { std::array<int64_t, 4> line; int64_t from, to; int owner; };
    struct Run { std::array<int64_t, 4> line; std::vector<int> owners; };
    struct District {
        bool built = false;
        Region region = Region::Suburb;
        uint64_t settlement = 0;
        int64_t cx = 0, cz = 0;
        int32_t radius = 0;
        std::array<int64_t, 4> x{}, z{};
        std::vector<Block> blocks;
        std::vector<Region> regions;
        std::vector<std::array<int64_t, 4>> streets; // Local streets between the blocks.
        std::array<bool, 4> side{};             // Whether a block borders the side.
    };
    const Plan& plan(int64_t i, int64_t j);
    struct Group { int64_t i, j; int group; };
    const Group& rootOf(uint64_t settlement, int64_t cx, int64_t cz);
    bool joined(int64_t i, int64_t j, int group);
    // The streets along the south (0) or west (3) side of a cell, from blocks
    // on both sides of it. Owners: twice the group for the cell itself, one
    // more for the cell beyond; of standing blocks just 0 and 1.
    const std::vector<Run>& planned(int64_t i, int64_t j, int side);
    const std::vector<Run>& along(int64_t i, int64_t j, int side);
    void stretches(const std::array<int64_t, 4>& line, const std::vector<Block>&, const std::function<int(size_t)>& owner, std::vector<Stretch>&);
    std::vector<Run> runs(std::vector<Stretch>, bool arterial);
    bool spans(int64_t ax, int64_t az, int64_t bx, int64_t bz, bool arterial);

    // The water's edge in towns, see Shores.cpp.
    const std::vector<int32_t>& shoreSquare(int64_t i, int64_t j);
    int32_t shorePoint(int64_t x, int64_t z);
    int32_t shore(int64_t gx, int64_t gz);
    std::vector<std::array<int64_t, 4>> promenade(int64_t i, int64_t j);
    void addPromenade(Superblock&);
    const District* townBehind(int64_t gx, int64_t gz);
    bool toPromenade(int64_t ax, int64_t az, int64_t& bx, int64_t& bz);
    const District& district(int64_t i, int64_t j);
    const District* blockAt(int64_t gx, int64_t gz, size_t& block);
    // Whether a plot stands on dry ground gentle enough to build on; sets its height.
    bool plotFits(Plot&);
    // Whether it can lie level with its street behind no wall taller than
    // `WallLimit`, after turning it to one of the sides in `turns` or
    // shortening it if need be.
    bool terraced(Plot&, uint8_t turns = 0);
    int32_t stepAround(const Plot&);
    // Grade, bridge, culvert and stairs of a street from the ground under it.
    void measure(Street&);

    struct Node { int64_t gx, gz; uint64_t key; SettlementKind kind; int64_t cellX, cellZ; uint32_t id; };
    struct Pair { LinkKind kind; Node a, b; };
    // Settlements of one link network within `reach` region cells.
    std::vector<Node> nodes(LinkKind, int64_t cellX, int64_t cellZ, int reach);
    const std::vector<Pair>& pairs(int64_t cellX, int64_t cellZ);
    // Settlements within 10 km that a road links to this one.
    std::vector<Node> partners(const Settlement&);
    static uint64_t routeKey(const Pair&);
    const Link& routed(const Pair&);
    struct Rect { int64_t x0, z0, x1, z1; };
    template<class F> void cellsNear(const Rect&, F&& each);
    static bool reaches(const Pair&, const Rect&);
    using CellPos = std::array<int64_t, 2>;
    void ahead(const std::vector<CellPos>&, const std::function<bool(const Pair&)>& wanted);

    // Junctions of links, see Junctions.cpp. A leg is the stretch of a link
    // from vertex i to the next.
    struct Leg { const Link* link; size_t i; };
    struct Touch { Leg leg; int64_t t, gx, gz, off; }; // t along the leg, fixed point.
    struct Join { const Link* by = nullptr; int64_t gx = 0, gz = 0; int32_t height = 0; bool under = false; };
    struct Laying {
        std::vector<int64_t> along; // Decimetres from the start to each vertex.
        std::vector<Join> joins;
        std::vector<LinkPoint> points;
        std::vector<uint8_t> known; // 1 the join, 2 the height, 4 the flags.
    };
    Laying& laying(const Link&);
    const std::vector<Leg>& legsNear(int64_t gx, int64_t gz);
    bool meets(const Link&, size_t k, const Leg&, Touch&);
    bool meets(const Link&, size_t k, const Link& other, Touch&);
    bool passes(const Link&, size_t k, const Touch&);
    int32_t heightAt(const Touch&);
    const Join& join(const Link&, size_t k);
    int32_t laidHeight(const Link&, size_t i);
    uint8_t laidFlags(const Link&, size_t i);
    std::vector<LinkPoint> throughTowns(const std::vector<LinkPoint>&, uint64_t from, uint64_t to);

    uint64_t seed_;
    std::unordered_map<uint64_t, Site> sites_;
    std::unordered_map<uint64_t, std::vector<Settlement>> settlements_;
    std::unordered_map<uint64_t, std::vector<Pair>> pairs_;
    std::unordered_map<uint64_t, Link> routes_; // Element references stay valid as it grows.
    std::unordered_map<const Link*, Laying> laid_;
    std::unordered_map<uint64_t, std::vector<Leg>> legs_;
    std::unordered_map<uint64_t, CityCentre> centres_;
    std::unordered_map<uint64_t, ReliefSquare> reliefs_;
    std::unordered_map<uint64_t, std::vector<int32_t>> flows_;
    std::unordered_map<uint64_t, RiverInfo> riverInfo_;
    std::array<Around<RiverInfo, 16>, 16> riversAround_;
    std::array<Around<Site, 25>, 16> sitesAround_;
    std::unordered_map<uint64_t, Basin> basins_;
    std::unordered_map<uint64_t, Town> towns_;
    std::unordered_map<uint64_t, Ward> wards_;
    std::unordered_map<uint64_t, Plan> plans_;
    std::unordered_map<uint64_t, bool> joined_;
    std::unordered_map<uint64_t, Group> roots_;
    std::unordered_map<uint64_t, std::vector<Run>> planned_, along_;
    std::unordered_map<uint64_t, std::vector<int32_t>> shores_;
    std::unordered_map<uint64_t, std::vector<Pond>> ponds_;
    std::unordered_map<uint64_t, District> districts_;
    std::unordered_map<uint64_t, Superblock> superblocks_;
    std::unordered_map<uint64_t, Superblock> villages_;
    std::unordered_map<uint64_t, VillageCore> villageCores_;
};

} // namespace be::world
