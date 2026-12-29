#pragma once

#include "Core/Deterministic.hpp"
#include "Modules/Building/Space.hpp"

#include <optional>
#include <utility>

namespace be::building {

// A single room while its walls, openings and shafts stay fixed. Furniture
// trials share the raster and the flood-fill storage, never reachability.
class RoomLayout {
public:
    RoomLayout(const Floor& floor, int32_t index, std::span<const Rect> obstacles)
        : f(floor), room(index), shafts(obstacles), area(grow(f.rooms[size_t(room)].box, Passage / 2)),
          nx(area.width() / Grid), ny(area.depth() / Grid) {}

    bool passable(std::span<const Furniture> items, bool ajar);
    bool place(det::Rng&, FurnitureType, std::vector<Furniture>& placed, bool ajar);
    bool placeFree(FurnitureType, std::vector<Furniture>& placed, bool ajar);

private:
    const Floor& f;
    int32_t room;
    std::span<const Rect> shafts;
    Rect area;
    int32_t nx, ny;
    std::optional<bool> prepared;
    std::vector<uint8_t> base, cells, seen;
    std::vector<int32_t> sum;
    std::vector<std::pair<int32_t, int32_t>> points, open;
    std::vector<size_t> doorEnds;

    void mark(Rect, uint8_t value);
    void prepare(bool ajar);
};

} // namespace be::building
