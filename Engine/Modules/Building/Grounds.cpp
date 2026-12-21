#include "Modules/Building/Flats.hpp"
#include "Modules/Building/Space.hpp"

#include <algorithm>

// The plot round a house: front, side and back yards inside garden walls,
// with gates to the streets and a back door. Every part of the plot is then a
// space with walls and doors that navigation and storytelling can use.
namespace be::building {

inline constexpr int32_t GardenWall = 180;

void addYards(Building& b, Floor& f, int32_t owner) {
    const Rect& p = b.plot;
    const Rect& h = b.footprint;
    f.outline = {h};
    const Rect front{p.x0, p.y0, p.x1, h.y0}, left{p.x0, h.y0, h.x0, h.y1}, right{h.x1, h.y0, p.x1, h.y1},
        back{p.x0, h.y1, p.x1, p.y1};
    // The side yards join front and back. Without one, only the house leads to
    // the back yard, and that makes it the household's own.
    const bool around = !left.empty() || !right.empty();
    for (const Rect& r : {front, left, right, back}) {
        if (r.empty()) continue;
        addRoom(f, RoomType::Yard, r == back && !around ? owner : -1, r);
        f.outline.push_back(r);
    }
}

void markPlotWalls(const Building& b, Floor& f, uint8_t streets) {
    for (Wall& w : f.walls) {
        const auto yard = [&](int32_t r) { return r >= 0 && openAir(f.rooms[size_t(r)].type); };
        if (yard(w.low) && yard(w.high)) {
            w.open = true, w.bearing = false;
            continue;
        }
        if (!w.exterior()) continue;
        w.fence = yard(w.low) || yard(w.high);
        if (w.fence) w.bearing = false, w.thickness = GardenWall;
        const Rect& p = b.plot;
        const Side side = w.vertical() ? (w.x0 == p.x0 ? Side::Left : Side::Right) : (w.y0 == p.y0 ? Side::Front : Side::Back);
        const bool edge = w.vertical() ? w.x0 == p.x0 || w.x0 == p.x1 : w.y0 == p.y0 || w.y0 == p.y1;
        // The front edge is always open ground: it is where the door is.
        w.party = !w.fence && edge && side != Side::Front && !(streets & bit(side));
    }
}

void openYards(Building& b, Floor& f, uint8_t streets, std::span<const int32_t> backs) {
    const Rect& p = b.plot;
    int32_t behind = -1;
    bool gated[2] = {false, false};
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (w.open && !w.bearing) f.doors.push_back({i, 0, w.length(), w.low, w.high, false});
        if (!w.fence) continue;
        const int32_t yard = w.low == Outside ? w.high : w.low;
        if (w.vertical() || f.rooms[size_t(yard)].type != RoomType::Yard) continue;
        const bool front = w.y0 == p.y0;
        if (!front) behind = yard;
        // One gate on the front, and one at the back where a street runs there.
        if (gated[front] || (!front && !(streets & bit(Side::Back)))) continue;
        // The gate swings in, so it is no wider than the yard is deep.
        const int32_t swing = std::clamp(f.rooms[size_t(yard)].box.depth() - 2 * Grid, 800, 1500);
        const int32_t gate = addDoorOn(f, i, Outside, yard, std::min(swing, w.length() - 4 * Grid), true, DoorAt::Middle);
        gated[front] = gate >= 0;
        if (gate >= 0) b.entrances.push_back(gate);
    }
    if (behind < 0) return;
    // The back door swings out into the yard, off the room's own floor. It goes
    // where the room keeps space for what it must hold; failing that, into a
    // room that can take a lesser use, which furnish then gives it.
    const auto yields = [&](int32_t r) {
        const RoomType t = f.rooms[size_t(r)].type;
        return t == RoomType::Dining || t == RoomType::Bedroom || t == RoomType::Storage;
    };
    for (const bool strict : {true, false})
        for (int32_t room : backs)
            for (DoorAt at : {DoorAt::Start, DoorAt::End, DoorAt::Middle}) {
                const int32_t door = addDoor(f, room, behind, f.rooms[size_t(room)].type == RoomType::Stair ? 700 : 800, true, at);
                if (door < 0) break;
                bool clash = false;
                for (int32_t k = 0; k < door; ++k) {
                    const Door& d = f.doors[size_t(k)];
                    clash = clash || (d.leaf && d.to == behind && !intersect(doorZone(f, d, behind), doorZone(f, f.doors.back(), behind)).empty());
                }
                if (!clash && (strict ? holdsNeeds(f, room, b.shafts) : yields(room))) {
                    // The yard goes with the room that leads to it.
                    int32_t& holder = f.rooms[size_t(behind)].household;
                    if (holder >= 0) holder = f.rooms[size_t(room)].household;
                    return;
                }
                f.doors.pop_back();
            }
}

void openArcade(Building& b, Floor& f, int32_t arcade) {
    for (int32_t i = 0; i < int32_t(f.walls.size()); ++i) {
        const Wall& w = f.walls[size_t(i)];
        if (!w.exterior() || (w.low != arcade && w.high != arcade)) continue;
        if (w.open) {
            f.doors.push_back({i, 0, w.length(), Outside, arcade, false});
            b.entrances.push_back(int32_t(f.doors.size()) - 1);
        } else {
            addDoorOn(f, i, Outside, arcade, w.length() - 4 * Grid, false, DoorAt::Middle);
        }
    }
}

void finishStorey(Building& b, Floor& f) {
    for (int32_t r = 0; r < int32_t(f.rooms.size()); ++r) {
        Room& room = f.rooms[size_t(r)];
        if (room.household >= 0) b.households[size_t(room.household)].rooms.push_back({f.level, r});
        const int32_t w = windowWidth(room.type);
        // A room against the neighbour's wall gets no light to live by.
        if (w && addWindow(f, r, w) < 0) room.type = unlit(room.type);
    }
    renovate(f, b.households);
    furnish(f, b.shafts, b.households);
}

} // namespace be::building
