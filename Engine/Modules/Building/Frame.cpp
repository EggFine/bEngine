#include "Modules/Building/Plan.hpp"

#include <algorithm>

// What framed buildings share: columns, and windows between them.
namespace be::building {

GridLine gridLine(int32_t at, int32_t size, int32_t lean) {
    constexpr int32_t Half = 120; // Of the wall it stands in.
    if (lean < 0) return {at + Half - size, at + Half};
    if (lean > 0) return {at - Half, at - Half + size};
    return {at - size / 2, at - size / 2 + size};
}

void raiseColumns(Floor& f, std::span<const GridLine> xs, std::span<const GridLine> ys) {
    for (const GridLine& y : ys)
        for (const GridLine& x : xs) {
            const Rect c{x.from, y.from, x.to, y.to};
            const bool core = std::ranges::any_of(f.rooms, [&](const Room& r) {
                return (r.type == RoomType::Stair || r.type == RoomType::Lift) && !intersect(r.box, c).empty();
            });
            if (!core) f.columns.push_back(c);
        }
}

void glaze(Floor& f, int32_t room, int32_t most, int32_t sill, int32_t height, uint8_t blind) {
    constexpr int32_t Pier = 600; // Between two windows of one gap.
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (!f.facade(w) || w.party || (w.low != room && w.high != room)) continue;
        const bool low = w.low != room; // Out is towards the low side.
        if (blind & bit(w.vertical() ? (low ? Side::Left : Side::Right) : (low ? Side::Front : Side::Back))) continue;
        if (std::ranges::any_of(f.doors, [&](const Door& d) { return d.wall == i && !d.leaf; })) continue;
        std::vector<std::pair<int32_t, int32_t>> doors;
        for (const Door& d : f.doors)
            if (d.wall == i) doors.push_back({d.offset - 2 * Grid, d.offset + d.width + 2 * Grid});
        std::ranges::sort(doors);
        for (auto [a, b] : between(f, i, 2 * Grid)) {
            // Beside the doors, and clear of the corners of the room.
            std::vector<std::pair<int32_t, int32_t>> gaps;
            for (const auto& [from, to] : doors) {
                if (from > a) gaps.push_back({a, std::min(b, from)});
                a = std::max(a, to);
            }
            gaps.push_back({a, b});
            for (const auto& [from, to] : gaps) {
                const int32_t length = to - from;
                if (length < 9 * Grid) continue;
                const int32_t count = most >= length ? 1 : std::max(1, (length + Pier) / (most + Pier));
                const int32_t width = std::min(most, (length - (count - 1) * Pier) / count) / Grid * Grid;
                // Evenly, with the same piers at the ends as between.
                const int32_t spare = length - count * width;
                for (int32_t k = 0; k < count; ++k)
                    f.windows.push_back({i, (from + spare * (k + 1) / (count + 1) + k * width + Grid / 2) / Grid * Grid, width, sill, height});
            }
        }
    }
}

} // namespace be::building
