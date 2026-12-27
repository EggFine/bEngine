#pragma once
#include "Runtime/Simulation.hpp"
#include "Network/Channel.hpp"

namespace be::play {
struct Input {
    glm::vec2 move{}; // World X,Z. The server chooses speed and collision.
    Id feature{};
    Action action{};
};
struct Player {
    Id id{};
    glm::dvec3 feet{};
    int items{};
};
struct Snapshot {
    uint64_t tick{},ack{};
    Id self{};
    std::vector<Player> players;
    Changes edits;
    const Player* find(Id) const;
};
struct ServerOptions {
    glm::dvec3 spawn{};
    unsigned short port{};
    bool local=true;
    unsigned capacity=16;
    double radius=48;
};
// One bounded simulation region. Call tick exactly once per fixed step.
// The caller owns the loaded world and save journal.
class Server {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    Server(WorldRuntime&,ServerOptions);
    ~Server();
    unsigned short port() const;
    size_t players() const;
    size_t refused() const;
    Population& population();
    void tick();
};
class Client {
    net::Channel wire_;
    Snapshot previous_,current_;
    uint64_t sequence_{};
public:
    bool connect(const std::string& ip,unsigned short port);
    void send(Input);
    bool poll();
    bool closed() const {return wire_.closed();}
    void close(){wire_.close();}
    const Snapshot& state() const {return current_;}
    std::optional<Player> sample(Id,double fraction) const;
    void apply(Town&) const;
};
} // namespace be::play
