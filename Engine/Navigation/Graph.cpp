#include "Navigation/Graph.hpp"
#include <algorithm>
#include <queue>
#include <limits>
#include <stdexcept>
#include <functional>

namespace be::nav {
Graph::Graph(int count) {
    if (count < 0) throw std::invalid_argument("Negative node count");
    out_.resize(count);
}
void Graph::check(int node) const {
    if (node < 0 || node >= size()) throw std::out_of_range("Invalid route node");
}
int Graph::connect(int from, int to, int cost, uint32_t modes) {
    check(from);
    check(to);
    if (cost <= 0 || !modes) throw std::invalid_argument("Invalid route cost or mode");
    int id = int(edges_.size());
    edges_.push_back({from, to, cost, modes});
    out_[from].push_back(id);
    return id;
}
void Graph::enable(int id, bool open) {
    edges_.at(id).open = open;
}
void Graph::setCost(int id, int cost) {
    if (cost <= 0) throw std::invalid_argument("Expected a positive cost");
    edges_.at(id).cost = cost;
}
std::optional<Path> Graph::shortest(int from, int to, uint32_t modes) const {
    check(from);
    check(to);
    using Q = std::pair<int, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
    std::vector<int> dist(size(), -1), back(size(), -1);
    q.emplace(0, from);
    dist[from] = 0;
    while (!q.empty()) {
        auto [cost, node] = q.top();
        q.pop();
        if (cost != dist[node]) continue;
        if (node == to) break;
        for (int id : out_[node]) {
            const auto& e = edge(id);
            if (!e.open || !(e.modes & modes) || e.cost > std::numeric_limits<int>::max() - cost) continue;
            const int d = cost + e.cost;
            if (dist[e.to] != -1 && dist[e.to] <= d) continue;
            dist[e.to] = d;
            back[e.to] = id;
            q.emplace(d, e.to);
        }
    }
    if (dist[to] < 0) return {};
    Path path{dist[to], {}};
    for (int i = to; i != from; i = edge(back[i]).from) path.edges.push_back(back[i]);
    std::ranges::reverse(path.edges);
    return path;
}
std::vector<int> Graph::exact(int from, int budget, uint32_t modes) const {
    check(from);
    if (budget < 0 || size_t(budget) + 1 > (1u << 24) / out_.size())
        throw std::length_error("Route budget too large");
    std::vector<bool> reached((size_t(budget) + 1) * out_.size());
    reached[from] = true;
    for (int cost = 0; cost < budget; ++cost)
        for (int i = 0; i < size(); ++i)
            if (reached[cost * size() + i]) {
                for (int id : out_[i]) {
                    const auto& e = edge(id);
                    if (e.open && (e.modes & modes) && e.cost <= budget - cost)
                        reached[(cost + e.cost) * size() + e.to] = true;
                }
            }
    std::vector<int> result;
    for (int i = 0; i < size(); ++i)
        if (reached[budget * size() + i]) result.push_back(i);
    return result;
}
bool Graph::connected(uint32_t modes) const {
    if (!size()) return false;
    // Strong connectivity needs one traversal on each orientation.
    for (bool reverse : {false, true}) {
        std::vector<std::vector<int>> list(size());
        for (auto& e : edges_)
            if (e.open && (e.modes & modes)) list[reverse ? e.to : e.from].push_back(reverse ? e.from : e.to);
        std::vector<bool> seen(size());
        std::vector<int> todo{0};
        seen[0] = true;
        for (size_t i = 0; i < todo.size(); ++i)
            for (int j : list[todo[i]])
                if (!seen[j]) {
                    seen[j] = true;
                    todo.push_back(j);
                }
        if (todo.size() != out_.size()) return false;
    }
    return true;
}
} // namespace be::nav
