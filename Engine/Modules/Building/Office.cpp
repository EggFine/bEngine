#include "Modules/Building/Flats.hpp"
#include "Modules/Building/Sizes.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdlib>
#include <utility>

// Office buildings on a concrete frame, their entrance on the street: from the
// offices of a small authority, three storeys high, to towers of 22. They have
// one of two plans. A slab has rooms on both sides of
// one corridor:
//
//   | firm | stair, lifts | toilets | firm | firm  |stair|  back
//   |------------------------ corridor ------------------|
//   | firm         | entrance hall  | firm  | firm       |  y = 0, the street
//
// On a deeper plot a block stands round a core, with the corridor round it:
//
//   | firm         | firm                  | firm        |
//   |       |------------ corridor ---------------|      |
//   | firm  |  | stair | toilets | stair |  | firm        |
//   |       |  |       | lifts   |       |  |             |
//   |       |------------ corridor ---------------|      |
//   | firm         | entrance hall         | firm        |  y = 0, the street
//
// Every storey is let anew: who rents how much of it changes from floor to
// floor, the core and the columns never do.
namespace be::building {
namespace {

inline constexpr int32_t FrameWall = 240, StairWidth = size::StairWell, LiftWidth = 2300, LiftDepth = 2500, LeastRow = 6000;
// A bay takes a stair with two lifts beside it, and the row behind, or the
// core, is as deep as a stair needs under the high ground floor.
inline constexpr int32_t LeastBay = StairWidth + 2 * LiftWidth, StairRow = 7300, LeastCore = 7500;

struct Design {
    bool block = false;
    int32_t storeys = 0, ground = 0, storey = 0; // Storeys, and how high the first and the others are.
    std::vector<int32_t> xs; // Column lines across the front, from the left end.
    int32_t front = 0, back = 0, depth = 0; // Where the front rooms end and the back rooms begin.
    int32_t column = 0;
    // A slab: the bays of the stair with the lifts, the toilets and the second stair, at one end.
    int32_t core = 0, toilets = 0, escape = 0;
    // A block: the depth of the rooms at its sides, and the corridors.
    int32_t side = 0, aisle = 0, corridor = 0, lift = 0, lifts = 0;
    int32_t pane = 0, sill = 0, glass = 0; // The widest window, and its heights.
    bool shops = false; // Along the street, either side of the entrance.
    Cladding cladding = Cladding::Painted;
    int32_t width() const { return xs.back(); }
};

inline constexpr int32_t SlabWidth = 3 * LeastBay, SlabDepth = LeastRow + size::Hall + StairRow;
inline constexpr int32_t BlockWidth = 2 * LeastRow + 2 * size::Hall + 2 * StairWidth + 3 * LiftWidth, BlockDepth = 2 * LeastRow + 2 * size::Hall + LeastCore;

// What the outside of a building of that height is made of. Glass is for tall
// ones, paint and tiles for small ones.
Cladding clad(det::Rng& rng, int32_t storeys) {
    static constexpr uint32_t shares[3][size_t(Cladding::Count)] = {{35, 35, 30, 0, 0, 0}, {14, 20, 26, 26, 7, 7}, {0, 8, 22, 24, 23, 23}};
    uint32_t at = rng.below(100);
    size_t k = 0;
    for (const auto& row = shares[storeys <= 5 ? 0 : storeys <= 12 ? 1 : 2]; at >= row[k]; ++k) at -= row[k];
    return Cladding(k);
}

// Its windows: how wide at most, and their heights.
void openUp(det::Rng& rng, Design& d) {
    d.cladding = clad(rng, d.storeys);
    const int32_t most = d.storey - 1300; // Under the beam, from the usual sill on.
    d.pane = INT_MAX, d.sill = 900;
    switch (d.cladding) {
    case Cladding::Painted:
        // Two windows to a bay in the older ones, a wide one in the others.
        if (rng.chance(1, 2)) d.pane = gridRange(rng, 1800, 2700);
        d.glass = gridRange(rng, 2000, std::min(2300, most));
        break;
    case Cladding::Tiled: d.pane = gridRange(rng, 1500, 2100), d.glass = gridRange(rng, 1900, std::min(2200, most)); break;
    case Cladding::Piers: d.pane = gridRange(rng, 1800, 2100), d.glass = most; break;
    case Cladding::Strips: d.glass = gridRange(rng, 1900, std::min(2200, most)); break;
    default: d.sill = gridRange(rng, 200, 800), d.glass = d.storey - 500 - d.sill; break; // From knee height to the ceiling.
    }
}

Design design(det::Rng& rng, int32_t width, int32_t depth) {
    Design d;
    // Grows a length past its least as far as `slack` allows.
    const auto grow = [&](int32_t& slack, int32_t least, int32_t most, int32_t times = 1) {
        const int32_t size = gridRange(rng, least, std::min(most, least + slack / times));
        slack -= times * (size - least);
        return size;
    };
    d.block = width >= BlockWidth && depth >= BlockDepth && rng.chance(1, 2);
    d.shops = rng.chance(1, 2);
    const uint32_t size = rng.below(100);
    if (d.block) {
        int32_t across = width - BlockWidth, along = depth - BlockDepth;
        // The tall ones are slender.
        d.storeys = size < 40 ? rng.range(6, 12) : rng.range(13, 22);
        if (d.storeys > 12) across = std::min(across, 5000), along = std::min(along, 3000);
        d.ground = gridRange(rng, 4600, 5000), d.storey = gridRange(rng, 4000, 4300);
        d.column = 800;
        d.lifts = across >= LiftWidth && rng.chance(1, 2) ? 4 : 3;
        across -= (d.lifts - 3) * LiftWidth;
        d.lift = grow(across, LiftWidth, 2500, d.lifts);
        d.aisle = grow(across, size::Hall, size::WideHall, 2);
        d.side = grow(across, LeastRow, 8000, 2);
        d.corridor = grow(along, size::Hall, size::WideHall, 2);
        d.front = grow(along, LeastRow, 8000, 2);
        const int32_t core = grow(along, LeastCore, 8000);
        d.back = d.front + 2 * d.corridor + core, d.depth = d.back + d.front;
        // Three bays before the core, so that the way in lies between two columns.
        const int32_t middle = 2 * d.aisle + 2 * StairWidth + d.lifts * d.lift;
        d.xs = {0, d.side};
        for (int32_t k = 1; k <= 3; ++k) d.xs.push_back(d.side + middle * k / 3 / Grid * Grid);
        d.xs.push_back(d.xs.back() + d.side);
        openUp(rng, d);
        return d;
    }
    // Three to five storeys for an authority, without shops, or up to eleven.
    d.storeys = size < 45 ? rng.range(3, 5) : size < 78 ? rng.range(6, 8) : rng.range(9, 11);
    d.ground = gridRange(rng, 4200, 4500), d.storey = gridRange(rng, 3800, 4100);
    if (d.storeys <= 5) d.shops = false;
    d.column = 600;
    const int32_t bays = std::min(width / LeastBay, 7), bay = gridRange(rng, LeastBay, std::min(9000, width / bays));
    for (int32_t k = 0; k <= bays; ++k) d.xs.push_back(k * bay);
    int32_t along = depth - SlabDepth;
    d.front = grow(along, LeastRow, 7500);
    d.back = d.front + grow(along, size::Hall, size::WideHall);
    d.depth = d.back + grow(along, StairRow, 7900);
    // The second stair at one end, the first well towards the other.
    d.core = rng.range(1, std::max(1, (bays - 1) / 2));
    d.toilets = d.core + 1 < bays - 1 && rng.chance(1, 2) ? d.core + 1 : d.core - 1;
    d.escape = bays - 1;
    if (rng.chance(1, 2)) d.core = bays - 1 - d.core, d.toilets = bays - 1 - d.toilets, d.escape = 0;
    openUp(rng, d);
    return d;
}

// A stretch of a row that one firm rents: its windows on side `out`, its door
// on the corridor behind.
struct Lot {
    Rect box;
    Side out = Side::Front;
    int32_t corridor = -1;
    int32_t corner = 0; // Which end of it runs past the corridor: the low one, the high one or neither.
};
struct Firm {
    int32_t household = -1, office = -1, corridor = -1;
    std::vector<int32_t> rooms; // Off the office.
    bool shop = false;
};
struct Storey {
    std::vector<int32_t> corridors, stairs, lifts, toilets;
    int32_t landing = -1, hall = -1, passage = -1; // Before the lifts of a slab; the ways in from the street and at the back.
    std::vector<Firm> firms;
};

struct Planner {
    Building& b;
    const Design& d;
    det::Rng rng; // For one storey.
    Floor& f;
    const int32_t ox, oy, level;
    Storey s{};

