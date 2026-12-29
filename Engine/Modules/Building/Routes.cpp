#include "Modules/Building/Routes.hpp"
#include "Modules/Building/Stairs.hpp"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <format>

namespace be::building {
namespace {

// Rooms on every floor as one graph: doors join rooms on a floor, flights join
// floors. A step is offered to `step(from, to, door)`; door is -1 for a flight.
struct Graph {
    const Building& b;
    std::vector<std::vector<char>> seen;
    std::vector<RoomRef> open, visited;
    size_t upstairs = 0;

    // Between completed traversals undo only the rooms reached since a mark.
    void rollback(size_t mark) {
        while (visited.size() > mark) {
            const auto r = visited.back();
            visited.pop_back();
            seen[size_t(r.floor)][size_t(r.room)] = 0;
            if (r.floor) --upstairs;
        }
    }

    explicit Graph(const Building& building) : b(building) {
        for (const Floor& f : b.floors) seen.emplace_back(f.rooms.size(), char(0));
    }
    bool valid(RoomRef r) const {
        return r.floor >= 0 && r.floor < int32_t(b.floors.size()) && r.room >= 0 &&
               r.room < int32_t(b.floors[size_t(r.floor)].rooms.size());
    }
    int32_t holder(RoomRef r) const { return b.floors[size_t(r.floor)].rooms[size_t(r.room)].household; }
    bool reached(RoomRef r) const { return valid(r) && seen[size_t(r.floor)][size_t(r.room)]; }
    void visit(RoomRef r) {
        if (!valid(r) || seen[size_t(r.floor)][size_t(r.room)]) return;
        seen[size_t(r.floor)][size_t(r.room)] = 1;
        open.push_back(r);
        visited.push_back(r);
        if (r.floor) ++upstairs;
    }
    template<class Step> void run(Step step) {
        while (!open.empty()) {
            const RoomRef at = open.back();
            open.pop_back();
            const Floor& f = b.floors[size_t(at.floor)];
            for (int32_t i = 0; i < int32_t(f.doors.size()); ++i) {
                const Door& d = f.doors[size_t(i)];
                const int32_t next = d.from == at.room ? d.to : d.to == at.room ? d.from : Outside;
                if (next != Outside && valid({at.floor, next}) && step(at, RoomRef{at.floor, next}, i))
                    visit({at.floor, next});
            }
            for (const Flight& s : b.flights) {
                if (s.lift) continue; // Every floor must be reached on foot.
                if (s.floor == at.floor && s.lower == at.room && valid({at.floor + 1, s.upper}) &&
                    step(at, RoomRef{at.floor + 1, s.upper}, -1))
                    visit({at.floor + 1, s.upper});
                if (s.floor + 1 == at.floor && s.upper == at.room && valid({s.floor, s.lower}) &&
                    step(at, RoomRef{s.floor, s.lower}, -1))
                    visit({s.floor, s.lower});
            }
        }
    }
};

} // namespace

void checkReach(const Building& b, Report& rep) {
    Graph g(b);
    for (int32_t h = 0; h < int32_t(b.households.size()); ++h) {
        const Household& hh = b.households[size_t(h)];
        if (hh.floor < 0 || hh.floor >= int32_t(b.floors.size())) {
            rep.add(Rule::Reach, std::format("household {} on a missing floor", h));
            continue;
        }
        const Floor& f = b.floors[size_t(hh.floor)];
        if (hh.entrance < 0 || hh.entrance >= int32_t(f.doors.size())) {
            rep.add(Rule::Reach, std::format("household {} has no entrance", h));
            continue;
        }
        g.rollback(0);
        const Door& in = f.doors[size_t(hh.entrance)];
        const RoomRef start{hh.floor, in.to};
        const bool fromOutside = in.from == Outside && hh.floor == 0;
        const bool fromShared = g.valid({hh.floor, in.from}) && g.holder({hh.floor, in.from}) < 0;
        if (!g.valid(start) || g.holder(start) != h || !(fromOutside || fromShared)) {
            rep.add(Rule::Reach, std::format("household {} entrance does not lead in from a shared space", h));
            continue;
        }
        g.visit(start);
        g.run([&](RoomRef, RoomRef next, int32_t) { return g.holder(next) == h; });
        for (const RoomRef& r : hh.rooms)
            if (!g.valid(r))
                rep.add(Rule::Reach, std::format("household {} lists a missing room {}", h, r.room));
            else if (!g.reached(r))
                rep.add(Rule::Reach, std::format("household {} {} {} on floor {} unreachable", h,
                                                 name(b.floors[size_t(r.floor)].rooms[size_t(r.room)].type), r.room,
                                                 r.floor));
    }
}

void checkStoreys(const Building& b, Report& rep) {
    if (b.floors.empty()) return;
    Graph g(b);
    // Shared spaces are open to all; a household's rooms only through its
    // front door or from its own rooms.
    auto enters = [&](int32_t household, int32_t floor, int32_t door) {
        const Household& hh = b.households[size_t(household)];
        return hh.floor == floor && hh.entrance == door;
    };
    const Floor& ground = b.floors[0];
    for (int32_t door : b.entrances) {
        if (door < 0 || door >= int32_t(ground.doors.size())) continue;
        const Door& d = ground.doors[size_t(door)];
        if (d.from != Outside && d.to != Outside) continue;
        const RoomRef in{0, d.from == Outside ? d.to : d.from};
        if (!g.valid(in)) continue;
        const int32_t h = g.holder(in);
        if (h < 0 || (h < int32_t(b.households.size()) && enters(h, 0, door))) g.visit(in);
    }
    g.run([&](RoomRef at, RoomRef next, int32_t door) {
        const int32_t h = g.holder(next);
        if (h < 0 || h == g.holder(at)) return true;
        return door >= 0 && h < int32_t(b.households.size()) && enters(h, at.floor, door);
    });
    for (size_t i = 0; i < b.floors.size(); ++i) {
        bool any = false;
        for (char c : g.seen[i]) any = any || c;
        if (!any) rep.add(Rule::Storey, std::format("floor {} cannot be reached by stairs", i));
    }
    // Whoever climbs past the last storey gets out on the roof.
    if (b.attic)
        for (int32_t r = 0; r < int32_t(b.floors.back().rooms.size()); ++r)
            if (!g.reached({b.top() + 1, r}) || std::ranges::none_of(b.floors.back().doors, [&](const Door& d) { return d.from == Outside && d.to == r; }))
                rep.add(Rule::Storey, std::format("stair {} does not lead out on the roof", r));
    for (size_t h = 0; h < b.households.size(); ++h) {
        const Household& hh = b.households[h];
        if (hh.floor < 0 || hh.floor >= int32_t(b.floors.size())) continue;
        const Floor& f = b.floors[size_t(hh.floor)];
        if (hh.entrance < 0 || hh.entrance >= int32_t(f.doors.size())) continue;
        if (!g.reached({hh.floor, f.doors[size_t(hh.entrance)].to}))
            rep.add(Rule::Storey, std::format("household {} front door cannot be reached from the street", h));
    }
}

void checkEgress(const Building& b, Report& rep) {
    const bool offices = b.kind == Kind::Office;
    const int32_t farthest = offices ? 30000 : 15000;
    const int32_t storeys = b.top() + 1 - b.ground;
    for (size_t h = 0; h < b.households.size(); ++h) {
        const Household& hh = b.households[h];
        if (hh.floor < 0 || hh.floor >= int32_t(b.floors.size())) continue;
        const Floor& f = b.floors[size_t(hh.floor)];
        if (hh.entrance < 0 || hh.entrance >= int32_t(f.doors.size()) || f.doors[size_t(hh.entrance)].from < 0) continue;
        // Shortest ways between doors of shared rooms, square to the walls.
        const auto middle = [&](const Door& d) {
            const Wall& w = f.walls[size_t(d.wall)];
            const int32_t along = d.offset + d.width / 2;
            return w.vertical() ? std::pair{w.x0, w.y0 + along} : std::pair{w.x0 + along, w.y0};
        };
        const auto shared = [&](int32_t r) { return r >= 0 && r < int32_t(f.rooms.size()) && f.rooms[size_t(r)].household < 0; };
        std::vector<int32_t> far(f.doors.size(), INT32_MAX);
        std::vector<char> done(f.doors.size(), 0);
        far[size_t(hh.entrance)] = 0;
        int32_t nearest = INT32_MAX;
        std::vector<int32_t> stairs, lifts;
        const auto note = [](std::vector<int32_t>& list, int32_t r) {
            if (std::ranges::find(list, r) == list.end()) list.push_back(r);
        };
        for (;;) {
            int32_t at = -1;
            for (int32_t i = 0; i < int32_t(far.size()); ++i)
                if (!done[size_t(i)] && far[size_t(i)] < INT32_MAX && (at < 0 || far[size_t(i)] < far[size_t(at)])) at = i;
            if (at < 0) break;
            done[size_t(at)] = 1;
            const Door& d = f.doors[size_t(at)];
            for (int32_t room : {d.from, d.to}) {
                // A yard is as good as the street.
                if (room < int32_t(f.rooms.size()) && f.outdoors(room)) nearest = std::min(nearest, far[size_t(at)]);
                if (!shared(room)) continue;
                const RoomType t = f.rooms[size_t(room)].type;
                if (t == RoomType::Stair) nearest = std::min(nearest, far[size_t(at)]), note(stairs, room);
                if (t == RoomType::Lift) note(lifts, room);
                if (t == RoomType::Stair || t == RoomType::Lift) continue; // Not a way through.
                for (size_t i = 0; i < f.doors.size(); ++i) {
                    const Door& e = f.doors[i];
                    if (e.from != room && e.to != room) continue;
                    const auto [ax, ay] = middle(d);
                    const auto [bx, by] = middle(e);
                    far[i] = std::min(far[i], far[size_t(at)] + std::abs(ax - bx) + std::abs(ay - by));
                }
            }
        }
        if (nearest > farthest) rep.add(Rule::Egress, std::format("household {} is {} mm from a stair", h, nearest));
        if ((offices || storeys > 18) && stairs.size() < 2) rep.add(Rule::Egress, std::format("household {} has {} stairs to escape by", h, stairs.size()));
        if (storeys >= 12 && lifts.size() < 2) rep.add(Rule::Egress, std::format("household {} has {} lifts", h, lifts.size()));
    }
}

void checkStairs(const Building& b, Report& rep) {
    const std::vector<Staircase> all = staircases(b);
    for (const Staircase& s : all) {
        const auto fail = [&](const char* what, int32_t have, int32_t need) {
            rep.add(Rule::Stairs, std::format("floor {} flight {} has {} mm {}, not {}", s.floor, s.flight, have, what, need));
        };
        if (const int32_t head = headroom(s, above(b, all, s)); head < StairHeadroom) fail("of headroom", head, StairHeadroom);
        const int32_t least = s.second ? size::Run : size::StraightRun;
        if (s.lane < least) fail("of width", s.lane, least);
        if (s.landing < least) fail("of landing", s.landing, least);
        if (s.length - s.turnAt() < least) fail("to turn round in", s.length - s.turnAt(), least);
        for (const bool up : {false, true})
            if (!open(b, s, up)) rep.add(Rule::Stairs, std::format("floor {} flight {} {} no landing with a door", s.floor, s.flight, up ? "arrives at" : "begins at"));
    }
}

std::vector<int32_t> waysIn(const Building& b, std::span<const int32_t> shut) {
    std::vector<int32_t> open;
    if (b.floors.empty()) return open;
    const Floor& ground = b.floors[0];
    Graph g(b);
    const auto passes = [&](RoomRef at, RoomRef, int32_t door) {
        return door < 0 || at.floor || std::ranges::find(shut, door) == shut.end() || std::ranges::find(open, door) != open.end();
    };
    // Enters by a door from outside, or from a room already reached.
    const auto enter = [&](int32_t door) {
        const Door& d = ground.doors[size_t(door)];
        if (d.from == Outside || g.reached({0, d.from})) g.visit({0, d.to});
        else if (d.to == Outside || g.reached({0, d.to})) g.visit({0, d.from});
        g.run(passes);
    };
    // A gate at the back is no way in for someone in the street.
    const auto fronts = [&](int32_t door) {
        const Wall& w = ground.walls[size_t(ground.doors[size_t(door)].wall)];
        const Side out = w.low == Outside ? (w.vertical() ? Side::Left : Side::Front) : (w.vertical() ? Side::Right : Side::Back);
        return out == b.front;
    };
    for (const int32_t door : b.entrances)
        if (fronts(door) && std::ranges::find(shut, door) == shut.end()) enter(door);
    for (const int32_t door : shut) {
        const size_t before = g.visited.size(), upstairs = g.upstairs;
        open.push_back(door);
        enter(door);
        if (g.upstairs > upstairs || !before) continue;
        g.rollback(before);
        open.pop_back();
    }
    return open;
}

} // namespace be::building
