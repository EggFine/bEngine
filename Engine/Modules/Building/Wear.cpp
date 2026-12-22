#include "Modules/Building/Wear.hpp"

#include "Modules/Building/Facade.hpp"

#include <algorithm>
#include <optional>

namespace be::building {
namespace {

// How run down the building was: hardly, somewhat, badly.
int rundown(const Building& b) {
    const uint32_t luck = det::Rng(det::child(b.request.building, 0x3ea)).below(100);
    return luck < 58 ? 0 : luck < 86 ? 1 : 2;
}
// How likely those who broke in came through a window, of a hundred, so far above the street.
constexpr uint32_t broken(int32_t storey) { return storey <= 0 ? 45 : storey == 1 ? 25 : 10; }

struct Weather {
    const Building& b;
    std::vector<Fitting> out;
    std::vector<Fitting> fallen;
    std::optional<std::vector<Component>> parts; // Made for the first thing that falls.
    const Ordeal ordeal;
    const int harm;

    explicit Weather(const Building& building, std::vector<Fitting> fittings, const Ordeal& o) : b(building), out(std::move(fittings)), ordeal(o), harm(rundown(building)) {}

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

    // What a household hung before its windows and nailed over them.
    struct Habit {
        Trace past;
        bool boards = false, sheet = false;
        uint8_t cloth = 0;
        uint32_t broken = 0, drawn = 0; // Of a hundred.
    };
    Habit habit(int32_t who, const Traces& traces) const {
        const Household& home = b.households[size_t(who)];
        const int32_t storey = home.floor - b.ground;
        const bool vacant = home.occupants.archetype == Archetype::Vacant;
        Habit h;
        h.past = traces ? traces(who) : Trace{};
        h.past.burnt |= ordeal.burnt;
        det::Rng rng(det::child(home.seed, 0x3ef));
        h.cloth = uint8_t(rng.below(5));
        const uint32_t nails = rng.below(100), signal = rng.below(100);
        // Those who meant to stay nailed up what others could reach.
        const bool stayed = !vacant && !h.past.hurried;
        h.boards = stayed && nails < (storey < 2 ? 14u : 5u);
        h.sheet = stayed && signal < 7;
        constexpr uint32_t aged[] = {4, 12, 30};
        h.broken = aged[harm] + (h.past.searched ? broken(storey) : 0);
        h.drawn = vacant ? 0 : h.past.shut ? 85 : h.past.hurried ? 16 : 36;
        return h;
    }

