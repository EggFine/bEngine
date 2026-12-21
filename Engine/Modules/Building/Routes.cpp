#include "Modules/Building/Routes.hpp"

#include <format>

namespace be::building {
namespace {

// Rooms on every floor as one graph: doors join rooms on a floor, flights join
// floors. A step is offered to `step(from, to, door)`; door is -1 for a flight.
struct Graph {
    const Building& b;
    std::vector<std::vector<char>> seen;
    std::vector<RoomRef> open;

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
        Graph g(b);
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
    for (size_t h = 0; h < b.households.size(); ++h) {
        const Household& hh = b.households[h];
        if (hh.floor < 0 || hh.floor >= int32_t(b.floors.size())) continue;
        const Floor& f = b.floors[size_t(hh.floor)];
        if (hh.entrance < 0 || hh.entrance >= int32_t(f.doors.size())) continue;
        if (!g.reached({hh.floor, f.doors[size_t(hh.entrance)].to}))
            rep.add(Rule::Storey, std::format("household {} front door cannot be reached from the street", h));
    }
}

} // namespace be::building
