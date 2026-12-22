#include "Modules/Building/Wear.hpp"

#include "Modules/Building/Facade.hpp"

#include <algorithm>
#include <optional>

namespace be::building {
namespace {

struct Weather {
    const Building& b;
    std::vector<Fitting> out;
    std::vector<Fitting> fallen;
    std::optional<std::vector<Component>> parts; // Made for the first thing that falls.
    const Ordeal ordeal;
    int harm = 0; // How run down the building was: hardly, somewhat, badly.

    explicit Weather(const Building& building, std::vector<Fitting> fittings, const Ordeal& o) : b(building), out(std::move(fittings)), ordeal(o) {
        const uint32_t luck = det::Rng(det::child(b.request.building, 0x3ea)).below(100);
        harm = luck < 58 ? 0 : luck < 86 ? 1 : 2;
    }

    // Whether something may lie on the ground there.
    bool clear(const Rect& at, Side side) {
        const Rect in = intersect(at, b.plot);
        if (in != at && !(b.request.plot.streets & bit(side))) return false;
        if (!parts) parts = components(b);
        for (const Component& c : *parts) {
            if (c.floor != b.ground) continue;
            const bool way = c.part == Part::Door || c.part == Part::Shutter || c.part == Part::Gate || c.part == Part::Opening || c.part == Part::Stair;
            const bool stands = c.part == Part::BearingWall || c.part == Part::Partition || c.part == Part::Fence || c.part == Part::FrameColumn;
            if (!way && !stands) continue;
            const int32_t round = way ? 900 : 0; // People still get in and out.
            if (!intersect(at, {c.box.x0 - round, c.box.y0 - round, c.box.x1 + round, c.box.y1 + round}).empty()) return false;
        }
        return std::ranges::none_of(fallen, [&](const Fitting& x) { return !intersect(at, x.box).empty(); });
    }

    // Drops an outdoor unit straight down. False when there is nowhere for it.
    bool drop(const Fitting& unit, det::Rng& rng) {
        constexpr int32_t Off = 180; // It kicks off the wall a little.
        const bool along = unit.facing == Side::Front || unit.facing == Side::Back;
        const int32_t length = unit.top - unit.bottom + 60, height = (along ? unit.box.depth() : unit.box.width()) - 20;
        const int32_t aside = 20 * rng.range(-9, 9);
        Rect r = unit.box;
        if (along) r.x0 += aside, r.x1 += aside;
        else r.y0 += aside, r.y1 += aside;
        if (unit.facing == Side::Front) r.y1 = unit.box.y1 - Off, r.y0 = r.y1 - length;
        if (unit.facing == Side::Back) r.y0 = unit.box.y0 + Off, r.y1 = r.y0 + length;
        if (unit.facing == Side::Left) r.x1 = unit.box.x1 - Off, r.x0 = r.x1 - length;
        if (unit.facing == Side::Right) r.x0 = unit.box.x0 + Off, r.x1 = r.x0 + length;

        Fitting x = unit;
        x.type = Fixture::Wreck, x.box = r;
        // A lower roof or a balcony in the way would keep it out of sight.
        for (int32_t k = b.ground; k < unit.floor; ++k) {
            const Floor& f = b.floors[size_t(k)];
            for (size_t i = 0; i < f.rooms.size(); ++i)
                if (!f.outdoors(int32_t(i)) && !intersect(r, f.rooms[i].box).empty()) return false;
            for (const Balcony& c : f.balconies)
                if (!intersect(r, c.box).empty()) return false;
        }
        const Fitting* on = nullptr;
        for (const Fitting& c : out)
            if ((c.type == Fixture::Canopy || c.type == Fixture::Awning) && c.top <= unit.bottom && !intersect(r, c.box).empty() && (!on || c.top > on->top)) on = &c;
        if (on) {
            x.host = on->host, x.source = on->source, x.floor = on->floor;
            x.bottom = on->type == Fixture::Awning ? (on->bottom + on->top) / 2 : on->top;
        } else {
            if (!clear(r, unit.facing)) return false;
            x.floor = b.ground, x.source = -1;
            x.bottom = b.floors[size_t(b.ground)].elevation;
        }
        x.top = x.bottom + height;
        fallen.push_back(x);
        return true;
    }

    void unit(Fitting& x, det::Rng& rng, const Trace& t, bool blown) {
        const uint32_t kind = rng.below(100);
        if (x.style != style::Bracket) return; // Nobody sees what stands behind an architect's screen.
        uint8_t to = 0;
        bool falls = false;
        if (blown) to = kind < 75 ? wear::Sagging : wear::Unguarded, falls = kind < 40;
        else if (t.burnt) to = kind < 45 ? wear::Stripped : wear::Sagging, falls = kind >= 70;
        else if (t.searched) to = kind < 55 ? wear::Taken : kind < 80 ? wear::Stripped : kind < 90 ? wear::Unguarded : wear::Sagging;
        else to = kind < 32 ? wear::Sagging : kind < 56 ? wear::Unguarded : kind < 68 ? wear::Stripped : wear::Sagging, falls = kind >= 68;
        x.wear = to;
        if (falls && drop(x, rng)) x.wear = wear::Taken;
    }

