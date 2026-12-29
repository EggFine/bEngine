#pragma once
#include "Runtime/WorldRuntime.hpp"
#include <array>

namespace be::play {
enum class Intent { Idle, Patrol, Investigate, Pursue, Search };
struct Agent {
    Id id{};
    glm::dvec3 feet{}, target{}, facing{0,0,-1};
    Intent intent{};
    double speed = 1.7, sight = 18, hearing = 1, memory{};
    std::vector<glm::dvec3> patrol;
    size_t nextPatrol{};
    Route route;
    size_t next{};
    double retry{};
    void go(glm::dvec3 destination, Intent);
    std::string save() const;
    static Agent load(std::string_view);
};
struct Senses {
    std::optional<glm::dvec3> player;
    std::span<const Event> sounds;
    std::span<const Obstacle> obstacles;
    std::function<bool(glm::dvec3,glm::dvec3)> visible;
};
enum class Result { Success, Failure, Running };
using Behaviour = std::function<Result(Agent&,const Senses&)>;
Behaviour sequence(std::vector<Behaviour>);
Behaviour selector(std::vector<Behaviour>);
Behaviour guard();
// Perception runs for all active agents. Only path requests are budgeted,
// in rotating order. Waypoints and actor coordinates stay in absolute metres.
class Crowd {
    size_t cursor_{};
public:
    Behaviour decide = guard();
    size_t tick(std::span<Agent>,Town&,const Senses&,double dt,size_t pathBudget=8);
};
class Grip {
    std::weak_ptr<physics::World> world_;
    physics::Id id_=physics::Id::None;
    glm::quat rotation_{1,0,0,0};
public:
    Grip()=default;
    Grip(const Grip&)=delete;
    Grip& operator=(const Grip&)=delete;
    ~Grip() { drop(); }
    bool grab(WorldRuntime&,glm::dvec3 eye,glm::dvec3 direction,double reach=3);
    bool pull(WorldRuntime&,glm::dvec3 target,float force=500);
    void drop();
    bool holding() const;
};

struct FrameSample {
    double milliseconds{}, simulation{}, render{}, upload{};
    size_t resident{}, queued{}, gpuBytes{}, bodies{};
    double physics{},gpu{};
    size_t draws{},triangles{};
    uint64_t submission{},generation{};
    bool resolved{},timed{},counted{},presented{};
    double wait{},acquire{},record{},submit{},present{};
    bool external{};
};
class Profiler {
    std::array<FrameSample,240> frames_{};
    size_t count_{}, next_{};
public:
    void record(FrameSample);
    // Join the fence result to the original CPU sample. Ignore retries,
    // duplicate results and samples that have already aged out of the ring.
    bool complete(const FrameSample& result);
    size_t size() const { return count_; }
    const FrameSample& latest(size_t ago=0) const;
    double percentile(double fraction) const;
    std::string csv() const;
    std::string detailedCsv() const;
};
} // namespace be::play