    int32_t shared(RoomType t, Rect r) { return addRoom(f, t, -1, {ox + r.x0, oy + r.y0, ox + r.x1, oy + r.y1}); }

    void let(const Lot& lot, bool shop) {
        Firm firm;
        firm.household = int32_t(b.households.size()), firm.corridor = lot.corridor, firm.shop = shop;
        b.households.push_back({level, -1, 0, {}});
        const bool across = lot.out == Side::Front || lot.out == Side::Back;
        const int32_t length = across ? lot.box.width() : lot.box.depth(), deep = across ? lot.box.depth() : lot.box.width();
        // A piece from `a` to `c` along the row, and from `near` to `far` in from the windows.
        const auto piece = [&](RoomType t, int32_t a, int32_t c, int32_t near, int32_t far) {
            const Rect& k = lot.box;
            Rect r = across ? Rect{k.x0 + a, k.y0 + near, k.x0 + c, k.y0 + far} : Rect{k.x0 + near, k.y0 + a, k.x0 + far, k.y0 + c};
            if (lot.out == Side::Back) r.y0 = k.y1 - far, r.y1 = k.y1 - near;
            if (lot.out == Side::Right) r.x0 = k.x1 - far, r.x1 = k.x1 - near;
            return addRoom(f, t, firm.household, {ox + r.x0, oy + r.y0, ox + r.x1, oy + r.y1});
        };
        // At one end the manager by the windows and a meeting room behind.
        // Between piers it takes half a bay, so that its walls meet one of them.
        const bool halves = d.cladding == Cladding::Piers && !d.block;
        const int32_t strip = halves ? (d.xs[1] - d.xs[0]) / 2 / Grid * Grid : gridRange(rng, 3300, 3900);
        const bool divided = !shop && length - strip >= (halves ? 3600 : 4200) && deep >= 5800 && rng.chance(3, 4);
        const bool low = lot.corner ? lot.corner < 0 : rng.chance(1, 2);
        const int32_t from = divided && low ? strip : 0, to = divided && !low ? length - strip : length;
        firm.office = piece(shop ? RoomType::Shop : RoomType::Office, from, to, 0, deep);
        if (divided) {
            const int32_t a = low ? 0 : to, c = low ? from : length, wall = gridRange(rng, 3300, deep - 2500);
            firm.rooms.push_back(piece(RoomType::Office, a, c, 0, wall));
            firm.rooms.push_back(piece(rng.chance(3, 4) ? RoomType::Meeting : RoomType::Storage, a, c, wall, deep));
        }
        s.firms.push_back(std::move(firm));
    }

