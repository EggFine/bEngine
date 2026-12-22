#include "Modules/Building/Plan.hpp"
#include "Modules/Building/Space.hpp"

namespace be::building {

const char* name(Archetype a) {
    static constexpr const char* names[Archetypes] = {"vacant",           "single",         "young_couple", "family",
                                                      "three_generations", "elderly_couple", "tenants", "staff"};
    return int(a) < Archetypes ? names[int(a)] : "?";
}

namespace {

// Weights out of each row's total, by bedrooms: a one-bedroom flat holds a
// single person or a couple, three bedrooms often three generations or
// tenants sharing. A year and a half after the outbreak these record who
// lived there before it.
constexpr uint32_t Weights[3][Archetypes] = {
    // Vacant, single, young couple, family, three generations, elderly couple, tenants
    {1, 3, 3, 0, 0, 2, 0},
    {1, 1, 2, 4, 1, 3, 1},
    {1, 0, 1, 4, 3, 1, 2},
};

} // namespace

bool unlet(const Household& h) { return det::Rng(det::child(h.seed, 0x0cb)).chance(1, 8); }

void settle(Building& b) {
    for (Household& h : b.households) {
        if (b.kind == Kind::Office) {
            // As many as there are desks for, or a few behind a counter.
            int32_t desks = 0;
            for (const RoomRef& r : h.rooms)
                for (const Furniture& i : b.floors[size_t(r.floor)].furniture) desks += i.room == r.room && i.type == FurnitureType::Workstation;
            const uint64_t who = det::child(h.seed, 0x0cd);
            const bool gone = unlet(h);
            h.occupants = {gone ? Archetype::Vacant : Archetype::Staff, gone ? 0 : desks ? desks : det::Rng(who).range(2, 5), who};
            continue;
        }
        int32_t bedrooms = 0;
        for (const RoomRef& r : h.rooms) bedrooms += b.floors[size_t(r.floor)].rooms[size_t(r.room)].type == RoomType::Bedroom;
        det::Rng rng(det::child(h.seed, 0x0cc));
        const auto& row = Weights[std::min(std::max(bedrooms, 1), 3) - 1];
        uint32_t total = 0;
        for (uint32_t w : row) total += w;
        uint32_t pick = rng.below(total);
        int a = 0;
        while (pick >= row[a]) pick -= row[a++];
        const Archetype archetype = Archetype(a);
        int32_t members = 0;
        switch (archetype) {
        case Archetype::Vacant: members = 0; break;
        case Archetype::Single: members = 1; break;
        case Archetype::YoungCouple:
        case Archetype::ElderlyCouple: members = 2; break;
        case Archetype::Family: members = rng.range(3, 4); break;
        case Archetype::ThreeGenerations: members = rng.range(4, 6); break;
        case Archetype::Tenants: members = std::max(2, bedrooms); break;
        default: break;
        }
        h.occupants = {archetype, members, det::child(h.seed, 0x0cd)};
    }
}

} // namespace be::building
