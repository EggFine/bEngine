#include "Modules/Building/Plan.hpp"

#include <algorithm>

namespace be::building {
namespace {

// Renovations people really make in these homes: the kitchen opened to the
// hall or dining room, or a bedroom given to the hall or living room as a
// dining room. Wet rooms keep their walls, and bearing walls never go.
bool wanted(RoomType a, RoomType b) {
    auto pair = [&](RoomType x, RoomType y) { return (a == x && b == y) || (a == y && b == x); };
    return pair(RoomType::Kitchen, RoomType::Hall) || pair(RoomType::Kitchen, RoomType::Dining) ||
           pair(RoomType::Bedroom, RoomType::Hall) || pair(RoomType::Bedroom, RoomType::Living);
}

// About half of all homes have their living room wide open to the hall or the
// dining room beside it. The wall may carry the floors above, so a stretch of
// it stays at either end and a beam over the opening.
void openUp(Floor& f, int32_t household, uint64_t seed) {
    if (!det::Rng(det::child(seed, uint64_t(0xa7c + f.level))).chance(1, 2)) return;
    const auto type = [&](int32_t r) { return f.rooms[size_t(r)].type; };
    const auto beside = [&](int32_t a, int32_t b) { return type(a) == RoomType::Living && (type(b) == RoomType::Hall || type(b) == RoomType::Dining); };
    for (size_t i = 0; i < f.doors.size(); ++i) {
        Door& d = f.doors[i];
        const Wall& w = f.walls[size_t(d.wall)];
        if (d.leaf || d.from < 0 || d.to < 0 || w.open || w.removed || f.rooms[size_t(d.from)].household != household || f.rooms[size_t(d.to)].household != household) continue;
        if (!beside(d.from, d.to) && !beside(d.to, d.from)) continue;
        bool alone = true;
        for (size_t j = 0; j < f.doors.size(); ++j) alone = alone && (j == i || f.doors[j].wall != d.wall);
        const int32_t width = std::min(size::WideArch, w.length() - 8 * Grid) / Grid * Grid;
        if (!alone || width <= d.width) continue;
        d.width = width, d.offset = (w.length() - width) / 2 / Grid * Grid;
    }
}

} // namespace

void renovate(Floor& f, std::span<Household> households) {
    // Households whose rooms are on this floor, each judged once by its own seed.
    std::vector<char> done(households.size(), 0);
    for (const Room& room : f.rooms) {
        const int32_t h = room.household;
        if (h < 0 || done[size_t(h)]) continue;
        done[size_t(h)] = 1;
        openUp(f, h, households[size_t(h)].seed);
        det::Rng rng(det::child(households[size_t(h)].seed, uint64_t(0x7e0 + f.level)));
        if (!rng.chance(1, 5)) continue;
        // A home that already has a dining room only opens its kitchen.
        bool dining = false;
        for (const Room& r : f.rooms) dining = dining || (r.household == h && r.type == RoomType::Dining);
        std::vector<int32_t> candidates;
        for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
            const Wall& w = f.walls[size_t(i)];
            // Not a stub of wall: the point is to open one room to the other.
            if (w.bearing || w.removed || w.exterior() || w.length() < 1500) continue;
            const Room& a = f.rooms[size_t(w.low)];
            const Room& c = f.rooms[size_t(w.high)];
            const bool bedroom = a.type == RoomType::Bedroom || c.type == RoomType::Bedroom;
            if (a.household == h && c.household == h && wanted(a.type, c.type) && !(dining && bedroom))
                candidates.push_back(i);
        }
        if (candidates.empty()) continue;
        const int32_t pick = candidates[rng.below(uint32_t(candidates.size()))];
        Wall& w = f.walls[size_t(pick)];
        w.removed = true;
        ++households[size_t(h)].renovations;
        for (int32_t side : {w.low, w.high})
            if (f.rooms[size_t(side)].type == RoomType::Bedroom) f.rooms[size_t(side)].type = RoomType::Dining;
        // The door in that wall becomes the whole open span; without one, the span opens anew.
        bool reused = false;
        for (Door& d : f.doors)
            if (d.wall == pick) {
                d.offset = 0, d.width = w.length(), d.leaf = false, reused = true;
                break;
            }
        if (!reused) f.doors.push_back({pick, 0, w.length(), w.low, w.high, false});
    }
}

} // namespace be::building
