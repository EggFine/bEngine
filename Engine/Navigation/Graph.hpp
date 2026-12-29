#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace be::nav {
// Directed, positive integral costs. An edge ID remains stable across closures.
struct Edge {
    int from, to, cost;
    uint32_t modes;
    bool open = true;
};
struct Path {
    int cost{};
    std::vector<int> edges;
};
class Graph {
  public:
    explicit Graph(int count = 0);
    int size() const { return int(out_.size()); }
    int connect(int from, int to, int cost = 1, uint32_t modes = 1);
    void enable(int edge, bool open);
    void setCost(int edge, int cost);
    const Edge& edge(int id) const { return edges_.at(id); }
    std::span<const int> outgoing(int node) const { return out_.at(node); }
    // First discovered equal-cost path wins. The mask restricts traversable edges.
    std::optional<Path> shortest(int from, int to, uint32_t modes = ~0u) const;
    std::vector<int> exact(int from, int budget, uint32_t modes = ~0u) const;
    bool connected(uint32_t modes = ~0u) const;

  private:
    std::vector<Edge> edges_;
    std::vector<std::vector<int>> out_;
    void check(int) const;
};
} // namespace be::nav