    // weather() has settled which are open and broken.
    void windows(const Traces& traces) {
        std::vector<Habit> habits;
        std::vector<char> burning(b.floors.size(), ordeal.burnt);
        for (int32_t who = 0; who < int32_t(b.households.size()); ++who) {
            habits.push_back(habit(who, traces));
            if (habits.back().past.burnt) burning[size_t(b.households[size_t(who)].floor)] = true;
        }
        std::vector<std::vector<Fitting*>> others(b.floors.size()); // By storey.
        for (Fitting& x : out)
            if (x.type != Fixture::Sash && x.host != Host::Roof) others[size_t(x.floor)].push_back(&x);
        for (Fitting& x : out) {
            if (x.type != Fixture::Sash) continue;
            const Floor& f = b.floors[size_t(x.floor)];
            const Pane pane = f.windows[size_t(x.source)].pane;
            const bool own = x.household >= 0;
            Habit h;
            if (own) h = habits[size_t(x.household)];
            else h.past.burnt = burning[size_t(x.floor)]; // On the stairs: nobody's.
            det::Rng rng(det::child(own ? b.households[size_t(x.household)].seed : b.request.building, uint64_t(0x3f0000 + x.floor * 256 + x.source)));
            const uint32_t fire = rng.below(100), luck = rng.below(100), cloth = rng.below(100);
            const uint8_t way = uint8_t(rng.below(6));
            Rect before = x.box; // With a strip of the outside.
            if (x.facing == Side::Front) before.y0 -= 300;
            if (x.facing == Side::Back) before.y1 += 300;
            if (x.facing == Side::Left) before.x0 -= 300;
            if (x.facing == Side::Right) before.x1 += 300;
            const bool balcony = std::ranges::any_of(f.balconies, [&](const Balcony& c) { return !intersect(before, c.box).empty(); });
            const auto below = [&] { // Something where a sheet would hang.
                for (int32_t k = std::max(0, x.floor - 1); k <= x.floor; ++k)
                    for (const Fitting* c : others[size_t(k)])
                        if (c->facing == x.facing && c->bottom < x.bottom && c->top > x.bottom - 1500 && !intersect(before, c->box).empty()) return true;
                return false;
            };
            if (h.boards && !h.past.burnt)
                for (Fitting* c : others[size_t(x.floor)])
                    if (c->type == Fixture::Grille && c->source == x.source) c->wear = wear::Planks, c->make = uint8_t(way % 3);
            if (h.past.burnt && fire < 85) x.wear = wear::Burnt, x.make = uint8_t((way & 1) | (balcony ? wear::InTheWay : 0));
            else if (pane == Pane::Barred && luck < h.broken / 2) // Bars keep most hands off the glass.
                 x.wear = wear::Smashed, x.make = way & 1;
            else if (h.past.burnt || pane == Pane::Open || pane == Pane::Broken || style::fixed(x.style)) continue; // Cloth is the first to go.
            else if (h.sheet && pane == Pane::Shut && !balcony && x.floor > b.ground && x.top - x.bottom >= 900 &&
                     std::max(x.box.width(), x.box.depth()) >= 900 && !below())
                x.wear = wear::Sheeted, x.make = h.cloth, habits[size_t(x.household)].sheet = false;
            else if (cloth < h.drawn) x.wear = wear::Drawn, x.make = h.cloth;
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

void weather(Building& b, const Ordeal& ordeal, const Traces& traces) {
    if (b.empty()) return;
    const int harm = rundown(b);
    const bool fixed = style::fixed(manner(b).sash); // Nobody opens those.
    for (int32_t k = 0; k < int32_t(b.floors.size()); ++k) {
        const std::vector<Face> walls = faces(b, k);
        Floor& f = b.floors[size_t(k)];
        for (size_t i = 0; i < f.windows.size(); ++i) {
            Window& w = f.windows[i];
            const auto face = std::ranges::find(walls, w.wall, &Face::wall);
            if (w.pane != Pane::Shut || face == walls.end()) continue;
            const int32_t who = f.rooms[size_t(face->room)].household;
            Trace t = who >= 0 && traces ? traces(who) : Trace{};
            t.burnt |= ordeal.burnt;
            constexpr uint32_t aged[] = {0, 5, 16};
            // Heat bursts the glass, and storms throw things through it.
            const uint32_t harmed = aged[harm] + (t.burnt ? 70 : 0) + (t.searched ? broken(k - b.ground) : 0) + (ordeal.battered & bit(face->out) ? 22 : 0);
            det::Rng rng(det::child(who >= 0 ? b.households[size_t(who)].seed : b.request.building, uint64_t(0x3f8000 + k * 256) + i));
            const uint32_t luck = rng.below(100), left = rng.below(100);
            // Nobody gets at the great panes of an office from inside, and few are thrown at so high up.
            const uint32_t spared = b.request.kind == Kind::Office && !t.burnt && k > b.ground ? 4 : 1;
            if (luck < harmed / spared) w.pane = Pane::Broken;
            else if (t.hurried && !fixed && left < 30) w.pane = Pane::Open;
        }
    }
}

std::vector<Fitting> weathered(const Building& b, std::vector<Fitting> fittings, const Ordeal& ordeal, const Traces& traces) {
    if (b.empty()) return fittings;
    Weather w(b, std::move(fittings), ordeal);
    w.units(traces);
    w.heaters();
    w.awnings(traces);
    w.windows(traces);
    w.out.insert(w.out.end(), w.fallen.begin(), w.fallen.end());
    return std::move(w.out);
}

} // namespace be::building