    // A row of bays from one line to another, let in stretches of one to three bays.
    void row(int32_t from, int32_t to, int32_t y0, int32_t y1, Side out, int32_t corridor, bool shop) {
        while (from < to) {
            const int32_t next = std::min(to, from + (shop ? 1 : 1 + int32_t(rng.below(3))));
            let({{d.xs[size_t(from)], y0, d.xs[size_t(next)], y1}, out, corridor}, shop);
            from = next;
        }
    }

    void slab() {
        const int32_t bays = int32_t(d.xs.size()) - 1;
        const auto x = [&](int32_t line) { return d.xs[size_t(line)]; };
        const int32_t corridor = shared(RoomType::Lobby, {0, d.front, d.width(), d.back});
        s.corridors = {corridor};
        // The front row, round the entrance hall downstairs, which faces the lifts.
        const bool ground = level == 0;
        const int32_t hall = std::min(d.core, d.toilets), wide = bays >= 5 ? 2 : 1, first = bays >= 5 ? hall : d.core;
        if (ground) s.hall = shared(RoomType::Lobby, {x(first), 0, x(first + wide), d.front});
        const bool shops = ground && d.shops;
        row(0, ground ? first : bays, 0, d.front, Side::Front, corridor, shops);
        if (ground) row(first + wide, bays, 0, d.front, Side::Front, corridor, shops);
        // The back row. Stairs take the end of their bays nearer the gable.
        const bool left = d.escape == 0;
        for (int32_t k = 0; k < bays; ++k) {
            const Rect bay{x(k), d.back, x(k + 1), d.depth};
            if (k == d.core) {
                const int32_t at = left ? bay.x1 - StairWidth : bay.x0, a = left ? bay.x0 : bay.x0 + StairWidth, c = left ? at : bay.x1;
                const int32_t half = a + (c - a) / 2 / Grid * Grid, behind = d.depth - LiftDepth;
                s.stairs.push_back(shared(RoomType::Stair, {at, d.back, at + StairWidth, d.depth}));
                s.landing = shared(RoomType::Lobby, {a, d.back, c, behind});
                s.lifts = {shared(RoomType::Lift, {a, behind, half, d.depth}), shared(RoomType::Lift, {half, behind, c, d.depth})};
            } else if (k == d.toilets) {
                const int32_t half = bay.x0 + bay.width() / 2 / Grid * Grid;
                s.toilets = {shared(RoomType::Restroom, {bay.x0, d.back, half, d.depth}), shared(RoomType::Restroom, {half, d.back, bay.x1, d.depth})};
                if (ground) b.shafts.push_back({ox + half - ShaftSize / 2, oy + d.depth - ShaftSize, ox + half + ShaftSize / 2, oy + d.depth});
            } else if (k == d.escape) {
                const int32_t at = left ? bay.x0 : bay.x1 - StairWidth;
                s.stairs.push_back(shared(RoomType::Stair, {at, d.back, at + StairWidth, d.depth}));
                let({{left ? at + StairWidth : bay.x0, d.back, left ? bay.x1 : at, d.depth}, Side::Back, corridor}, false);
            } else {
                // As far as the next bay that is taken.
                int32_t next = k + 1;
                while (next < bays && next != d.core && next != d.toilets && next != d.escape && rng.chance(1, 2)) ++next;
                let({{x(k), d.back, x(next), d.depth}, Side::Back, corridor}, false);
                k = next - 1;
            }
        }
    }

