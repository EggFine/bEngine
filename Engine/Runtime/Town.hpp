#pragma once
#include "Modules/Inventory/Inventory.hpp"
#include "Modules/Ledger/Ledger.hpp"
#include "Modules/World/Coord.hpp"
#include <glm/glm.hpp>
#include <compare>
#include <span>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace be::play {
using Id = uint64_t;
enum class Kind { Door, Window, Storage, Prop };
enum class Action { Open, Close, Lock, Unlock, Break, Take, Store };
struct State {
    bool open{}, locked{}, broken{};
    int items{};
    bool operator==(const State&) const = default;
};
using Changes = std::map<Id, State>;
struct Feature {
    Id id{};
    Kind kind{};
    Id building{};
    int floor{}, index{};
    glm::dvec3 center{};
    glm::vec3 half{};
    glm::vec2 turn{1,0};
    State state;
    bool exterior{};
    uint32_t node = UINT32_MAX;
};
struct Event {
    Id id{};
    Action action{};
    glm::dvec3 position{};
    float audible{}; // Sound radius in metres.
    Id source{};
};
enum class Area { Street, Entry, Room, Threshold, Stair };
struct Step {
    glm::dvec3 position{};
    Area area{};
    Id gate{};
};
struct Node : Step {
    std::vector<uint32_t> links;
};
struct District {
    world::ChunkPos chunk;
    std::vector<Feature> features;
    std::vector<Node> nodes;
    uint32_t node(glm::dvec3, Area, Id gate = 0);
    void link(uint32_t, uint32_t);
};
struct Obstacle { glm::dvec3 center; float radius; };
struct Route {
    std::vector<Step> steps;
    double length{};
    uint64_t revision{};
    explicit operator bool() const { return !steps.empty(); }
};
class Navigation {
    // Districts are editable. The pathfinder reads an immutable snapshot
    // with a single adjacency array, in the same order as the district links.
    struct Waypoint : Step {
        size_t first{}, count{};
    };
    std::vector<Waypoint> nodes_;
    std::vector<uint32_t> links_;
    using Cell=std::pair<int64_t,int64_t>;
    std::map<Cell,std::vector<uint32_t>> spatial_;
public:
    void rebuild(const std::vector<std::shared_ptr<District>>&);
    size_t size() const { return nodes_.size(); }
    // Gates for which passable returns false are excluded from this search.
    Route path(glm::dvec3 from, glm::dvec3 to, const std::function<bool(Id)>& passable,
               std::span<const Obstacle> obstacles = {}) const;
};

// One instance per runtime. All public operations except district construction
// run on its owner thread. Changes are committed to the ledger before rebaking.
class Town {
    ledger::Ledger* book_;
    using Key = std::pair<int32_t,int32_t>;
    std::map<Key, Changes> memory_;
    std::map<Key, std::shared_ptr<District>> tiles_;
    std::map<Id, std::pair<Key,size_t>> index_;
    std::set<Key> dirty_;
    std::vector<Event> events_;
    Navigation navigation_;
    bool rebuild_ = true;
    uint64_t revision_{};
    void store(Key, Id, State);
public:
    explicit Town(ledger::Ledger* book = nullptr) : book_(book) {}
    // Snapshot for the worker. Only called for prefetched regions.
    Changes snapshot(world::ChunkPos);
    void publish(std::shared_ptr<District>);
    void retire(world::ChunkPos);
    bool pending() const { return !dirty_.empty(); }
    std::vector<world::ChunkPos> changed();
    const Feature* find(Id) const;
    const auto& districts() const { return tiles_; }
    std::optional<Id> select(glm::dvec3 eye, glm::dvec3 direction, double reach) const;
    bool act(Id, Action, inventory::Item* transfer = nullptr, int itemType = 0, int limit = 1, Id source = 0);
    // Called on load and for authoritative remote changes.
    bool restore(Id, State);
    std::vector<Event> events();
    const Navigation& navigation();
    Route route(glm::dvec3 from, glm::dvec3 to, bool openDoors = true,
                std::span<const Obstacle> obstacles = {});
    uint64_t revision() const { return revision_; }
};
} // namespace be::play
