#pragma once
#include "PlayerView.hpp"
#include "Tools.hpp"
#include "Runtime/PlayerGoal.hpp"
#include <chrono>

namespace be::mcp::player {
using namespace play;
using Wall=std::chrono::steady_clock;
inline constexpr auto interval=std::chrono::nanoseconds(1000000000/Clock::Hz);
inline constexpr size_t limit=3600;
inline constexpr std::array actions={"open","close","lock","unlock","break","take","store"};
inline constexpr std::array kinds={"door","window","storage","prop"};
inline constexpr std::array objectives={"approach","enter","collect"};
inline constexpr std::array outcomes={"moved","accepted","no_target","wrong_target","rejected"};
inline Json xyz(glm::dvec3 v) { return {v.x,v.y,v.z}; }

struct Sample {
    Controls controls;
    PlayerFrame result;
    glm::dvec3 feet;
    int hand;
    bool grounded;
};

struct Session {
    Document script;
    Logic logic;
    inventory::Item hand;
    PlayerView view;
    std::unique_ptr<WorldRuntime> world;
    std::unique_ptr<PlayerControl> pilot;
    std::vector<Sample> tape;
    double spawnHeight{};
    bool live{};
    Wall::time_point next;
    std::string fault;
    size_t signalCount{};

    explicit Session(Document source);
    void clock(bool run);
    PlayerFrame advance(Controls);
    Json observe() const;
    std::string capture() { return view.capture(*world,*pilot); }
    Json trace(size_t offset,size_t count) const;
    Json execute(const Json& command);
    Json test(const Json& steps);
    Json replay() const;
};
Id parseId(const Json& value);
void checkCommand(const Json& command);
} // namespace be::mcp::player
