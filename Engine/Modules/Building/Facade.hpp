#pragma once

#include "Modules/Building/Exterior.hpp"

#include "Core/Deterministic.hpp"

// The space round a building's outside walls, shared by what puts fittings
// there and what checks them. Not part of the public interface.
namespace be::building {

inline constexpr int32_t SlabThickness = 120, RailingHeight = 1100;
// How far light fittings may reach over a street from so high above it on.
// Nothing reaches over any other edge of the plot.
inline constexpr int32_t OverStreet = 2500, StreetReach = 300, WellOverStreet = 4000, WideStreetReach = 600;
// People walk under anything this high, and past anything lower that leaves
// them this much ground.
inline constexpr int32_t Headroom = 2100, Footway = 900;

struct Solid {
    Rect box;
    int32_t bottom = 0, top = 0;
};
inline bool clash(const Solid& a, const Solid& b) {
    return a.bottom < b.top && b.bottom < a.top && !intersect(a.box, b.box).empty();
}

// Space a fitting may not take, unless it hangs on the very thing that needs it.
struct Keep {
    Solid space;
    Host host = Host::Wall;
    int32_t source = -1; // -1: nothing may.
    bool parapet = false;
};

// An outside wall of one storey, seen from outdoors.
struct Face {
    int32_t floor = 0, wall = -1, room = -1; // The room behind it.
    Side out = Side::Front;
    int32_t at = 0;           // The outer surface, across the wall.
    int32_t from = 0, to = 0; // Its ends, along it.
    // The plan of something on it between `a` and `b` along the wall, from
    // `near` to `far` off its surface.
    Rect box(int32_t a, int32_t b, int32_t near, int32_t far) const;
    bool along(const Face& o) const { return out == o.out && at == o.at; }
};
// Every wall of the storey with windows or doors to the open air, or that could have them.
std::vector<Face> faces(const Building&, int32_t floor);
// The wall round a shop's shutter, seen from the street or the arcade.
Face shopfront(const Building&, const Component& shutter);
// Whether a fitting fills a hole in its wall instead of hanging outside it.
constexpr bool inset(Fixture x) { return x == Fixture::Sash || x == Fixture::Shutter; }
// Whether the opening is large and low enough to climb through.
bool climbable(const Floor&, const Window&);
// A balcony's plan outside the face of its wall.
Rect outside(const Building&, const Balcony&, const Floor&);
Side facing(const Building&, const Balcony&);

// The space of windows, doors, balconies and masonry, by storey.
using Keeps = std::vector<std::vector<Keep>>;
Keeps keeps(const Building&, std::span<const Component>);

// Why a fitting cannot be where it is, or null. Leaves out other fittings.
const char* trouble(const Building&, const Keeps&, const Fitting&);

// What is left of `r` once every rectangle of `cover` is taken out of it.
std::vector<Rect> minus(Rect r, std::span<const Rect> cover);
// The open roofs on top of a storey.
std::vector<Rect> roofs(const Building&, int32_t floor);

// Collects fittings, turning down any that find no room.
class Fitter {
public:
    explicit Fitter(const Building&);
    const Building& building;
    std::vector<Fitting> placed;

    bool fits(const Fitting&) const;
    bool put(const Fitting&);
    void withdraw(std::span<const int32_t> which); // Takes some out again, by index in rising order.
    std::span<const Face> walls(int32_t floor) const { return faces_[size_t(floor)]; }
    // The storey's window components, for where each opening begins and ends.
    std::span<const Component> windows(int32_t floor) const { return windows_[size_t(floor)]; }
    std::span<const Component> shutters() const { return shutters_; }

private:
    Keeps keeps_;
    std::vector<std::vector<Face>> faces_;
    std::vector<std::vector<Component>> windows_;
    std::vector<Component> shutters_;
    std::vector<std::vector<int32_t>> byFloor_; // Indices into `placed`.
};

// The parts of the work: the building's own fittings, its roof, and each home's.
struct Manner {
    uint64_t seed = 0;
    uint8_t sash = 0;
    bool aprons = false; // Balconies have solid fronts instead of bars.
    uint8_t apron = 0;
    bool ledges = false; // Air conditioners stand on ledges the architect drew.
    bool heads = false, tanks = false, solar = false;
    uint8_t tank = 0;
    bool bands = false, crest = false;
    bool plant = false; // Air conditioned from the roof.
};
Manner manner(const Building&);
void hangServices(Fitter&, const Manner&);
// What only public buildings have: a porch at the main door, steps to the
// other doors, and ribs or ledges as their cladding wants them.
bool porch(Fitter&, const Face&, int32_t door);
void climbs(Fitter&);
void ribs(Fitter&);
// The straight fronts of a storey, their pieces joined into one.
std::vector<Face> fronts(const Fitter&, int32_t floor);
void topOut(Fitter&, const Manner&);
void dress(Fitter&, const Manner&, int32_t household);

} // namespace be::building