    void block() {
        const int32_t w = d.width(), a = d.side, c = w - d.side, near = d.front + d.corridor, far = d.back - d.corridor;
        const int32_t front = shared(RoomType::Lobby, {a, d.front, c, near}), back = shared(RoomType::Lobby, {a, far, c, d.back});
        const int32_t left = shared(RoomType::Lobby, {a, near, a + d.aisle, far}), right = shared(RoomType::Lobby, {c - d.aisle, near, c, far});
        s.corridors = {front, back, left, right};
        const int32_t c0 = a + d.aisle, c1 = c - d.aisle, m0 = c0 + StairWidth, m1 = c1 - StairWidth, half = m0 + (m1 - m0) / 2 / Grid * Grid;
        s.stairs = {shared(RoomType::Stair, {c0, near, m0, far}), shared(RoomType::Stair, {m1, near, c1, far})};
        for (int32_t k = 0; k < d.lifts; ++k) s.lifts.push_back(shared(RoomType::Lift, {m0 + k * d.lift, near, m0 + (k + 1) * d.lift, near + LiftDepth}));
        s.toilets = {shared(RoomType::Restroom, {m0, near + LiftDepth, half, far}), shared(RoomType::Restroom, {half, near + LiftDepth, m1, far})};
        if (level == 0) b.shafts.push_back({ox + half - ShaftSize / 2, oy + near + LiftDepth, ox + half + ShaftSize / 2, oy + near + LiftDepth + ShaftSize});
        // The rooms at the sides, then the rows before and behind, corners and all.
        let({{0, d.front, a, d.back}, Side::Left, left}, false);
        let({{c, d.front, w, d.back}, Side::Right, right}, false);
        for (const bool street : {true, false}) {
            const int32_t y0 = street ? 0 : d.back, y1 = street ? d.front : d.depth;
            int32_t corridor = street ? front : back;
            const Side out = street ? Side::Front : Side::Back;
            std::vector<int32_t> cuts{0};
            if (level == 0) {
                // The way in takes the middle: a hall at the front, a passage at the back.
                const bool grand = street && !d.shops && rng.chance(1, 2);
                const int32_t from = d.xs[grand ? 1 : 2], to = d.xs[grand ? 4 : 3];
                const int32_t wide = street ? to - from : size::WideHall, at = from + (to - from - wide) / 2 / Grid * Grid;
                (street ? s.hall : s.passage) = shared(RoomType::Lobby, {at, y0, at + wide, y1});
                cuts.insert(cuts.end(), {at, -(at + wide)});
                if (grand) corridor = s.hall; // It reaches as far as the corridor, so the corners open onto it.
                if (street && d.shops) cuts = {0, d.xs[1], at, -(at + wide), d.xs[4]}; // A shop to every bay.
            } else {
                for (size_t k = 2; k + 2 < d.xs.size(); ++k)
                    if (rng.chance(2, 3)) cuts.push_back(d.xs[k]);
            }
            cuts.push_back(w);
            for (size_t k = 0; k + 1 < cuts.size(); ++k) {
                if (cuts[k + 1] < 0) continue; // The hall itself.
                const int32_t from = std::abs(cuts[k]), to = cuts[k + 1];
                // The whole width has both corners. Its manager sits at the low one.
                let({{from, y0, to, y1}, out, corridor, from == 0 ? -1 : to == w ? 1 : 0}, level == 0 && street && d.shops);
            }
        }
    }

