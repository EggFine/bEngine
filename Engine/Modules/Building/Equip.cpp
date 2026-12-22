#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>

// Furniture of rooms people work in: islands of desks standing free on the
// floor, a table in the middle of a meeting room, rows of stalls.
namespace be::building {
namespace {

using Items = std::vector<Furniture>;

struct Outfitter {
    Floor& f;
    const std::span<const Rect> shafts;
    const int32_t room;
    det::Rng rng;
    Items placed{};
    const Rect clear = clearBox(f.rooms[size_t(room)]);

    bool put(const Furniture& item) {
        if (!fits(f, item, placed, shafts)) return false;
        placed.push_back(item);
        return true;
    }
    bool open() const { return passable(f, room, placed, shafts); }
    bool stand(FurnitureType t) { return place(f, rng, room, t, placed, shafts); }

    // A box `u`, `v` from the clear box's corner, `long_` along the rows and
    // `deep` across; rows run along x or along y.
    Rect at(bool alongX, int32_t u, int32_t v, int32_t long_, int32_t deep) const {
        return alongX ? Rect{clear.x0 + u, clear.y0 + v, clear.x0 + u + long_, clear.y0 + v + deep}
                      : Rect{clear.x0 + v, clear.y0 + u, clear.x0 + v + deep, clear.y0 + u + long_};
    }

    // Desks face to face in islands, with a way between them and round them.
    void desks(uint32_t eighths) {
        const FurnitureSpec d = spec(FurnitureType::Workstation);
        const bool alongX = clear.width() >= clear.depth() ? rng.chance(1, 4) : rng.chance(3, 4);
        const int32_t length = alongX ? clear.width() : clear.depth(), across = alongX ? clear.depth() : clear.width();
        const int32_t island = 2 * d.depth, aisle = gridRange(rng, 1600, 2000), run = rng.range(2, 4), gap = gridRange(rng, 1000, 1400);
        // The same way at both ends as between.
        const int32_t rows = std::max(1, (across - d.access * 2 + aisle) / (island + aisle));
        const int32_t first = std::max(0, (across - rows * island - (rows - 1) * aisle) / 2 / Grid * Grid);
        for (int32_t row = 0; row < rows; ++row) {
            const int32_t v = first + row * (island + aisle);
            for (int32_t u = gap; u + d.width <= length - gap / 2;) {
                const size_t before = placed.size();
                int32_t end = u;
                for (int32_t k = 0; k < run && end + d.width <= length - gap / 2; ++k, end += d.width)
                    for (const bool far : {false, true}) {
                        Furniture item{FurnitureType::Workstation, room, at(alongX, end, v + (far ? d.depth : 0), d.width, d.depth)};
                        item.facing = alongX ? (far ? Side::Back : Side::Front) : (far ? Side::Right : Side::Left);
                        if (rng.chance(eighths, 8)) put(item);
                    }
                // An island in the way of a door gives up desks from its end.
                while (placed.size() > before && !open()) placed.pop_back();
                u = end + gap;
            }
        }
    }

    void middle(FurnitureType t) {
        const FurnitureSpec s = spec(t);
        for (const bool alongX : {clear.width() >= clear.depth(), clear.width() < clear.depth()}) {
            const int32_t length = alongX ? clear.width() : clear.depth(), across = alongX ? clear.depth() : clear.width();
            if (length < s.width || across < s.depth) continue;
            Furniture item{t, room, at(alongX, (length - s.width) / 2 / Grid * Grid, (across - s.depth) / 2 / Grid * Grid, s.width, s.depth)};
            for (const bool far : {false, true}) {
                item.facing = alongX ? (far ? Side::Back : Side::Front) : (far ? Side::Right : Side::Left);
                if (!put(item)) continue;
                if (open()) return;
                placed.pop_back();
            }
        }
    }

    // Side by side along one wall, up to `most`. Returns how many stand.
    int32_t row(FurnitureType t, Side wall, int32_t most) {
        const FurnitureSpec s = spec(t);
        const bool alongX = wall == Side::Front || wall == Side::Back, far = wall == Side::Back || wall == Side::Right;
        const int32_t length = alongX ? clear.width() : clear.depth(), across = alongX ? clear.depth() : clear.width();
        int32_t count = 0;
        for (int32_t u = 0; u + s.width <= length && count < most;) {
            Furniture item{t, room, at(alongX, u, far ? across - s.depth : 0, s.width, s.depth)};
            item.facing = Side((int(wall) + 2) % 4);
            if (put(item)) {
                if (open()) {
                    ++count, u += s.width;
                    continue;
                }
                placed.pop_back();
            }
            u += Grid;
        }
        return count;
    }

    void restroom(bool men) {
        // Stalls where most of them fit, basins by whatever wall is left.
        Side best = Side::Left;
        int32_t most = -1;
        const Items empty;
        for (const Side s : {Side::Left, Side::Right, Side::Front, Side::Back}) {
            placed = empty;
            const int32_t stalls = row(FurnitureType::Stall, s, 5);
            const int32_t score = 2 * stalls + (stand(FurnitureType::Basin) ? 5 : 0);
            if (score > most) most = score, best = s;
        }
        placed = empty;
        row(FurnitureType::Stall, best, men ? 3 : 5);
        stand(FurnitureType::Basin);
        if (men) row(FurnitureType::Urinal, Side((int(best) + 2) % 4), 4);
        stand(FurnitureType::Basin);
    }
};

} // namespace

void equip(Floor& f, std::span<const Rect> shafts, std::span<const Household> households, uint64_t seed) {
    bool men = false;
    for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
        Room& room = f.rooms[size_t(r)];
        const Household* firm = room.household >= 0 ? &households[size_t(room.household)] : nullptr;
        Outfitter x{f, shafts, r, det::Rng(det::child(firm ? firm->seed : seed, uint64_t(0x0de5 + r)))};
        switch (room.type) {
        case RoomType::Office:
            if (room.box.area() < 28'000'000) {
                x.stand(FurnitureType::Workstation);
                x.stand(FurnitureType::Shelf);
                if (x.rng.chance(1, 2)) x.stand(FurnitureType::Sofa);
            } else {
                // Along the walls first, out of the way of the desks.
                for (int k = x.rng.range(1, 3); k > 0; --k) x.stand(FurnitureType::Shelf);
                x.desks(unlet(*firm) ? 2 : x.rng.chance(1, 4) ? 6 : 8);
            }
            if (std::ranges::none_of(x.placed, [](const Furniture& i) { return i.type == FurnitureType::Workstation; }) &&
                !x.stand(FurnitureType::Workstation)) {
                room.type = RoomType::Storage;
                x.placed.clear();
            }
            break;
        case RoomType::Meeting:
            x.middle(FurnitureType::MeetingTable);
            if (x.placed.empty()) x.middle(FurnitureType::Table);
            if (x.placed.empty() && !x.stand(FurnitureType::Table)) room.type = RoomType::Storage;
            break;
        case RoomType::Restroom: x.restroom(men = !men); break;
        case RoomType::Lobby:
            // The hall behind the street door: somebody sat at a desk there.
            if (std::ranges::any_of(f.doors, [&](const Door& d) { return d.from == Outside && d.to == r && d.width >= 2000; })) {
                x.stand(FurnitureType::Counter);
                x.stand(FurnitureType::Sofa);
                x.stand(FurnitureType::Sofa);
            }
            break;
        default: break;
        }
        f.furniture.insert(f.furniture.end(), x.placed.begin(), x.placed.end());
    }
}

} // namespace be::building