    void units(const Traces& traces) {
        for (int32_t who = 0; who < int32_t(b.households.size()); ++who) {
            const Household& home = b.households[size_t(who)];
            Trace t = traces ? traces(who) : Trace{};
            t.burnt |= ordeal.burnt;
            det::Rng rng(det::child(home.seed, 0x3eb));
            // Bought at different times, and some have hung in the sun for longer.
            const uint8_t make = uint8_t(rng.below(3)), age = uint8_t(rng.below(4));
            constexpr uint32_t alone[] = {4, 20, 58}, robbed[] = {12, 32, 40};
            uint32_t odds = alone[harm] + (t.searched ? robbed[harm] : 0) + (t.burnt ? 60 : 0);
            if (t.shut && !t.searched) odds /= 2;
            const uint32_t luck = rng.below(100);
            int k = 0;
            for (Fitting& x : out) {
                if (x.type != Fixture::AirConditioner || x.household != who) continue;
                det::Rng own(det::child(home.seed, uint64_t(0x3ec00 + k++)));
                const bool other = own.chance(1, 3), hit = own.chance(3, 4);
                x.make = uint8_t((other ? own.below(3) : make) | std::min(3u, age + own.below(2)) << 2);
                // Wind tears at every unit on its side, whoever owns it.
                const bool blown = ordeal.battered & bit(x.facing);
                if (hit && luck < odds + (blown ? 25 : 0)) unit(x, own, t, blown && luck >= odds);
            }
        }
    }

    // The roof has no owner: wind, hail and people carrying off the tanks.
    void heaters() {
        int k = 0;
        for (Fitting& x : out) {
            if (x.type != Fixture::SolarHeater) continue;
            det::Rng rng(det::child(b.request.building, uint64_t(0x3ed00 + k++)));
            constexpr uint32_t odds[] = {14, 34, 62};
            const uint32_t luck = rng.below(100), kind = rng.below(100);
            x.make = uint8_t(rng.below(4) | rng.below(4) << 2);
            if (luck >= odds[harm] + (ordeal.battered ? 20 : 0)) continue;
            x.wear = kind < 50 ? wear::Cracked : kind < 76 ? wear::Toppled : wear::Drained;
            if (x.wear == wear::Toppled) x.top = x.bottom + 560;
        }
    }

    void awnings(const Traces& traces) {
        for (int32_t who = 0; who < int32_t(b.households.size()); ++who) {
            const Household& home = b.households[size_t(who)];
            det::Rng rng(det::child(home.seed, 0x3ee));
            const uint8_t colour = uint8_t(rng.below(3));
            constexpr uint32_t aged[] = {8, 24, 52};
            const uint32_t odds = aged[harm] + (ordeal.burnt || (traces && traces(who).burnt) ? 50 : 0);
            for (Fitting& x : out) {
                if (x.type != Fixture::Awning || x.household != who) continue;
                det::Rng own(det::child(home.seed, uint64_t(0x3f000 + x.floor * 256 + x.source)));
                const uint32_t luck = own.below(100), kind = own.below(100);
                x.make = uint8_t(colour | own.below(2) << 2);
                if (luck >= odds + (ordeal.battered & bit(x.facing) ? 30 : 0)) continue;
                // One with something lying on it still holds.
                if (std::ranges::any_of(fallen, [&](const Fitting& c) { return !intersect(c.box, x.box).empty() && c.bottom >= x.bottom && c.bottom <= x.top; })) continue;
                // An end needs room to come down before the window.
                const bool caged = std::ranges::any_of(out, [&](const Fitting& c) {
                    return c.type == Fixture::Grille && c.style == style::Cage && c.floor == x.floor && c.source == x.source;
                });
                x.wear = kind < 34 && x.host == Host::Window && !caged ? wear::Fallen : kind < 82 ? wear::Torn : wear::Bare;
            }
        }
    }
};

} // namespace

std::vector<Fitting> weathered(const Building& b, std::vector<Fitting> fittings, const Ordeal& ordeal, const Traces& traces) {
    if (b.empty()) return fittings;
    Weather w(b, std::move(fittings), ordeal);
    w.units(traces);
    w.heaters();
    w.awnings(traces);
    w.out.insert(w.out.end(), w.fallen.begin(), w.fallen.end());
    return std::move(w.out);
}

} // namespace be::building
