#include "Modules/Building/Plan.hpp"

#include <array>

namespace be::building {

Building generateWalkUp(const Request&);
Building generateSelfBuilt(const Request&);

uint32_t generatorVersion() { return GeneratorVersion; }

const char* name(Refusal r) {
    static constexpr const char* names[] = {"none", "off_grid", "narrow", "shallow", "unknown_kind"};
    return int(r) < int(Refusal::Count) ? names[int(r)] : "?";
}

const char* name(RoomType t) {
    static constexpr const char* names[RoomTypes] = {"stair", "living", "bedroom", "kitchen", "bath", "hall", "dining", "shop", "storage", "arcade", "courtyard", "yard", "lobby", "lift",
                                                         "office", "meeting", "restroom"};
    return int(t) < RoomTypes ? names[int(t)] : "?";
}

namespace {
// Plot edges by how nearly they face south: the south edge, its neighbours,
// then the edge opposite. Without a south edge, a fixed order.
std::array<Side, 4> bySun(uint8_t south) {
    int s = 0;
    while (s < 4 && south != bit(Side(s))) ++s;
    if (s == 4) return {Side::Front, Side::Back, Side::Left, Side::Right};
    return {Side(s), Side((s + 1) % 4), Side((s + 3) % 4), Side((s + 2) % 4)};
}

// Which plot edge the generator's front edge lands on.
// - A walk-up keeps its living rooms on the front edge and its stair doors on
//   the back. It turns its living rooms to the south edge if it fits that
//   way; without one, it turns its doors to a street on the front edge.
// - A town house or narrow walk-up fronts a street, the sunniest that fits.
Side facing(const Request& req) {
    const Plot& p = req.plot;
    if (req.kind == Kind::WalkUp) {
        if (p.south)
            for (Side side : bySun(p.south)) {
                const Plot c = canonical(p, side);
                if (c.width >= StairUnitWidth && c.depth >= StairUnitDepth) return side;
            }
        if (p.width >= StairUnitWidth && p.depth >= StairUnitDepth)
            return (p.streets & bit(Side::Front)) && !(p.streets & bit(Side::Back)) ? Side::Back : Side::Front;
    }
    // A shophouse keeps its arcade on the main street, the plot's front.
    if (req.kind == Kind::Shophouse && (p.streets & bit(Side::Front)) && holdsShophouse(p.width, p.depth)) return Side::Front;
    if (req.kind == Kind::Tower) {
        // Towers stand free on estate land: living rooms to the sun, wherever that is.
        for (Side side : bySun(p.south)) {
            const Plot c = canonical(p, side);
            if (c.width >= leastTower().width && c.depth >= leastTower().depth) return side;
        }
        return Side::Front;
    }
    if (req.kind == Kind::Office) {
        // Its entrance on the main street, else on any that it fits.
        for (const Side side : {Side::Front, Side::Back, Side::Left, Side::Right}) {
            const Plot c = canonical(p, side);
            if ((p.streets & bit(side)) && c.width >= leastOffice().width && c.depth >= leastOffice().depth) return side;
        }
        return Side::Front;
    }
    const auto fits = [&](const Plot& c) {
        return req.kind == Kind::Shophouse ? holdsShophouse(c.width, c.depth) : c.width >= HouseWidth && c.depth >= (req.kind == Kind::WalkUp ? TenementDepth : HouseDepth);
    };
    for (Side side : bySun(p.south)) {
        const Plot c = canonical(p, side);
        if ((p.streets & bit(side)) && fits(c)) return side;
    }
    return Side::Front;
}
} // namespace

PlotSize leastPlot(Kind kind) {
    switch (kind) {
    case Kind::WalkUp: return {TenementWidth, TenementDepth};
    case Kind::Shophouse: return {ShophouseWidth, DeepShophouse}; // From 6.4 m of width on, less depth will do.
    case Kind::Tower: return leastTower();
    case Kind::Office: return leastOffice();
    default: return {HouseWidth, HouseDepth};
    }
}

Cladding cladding(const Request& req) {
    if (req.kind != Kind::Office) return Cladding::Painted;
    Request turned = req;
    turned.plot = canonical(req.plot, facing(req));
    return officeCladding(turned);
}

Building generate(const Request& req) {
    const Plot& p = req.plot;
    if (p.width <= 0 || p.depth <= 0 || p.width % Grid || p.depth % Grid) return refuse(Refusal::OffGrid);
    const Side front = facing(req);
    Request turned = req;
    turned.plot = canonical(p, front);
    Building b;
    switch (req.kind) {
    case Kind::WalkUp: b = generateWalkUp(turned); break;
    case Kind::SelfBuilt: b = generateSelfBuilt(turned); break;
    case Kind::Shophouse: b = generateShophouse(turned); break;
    case Kind::Tower: b = generateTower(turned); break;
    case Kind::Office: b = generateOffice(turned); break;
    default: return refuse(Refusal::UnknownKind);
    }
    openRoof(b, turned.plot.streets);
    b.request = req;
    orient(b, front, p);
    settleWindows(b);
    return b;
}

std::vector<int32_t> split(det::Rng& rng, int32_t total, int32_t count, int32_t least) {
    std::vector<int32_t> parts(size_t(count), least);
    for (int32_t left = total - count * least; left > 0; --left) ++parts[rng.below(uint32_t(count))];
    return parts;
}

} // namespace be::building
