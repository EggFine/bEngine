#pragma once
#include "Modules/Physics/Fracture.hpp"
#include "Modules/Physics/Ragdoll.hpp"
#include <optional>
#include <string_view>

namespace be::play {
// Shared, renderer-independent fixture used by the sample, tests and MCP.
// All inputs are in the wall's frame with the middle of its bottom edge at zero.
struct WallInput {
    unsigned step{};
    glm::vec3 point{},impulse{};
};
struct WallTrial {
    physics::WallSpec wall;
    unsigned steps=120;
    int workers{};
    std::vector<WallInput> hits;
    std::vector<std::pair<uint16_t,float>> strengths;
    bool projectile{},actor{},diagnostics{};
    unsigned shotStep=1,riseStep{},liftStep{}; // Zero lift leaves the obstacle in place.
    unsigned bodies=256;
    float actorX=.25f;
};
struct WallFrame {
    unsigned step{},anchors{},supported{};
    std::vector<uint16_t> broken;
    std::vector<std::pair<uint16_t,float>> damage;
    std::vector<physics::MemberState> members;
    std::vector<physics::PendingSplit> pending;
    physics::RiseStatus rise;
    physics::Stats stats;
    std::vector<physics::WallPiece> pieces;
    std::vector<physics::DebrisState> debris;
    std::vector<bool> grounded;
    std::optional<glm::vec3> projectile,beam;
    std::vector<physics::Pose> actor;
    bool released{},resting{},rising{},idle{};
    bool hole{},adjacent{};
};
struct WallTrace {
    WallTrial trial;
    std::vector<physics::Bond> bonds;
    std::vector<WallFrame> frames;
    std::vector<physics::Fracture> events;
    std::vector<unsigned> missed;
    unsigned knocked{},blocked{},cleared{},restarted{},stood{};
    std::vector<physics::StepTrace> diagnostics;
    std::vector<physics::RiseEvent> riseEvents;
};
struct WallDifference {
    unsigned step{};
    uint16_t cell{};
    std::string field,expected,actual;
};
WallTrial wallCase(std::string_view name);
WallTrace runWall(const WallTrial&);
// Compare event order and sampled state using several worker and update counts.
std::string checkWallScheduling(const WallTrace&);
std::optional<WallDifference> compareWalls(const WallTrace& expected,const WallTrace& actual);
// Each built-in case checks an outcome beyond matching its own replay.
std::string checkWall(std::string_view name,const WallTrace&);
} // namespace be::play
