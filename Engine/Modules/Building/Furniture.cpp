#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>
#include <array>
#include <climits>

// Furniture slots by room use. Each household's seed decides which optional
// pieces it owns and where they stand, so neighbours with the same plan still
// live differently.
namespace be::building {

const char* name(FurnitureType t) {
    static constexpr const char* names[FurnitureTypes] = {
        "bed",    "single_bed", "wardrobe", "desk",   "sofa",   "tv_stand", "table",
        "stove",  "sink",       "fridge",   "toilet", "basin",  "shower",   "shoe_cabinet", "counter", "shelf",
        "workstation", "meeting_table", "stall", "urinal", "bicycle", "clutter"};
    return int(t) < FurnitureTypes ? names[int(t)] : "?";
}

namespace {

struct Wish {
    FurnitureType type, fallback;
    uint32_t chance; // In eighths; 8 means required.
};

constexpr int64_t M2 = 1'000'000;

// Large rooms hold more, so none stands empty in the middle.
std::vector<Wish> wishes(RoomType t, int64_t area, bool roomy) {
    using F = FurnitureType;
    std::vector<Wish> out;
    const auto want = [&](F type, uint32_t chance) { out.push_back({type, type, chance}); };
    switch (t) {
    case RoomType::Bedroom:
        out.push_back({F::Bed, F::SingleBed, 8});
        want(F::Wardrobe, 7), want(F::Desk, 5), want(F::Shelf, area >= 14 * M2 ? 5 : 3), want(F::Wardrobe, area >= 14 * M2 ? 4 : 2);
        if (area >= 18 * M2) want(F::Sofa, 3);
        break;
    case RoomType::Living:
        want(F::Sofa, 8), want(F::TvStand, 7), want(F::Table, 5), want(F::Shelf, 4), want(F::Sofa, area >= 18 * M2 ? 4 : 2);
        if (area >= 18 * M2) want(F::ShoeCabinet, 4);
        if (area >= 22 * M2) want(F::Table, 5), want(F::Shelf, 4);
        break;
    case RoomType::Kitchen:
        want(F::Stove, 8), want(F::Sink, 8), want(F::Fridge, 6), want(F::Counter, 4), want(F::Table, area >= 11 * M2 ? 5 : 2);
        break;
    case RoomType::Bath: want(F::Toilet, 8), want(F::Basin, 8), want(F::Shower, 5); break;
    case RoomType::Dining:
        want(F::Table, 8), want(F::Shelf, 4);
        if (area >= 14 * M2) want(F::Fridge, 3), want(F::Sofa, 3), want(F::ShoeCabinet, 4);
        break;
    case RoomType::Hall:
        // One wide enough to sit in is the family's room on that storey.
        if (roomy && area >= 12 * M2) want(F::Sofa, 6), want(F::TvStand, 5), want(F::Table, 6), want(F::Shelf, 5), want(F::Desk, 4);
        else want(F::Table, 4);
        want(F::ShoeCabinet, 6), want(F::Clutter, 5);
        // A long one fills up with what the rooms have no place for.
        if (area >= 8 * M2) want(F::Bicycle, 3), want(F::Shelf, 4);
        for (int64_t more = std::min<int64_t>(area / (6 * M2), 6); more > 1; --more) want(more % 2 ? F::ShoeCabinet : F::Clutter, 4);
        break;
    case RoomType::Shop:
        want(F::Counter, 8), want(F::Shelf, 7), want(F::Shelf, 5);
        for (int64_t more = std::min<int64_t>(area / (7 * M2), 8); more > 2; --more) want(F::Shelf, 6);
        if (area >= 25 * M2) want(F::Fridge, 5), want(F::Table, 4);
        want(F::Clutter, 5);
        break;
    case RoomType::Storage:
        want(F::Shelf, 6);
        for (int64_t more = std::min<int64_t>(area / (5 * M2), 4); more > 1; --more) want(F::Shelf, 5);
        want(F::Clutter, 6), want(F::Bicycle, 3);
        break;
    default: break;
    }
    return out;
}

// What a room becomes when no arrangement holds what its use requires. Baths,
// kitchens and shops have no lesser use: the plan must give them the space.
RoomType lesser(RoomType t) {
    switch (t) {
    case RoomType::Dining:
    case RoomType::Living: return RoomType::Hall;
    case RoomType::Bedroom: return RoomType::Storage;
    default: return t;
    }
}

// Standing against side `s` of the clear box at `along` from its low corner.
Furniture against(int32_t room, FurnitureType type, Rect c, Side s, int32_t along) {
    const FurnitureSpec sp = spec(type);
    Furniture f{type, room, {}, s};
    switch (s) {
    case Side::Back: f.box = {c.x0 + along, c.y1 - sp.depth, c.x0 + along + sp.width, c.y1}, f.facing = Side::Front; break;
    case Side::Front: f.box = {c.x0 + along, c.y0, c.x0 + along + sp.width, c.y0 + sp.depth}, f.facing = Side::Back; break;
    case Side::Left: f.box = {c.x0, c.y0 + along, c.x0 + sp.depth, c.y0 + along + sp.width}, f.facing = Side::Right; break;
    case Side::Right: f.box = {c.x1 - sp.depth, c.y0 + along, c.x1, c.y0 + along + sp.width}, f.facing = Side::Left; break;
    }
    return f;
}

} // namespace

// Tries every wall of the room in a random order, corners first, and keeps the
// first spot that fits and leaves the room passable.
bool place(Floor& f, det::Rng& rng, int32_t room, FurnitureType type, std::vector<Furniture>& placed,
           std::span<const Rect> shafts, bool ajar) {
    const Rect c = clearBox(f.rooms[size_t(room)]);
    std::array<Side, 4> sides{Side::Front, Side::Right, Side::Back, Side::Left};
    for (size_t i = sides.size(); i > 1; --i) std::swap(sides[i - 1], sides[rng.below(uint32_t(i))]);
    const auto alongX = [](Side s) { return s == Side::Front || s == Side::Back; };
    // A sofa looks across a long room rather than down it.
    if (type == FurnitureType::Sofa && std::abs(c.width() - c.depth()) >= 1000)
        std::ranges::stable_partition(sides, [&](Side s) { return alongX(s) == (c.width() > c.depth()); });
    // A television faces the sofa from the opposite wall, as straight as may be.
    const Furniture* seat = nullptr;
    if (type == FurnitureType::TvStand)
        for (const Furniture& o : placed)
            if (o.type == FurnitureType::Sofa && !seat) seat = &o, sides = {o.facing, o.facing, o.facing, o.facing};
    const int32_t width = spec(type).width;
    for (size_t si = 0; si < sides.size(); ++si) {
        const Side s = sides[si];
        if (si > 0 && s == sides[si - 1]) continue;
        const int32_t length = alongX(s) ? c.width() : c.depth();
        const int32_t steps = (length - width) / Grid;
        if (steps < 0) continue;
        // Along a hall things stand anywhere, not only in its corners.
        const int32_t first = f.rooms[size_t(room)].type == RoomType::Hall ? int32_t(rng.below(uint32_t(steps + 1))) : -1;
        const int32_t straight = !seat ? 0 : std::clamp((alongX(s) ? seat->box.x0 + seat->box.x1 - 2 * c.x0 : seat->box.y0 + seat->box.y1 - 2 * c.y0) / 2 - width / 2, 0, steps * Grid) / Grid;
        for (int32_t k = 0; k <= (seat ? 2 * steps + 1 : steps); ++k) {
            const int32_t at = seat ? straight + (k % 2 ? -(k + 1) / 2 : k / 2) : first >= 0 ? (first + k) % (steps + 1) : k % 2 ? steps - k / 2 : k / 2;
            if (at < 0 || at > steps) continue;
            const int32_t along = at * Grid;
            Furniture item = against(room, type, c, s, along);
            if (!fits(f, item, placed, shafts)) continue;
            placed.push_back(item);
            if (passable(f, room, placed, shafts, ajar)) return true;
            placed.pop_back();
        }
    }
    return false;
}

bool placeFree(Floor& f, int32_t room, FurnitureType type, std::vector<Furniture>& placed, std::span<const Rect> shafts, bool ajar) {
    const Rect c = clearBox(f.rooms[size_t(room)]);
    const FurnitureSpec s = spec(type);
    for (const bool alongX : {c.width() >= c.depth(), c.width() < c.depth()}) {
        const int32_t w = alongX ? s.width : s.depth, d = alongX ? s.depth : s.width;
        if (c.width() < w || c.depth() < d) continue;
        const int32_t x = c.x0 + (c.width() - w) / 2 / Grid * Grid, y = c.y0 + (c.depth() - d) / 2 / Grid * Grid;
        for (const bool far : {false, true}) {
            const Furniture item{type, room, {x, y, x + w, y + d}, alongX ? (far ? Side::Back : Side::Front) : (far ? Side::Right : Side::Left)};
            if (!fits(f, item, placed, shafts)) continue;
            placed.push_back(item);
            if (passable(f, room, placed, shafts, ajar)) return true;
            placed.pop_back();
        }
    }
    return false;
}

namespace {
// Furnishes one room in the first of a few arrangements that holds everything
// required, or the fullest. Returns how many required pieces are missing.
int32_t arrange(Floor& f, int32_t r, uint64_t seed, std::span<const Rect> shafts, std::vector<Furniture>& best) {
    // A first piece can stand where it leaves no room for a second one a
    // small room also needs, so later attempts place them the other way round.
    // The last ones only leave a way once the doors are shut.
    int32_t bestMissing = INT32_MAX;
    const Rect box = f.rooms[size_t(r)].box;
    const bool roomy = std::min(box.width(), box.depth()) >= 3000;
    const std::vector<Wish> list = wishes(f.rooms[size_t(r)].type, box.area(), roomy);
    for (uint64_t attempt = 0; attempt < 24 && bestMissing > 0; ++attempt) {
        const bool ajar = attempt < 12;
        det::Rng rng(det::child(seed, uint64_t(r) + (attempt << 32)));
        std::vector<Wish> order = list;
        if (attempt % 2 && order.size() > 1 && order[1].chance == 8) std::swap(order[0], order[1]);
        std::vector<Furniture> placed;
        int32_t missing = 0;
        for (const Wish& w : order) {
            if (!rng.chance(w.chance, 8)) continue;
            // Many a table stands in the middle of the floor, with people all round it.
            const bool free = roomy && w.type == FurnitureType::Table && f.rooms[size_t(r)].type != RoomType::Kitchen && rng.chance(5, 8);
            const bool ok = (free && placeFree(f, r, w.type, placed, shafts, ajar)) ||
                            place(f, rng, r, w.type, placed, shafts, ajar) ||
                            (w.fallback != w.type && place(f, rng, r, w.fallback, placed, shafts, ajar));
            missing += !ok && w.chance == 8;
        }
        if (missing < bestMissing) bestMissing = missing, best = std::move(placed);
    }
    return bestMissing;
}
// Takes away a room's balcony and its door. Nothing but balconies refers to
// doors added this late, so only their indices move.
bool dropBalcony(Floor& f, int32_t room) {
    for (size_t i = 0; i < f.balconies.size(); ++i) {
        if (f.balconies[i].room != room) continue;
        const int32_t door = f.balconies[i].door;
        f.doors.erase(f.doors.begin() + door);
        f.balconies.erase(f.balconies.begin() + std::ptrdiff_t(i));
        for (Balcony& c : f.balconies) c.door -= c.door > door;
        return true;
    }
    return false;
}
} // namespace

bool holdsNeeds(Floor& f, int32_t room, std::span<const Rect> shafts) {
    std::vector<Furniture> any;
    return arrange(f, room, 0, shafts, any) == 0;
}

void furnish(Floor& f, std::span<const Rect> shafts, std::span<const Household> households) {
    for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
        Room& room = f.rooms[size_t(r)];
        if (room.household < 0) continue;
        const uint64_t seed = households[size_t(room.household)].seed;
        std::vector<Furniture> best;
        // Doors, shafts and odd plot sizes can leave a room that cannot serve
        // the use the plan had for it. It gives up its balcony door first, then
        // takes a lesser use.
        while (arrange(f, r, seed, shafts, best) > 0) {
            if (dropBalcony(f, r)) continue;
            if (lesser(room.type) == room.type) break;
            room.type = lesser(room.type);
        }
        f.furniture.insert(f.furniture.end(), best.begin(), best.end());
    }
}

std::vector<std::vector<FurnitureType>> requirements(RoomType room) {
    using F = FurnitureType;
    switch (room) { // What `equip` puts there.
    case RoomType::Office: return {{F::Workstation}};
    case RoomType::Meeting: return {{F::MeetingTable, F::Table}};
    case RoomType::Restroom: return {{F::Stall}, {F::Basin}};
    default: break;
    }
    std::vector<std::vector<F>> out;
    for (const Wish& w : wishes(room, 0, false))
        if (w.chance == 8) out.push_back(w.fallback == w.type ? std::vector{w.type} : std::vector{w.type, w.fallback});
    return out;
}

} // namespace be::building