    void doors() {
        for (Firm& k : s.firms) {
            int32_t& in = b.households[size_t(k.household)].entrance;
            if (k.shop) {
                const int32_t wall = facadeWall(f, k.office, Side::Front, b.footprint);
                int32_t widest = 0;
                for (const auto& [a, c] : between(f, wall, 3 * Grid)) widest = std::max(widest, c - a);
                in = addDoorOn(f, wall, Outside, k.office, std::min(widest / Grid * Grid, 5400), false, DoorAt::Middle);
                b.entrances.push_back(in);
                continue;
            }
            const DoorAt at = rng.chance(1, 2) ? DoorAt::Start : rng.chance(1, 2) ? DoorAt::Middle : DoorAt::End;
            in = addDoor(f, k.corridor, k.office, 1500, true, at);
            if (in < 0) in = addDoor(f, k.corridor, k.office, size::HomeDoor, true, DoorAt::Middle);
            for (const int32_t r : k.rooms) {
                const bool start = rng.chance(1, 2);
                const int32_t door = addDoor(f, k.office, r, size::RoomDoor, true, start ? DoorAt::Start : DoorAt::End);
                if (door < 0 || in < 0 || !standsBefore(f, in, door, k.office)) continue;
                f.doors.pop_back(); // At the other end nothing stands before it.
                addDoor(f, k.office, r, size::RoomDoor, true, start ? DoorAt::End : DoorAt::Start);
            }
        }
        const int32_t main = s.corridors[0], rear = d.block ? s.corridors[1] : main;
        if (d.block) {
            for (const int32_t end : {s.corridors[2], s.corridors[3]})
                for (const int32_t c : {main, rear}) addArch(f, c, end, size::Arch);
            addDoor(f, main, s.stairs[0], size::UnitDoor, true, DoorAt::Middle);
            addDoor(f, main, s.stairs[1], size::UnitDoor, true, DoorAt::Middle);
        } else {
            addArch(f, main, s.landing, 3000);
            for (const int32_t k : s.stairs) addDoor(f, main, k, size::UnitDoor, true, DoorAt::Middle);
        }
        for (const int32_t k : s.lifts) addDoor(f, d.block ? main : s.landing, k, 1100, false, DoorAt::Middle);
        for (const int32_t k : s.toilets) addDoor(f, rear, k, size::RoomDoor, true, DoorAt::Middle);
        if (s.hall >= 0) {
            addArch(f, s.hall, main, 3000);
            b.entrances.push_back(addDoorOn(f, facadeWall(f, s.hall, Side::Front, b.footprint), Outside, s.hall, 2400, true, DoorAt::Middle));
        }
        if (s.passage >= 0) {
            addArch(f, s.passage, rear, size::Arch);
            b.entrances.push_back(addDoorOn(f, facadeWall(f, s.passage, Side::Back, b.footprint), Outside, s.passage, 1500, true, DoorAt::Middle));
        }
        if (!d.block && level == 0) // Out at the end of the corridor, by the second stair.
            b.entrances.push_back(addDoorOn(f, facadeWall(f, main, d.escape == 0 ? Side::Left : Side::Right, b.footprint), Outside, main, size::UnitDoor, true, DoorAt::Middle));
    }
};

} // namespace

// Light for the back rooms, a way round the house from its second door, and
// room for a porch and its steps.
inline constexpr int32_t Behind = 900, Beside = 1200, Around = 2400, Forecourt = 4800;

PlotSize leastOffice() { return {SlabWidth + Beside, SlabDepth + Behind}; }

namespace {
// More ground round it where the plot allows.
Design designOn(const Plot& plot, uint64_t seed) {
    det::Rng rng(det::child(seed, uint64_t(Kind::Office)));
    return design(rng, plot.width - std::min(Around, plot.width - SlabWidth), plot.depth - std::min(Behind + Forecourt, plot.depth - SlabDepth));
}
} // namespace

Cladding officeCladding(const Request& req) {
    const PlotSize least = leastOffice();
    if (req.plot.width < least.width || req.plot.depth < least.depth) return Cladding::Painted;
    return designOn(req.plot, req.building).cladding;
}

Building generateOffice(const Request& req) {
    const Plot& plot = req.plot;
    const PlotSize least = leastOffice();
    if (plot.width < least.width) return refuse(Refusal::Narrow);
    if (plot.depth < least.depth) return refuse(Refusal::Shallow);
    const Design d = designOn(plot, req.building);

    Building b;
    b.kind = Kind::Office;
    b.framed = true;
    b.cladding = d.cladding;
    b.plot = {0, 0, plot.width, plot.depth};
    // In the middle, but for the way out at one end of a slab and the ground behind.
    const int32_t spare = plot.width - d.width(), before = plot.depth - d.depth;
    int32_t ox = spare / 2, oy = std::min(std::max(before / 2, Forecourt), before - Behind);
    if (!d.block) ox = d.escape == 0 ? std::max(ox, Beside) : std::min(ox, spare - Beside);
    ox = ox / Grid * Grid, oy = oy / Grid * Grid;
    // No windows onto a neighbour's wall, and in older slabs few in the gables at all.
    uint8_t blind = 0;
    if (ox < Behind && !(plot.streets & bit(Side::Left))) blind |= bit(Side::Left);
    if (spare - ox < Behind && !(plot.streets & bit(Side::Right))) blind |= bit(Side::Right);
    const uint8_t gables = d.pane < INT_MAX && !d.block ? uint8_t(blind | bit(Side::Left) | bit(Side::Right)) : blind;
    b.footprint = {ox, oy, ox + d.width(), oy + d.depth};
    std::vector<GridLine> xs, ys;
    const int32_t last = int32_t(d.xs.size()) - 1;
    for (int32_t k = 0; k <= last; ++k) {
        const int32_t lean = k == 0 || (d.block && k == last - 1) ? 1 : k == last || (d.block && k == 1) ? -1 : 0;
        xs.push_back(gridLine(ox + d.xs[size_t(k)], d.column, lean));
    }
    for (const auto& [y, lean] : {std::pair{0, 1}, std::pair{d.front, -1}, std::pair{d.back, 1}, std::pair{d.depth, -1}}) ys.push_back(gridLine(oy + y, d.column, lean));
    Storey below;
    for (int32_t level = 0; level < d.storeys; ++level) {
        Floor& f = b.floors.emplace_back();
        f.level = level;
        f.height = level == 0 ? d.ground : d.storey;
        f.elevation = level == 0 ? 0 : b.floors[size_t(level - 1)].elevation + b.floors[size_t(level - 1)].height;
        const size_t first = b.households.size();
        Planner p{b, d, det::Rng(det::child(req.building, uint64_t(0x0ff1ce + level))), f, ox, oy, level};
        d.block ? p.block() : p.slab();
        f.outline = {b.footprint};
        for (size_t h = first; h < b.households.size(); ++h) b.households[h].seed = det::child(req.building, h);
        buildWalls(f, FrameWall, Partition);
        raiseColumns(f, xs, ys);
        if (d.block && d.back - d.front > 9000) {
            // One more half way along the sides and the corridors beside the core.
            const GridLine middle = gridLine(oy + (d.front + d.back) / 2 / Grid * Grid, d.column, 0);
            raiseColumns(f, std::array{xs[0], xs[1], xs[size_t(last) - 1], xs[size_t(last)]}, std::array{middle});
        }
        const auto carries = [&](int32_t r) { return r >= 0 && (f.rooms[size_t(r)].type == RoomType::Stair || f.rooms[size_t(r)].type == RoomType::Lift); };
        const auto let = [&](int32_t r) { return r >= 0 && f.rooms[size_t(r)].household >= 0; };
        for (Wall& w : f.walls) {
            w.bearing = carries(w.low) || carries(w.high);
            if (w.bearing || let(w.low) != let(w.high)) w.thickness = FrameWall;
        }
        p.doors();
        for (size_t k = 0; level > 0 && k < p.s.stairs.size(); ++k) b.flights.push_back({level - 1, below.stairs[k], p.s.stairs[k], false});
        for (size_t k = 0; level > 0 && k < p.s.lifts.size(); ++k) b.flights.push_back({level - 1, below.lifts[k], p.s.lifts[k], true});
        for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
            const Room& room = f.rooms[size_t(r)];
            if (room.household >= 0) b.households[size_t(room.household)].rooms.push_back({level, r});
            if (room.type == RoomType::Lift) continue;
            const bool high = room.type == RoomType::Stair || room.type == RoomType::Restroom;
            if (high) glaze(f, r, 1500, room.type == RoomType::Stair ? d.storey / 2 : 1600, room.type == RoomType::Stair ? 1200 : 700, gables);
            else if (r == p.s.hall) glaze(f, r, INT_MAX, 100, d.ground - 900, blind);
            else glaze(f, r, d.pane, d.sill, d.glass, room.type == RoomType::Lobby ? blind : gables);
        }
        if (level + 1 == d.storeys) b.roofStairs = p.s.stairs;
        furnish(f, b.shafts, b.households);
        equip(f, b.shafts, b.households, det::child(req.building, uint64_t(0x0de5c + level)));
        below = std::move(p.s);
    }
    settle(b);
    return b;
}

} // namespace be::building
