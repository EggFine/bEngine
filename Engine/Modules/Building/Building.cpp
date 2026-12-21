#include "Modules/Building/Plan.hpp"

namespace be::building {

Building generateWalkUp(const Request&);
Building generateSelfBuilt(const Request&);

uint32_t generatorVersion() { return GeneratorVersion; }

const char* name(Refusal r) {
    static constexpr const char* names[] = {"none", "off_grid", "narrow", "shallow", "unknown_kind"};
    return int(r) < int(Refusal::Count) ? names[int(r)] : "?";
}

const char* name(RoomType t) {
    static constexpr const char* names[RoomTypes] = {"stair", "living", "bedroom", "kitchen", "bath", "hall", "dining", "shop", "storage"};
    return int(t) < RoomTypes ? names[int(t)] : "?";
}

namespace {
// Which plot edge the generator's front edge lands on. A town house fronts a
// street, trying the plot's edges in a fixed order. A walk-up keeps its
// living rooms on the front edge and its stair doors on the back, so when
// only the front edge is a street it turns round to face its doors to it.
Side facing(const Request& req) {
    const uint8_t s = req.plot.streets;
    if (req.kind == Kind::WalkUp && req.plot.width >= StairUnitWidth)
        return (s & bit(Side::Front)) && !(s & bit(Side::Back)) ? Side::Back : Side::Front;
    // Town houses and narrow walk-ups front a street.
    const int32_t least = req.kind == Kind::WalkUp ? TenementWidth : 5400;
    for (Side side : {Side::Front, Side::Back, Side::Left, Side::Right}) {
        const Plot c = canonical(req.plot, side);
        if ((s & bit(side)) && c.width >= least && c.depth >= 9000) return side;
    }
    return Side::Front;
}
} // namespace

Building generate(const Request& req) {
    const Plot& p = req.plot;
    if (p.width <= 0 || p.depth <= 0 || p.width % Grid || p.depth % Grid) return refuse(Refusal::OffGrid);
    const Side front = facing(req);
    Request turned = req;
    turned.plot = canonical(p, front);
    if (!(p.streets & bit(front))) turned.plot.streets = 0;
    Building b;
    switch (req.kind) {
    case Kind::WalkUp: b = generateWalkUp(turned); break;
    case Kind::SelfBuilt: b = generateSelfBuilt(turned); break;
    default: return refuse(Refusal::UnknownKind);
    }
    orient(b, front, p);
    return b;
}

std::vector<int32_t> split(det::Rng& rng, int32_t total, int32_t count, int32_t least) {
    std::vector<int32_t> parts(size_t(count), least);
    for (int32_t left = total - count * least; left > 0; --left) ++parts[rng.below(uint32_t(count))];
    return parts;
}

} // namespace be::building
