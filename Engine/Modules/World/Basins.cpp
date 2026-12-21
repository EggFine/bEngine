#include "Modules/World/Noise.hpp"
#include "Modules/World/World.hpp"

#include <algorithm>
#include <queue>
#include <tuple>

namespace be::world {
namespace {

constexpr int dxs[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dzs[8] = {0, 0, 1, -1, 1, -1, 1, -1};
// A hollow floods at most this many lattice steps out and this many nodes
// deep before it counts as a closed basin.
constexpr int64_t Radius = 3;
constexpr int Flooded = 20;

} // namespace

// Water filling a hollow rises over the lowest ground around it, one node at
// a time, until it reaches a node that drains away from the hollow: the
// outlet. A priority flood limited to a few nodes, so any machine and any
// block find the same outlet.
const Generator::Basin& Generator::basin(int64_t px, int64_t pz) {
    const uint64_t key = cellKey(px, pz);
    if (const auto it = basins_.find(key); it != basins_.end()) return it->second;
    Basin b;
    std::vector<uint64_t> members{key}, seen{key};
    using Entry = std::tuple<int32_t, uint64_t, int64_t, int64_t>; // Height, key for ties, node.
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> rim;
    const auto visit = [&](int64_t x, int64_t z) {
        for (int k = 0; k < 8; ++k) {
            const int64_t nx = x + dxs[k], nz = z + dzs[k];
            if (std::max(std::abs(nx - px), std::abs(nz - pz)) > Radius) continue;
            const uint64_t n = cellKey(nx, nz);
            if (std::ranges::find(seen, n) != seen.end()) continue;
            seen.push_back(n);
            rim.push({nodeRelief(nx, nz), n, nx, nz});
        }
    };
    const auto member = [&](int64_t x, int64_t z) { return std::ranges::find(members, cellKey(x, z)) != members.end(); };
    // Whether water leaving a node finds its way back into the hollow.
    const auto returns = [&](int64_t x, int64_t z) {
        for (int step = 0; step < 12; ++step) {
            if (member(x, z)) return true;
            const int8_t d = downhill(x, z);
            if (d < 0) return false;
            x += dxs[d], z += dzs[d];
        }
        return false;
    };
    int32_t level = nodeRelief(px, pz);
    visit(px, pz);
    for (int n = 0; n < Flooded && !rim.empty(); ++n) {
        const auto [h, k, x, z] = rim.top();
        rim.pop();
        level = std::max(level, h);
        const int8_t d = downhill(x, z);
        if (h < 0 || (d >= 0 && !returns(x + dxs[d], z + dzs[d]))) {
            b.spills = true;
            b.ox = x, b.oz = z;
            b.hops = int32_t(std::max(std::abs(x - px), std::abs(z - pz)));
            break;
        }
        members.push_back(k);
        visit(x, z);
    }
    if (b.spills) {
        b.level = level;
        std::ranges::sort(members);
        b.members = std::move(members);
    } else {
        // A closed basin keeps a lake halfway up to its lowest rim.
        int32_t lowest = INT32_MAX;
        for (int k = 0; k < 8; ++k) lowest = std::min(lowest, nodeRelief(px + dxs[k], pz + dzs[k]));
        b.level = nodeRelief(px, pz) + (lowest - nodeRelief(px, pz)) / 2;
        b.members = {key};
    }
    return basins_.emplace(key, std::move(b)).first->second;
}

} // namespace be::world
